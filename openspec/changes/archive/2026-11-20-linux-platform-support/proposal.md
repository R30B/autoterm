# Proposal: Linux Platform Support

## Why

`autoterm` was originally created as a Windows-only terminal automation tool using the ConPTY API. However, approximately 75% of the codebase—including the `ExpectEngine`, embedded Lua 5.4 scripting runtime, ANSI sequence stripper, YAML DSL parser, and CLI frontend—is already standard C++17 with no Windows dependencies.

Extending `autoterm` to run natively on Linux provides a unified, modern terminal automation and scripting experience across both Windows and Linux, replacing legacy Tcl-based `expect` and Python `pexpect` with a fast, zero-dependency C++17/Lua engine on Linux.

## What Changes

- **Platform-Agnostic PTY Abstraction**:
  - Abstract terminal session management so `ConPtySession` (Windows) and a new `PosixPtySession` (Linux) share a unified interface or polymorphic abstraction (`TerminalSession`).
  - Implement Linux pseudo-terminal allocation and process execution using POSIX `openpty()` / `forkpty()`, `termios`, and `execvp()`.
- **Cross-Platform Build System (CMake)**:
  - Update `CMakeLists.txt` to conditionally compile Windows-specific files (`src/platform/windows/session.cpp`) on `WIN32` and Linux-specific files (`src/platform/linux/session.cpp`) on UNIX/Linux.
  - Link `libutil` (`-lutil`) on Linux where needed for `openpty`.
  - Ensure embedded Lua, yaml-cpp, CLI11, and GoogleTest build identically on Linux (GCC/Clang) and Windows (MSVC/Clang).
- **Cross-Platform Tests & CLI**:
  - Ensure all 51 existing test cases (process spawning, pattern matching, script running, CLI execution, Lua scripting) run and pass on Linux environments (e.g. WSL Fedora/CentOS/Ubuntu).

## Capabilities

### New Capabilities
*(None - existing capabilities are expanded cross-platform).*

### Modified Capabilities
- `process-spawning`: Expands the process spawning requirement to support POSIX pseudo-terminals (`openpty`/`forkpty`) on Linux alongside Windows ConPTY.
- `cli`: Supports building and running `autoterm` on Linux distributions with POSIX shell environments.

## Impact

- **Affected Code**:
  - `include/autoterm/session.h`: Decouple Windows-specific types (`HANDLE`, `HPCON`, `PROCESS_INFORMATION`) behind platform guards or a unified header interface.
  - `src/session.cpp` $\to$ move Windows implementation to `src/platform/windows/session.cpp` and implement Linux in `src/platform/linux/session.cpp`.
  - `CMakeLists.txt`: Add platform detection (`if(WIN32) ... else() ... endif()`).
- **Dependencies**: No external runtime dependencies introduced; uses native glibc/libutil on Linux.
- **Breaking Changes**: None. All existing Windows functionality and Lua/CLI APIs remain identical.
