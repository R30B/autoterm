# Spec Delta: process-spawning

## MODIFIED Requirements

### Requirement: Configure pseudo-console dimensions
The system SHALL allow the caller to specify the initial column and row dimensions of the pseudo-console, or automatically detect the host terminal window size when connected to an interactive terminal.

#### Scenario: Custom terminal size
- **WHEN** the caller specifies 120 columns and 40 rows
- **THEN** the ConPTY pseudo-console is created with those dimensions
- **AND** the child process sees a terminal of 120×40

#### Scenario: Default terminal size
- **WHEN** the caller does not specify dimensions
- **THEN** the system uses a default size of 80 columns and 24 rows in non-interactive environments, or auto-detects host terminal dimensions when connected to an interactive terminal

#### Scenario: Automatic host terminal size detection
- **WHEN** the caller specifies 0 for dimensions and standard input/output is connected to an interactive terminal
- **THEN** the system queries the host terminal's current columns and rows
- **AND** the pseudo-terminal is initialized matching the host terminal's geometry

## ADDED Requirements

### Requirement: Dynamic pseudo-terminal resizing at runtime
The system SHALL support resizing an active pseudo-terminal session at runtime, updating both Windows ConPTY and Linux POSIX PTY dimensions and notifying child processes.

#### Scenario: Resize active session
- **WHEN** the caller requests to resize the session to new column and row dimensions
- **THEN** the underlying pseudo-console or PTY dimensions are updated immediately
- **AND** child processes receive the window resize event
