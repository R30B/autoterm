# Spec Delta: process-spawning

## ADDED Requirements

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
