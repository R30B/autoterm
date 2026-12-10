# Design: Auto-Terminal Resizing and Dimension Synchronization

## Context

`autoterm` spawns pseudo-terminals on Windows (ConPTY) and Linux (POSIX PTY). Until now, initial dimensions have defaulted to 80x24 unless explicitly configured, and no mechanism existed to resize the PTY or monitor window resize signals (`SIGWINCH`). When running full-screen interactive tools like `nano`, `htop`, or remote SSH sessions, this geometry mismatch leads to cursor corruption and truncated viewport rendering.

See `proposal.md` for the motivation and high-level goals.

## Goals / Non-Goals

**Goals:**
- Auto-detect the host terminal window size on session creation when connected to an interactive TTY.
- Provide a cross-platform `resize(uint16_t cols, uint16_t rows)` method on `TerminalSession` and expose it to Lua (`session:resize`).
- Synchronize terminal geometry dynamically in real time during `ExpectEngine::interact` via `SIGWINCH` on Linux and console buffer tracking on Windows.
- Ensure full-screen TUI apps (e.g. `nano`, `vim`, `htop`) render across the entire terminal window without clipping or line overwriting.

**Non-Goals:**
- Emulating terminal window sizes for headless CI runs where standard output is redirected to a non-TTY pipe or file.
- Writing a virtual window manager or layout engine; `autoterm` synchronizes terminal dimensions, not visual panes.

## Decisions

### D1: Host Terminal Dimension Discovery Utility
**Decision**: Implement a cross-platform helper `std::pair<uint16_t, uint16_t> getHostTerminalSize()`:
- On Windows:
  ```cpp
  CONSOLE_SCREEN_BUFFER_INFO csbi{};
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  if (GetConsoleScreenBufferInfo(hOut, &csbi)) {
      uint16_t cols = static_cast<uint16_t>(csbi.srWindow.Right - csbi.srWindow.Left + 1);
      uint16_t rows = static_cast<uint16_t>(csbi.srWindow.Bottom - csbi.srWindow.Top + 1);
      if (cols > 0 && rows > 0) return {cols, rows};
  }
  return {80, 24};
  ```
- On Linux:
  ```cpp
  struct winsize ws{};
  if (ioctl(STDIN_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
      return {ws.ws_col, ws.ws_row};
  }
  return {80, 24};
  ```
*Rationale*: When `config.cols == 0` or `config.rows == 0` (or defaulted in CLI / Lua), this helper guarantees that interactive sessions immediately match the user's real screen instead of restricting it to 80x24.

### D2: Dynamic Runtime PTY Resize
**Decision**: Add `bool resize(uint16_t cols, uint16_t rows)` to `TerminalSession`:
- Windows:
  ```cpp
  COORD coord{static_cast<SHORT>(cols), static_cast<SHORT>(rows)};
  HRESULT hr = ResizePseudoConsole(hPC_, coord);
  return SUCCEEDED(hr);
  ```
- Linux:
  ```cpp
  struct winsize ws{};
  ws.ws_col = cols;
  ws.ws_row = rows;
  return ioctl(masterFd_, TIOCSWINSZ, &ws) == 0;
  ```
*Rationale*: In POSIX, `ioctl(TIOCSWINSZ)` updates the slave PTY size and kernel immediately dispatches `SIGWINCH` to the foreground process group. For Windows ConPTY, `ResizePseudoConsole` signals the driver and causes the child console application to receive a buffer resize event.

### D3: Interactive Mode Real-Time Resize Forwarding
**Decision**:
- **On Linux**:
  Install a `SIGWINCH` signal handler using `sigaction` inside `ExpectEngine::interact`:
  - When `SIGWINCH` fires, set an `std::atomic<bool> g_winchReceived{false};`.
  - In the 50ms `poll()` loop, if `g_winchReceived` is flagged, fetch the updated `ioctl(STDIN_FILENO, TIOCGWINSZ)` and call `session_->resize(cols, rows)`.
  - An RAII signal guard restores the original `struct sigaction` when `interact` finishes.
- **On Windows**:
  In the `WaitForMultipleObjects` 50ms wait loop, query `GetConsoleScreenBufferInfo`. If dimensions differ from the previous known dimensions, call `session_->resize(cols, rows)`.
*Rationale*: This automatically forwards resize events to OpenSSH (`ssh`), which transmits `SSH_MSG_CHANNEL_WINDOW_CHANGE` across SSH hops to the remote VM without any user intervention.

### D4: Lua and DSL Bindings
**Decision**:
- Lua: Expose `session:resize(cols, rows)` in the session metatable.
- YAML DSL: Support `resize: { cols: 120, rows: 40 }` as a script step type.

## Risks / Trade-offs

- **[Risk] Headless / Non-TTY Execution**: When running in automated CI or redirected stdout (e.g. tests or logging to file), `ioctl(TIOCGWINSZ)` and `GetConsoleScreenBufferInfo` fail or return 0.
  - *Mitigation*: The discovery function verifies `isatty` / `FILE_TYPE_CHAR` and safely falls back to standard 80x24.
- **[Risk] Signal Handler Safety in Multi-threaded Contexts**: Signal handlers must be minimal and async-signal-safe.
  - *Mitigation*: The `SIGWINCH` handler only flips a single `std::atomic<bool>`, leaving all `ioctl` and session method calls to the main interactive loop.
