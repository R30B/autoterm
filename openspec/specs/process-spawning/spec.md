# process-spawning Specification

## Purpose
Spawns and manages child processes through the Windows ConPTY pseudo-console API, providing lifecycle control and pipe-based I/O for interactive process automation.

## Requirements

### Requirement: Spawn a process via ConPTY
The system SHALL spawn a child process attached to a ConPTY pseudo-console, with its stdin/stdout/stderr connected through pipe handles for programmatic I/O.

#### Scenario: Spawn cmd.exe successfully
- **WHEN** the caller requests to spawn `cmd.exe` with no additional arguments
- **THEN** a child process is created attached to a ConPTY pseudo-console
- **AND** the system returns a session handle that can be used for reading output and sending input
- **AND** the child process is running and responsive

#### Scenario: Spawn a process with arguments
- **WHEN** the caller requests to spawn `ssh.exe` with arguments `user@host`
- **THEN** the child process is created with the specified command line
- **AND** the process receives the arguments as provided

#### Scenario: Spawn a process with environment variables
- **WHEN** the caller specifies custom environment variables (e.g., `TERM=xterm`)
- **THEN** the child process inherits the custom environment variables merged with the parent environment

#### Scenario: Spawn a process with a working directory
- **WHEN** the caller specifies a working directory
- **THEN** the child process starts in the specified directory

#### Scenario: Spawn fails for non-existent executable
- **WHEN** the caller requests to spawn a non-existent executable
- **THEN** the system SHALL return an error indicating the executable was not found
- **AND** no child process or ConPTY resources are leaked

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

### Requirement: Terminate a spawned process
The system SHALL allow the caller to terminate a running child process and release all associated ConPTY resources.

#### Scenario: Graceful termination
- **WHEN** the caller requests termination of a running process
- **THEN** the child process is terminated
- **AND** all pipe handles and the ConPTY pseudo-console are closed
- **AND** the exit code of the process is available to the caller

#### Scenario: Terminate an already-exited process
- **WHEN** the caller requests termination of a process that has already exited
- **THEN** the system releases resources without error
- **AND** the exit code is still available

### Requirement: Detect process exit
The system SHALL detect when a child process exits and report its exit code.

#### Scenario: Process exits normally
- **WHEN** the child process exits with code 0
- **THEN** the system reports that the process has exited
- **AND** the exit code 0 is available to the caller

#### Scenario: Process exits with error
- **WHEN** the child process exits with a non-zero code
- **THEN** the system reports the process has exited with the specific exit code

### Requirement: Resource cleanup on session destruction
The system SHALL release all ConPTY handles, pipe handles, and process handles when a session is destroyed, whether by explicit termination or object destruction.

#### Scenario: RAII cleanup
- **WHEN** a session object goes out of scope while the child process is still running
- **THEN** the child process is terminated
- **AND** all handles (ConPTY, pipes, process, thread) are closed
- **AND** no resource leaks occur

### Requirement: Spawn a process via POSIX PTY on Linux
The system SHALL spawn a child process attached to a POSIX pseudo-terminal (`openpty`/`forkpty`) on Linux platforms with connected stdin/stdout/stderr for programmatic I/O.

#### Scenario: Spawn a shell on Linux successfully
- **WHEN** the caller requests to spawn `/bin/sh` or `/bin/bash` on Linux
- **THEN** a child process is spawned inside a POSIX pseudo-terminal
- **AND** the system returns a valid session handle for reading process output and writing input
- **AND** the child process is active and running

#### Scenario: Spawn Linux process with arguments and environment
- **WHEN** the caller requests to spawn a Linux command with custom arguments and environment variables
- **THEN** the child process is executed with the specified argument list and environment settings

#### Scenario: Configure terminal dimensions on Linux
- **WHEN** the caller specifies custom column and row dimensions on Linux
- **THEN** the POSIX pseudo-terminal window size (`struct winsize`) is configured with the specified dimensions

#### Scenario: Terminate a Linux child process
- **WHEN** the caller terminates a running process on Linux
- **THEN** SIGTERM or SIGKILL is delivered to the child process
- **AND** the pseudo-terminal file descriptors are cleanly closed
- **AND** the child's exit status is collected and reported

### Requirement: Dynamic pseudo-terminal resizing at runtime
The system SHALL support resizing an active pseudo-terminal session at runtime, updating both Windows ConPTY and Linux POSIX PTY dimensions and notifying child processes.

#### Scenario: Resize active session
- **WHEN** the caller requests to resize the session to new column and row dimensions
- **THEN** the underlying pseudo-console or PTY dimensions are updated immediately
- **AND** child processes receive the window resize event
