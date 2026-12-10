# session-interaction Specification

## Purpose
Sends input to spawned processes and manages interactive sessions, including keystroke injection, line-based input, special key sequences, chained session hopping through multiple remote hosts, and live bidirectional console passthrough (`interact`).

## Requirements

### Requirement: Send a line of text to a process
The system SHALL send a string followed by a newline character to the spawned process's stdin.

#### Scenario: Send a command
- **WHEN** the caller sends the text `"ls -la"`
- **THEN** the string `"ls -la\n"` is written to the process's input pipe
- **AND** the process receives and processes the command

### Requirement: Send raw text without newline
The system SHALL support sending raw text to the process without appending a newline.

#### Scenario: Send partial input
- **WHEN** the caller sends raw text `"yes"` without newline
- **THEN** exactly `"yes"` is written to the process's input pipe with no trailing newline

### Requirement: Send special key sequences
The system SHALL support sending control characters and special key sequences (e.g., Ctrl+C, Ctrl+D, Ctrl+Z, Tab, Escape, arrow keys).

#### Scenario: Send Ctrl+C to interrupt
- **WHEN** the caller sends the Ctrl+C key sequence
- **THEN** the byte `0x03` (ETX) is written to the process's input pipe
- **AND** the process receives the interrupt signal

#### Scenario: Send Tab for completion
- **WHEN** the caller sends the Tab key
- **THEN** the byte `0x09` (HT) is written to the process's input pipe

#### Scenario: Send arrow keys
- **WHEN** the caller sends an Up Arrow key
- **THEN** the appropriate VT escape sequence (`\x1b[A`) is written to the input pipe

### Requirement: Interactive expect-send loop
The system SHALL support chaining multiple expect-then-send steps in sequence, where each send occurs only after its preceding expect matches.

#### Scenario: SSH login automation
- **WHEN** the caller defines a sequence: expect `"password:"` → send `"mypass"`, then expect `"$"` → send `"whoami"`
- **THEN** the system waits for `"password:"`, sends `"mypass\n"`, waits for `"$"`, and sends `"whoami\n"`
- **AND** each step only proceeds after its expected pattern is matched

#### Scenario: Step fails on timeout
- **WHEN** an expect step in the chain times out
- **THEN** the system halts the chain and reports which step failed, the expected pattern, and the timeout duration

### Requirement: Session chaining (SSH hopping)
The system SHALL support spawning a session inside an already-running session, enabling multi-hop SSH scenarios where one SSH session is used to launch another.

#### Scenario: Two-hop SSH session
- **WHEN** the caller spawns `ssh user@bastion`, completes authentication, then sends `ssh user@internal-host` within the same session
- **AND** completes authentication on the internal host
- **THEN** the caller can expect/send against the inner session through the same I/O pipes
- **AND** the outer session remains the transport

#### Scenario: Exit inner session returns to outer
- **WHEN** the caller sends `exit` in the inner SSH session
- **THEN** output from the outer session (bastion) becomes visible again
- **AND** the caller can continue expect/send against the outer session

### Requirement: Read all available output
The system SHALL support reading all currently available output from the process without blocking, for scenarios where the caller wants to drain the buffer or capture output without matching a specific pattern.

#### Scenario: Drain output buffer
- **WHEN** the caller requests all available output
- **THEN** the system returns all buffered output that has been received from the process
- **AND** the call returns immediately without waiting for more output

### Requirement: Configurable inter-character send delay
The system SHALL support an optional delay between characters when sending input, to accommodate processes that cannot handle rapid input.

#### Scenario: Slow typing mode
- **WHEN** the caller sets a 50ms inter-character delay and sends `"hello"`
- **THEN** each character is sent 50ms apart (total ~200ms for 4 inter-character gaps)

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
