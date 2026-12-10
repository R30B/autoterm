# Design: Linux Platform Support

## Context

`autoterm` was originally architected for Windows 10/11 using the ConPTY API. While `ExpectEngine`, Lua 5.4, YAML DSL, ANSI stripping, and the CLI are platform-independent C++17, process spawning and terminal handle management in `ConPtySession` are tightly coupled to Win32 APIs (`windows.h`, `HPCON`, `CreateProcessW`, `HANDLE`).

See `proposal.md` for the motivation and high-level goals.

## Goals / Non-Goals

**Goals:**
- Provide native Linux support for `autoterm` using POSIX pseudo-terminals (`openpty`, `termios`, `fork`, `execvp`).
- Maintain 100% backward compatibility on Windows (MSVC + ConPTY).
- Maintain an identical public C++ API, Lua scripting API (`autoterm.spawn`), and CLI options across platforms.
- Separate platform-specific implementation files (`src/platform/windows/session.cpp` vs `src/platform/linux/session.cpp`) managed cleanly via CMake.

**Non-Goals:**
- Supporting legacy Unix systems without POSIX PTY support.
- Building a full TUI multiplexer (tabs/panes); visual terminal multiplexing remains outside `autoterm` scope.
- Replacing Linux `tmux` for human interactive multitasking.

## Decisions

### D1: Platform File Organization & CMake Dispatch
**Decision**: Organize platform-specific implementations into dedicated platform directories under `src/platform/`:
- `src/platform/windows/session.cpp`: Windows ConPTY implementation (`CreatePseudoConsole`, `CreateProcessW`, Win32 pipes).
- `src/platform/linux/session.cpp`: Linux POSIX PTY implementation (`openpty`, `fork`, `execvp`, POSIX pipes/threads).

In `CMakeLists.txt`:
```cmake
if(WIN32)
    target_sources(autoterm_lib PRIVATE src/platform/windows/session.cpp)
    target_link_libraries(autoterm_lib PUBLIC kernel32)
else()
    target_sources(autoterm_lib PRIVATE src/platform/linux/session.cpp)
    find_library(UTIL_LIB util)
    if(UTIL_LIB)
        target_link_libraries(autoterm_lib PUBLIC ${UTIL_LIB})
    endif()
endif()
```
*Rationale*: Clean separation prevents messy `#ifdef _WIN32` blocks throughout the codebase, keeps `src/` root clean, and provides a scalable home for future platform code (e.g. IPC transports).

### D2: Unified Session Class Architecture (`TerminalSession` / `ConPtySession`)
**Decision**: Keep the primary class name `TerminalSession` with `using ConPtySession = TerminalSession;` for full backwards compatibility with all existing code, tests, and Lua bindings.

In `include/autoterm/session.h`:
- Platform types are conditional:
  - On `_WIN32`: `HPCON`, `HANDLE`, `PROCESS_INFORMATION`.
  - On Linux/POSIX: `pid_t childPid_`, `int masterFd_`, `int exitCode_`.
- Public methods remain identical:
  - `sendInput(const std::string&)`
  - `readAvailable()`
  - `waitForData(timeoutMs)`
  - `isRunning()`
  - `exitCode()`
  - `terminate()`
  - `setOutputCallback(...)`

### D3: Linux PTY Process Creation (`openpty` + `fork` + `execvp`)
**Decision**: Use `openpty()` from `<pty.h>` (or `<util.h>`) to allocate master/slave PTY file descriptors.
1. `openpty(&masterFd, &slaveFd, nullptr, &winsize, nullptr)` sets up terminal rows/cols.
2. `fork()`:
   - **Child process**:
     - Closes `masterFd`.
     - Sets session ID: `setsid()`.
     - Acquires controlling terminal: `ioctl(slaveFd, TIOCSCTTY, nullptr)`.
     - Duplicates `slaveFd` to `STDIN_FILENO`, `STDOUT_FILENO`, and `STDERR_FILENO`.
     - Applies environment variables.
     - Calls `execvp()`.
   - **Parent process**:
     - Closes `slaveFd`.
     - Spawns a background reader thread monitoring `masterFd` with `poll()` or `select()`, buffering output chunks exactly like the Windows reader thread.

### D4: Raw Interactive Console Mode on Linux (`ExpectEngine::interact`)
**Decision**:
- On Windows: Uses `GetConsoleMode` / `SetConsoleMode` (`ENABLE_VIRTUAL_TERMINAL_PROCESSING`).
- On Linux: Uses `tcgetattr(STDIN_FILENO, &orig)` and `cfmakeraw(&raw)` followed by `tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw)` to enter raw VT passthrough mode, restoring original terminal attributes upon detachment (<kbd>Ctrl</kbd>+<kbd>]</kbd>).

## Risks / Trade-offs

- **[Risk] Library dependency on `libutil` on Linux**: Some Linux distros (older glibc) package `openpty` in `libutil.so`, while musl/modern glibc integrate it directly into libc.
  - *Mitigation*: CMake uses `find_library(UTIL_LIB util)` and links conditionally.
- **[Risk] Terminal size propagation**: Resizing the terminal window during interactive mode.
  - *Mitigation*: Handle `SIGWINCH` on Linux and call `ioctl(masterFd, TIOCSWINSZ, &ws)`.
