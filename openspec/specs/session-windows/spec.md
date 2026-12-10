# session-windows Specification

## Purpose

Provides a two-level Session → Window hierarchy for multi-terminal test scenarios, enabling atomic scenario lifecycle management, tmux-style `<session>[:<window>]` target addressing, per-window transcript isolation, and cross-window coordination through a persistent background daemon.

## Requirements

### Requirement: Two-level Session and Window hierarchy
The system SHALL organize daemon-hosted terminals into a two-level hierarchy where each named session (`<session>`) represents a test scenario containing one or more independently running named terminal windows (`<window>`), with one active window designated per session.

#### Scenario: Creating a session initializes a default window
- **WHEN** a client creates a session `vpn-lab` without specifying a window name
- **THEN** the system creates session `vpn-lab` with an active initial window named `"0"`

#### Scenario: Creating a session with an explicit initial window name
- **WHEN** a client creates a session `vpn-lab` with initial window name `"server"`
- **THEN** the system creates session `vpn-lab` with an active initial window named `"server"`

#### Scenario: Adding a window assigns sequential index when unnamed
- **WHEN** session `vpn-lab` currently has window `"0"` and a client creates a new window without specifying a name
- **THEN** the system creates window `"1"` inside `vpn-lab` and switches `vpn-lab`'s active window to `"1"` unless detached mode is requested

#### Scenario: Adding a window in detached mode preserves active window
- **WHEN** a client creates a new window named `"monitor"` in session `vpn-lab` with detached mode enabled
- **THEN** window `"monitor"` is started inside `vpn-lab`, while `vpn-lab`'s previously active window remains active

#### Scenario: Reject duplicate window names within the same session
- **WHEN** a client attempts to create a window named `"server"` in session `vpn-lab` where window `"server"` already exists
- **THEN** the system rejects the request with an error stating the window already exists in that session

#### Scenario: Allow identical window names across different sessions
- **WHEN** session `scenario-a` and session `scenario-b` both create a window named `"server"`
- **THEN** both windows run independently without name conflict

### Requirement: Target resolution and window lifecycle management
The system SHALL resolve `<session>[:<window>]` target identifiers, support selecting, renaming, listing, and terminating individual windows, and support checking, renaming, and atomically tearing down entire multi-window sessions.

#### Scenario: Resolve explicit session:window target
- **WHEN** a client targets `"vpn-lab:server"` for command execution, keystroke sending, script running, or pattern waiting
- **THEN** the system dispatches the operation specifically to window `"server"` inside session `"vpn-lab"`

#### Scenario: Resolve omitted window target to active window
- **WHEN** a client targets `"vpn-lab"` without specifying `:<window>`
- **THEN** the system dispatches the operation to `vpn-lab`'s currently active window

#### Scenario: Select active window
- **WHEN** a client selects window `"client"` in session `vpn-lab`
- **THEN** `"client"` becomes the active window for `vpn-lab` for subsequent operations omitting a window name

#### Scenario: Kill a single window while other windows remain
- **WHEN** session `vpn-lab` has windows `"server"` and `"client"` and a client kills `"vpn-lab:client"`
- **THEN** `"client"`'s process tree is terminated, its transcript log is flushed, and `"server"` continues running inside `vpn-lab` (becoming active if `"client"` was active)

#### Scenario: Killing the last window removes the session
- **WHEN** a client kills the only remaining window in session `vpn-lab`
- **THEN** that window is terminated and session `vpn-lab` is cleanly removed from the active session registry

#### Scenario: Kill session atomically tears down all windows
- **WHEN** a client kills or stops session `vpn-lab` containing multiple windows
- **THEN** every window inside `vpn-lab` has its child process tree terminated and transcript log flushed, and `vpn-lab` is removed from the active session registry

#### Scenario: Rename session and rename window
- **WHEN** a client renames session `"old-lab"` to `"new-lab"` or renames window `"0"` in `"new-lab"` to `"router"`
- **THEN** subsequent commands and target lookups resolve via `"new-lab:router"` while keeping the underlying processes running uninterrupted

#### Scenario: List windows in a session
- **WHEN** a client queries windows for session `vpn-lab`
- **THEN** the system returns every window's name, active indicator, process ID, running status, prompt detection mode, and transcript log file path

### Requirement: Per-window transcript isolation and buffer continuity
The system SHALL maintain an independent transcript log formatted as `<session>_<window>_ddmmyyyy_hhmmss.log` and an independent expect buffer and prompt detection mode per window, keeping each window safe during concurrent operations across sibling windows.

#### Scenario: Independent transcript files per window
- **WHEN** session `vpn-lab` runs windows `"server"` and `"client"`
- **THEN** `"server"` logs ANSI-stripped I/O to `vpn-lab_server_<ddmmyyyy_hhmmss>.log` and `"client"` logs to `vpn-lab_client_<ddmmyyyy_hhmmss>.log`

#### Scenario: Concurrent operations on sibling windows
- **WHEN** window `"server"` is waiting in `exec` or `expect` while another client request sends input or runs a command in window `"client"`, or sends an interrupt keystroke to `"server"`
- **THEN** sibling window operations proceed without waiting for `"server"`'s blocking command to finish
