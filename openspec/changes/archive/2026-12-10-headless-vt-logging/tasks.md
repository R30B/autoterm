# Tasks

## 1. Build System & `libvterm` Integration

- [x] 1.1 Declare `neovim/libvterm` (`GIT_TAG 934bc2fbf21800ac3458a499df8820ca5fb45fd3`) in `CMakeLists.txt` via `FetchContent_Populate`, compile `src/*.c` as static C99 library `vterm_lib`, link `vterm_lib` into `autoterm_lib`, and verify CMake configure + build of `vterm_lib` succeeds cleanly on MSVC Windows.

## 2. Headless `VTerm` `TranscriptLogger` Implementation

- [x] 2.1 Add Pimpl state (`Impl`) and `resize(uint16_t cols, uint16_t rows)` declaration in `include/autoterm/transcript.h` while preserving existing public signatures, and verify downstream callers compile cleanly.
- [x] 2.2 Implement `VTerm` + `VTermScreen` setup (UTF-8, LNM newline mode `\x1b[20h`, altscreen support), `committedRow_` live-commit callbacks (`movecursor`, `sb_pushline`, `moverect`, `damage`, `settermprop`), UTF-8 row extraction, and sentinel sanitization in `src/transcript.cpp`, verifying real-time flushing before 24 rows and zero duplicate lines across scrolling.
- [x] 2.3 Implement live active-prompt trailing-line rewriting (`activeLineOffset_` + shared cross-platform seek/truncate handles + soft-wrap continuation handling) so waiting prompts and in-place backspaces update the `.log` file immediately without premature newlines.
- [x] 2.4 Expand `TranscriptLogger` unit tests in `tests/test_session_manager.cpp` covering SGR/sentinel cleanup, ConPTY `CSI H`/`CSI C` jumps, `\r` overwrites, `CSI K`, >24-line scrolling without duplicates, mid-screen live flushing, `\x1b[2J\x1b[H` pre-clear preservation, altscreen suppression, live typing + backspace shrinking + soft-wrap backspace, and `resize()`, verifying `ctest -R SessionManager` passes.

## 3. Session Dimension Sync & `ExpectEngine::stripAnsi` Normalization

- [x] 3.1 Synchronize `SessionWindow::logger` initial dimensions (`getCols()`, `getRows()`) in `src/session_manager.cpp` (`spawnWindowInstance`) and runtime `resizeWindow` / session resize paths if applicable, verifying multi-window session spawning compiles and passes tests.
- [x] 3.2 Update `ExpectEngine::stripAnsi` in `src/ansi.cpp` to normalize `CSI <n>C` into spaces and `CSI <r>;<c>H` / `CSI f` into `\n`, and add regression tests in `tests/test_expect.cpp` verifying both existing SGR cases and ConPTY cursor-jump/forward normalization pass.

## 4. Cross-Platform Verification & Live SSH Integration

- [x] 4.1 Run full CMake build and `ctest --output-on-failure` on Windows (MSVC Release) and Linux (WSL Fedora GCC), verifying 100% test pass rate with zero regressions.
- [x] 4.2 Run `examples/session_multiwindow_ssh.lua` live against the local SSH lab hosts (`192.168.1.12`, `192.168.1.13`, `192.168.1.14`) and inspect `logs/ssh-lab_vm*.log` to confirm Bodhi MOTD URLs, `Last login`, prompts, and spaced commands render on cleanly separated lines in real time.
