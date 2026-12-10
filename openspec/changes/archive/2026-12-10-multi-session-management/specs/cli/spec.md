# Spec Delta

## ADDED Requirements

### Requirement: Session subcommand for multi-session management
The CLI SHALL provide a `session` subcommand supporting `start`, `exec`, `run`, `send`, `list`, and `stop` actions for controlling background persistent terminal sessions.

#### Scenario: Session start invocation
- **WHEN** the user executes `autoterm session start --name <name> [--command "<cmd>"] [--script <path>] [--prompt-detection <quiescence|sentinel>]`
- **THEN** the CLI communicates with the background daemon to initialize and register the named session with the specified prompt detection mode (defaulting to `quiescence`)

#### Scenario: Session exec invocation with default quiescence mode
- **WHEN** the user executes `autoterm session exec --name <name> "<cmd>"`
- **THEN** the CLI uses the session's prompt detection mode (default `quiescence`), sends the raw command without injecting synthetic sentinels, captures output until the output settles (default 200ms silence), and prints clean stdout

#### Scenario: Session exec with explicit sentinel mode override
- **WHEN** the user executes `autoterm session exec --name <name> --mode sentinel "<cmd>"`
- **THEN** the CLI forces sentinel mode, transmitting the command with OSC 133 or token sentinel, capturing the response, printing clean stdout, and exiting with the remote command's exit code

#### Scenario: Session exec with explicit quiet window duration
- **WHEN** the user executes `autoterm session exec --name <name> --quiet-ms 300 "<cmd>"`
- **THEN** the CLI sets the quiescence silence duration to 300 milliseconds

#### Scenario: Session exec with explicit sentinel override
- **WHEN** the user executes `autoterm session exec --name <name> --mode sentinel --sentinel token "<cmd>"`
- **THEN** the CLI uses a unique text token sentinel for systems without ANSI escape sequence support

#### Scenario: Session run invocation for scripts
- **WHEN** the user executes `autoterm session run --name <name> <script_path>`
- **THEN** the CLI binds to the active named session, executes the YAML or Lua script against the live stream, streams output, and leaves the session running upon completion

#### Scenario: Session list invocation
- **WHEN** the user executes `autoterm session list`
- **THEN** the CLI queries the daemon and prints active sessions with their names, process IDs, and transcript log paths

#### Scenario: Session stop invocation
- **WHEN** the user executes `autoterm session stop --name <name>`
- **THEN** the CLI requests the daemon to terminate the named session and confirms closure

### Requirement: Daemon subcommand for background host control
The CLI SHALL provide a `daemon` subcommand with `start`, `stop`, and `status` actions to manage the background daemon process lifecycle.

#### Scenario: Daemon start via CLI
- **WHEN** the user runs `autoterm daemon start`
- **THEN** the CLI launches the background daemon process detached from the current console and confirms successful IPC readiness

#### Scenario: Daemon status via CLI
- **WHEN** the user runs `autoterm daemon status`
- **THEN** the CLI connects to the IPC channel and reports whether the daemon is active and responsive
