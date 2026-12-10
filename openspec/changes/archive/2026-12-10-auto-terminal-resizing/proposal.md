# Proposal: Auto-Terminal Resizing and Dimension Synchronization

## Why

Currently, `autoterm` initializes pseudo-terminal sessions (Windows ConPTY and Linux POSIX PTY) with a hardcoded fallback size of 80 columns by 24 rows unless explicitly overridden. When users attach interactive sessions (`interact`), SSH into remote systems, or launch full-screen TUI applications like `nano`, `vim`, or `htop`, this geometry mismatch causes severe display corruption:
1. `nano` renders in an 80x24 box while the physical terminal is 140+ columns wide and 40+ rows tall.
2. Upon exit from `nano`, cursor restoration places the prompt at row 24 without clearing the rest of the physical line, causing subsequent command input and output (e.g. `pwdc Pictures Public Templates Videos`) to overwrite existing lines and get trapped at the bottom row.
3. Resizing the terminal window during live passthrough is never detected or propagated to the child process.

Resolving this with automatic host window dimension detection on startup and dynamic `SIGWINCH` / console resize synchronization in interactive mode provides seamless full-screen terminal experience on both Windows and Linux.

## What Changes

- **Host Terminal Geometry Auto-Detection**:
  - When configuring a `TerminalSession`, if column or row dimensions are set to 0 (or default), detect the host terminal's actual dimensions (`GetConsoleScreenBufferInfo` on Windows, `ioctl(STDIN_FILENO, TIOCGWINSZ)` on Linux) when attached to a TTY.
  - Fall back to standard 80x24 only when spawned in headless or non-interactive environments (pipes/redirects).
- **Runtime PTY Resize API**:
  - Add `TerminalSession::resize(uint16_t cols, uint16_t rows)`:
    - On Windows: invoke `ResizePseudoConsole(hPC_, {cols, rows})`.
    - On Linux: invoke `ioctl(masterFd_, TIOCSWINSZ, &ws)`.
  - Expose `session:resize(cols, rows)` in the Lua scripting API.
- **Dynamic Window Resizing during Interactive Mode (`interact`)**:
  - On Linux: install a `SIGWINCH` signal handler during `ExpectEngine::interact` that queries the updated window size and calls `session_->resize(cols, rows)`.
  - On Windows: check for console window/buffer size changes during the interactive wait loop and call `session_->resize(cols, rows)`.
  - Propagate window resize events to child processes (such as `ssh`, which forwards `SSH_MSG_CHANNEL_WINDOW_CHANGE` to remote hosts).

## Capabilities

### New Capabilities
*(None - existing capabilities are expanded).*

### Modified Capabilities
- `process-spawning`: Adds auto-detection of host terminal dimensions on session creation and dynamic PTY resizing (`TerminalSession::resize`).
- `session-interaction`: Adds real-time window resize event propagation (`SIGWINCH` on Linux / console resize on Windows) during interactive passthrough (`interact`).

## Impact

- **Affected Code**:
  - `include/autoterm/session.h`: Add `bool resize(uint16_t cols, uint16_t rows)`.
  - `src/platform/windows/session.cpp`: Implement `ResizePseudoConsole` and initial `GetConsoleScreenBufferInfo` auto-detection.
  - `src/platform/linux/session.cpp`: Implement `ioctl(TIOCSWINSZ)` and initial `ioctl(TIOCGWINSZ)` auto-detection.
  - `src/expect.cpp`: Add `SIGWINCH` listener (Linux) and console size check (Windows) in `ExpectEngine::interact`.
  - `src/lua_engine.cpp`: Expose `session:resize(cols, rows)`.
- **Breaking Changes**: None. Default programmatic behavior remains backward-compatible.
