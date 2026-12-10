# cli Specification

## Purpose
Provides the command-line interface for autoterm, enabling one-shot expect/send commands, YAML script execution, live terminal streaming, script logging, and session transcript capture for interactive and unattended console automation.

## Requirements

### Requirement: Run a YAML automation script
The system SHALL accept a YAML script file path as a command-line argument and execute it.

#### Scenario: Execute a script file
- **WHEN** the user runs `autoterm run script.yaml`
- **THEN** the system loads and executes the YAML automation script
- **AND** exits with code 0 on success or non-zero on failure

#### Scenario: Pass variables via command line
- **WHEN** the user runs `autoterm run script.yaml --var host=bastion --var user=admin`
- **THEN** the variables `host` and `user` are available in the script with the specified values

### Requirement: One-shot expect-send from command line
The system SHALL support inline expect-send operations without a script file, for simple automation tasks.

#### Scenario: Inline expect and send
- **WHEN** the user runs `autoterm exec "cmd.exe" --expect ">" --send "echo hello" --expect "hello"`
- **THEN** the system spawns `cmd.exe`, waits for `">"`, sends `"echo hello\n"`, and waits for `"hello"`
- **AND** exits with code 0 on success

#### Scenario: Inline with timeout
- **WHEN** the user runs `autoterm exec "ssh user@host" --expect "password:" --timeout 30 --send "mypass"`
- **THEN** the system uses a 30-second timeout for the expect step

### Requirement: Script logging and session transcript capture
The system SHALL support logging script steps and writing process transcripts, controllable via the `--log` flag.

#### Scenario: Enable script step logging to stdout
- **WHEN** the user runs `autoterm run script.yaml --log` (without a file argument)
- **THEN** high-level script step progress (`[autoterm] ...`) is printed to stdout

#### Scenario: Transcript to file
- **WHEN** the user runs `autoterm run script.yaml --log transcript.txt`
- **THEN** high-level script step logs are printed to stdout and full process output is written to `transcript.txt`

### Requirement: Live terminal process streaming
The system SHALL support streaming child process terminal output in real time to stdout.

#### Scenario: Verbose terminal streaming
- **WHEN** the user runs `autoterm run script.yaml --verbose` (or `-v`)
- **THEN** child process output is echoed to stdout in real time as it is produced, decoupled from script logging

### Requirement: Debug diagnostics logging
The system SHALL support a debug mode that logs internal engine diagnostics (spawn, expect attempts, matches, sends, timeouts) for troubleshooting.

#### Scenario: Debug mode enabled
- **WHEN** the user runs `autoterm run script.yaml --debug` (or `-d`)
- **THEN** internal engine diagnostic messages are logged to stderr with timestamps (`[DEBUG HH:MM:SS] ...`)

### Requirement: Display version and help
The system SHALL display version information and usage help.

#### Scenario: Version flag
- **WHEN** the user runs `autoterm --version`
- **THEN** the system prints the version string and exits

#### Scenario: Help flag
- **WHEN** the user runs `autoterm --help`
- **THEN** the system prints usage information, available commands, and options

### Requirement: Exit code reflects script outcome
The system SHALL exit with code 0 on success, 1 on script error (timeout, pattern not found), and 2 on usage/argument errors.

#### Scenario: Success exit
- **WHEN** a script completes all steps successfully
- **THEN** `autoterm` exits with code 0

#### Scenario: Script failure exit
- **WHEN** an expect step times out during script execution
- **THEN** `autoterm` exits with code 1

#### Scenario: Usage error exit
- **WHEN** the user provides invalid command-line arguments
- **THEN** `autoterm` exits with code 2 and prints an error message to stderr

### Requirement: Run a Lua automation script via CLI
The system SHALL accept a Lua script file path as an argument to `autoterm run` and execute it using the embedded Lua engine.

#### Scenario: Execute a Lua script file
- **WHEN** the user runs `autoterm run script.lua`
- **THEN** the system detects the `.lua` extension, executes the file using the embedded Lua engine, and returns exit code 0 on success or non-zero on failure

#### Scenario: Script execution with logging flags
- **WHEN** the user runs `autoterm run script.lua --verbose` or `--debug`
- **THEN** child process output is streamed in real time to stdout and backend engine diagnostics are logged to stderr

### Requirement: Cross-platform command execution on Linux
The CLI executable SHALL compile and execute natively on Linux systems, providing identical subcommands, flags, exit codes, and output streaming behavior as the Windows version.

#### Scenario: Inline execution on Linux
- **WHEN** the user runs `autoterm exec "/bin/sh" --expect "$" --send "echo hello" --expect "hello"` on Linux
- **THEN** the system executes `/bin/sh`, sends input, matches expected patterns, and exits with code 0 on success

#### Scenario: Script execution on Linux
- **WHEN** the user runs `autoterm run script.lua` or `autoterm run script.yaml` on Linux
- **THEN** the system loads and executes the script, returning identical exit codes and log output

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

### Requirement: tmux-style session and window commands
The CLI SHALL provide `tmux`-style session and window management subcommands (`new-session`, `kill-session`, `list-sessions`/`ls`, `has-session`, `rename-session`, `new-window`, `kill-window`/`killw`, `list-windows`/`lsw`, `select-window`/`selectw`, `rename-window`/`renamew`, `send-keys`) while preserving existing `session start|stop|list|send` commands for backward compatibility.

#### Scenario: Create a new session with tmux syntax
- **WHEN** the user runs `autoterm new-session -s vpn-lab -n server -c "/bin/bash"`
- **THEN** the CLI requests the daemon to start session `vpn-lab` with initial window `server` running `/bin/bash`, prints the session and window confirmation and transcript path, and exits 0

#### Scenario: Create a new window in an existing session
- **WHEN** the user runs `autoterm new-window -t vpn-lab -n client --script connect.yaml`
- **THEN** the CLI adds window `client` to `vpn-lab`, runs `connect.yaml` inside `client`, switches active window to `client` (unless `-d` is passed), and exits 0

#### Scenario: List sessions and windows
- **WHEN** the user runs `autoterm list-sessions` (or `autoterm ls`) or `autoterm list-windows -t vpn-lab` (or `autoterm lsw -t vpn-lab`)
- **THEN** `list-sessions` prints active sessions with window counts, active window, PID, status, and uptime, and `list-windows` prints every window in `vpn-lab` marking the active window with `*`

#### Scenario: Select, rename, check, and kill sessions or windows
- **WHEN** the user runs `has-session -t vpn-lab`, `select-window -t vpn-lab:server`, `rename-window -t vpn-lab:server api`, `rename-session -t vpn-lab prod-lab`, `kill-window -t prod-lab:client`, or `kill-session -t prod-lab`
- **THEN** the CLI performs the corresponding session or window state change via daemon IPC and exits 0 on success (or non-zero when missing/invalid)

#### Scenario: Send raw keys with send-keys
- **WHEN** the user runs `autoterm send-keys -t vpn-lab:server "^C"`
- **THEN** the CLI delivers the control/key sequence to window `server` inside session `vpn-lab`

### Requirement: Target window addressing in session commands
The CLI SHALL accept `-t <session>[:<window>]` target syntax (and existing `-n/--name <session>` plus optional `-w/--window <window>`) across `session exec`, `session run`, `session send`, and `session expect`.

#### Scenario: Execute command in a named window using target syntax
- **WHEN** the user runs `autoterm session exec -t vpn-lab:server "ss -tlnp"`
- **THEN** the CLI executes `"ss -tlnp"` in window `server` of `vpn-lab`, prints clean stdout, and returns the command exit code

#### Scenario: Legacy single-session CLI commands target active window
- **WHEN** the user runs existing commands such as `autoterm session start --name legacy-node`, `autoterm session exec --name legacy-node "echo ok"`, and `autoterm session stop --name legacy-node` without specifying a window
- **THEN** all operations resolve transparently to `legacy-node`'s default active window (`"0"`) with identical behavior and exit codes

### Requirement: Synchronous pattern wait subcommand on sessions and windows
The CLI SHALL provide `autoterm session expect` to wait synchronously for a literal or regular-expression pattern on a targeted session window without injecting commands.

#### Scenario: Expect pattern in a targeted window
- **WHEN** the user runs `autoterm session expect -t vpn-lab:server "Listening on 8080" --timeout 10`
- **THEN** the CLI waits up to 10 seconds for `"Listening on 8080"` in window `server`'s persistent buffer, prints output up to the match, and exits 0 (or exits non-zero on timeout)
