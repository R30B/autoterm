# Tasks: Auto-Terminal Resizing and Dimension Synchronization

## 1. Terminal Dimension Discovery & Session Resizing

- [x] 1.1 Implement `getHostTerminalSize()` helper to query the host terminal's dimensions (`GetConsoleScreenBufferInfo` on Windows, `ioctl(TIOCGWINSZ)` on Linux) with an 80x24 fallback for non-TTY/headless environments.
- [x] 1.2 Update `TerminalSession::init` on both Windows and Linux to auto-detect dimensions when `cols == 0` or `rows == 0`.
- [x] 1.3 Implement `bool TerminalSession::resize(uint16_t cols, uint16_t rows)` across Windows ConPTY (`ResizePseudoConsole`) and Linux POSIX PTY (`ioctl(masterFd_, TIOCSWINSZ)`).

## 2. Dynamic Resize Event Handling in Interactive Mode

- [x] 2.1 Implement `SIGWINCH` signal monitoring in `ExpectEngine::interact` on Linux in `src/expect.cpp` with RAII handler restoration and auto-resize dispatch.
- [x] 2.2 Implement console buffer size tracking in `ExpectEngine::interact` on Windows in `src/expect.cpp` to propagate live window resize events to ConPTY.

## 3. Lua and DSL Integration

- [x] 3.1 Expose `session:resize(cols, rows)` in Lua metatable in `src/lua_engine.cpp`.
- [x] 3.2 Add `resize` step parsing and execution in YAML DSL runner in `src/script.cpp`.

## 4. Verification & Cross-Platform Testing

- [x] 4.1 Add tests for `resize()` and dimension auto-detection in `tests/test_session.cpp` and `tests/test_lua.cpp`.
- [x] 4.2 Compile with MSVC + Ninja on Windows and GCC + Ninja on Linux (WSL Fedora), verifying all test suites pass.
