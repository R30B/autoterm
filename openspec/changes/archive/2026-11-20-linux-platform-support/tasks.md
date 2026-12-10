# Tasks: Linux Platform Support

## 1. Header & Type Decoupling

- [x] 1.1 Decouple `include/autoterm/session.h` and `types.h` by guarding `<windows.h>` under `#ifdef _WIN32`. Add Linux POSIX types (`pid_t`, file descriptors) under `#else`.
- [x] 1.2 Define `TerminalSession` as the primary session class with a backward-compatibility alias `using ConPtySession = TerminalSession;`. Verify Windows compilation is unaffected.

## 2. Platform Implementation Split & CMake Configuration

- [x] 2.1 Move Windows implementation from `src/session.cpp` to `src/platform/windows/session.cpp`.
- [x] 2.2 Implement `src/platform/linux/session.cpp` using POSIX `openpty()`, `fork()`, `execvp()`, reader thread with `poll()`/`select()`, process wait, and clean signal termination.
- [x] 2.3 Update `CMakeLists.txt` with platform dispatch (`src/platform/windows/session.cpp` on `WIN32`, `src/platform/linux/session.cpp` on UNIX), linking `libutil` where required on Linux.

## 3. Interactive Mode on Linux

- [x] 3.1 Update `ExpectEngine::interact` in `src/expect.cpp` to support raw terminal passthrough on Linux using `termios` (`tcgetattr`, `cfmakeraw`, `tcsetattr`) and <kbd>Ctrl</kbd>+<kbd>]</kbd> escape detachment.
- [x] 3.2 Ensure consistent line-ending handling (`\r\n` vs `\n`) between Windows ConPTY and Linux POSIX PTY.

## 4. Verification & Test Suite

- [x] 4.1 Compile on Windows with MSVC + Ninja and verify all 51 tests pass in `autoterm_tests.exe`.
- [x] 4.2 Compile on Linux (WSL Fedora / GCC) and verify all test suites (`SessionTest`, `ExpectTest`, `ScriptTest`, `CliTest`, `LuaTest`) pass.
