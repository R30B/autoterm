# session-management Specification

## Purpose

Enables persistent background terminal session management, local IPC client-server coordination, synchronous command dispatch and output retrieval via semantic OSC 133 sentinels, execution of YAML/Lua automation scripts on existing live sessions, and standardized timestamped transcript logging for multi-hop automation.

## Requirements

### Requirement: Background Session Daemon Lifecycle
The system SHALL provide a background daemon process that hosts and manages persistent terminal sessions independently of short-lived client invocations, communicating over local IPC (`\\.\pipe\autoterm_*` on Windows, `/tmp/autoterm_*.sock` on Linux).

#### Scenario: Explicit daemon startup
- **WHEN** the user runs `autoterm daemon start`
- **THEN** the system launches the background daemon process, creates the IPC endpoint, and returns confirmation once ready

#### Scenario: Daemon status check
- **WHEN** the user runs `autoterm daemon status`
- **THEN** the system reports whether the daemon is actively running and the number of live hosted sessions

#### Scenario: Graceful daemon shutdown
- **WHEN** the user runs `autoterm daemon stop`
- **THEN** the daemon terminates all hosted child sessions, flushes transcript logs, removes the IPC endpoint, and exits cleanly

### Requirement: Named Persistent Sessions
The system SHALL support creating, holding, and tracking multiple concurrent terminal sessions, each identified by a unique alphanumeric name provided by the user or an LLM agent, and storing a default prompt detection mode (`quiescence` or `sentinel`).

#### Scenario: Start a named session from a script
- **WHEN** the user runs `autoterm session start --name target-node --script multihop.yaml`
- **THEN** the daemon starts a new persistent session named `target-node` with default prompt detection set to `quiescence`, executes the script to establish the terminal state, and holds the session open upon completion

#### Scenario: Start a named session from a command
- **WHEN** the user runs `autoterm session start --name shell-1 --command "cmd.exe" --prompt-detection sentinel`
- **THEN** the daemon spawns `cmd.exe` in a persistent session named `shell-1` with prompt detection configured as `sentinel`

#### Scenario: Reject duplicate session names
- **WHEN** a client attempts to start a session with a name that is already active
- **THEN** the system rejects the request with an error indicating the session name already exists

### Requirement: Synchronous Command Execution with Dual Prompt Detection (Quiescence and Sentinel)
The system SHALL allow clients to execute a command or send keystrokes to a specific running named session and synchronously return clean command output and exit status using either Quiescence Mode (default) or Sentinel Mode.

#### Scenario: Command execution in quiescence mode (default)
- **WHEN** a command is executed in quiescence mode (either via session default or `--mode quiescence`)
- **THEN** the system transmits the raw command without appending any synthetic sentinel syntax, monitors output until a quiet window elapses without new bytes (default 200ms), strips echoed input, and returns the captured output

#### Scenario: Command execution on non-standard shells and REPLs
- **WHEN** a session is inside a database REPL (`mysql>`, `psql>`), language REPL (`python >>>`), router CLI, or SSH authentication prompt
- **THEN** quiescence mode detects prompt readiness without causing syntax errors from injected sentinels

#### Scenario: Command execution with OSC 133 sentinel injection
- **WHEN** the user runs `autoterm session exec --name target-node --mode sentinel "uname -a"`
- **THEN** the system appends the OSC 133 completion sequence `printf "\033]133;D;%d\007\033]133;A\007\033]133;B\007" $?` (or PowerShell/CMD equivalent) to the command, captures the output, extracts the remote exit code, removes the escape sequence, and prints the clean command output to client stdout

#### Scenario: Configurable quiet window duration
- **WHEN** the user runs `autoterm session exec --name target-node --quiet-ms 350 "make"`
- **THEN** the system waits for at least 350ms of silence before declaring the command completed and prompt ready

#### Scenario: Dual OSC 133 and OSC 633 recognition
- **WHEN** sentinel mode is active and the remote shell emits either OSC 133 (`\x1b]133;D;<code;>\x07`) or OSC 633 (`\x1b]633;D;<code;>\x07`)
- **THEN** the parsing engine recognizes the boundary, extracts the exit code, and finishes output capture immediately

#### Scenario: Fallback token sentinel execution
- **WHEN** the user runs `autoterm session exec --name target-node --mode sentinel --sentinel token "dir"`
- **THEN** the system injects a unique string token sentinel (`echo __AUTOTERM_END_<uuid>_$?__`) and captures the output up to that token

#### Scenario: Send raw keystrokes to a session
- **WHEN** the user runs `autoterm session send --name target-node --keys "^C"`
- **THEN** the daemon delivers the control keystroke to the named session without waiting for command completion

#### Scenario: Command execution on non-existent session
- **WHEN** a client runs `autoterm session exec --name invalid-node "uptime"`
- **THEN** the system exits with a non-zero error code and an error message stating the session was not found

### Requirement: Script Execution on Existing Session
The system SHALL support executing YAML or Lua automation scripts within an active, running named session without closing or restarting the underlying PTY session upon script completion.

#### Scenario: Run YAML test script on active session
- **WHEN** the user runs `autoterm session run --name target-node test_suite.yaml`
- **THEN** the system executes the sequence of `sendline`, `expect`, and conditional steps in `test_suite.yaml` directly against `target-node`, streams output to the client, and leaves `target-node` active and open when the script finishes

#### Scenario: Run Lua automation script on active session
- **WHEN** the user runs `autoterm session run --name target-node deploy.lua`
- **THEN** the Lua engine binds to `target-node`'s live `ExpectEngine` and `TerminalSession`, executes the Lua script, and leaves the session running

#### Scenario: Script failure isolation
- **WHEN** an expect step in a script times out or fails during `autoterm session run`
- **THEN** the CLI returns a failure exit code, but the background session `target-node` remains hosted and alive for debugging

### Requirement: Timestamped Session Transcript Logging
The system SHALL automatically log all input and output for each persistent session to a transcript file formatted as `<name_of_session_given_by_llm_or_human>_ddmmyyyy_hhmmss.log` with ANSI escape sequences stripped to ensure clean plain-text logs.

#### Scenario: Transcript file creation on session start
- **WHEN** a session named `my_jumpbox` is started on 24 November 2026 at 15:30:45
- **THEN** the system creates and appends all session I/O to a log file named `my_jumpbox_24112026_153045.log`

#### Scenario: Continuous transcript capture with ANSI stripping
- **WHEN** commands produce output or keystrokes are received in session `my_jumpbox` containing ANSI escape sequences (CSI colors, cursor moves, OSC sentinels)
- **THEN** the escape sequences are stripped and clean plain text is immediately written to `my_jumpbox_24112026_153045.log` on disk

### Requirement: Session Listing and Querying
The system SHALL support listing all active persistent sessions, including their names, target processes, uptime, and transcript log paths.

#### Scenario: List active sessions
- **WHEN** the user runs `autoterm session list`
- **THEN** the system displays a table or list of all active sessions, including session name, process ID, running status, and associated log file path

### Requirement: Individual Session Termination
The system SHALL support stopping a specific named session, ensuring its child process tree and pseudo console handles are cleanly closed.

#### Scenario: Stop an active session
- **WHEN** the user runs `autoterm session stop --name target-node`
- **THEN** the daemon gracefully closes the session `target-node`, flushes its transcript log, and unregisters it from the active session pool
