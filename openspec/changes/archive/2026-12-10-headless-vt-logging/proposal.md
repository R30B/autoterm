# Proposal: Headless Virtual Terminal Emulation for Live Transcript Logging

## Why

Windows ConPTY frequently emits absolute cursor positioning (`CSI <row>;<col>H`), cursor-forward spacing (`CSI <n>C`), in-place `\r` progress overwrites, and line erasures (`CSI K`) rather than raw spaces or `\r\n` newlines. Because the current `TranscriptLogger` strips escape sequences with a stateless regex (`stripAnsi`), distinct terminal lines and spaced tokens concatenate into single corrupted lines (for example merging URLs and `Last login:` in SSH MOTD transcripts), while edge cases keep accumulating across shells and platforms.

## What Changes

- Embed **`neovim/libvterm`** (C99 static library via CMake `FetchContent`) into `autoterm_lib` with zero runtime dependencies and zero Perl build prerequisites.
- Replace stateless regex stripping in `TranscriptLogger` with an in-memory `VTerm` + `VTermScreen` terminal emulator (`Pimpl`) synchronized with the backing session window dimensions (`resize(cols, rows)`).
- Stream transcript lines in real time using a **committed-row cursor watermark** combined with `sb_pushline` / `moverect` / `movecursor` callbacks so completed rows flush immediately to disk without waiting for a 24-row scrollback eviction and without emitting duplicate lines.
- Preserve ANSI/OSC sentinel echo stripping on flushed lines, normalize bare `\n` via ANSI LNM mode, and handle full-screen clears (`CSI 2J`) and alternate screen transitions (`?1049h`/`?1049l`) cleanly without frame spam.
- Upgrade `ExpectEngine::stripAnsi` to translate ConPTY cursor row jumps (`CSI H`/`f`) into newlines and cursor-forward sequences (`CSI <n>C`) into spaces so pattern matching and quiescence command output avoid concatenated tokens.

## Capabilities

### New Capabilities
- `transcript-logging`: Headless VT-backed session transcript logging (`TranscriptLogger`) producing clean, accurately line-broken UTF-8 `.log` files in real time across ConPTY and POSIX PTYs.

### Modified Capabilities
- `pattern-matching`: Extend `Strip ANSI escape sequences from match input` so cursor positioning (`CSI H`/`f`) and cursor-forward (`CSI C`) sequences preserve line breaks and spaces when ANSI stripping is enabled.

## Impact

- `CMakeLists.txt`: Add `FetchContent_Declare(libvterm ...)` (`vterm_lib` C99 static target) and link into `autoterm_lib`.
- `include/autoterm/transcript.h`, `src/transcript.cpp`: Add `resize(uint16_t cols, uint16_t rows)` and `VTerm` live-commit engine; preserve public constructor, `log`, `flush`, `getFilePath`, `generateLogFileName`.
- `src/session_manager.cpp`: Propagate initial session dimensions (`getCols()`, `getRows()`) and runtime window resizes to `SessionWindow::logger`.
- `src/ansi.cpp`: Preserve line breaks on `CSI H`/`f` and spaces on `CSI C` when stripping ANSI escape codes.
- `tests/test_session_manager.cpp`, `tests/test_expect.cpp`: Add unit tests covering ConPTY cursor jumps, cursor-forward spacing, `\r` overwrites, `CSI K`, >24-line scrolling without duplicates, mid-screen live flushing, altscreen, and resize.
