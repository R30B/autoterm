# Spec Delta

## ADDED Requirements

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
