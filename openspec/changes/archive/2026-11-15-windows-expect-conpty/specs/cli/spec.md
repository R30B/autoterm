# Spec Delta

## Purpose

Provides the command-line interface for winexpect, enabling one-shot expect/send commands, YAML script execution, live terminal streaming, script logging, and session transcript capture for interactive and unattended console automation.

## ADDED Requirements

### Requirement: Run a YAML automation script
The system SHALL accept a YAML script file path as a command-line argument and execute it.

#### Scenario: Execute a script file
- **WHEN** the user runs `winexpect run script.yaml`
- **THEN** the system loads and executes the YAML automation script
- **AND** exits with code 0 on success or non-zero on failure

#### Scenario: Pass variables via command line
- **WHEN** the user runs `winexpect run script.yaml --var host=bastion --var user=admin`
- **THEN** the variables `host` and `user` are available in the script with the specified values

### Requirement: One-shot expect-send from command line
The system SHALL support inline expect-send operations without a script file, for simple automation tasks.

#### Scenario: Inline expect and send
- **WHEN** the user runs `winexpect exec "cmd.exe" --expect ">" --send "echo hello" --expect "hello"`
- **THEN** the system spawns `cmd.exe`, waits for `">"`, sends `"echo hello\n"`, and waits for `"hello"`
- **AND** exits with code 0 on success

#### Scenario: Inline with timeout
- **WHEN** the user runs `winexpect exec "ssh user@host" --expect "password:" --timeout 30 --send "mypass"`
- **THEN** the system uses a 30-second timeout for the expect step

### Requirement: Script logging and session transcript capture
The system SHALL support logging script steps and writing process transcripts, controllable via the `--log` flag.

#### Scenario: Enable script step logging to stdout
- **WHEN** the user runs `winexpect run script.yaml --log` (without a file argument)
- **THEN** high-level script step progress (`[winexpect] ...`) is printed to stdout

#### Scenario: Transcript to file
- **WHEN** the user runs `winexpect run script.yaml --log transcript.txt`
- **THEN** high-level script step logs are printed to stdout and full process output is written to `transcript.txt`

### Requirement: Live terminal process streaming
The system SHALL support streaming child process terminal output in real time to stdout.

#### Scenario: Verbose terminal streaming
- **WHEN** the user runs `winexpect run script.yaml --verbose` (or `-v`)
- **THEN** child process output is echoed to stdout in real time as it is produced, decoupled from script logging

### Requirement: Debug diagnostics logging
The system SHALL support a debug mode that logs internal engine diagnostics (spawn, expect attempts, matches, sends, timeouts) for troubleshooting.

#### Scenario: Debug mode enabled
- **WHEN** the user runs `winexpect run script.yaml --debug` (or `-d`)
- **THEN** internal engine diagnostic messages are logged to stderr with timestamps (`[DEBUG HH:MM:SS] ...`)

### Requirement: Display version and help
The system SHALL display version information and usage help.

#### Scenario: Version flag
- **WHEN** the user runs `winexpect --version`
- **THEN** the system prints the version string and exits

#### Scenario: Help flag
- **WHEN** the user runs `winexpect --help`
- **THEN** the system prints usage information, available commands, and options

### Requirement: Exit code reflects script outcome
The system SHALL exit with code 0 on success, 1 on script error (timeout, pattern not found), and 2 on usage/argument errors.

#### Scenario: Success exit
- **WHEN** a script completes all steps successfully
- **THEN** `winexpect` exits with code 0

#### Scenario: Script failure exit
- **WHEN** an expect step times out during script execution
- **THEN** `winexpect` exits with code 1

#### Scenario: Usage error exit
- **WHEN** the user provides invalid command-line arguments
- **THEN** `winexpect` exits with code 2 and prints an error message to stderr
