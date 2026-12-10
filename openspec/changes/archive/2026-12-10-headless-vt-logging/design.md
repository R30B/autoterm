# Design: Headless Virtual Terminal Emulation for Live Transcript Logging

## Context

See `proposal.md` for motivation. Currently `TranscriptLogger` appends chunks into a string buffer, slices at `\n`, and runs `ExpectEngine::stripAnsi()` plus `sentinelSuffixPattern` regex cleanup. Under Windows ConPTY, visual updates frequently arrive via VT cursor positioning (`CSI r;cH`, `CSI nC`, `\r`, `CSI K`, `CSI 2J`) rather than clean `\r\n` bytes, producing merged lines and missing spaces in session logs. Meanwhile, `SessionWindow` already owns both `TerminalSession` (with initial `cols`/`rows` and `resize()`) and `TranscriptLogger`.

## Goals / Non-Goals

**Goals:**
- Render every byte emitted by ConPTY/PTY sessions through a full ANSI/ECMA-48/xterm terminal state machine (`neovim/libvterm`) inside `TranscriptLogger`.
- Flush completed transcript lines immediately to disk (single-line latency, not 24-row viewport batching) with zero duplicate lines across bottom scrolling and resize.
- Keep `vterm.h` private behind Pimpl in `TranscriptLogger` so external headers (`include/autoterm/transcript.h`) stay clean.
- Build completely statically from source via CMake `FetchContent` on both MSVC (Windows) and GCC/Clang (Linux) without Perl or external DLLs.
- Improve `ExpectEngine::stripAnsi()` to preserve spaces on `CSI <n>C` and line breaks on `CSI <r>;<c>H` / `CSI f` when cursor moves row-to-row.

**Non-Goals:**
- Adding tmux `capture-pane` / scrollback query CLI commands or storing rendered color/attribute styled HTML logs.
- Replacing `ExpectEngine`'s fast streaming regex matcher with full `VTerm` snapshots on every expect poll (which would disrupt streaming prompt/echo matching and sentinel token detection).

## Decisions

### 1. Terminal Emulator Choice: `neovim/libvterm` (C99 Static Library)
- **Decision**: Fetch `neovim/libvterm` (`GIT_TAG 934bc2fbf21800ac3458a499df8820ca5fb45fd3`) via CMake `FetchContent_Populate` and compile `${libvterm_SOURCE_DIR}/src/*.c` as a static C99 library `vterm_lib`, matching how `lua_lib` is built in `CMakeLists.txt`.
- **Rationale**:
  - Mature xterm/VT220 parser tested extensively by Neovim across Windows/Linux/macOS.
  - Zero C++ template bloat, tiny ~3,500 LOC footprint, MIT license.
  - Unlike upstream Launchpad `libvterm`, `neovim/libvterm` commits pre-generated `.inc` character tables (`src/encoding/*.inc`, `src/fullwidth.inc`), eliminating any Perl build dependency on Windows/Linux.
- **Alternatives Considered**: Microsoft Terminal `terminalparser` (heavy WinRT/TIL/C++20 coupling), `libtsm` (Linux-focused autotools), custom regex patch-ups (brittle whack-a-mole for `CSI K`, `CSI A/B`, `\r`, wrap).

### 2. Real-Time Line Streaming: `committedRow_` Watermark + Callback Invariants
- **Decision**: Maintain `int committedRow_ = 0` (the first primary-screen row index not yet emitted to disk) plus a per-row `dirtyRows_` vector inside `TranscriptLogger::Impl`, hooking `VTermScreenCallbacks`:
  - **`movecursor(pos, oldpos, ...)`**:
    - Skip while alternate screen (`inAltScreen_`) is active.
    - When cursor advances downward (`pos.row > committedRow_`), immediately commit rows `committedRow_ .. pos.row - 1` (reading cells BEFORE any subsequent clear/jump in the same chunk can overwrite them) and advance `committedRow_ = pos.row`.
    - When cursor jumps upward (`pos.row < committedRow_`, e.g., after `\x1b[2J\x1b[H`), set `committedRow_ = pos.row` and rely on `dirtyRows_[r]` (set by `damage`) so non-modified previously committed rows are not duplicated, while freshly cleared/overwritten rows ARE committed cleanly when cursor next descends past them.
  - **`sb_pushline(cols, cells, ...)`**:
    - When scrolling off row 0 of the primary screen:
      - If `committedRow_ == 0`, row 0 was never committed yet -> extract, sanitize, and write immediately.
      - Else (`committedRow_ > 0`), row 0 was already committed -> decrement `committedRow_--` (zero duplicates!).
  - **`moverect(dest, src, ...)`**:
    - After `libvterm` finishes shifting `scrollrect` cells upward on bottom-row `\n` (which leaves `cursor.row` unchanged so `movecursor` does not fire!), flush `committedRow_ .. cursor.row - 1` immediately inside `moverect` so the just-scrolled bottom row hits disk right away instead of staying buffered in `committedRow_` before a possible same-chunk `\x1b[2J`.
  - **`settermprop(VTERM_PROP_ALTSCREEN)`**:
    - Track `inAltScreen_` boolean; suppress live commits while inside alternate screen TUI apps (`vim`/`less`/`htop`).
  - **`damage(rect, ...)`**:
    - Mark affected primary rows dirty in `dirtyRows_`; if a full-screen erase covers row `0 .. rows_ - 1` (`rect.start_row == 0 && rect.end_row >= rows_ && !inAltScreen_` via clear), track full-screen clear state so refreshed rows below/at row 0 re-commit accurately.
- **Rationale**: Combines single-line interactive responsiveness (zero 24-row batch lag) with exact chronological ordering across arbitrary mid-screen jumps and high-volume bottom scrolling.

### 2b. Live Active-Prompt Preview (`activeLineOffset_` + File Truncate)
- **Decision**: Maintain `uint64_t activeLineOffset_` pointing to the byte offset immediately after the last permanently committed `\n`. Instead of append-only `std::ofstream`, open the transcript file with explicit read/write shared handles (`CreateFileA` + `FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE` + `SetFilePointerEx` / `SetEndOfFile` on Windows; `open(O_RDWR | O_CREAT)` + `lseek` / `ftruncate` on Linux).
  - Before permanently committing completed lines (`\n` / scroll), rewind to `activeLineOffset_` and overwrite any temporary preview.
  - At the end of `TranscriptLogger::log()`, extract the active logical line starting at `committedRow` (joining soft-wrapped rows where `lineinfo->continuation == 1` so wrapped backspaces stay consistent), sanitize sentinels, write the active line after `activeLineOffset_` without `\n`, and truncate EOF to `activeLineOffset_ + preview.size()`.
  - Inside `inAltScreen`, suppress preview updates so primary prompt state stays intact.
- **Rationale**: Snapshot readers and LLMs see `[some prompt]#commands` → `[some prompt]#comma` and waiting prompts (`password: `, `~$ `) in real time while interactive editing happens, without leaving trailing `\n` artifacts or duplicate partial frames.

### 3. Newline Normalization (`LNM`) & Sentinel Token Sanitization
- **Decision**: Send ANSI LNM enable (`"\x1b[20h"`) to `vt_` after `vterm_screen_reset()` (and after hard resets if any) so standalone `\n` resets column to 0 in addition to advancing vertically. Run existing `sentinelSuffixPattern` regex over each extracted UTF-8 row before writing to `fileStream_` (dropping lines whose entire content was an internal sentinel, or keeping non-empty lines trimmed of trailing right-edge spaces).
- **Rationale**: Preserves exact compatibility with Linux cooked PTY `\r\n`, ConPTY `CSI H`/`\r\n`, and direct raw-`\n` callers/unit tests (`"line1\nline2\n"`). Notice `VTermScreen` strips CSI/SGR/OSC sequences natively before text extraction; only textual echoed shell sentinels (`; __at_end`, `__AUTOTERM_END_...__`, etc.) remain to be filtered by `sentinelSuffixPattern` (including orphaned `]133;` fragments if emitted raw).

### 4. Cell Extraction & Trim Rules
- **Decision**: Extract a row `[0, cols)` using `vterm_screen_get_cell()` directly rather than `vterm_screen_get_text()`, converting UCS codepoints to UTF-8, skipping continuation cells (`chars[0] == (uint32_t)-1`), buffering empty (`chars[0] == 0`) cells as padding spaces emitted only when followed by non-empty glyphs, and trimming trailing spaces at the right edge of the row.
- **Rationale**: `vterm_screen_get_cell` gives direct per-row control, handles combining characters (`chars[i]` up to `VTERM_MAX_CHARS_PER_CELL`), avoids extra full-screen buffer allocations, and naturally drops right-edge blank cells.

### 5. Lightweight ConPTY Normalization in `ExpectEngine::stripAnsi()`
- **Decision**: Before removing generic CSI sequences in `src/ansi.cpp`, translate cursor-forward `\x1b[<n>C` into `std::min(n, 256)` ASCII spaces and cursor-position `\x1b[<r>;<c>H` / `\x1b[<r>;<c>f` (and `\x1b[H` / `\x1b[f`) into `"\n"`.
- **Rationale**: Keeps `ExpectEngine::stripAnsi` fast and stateless for high-frequency `expect()` regex matching and quiescence command output while fixing missing spaces (`PS D:\>ssh`) and merged lines (`urlLast login:`).

## Risks / Trade-offs

- **Risk**: `libvterm` C99 files compiled under MSVC (`cl.exe`) might emit warnings or C99-extension errors (e.g., designated initializers, POSIX `__attribute__`, or VLAs). → **Mitigation**: Test compilation cleanly on both MSVC Release (`C_STANDARD 99`, `_CRT_SECURE_NO_WARNINGS`) and GCC Linux; add target-local compile flags (`-Wno-...` or C11 if needed — zero edits to vendored `libvterm` files).
- **Risk**: `movecursor` on spurious upward-then-downward ConPTY cursor jitter without erasing text might re-emit committed rows. → **Mitigation**: Track `maxCommittedRow_` alongside per-row `dirtyRows_` flags cleared on commit and set on `damage`; rows below `maxCommittedRow_` only re-commit if `dirtyRows_[r]` became true.
- **Risk**: `CSI H` in `ExpectEngine::stripAnsi()` inserts extra `\n` when existing tests check SGR-only ANSI strings. → **Mitigation**: `CSI H`/`f` is distinct from SGR (`CSI ... m`); existing tests (`\x1b[32mSuccess\x1b[0m`) are completely unaffected, and we verify all `test_expect` suites pass.
