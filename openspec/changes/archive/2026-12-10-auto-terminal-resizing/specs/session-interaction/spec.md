# Spec Delta: session-interaction

## MODIFIED Requirements

### Requirement: Interactive console passthrough mode
The system SHALL provide an interactive passthrough mode (`interact`) that hooks the host console directly to the active ConPTY session for human-in-the-loop control, with raw byte streaming, multi-key detachment, and dynamic window resize propagation.

#### Scenario: Live keystroke streaming via raw console mode
- **WHEN** interactive passthrough is invoked on an active session
- **THEN** the host console standard input is placed into raw mode with `ENABLE_LINE_INPUT`, `ENABLE_ECHO_INPUT`, `ENABLE_PROCESSED_INPUT`, and `ENABLE_VIRTUAL_TERMINAL_INPUT` stripped
- **AND** keystrokes are read via atomic stream `ReadFile` and written directly to ConPTY without line buffering or Windows Terminal `win32-input-mode` escape sequences

#### Scenario: Multi-key escape sequence detachment
- **WHEN** the user presses the configured detachment escape sequence (default `Ctrl+]` / `0x1D`), `Ctrl+\` (`0x1C`), or `Ctrl+E` (`0x05`)
- **THEN** interactive passthrough immediately stops, restores the original console mode via RAII, and returns control to the caller

#### Scenario: Child process termination during passthrough
- **WHEN** the child process exits while interactive passthrough is active
- **THEN** interactive passthrough exits cleanly, restores the host console mode, and returns the exit status

#### Scenario: Banner display configuration
- **WHEN** interactive passthrough starts and stops
- **THEN** notice and detach banners default to empty strings for silent operation, but display cleanly with trailing newlines when explicitly configured

#### Scenario: Dynamic window resize propagation
- **WHEN** the user resizes the terminal window while interactive passthrough is active
- **THEN** the system detects the dimension change via `SIGWINCH` on Linux or console buffer size events on Windows
- **AND** updates the pseudo-terminal dimensions in real time so child applications redraw to the new window size
