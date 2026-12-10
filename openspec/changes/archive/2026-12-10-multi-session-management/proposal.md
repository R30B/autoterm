# Proposal

## Why

Currently, `autoterm` processes and scripts run synchronously and terminate the underlying ConPTY or POSIX PTY session upon exit. In complex testing and administration workflows—especially multi-hop SSH hop chains across multiple nodes with password/MFA prompts—re-authenticating and unwinding hops for every single command is slow, fragile, and impractical for LLM agents and human developers.

Furthermore, once a complex session is established (e.g. 3 hops away at a target node), developers and automated agents need the ability to:
1. Dispatch one-off commands and immediately retrieve exit codes and clean output without custom prompt heuristics.
2. Run automated multi-step scripts (YAML or Lua) directly against the *already-connected* live session without re-spawning connections or tearing down session state upon script completion.

`autoterm` needs persistent session management similar to `tmux` and `zellij`: a daemon that keeps multiple terminal sessions alive in the background, allowing clients to send commands, run scripts, receive execution output immediately using standard semantic shell integration (OSC 133), and persist timestamped session logs.

## What Changes

- **Background Session Daemon & IPC Architecture**: A lightweight, background-resident session host communicating over local IPC (`\\.\pipe\autoterm_*` Named Pipes on Windows, `/tmp/autoterm_*.sock` UNIX domain sockets on Linux).
- **Multiple Concurrent Named Sessions**: Ability to spawn, maintain, and manage multiple independent terminal sessions simultaneously, each identified by a human- or LLM-provided name.
- **Immediate Keystroke Sending & Output Retrieval**: Ability to send keystrokes or whole commands to a specific running session and synchronously capture the command's output immediately (analogous to `ssh user@host <command>`).
- **Dual Prompt Detection (Quiescence Default & Sentinel Modes)**:
  - **Quiescence Mode (Default)**: Detect command completion by monitoring output silence (settling window, default 200ms) and prompt boundaries without injecting synthetic shell commands. Universally compatible with any shell, REPL (`mysql>`, `python >>>`, `redis-cli>`), router CLI, or interactive prompt.
  - **Sentinel Mode**: Leverage standard semantic shell integration escape sequences (`OSC 133;D;<exit_code>` and `OSC 133;B`) or fallback tokens for deterministic command boundary and numeric exit code detection in programmable shells.
  - Sessions can set their default prompt detection preference upon startup (`quiescence` or `sentinel`), which can be overridden per execution via `--mode`.
- **Script Execution on Active Sessions (`session run`)**: Ability to run existing YAML and Lua automation scripts within a running session, keeping the session alive and interactive after the script finishes.
- **Standardized Session Transcript Logging**: Automatic logging of session I/O to disk formatted as `<name_of_session_given_by_llm_or_human>_ddmmyyyy_hhmmss.log` with automated ANSI escape code stripping (CSI colors/styles, cursor movements, and OSC sentinels) to ensure transcripts are clean plain text.
- **Session Management CLI**: New CLI commands:
  - `autoterm session start --name <name> [--script <path>] [--command <cmd>] [--prompt-detection quiescence|sentinel]`: Start and register a named background session with a default prompt detection mode (defaults to `quiescence`).
  - `autoterm session exec --name <name> "<command>" [--mode quiescence|sentinel] [--quiet-ms 200] [--sentinel osc133|token|none] [--shell auto|posix|powershell|cmd]`: Send a command to a named session and synchronously return clean output and exit code using quiescence (default) or sentinel mode.
  - `autoterm session run --name <name> <script.yaml|script.lua>`: Execute a YAML or Lua automation script on an active running session.
  - `autoterm session send --name <name> "<keystrokes>"`: Send raw keystrokes/input to a named session.
  - `autoterm session list`: View all active sessions, target processes, uptime, and log file paths.
  - `autoterm session stop --name <name>`: Gracefully terminate and unregister a named session.
  - `autoterm daemon start|stop|status`: Control the daemon lifecycle.
- **Attach/Detach Protocol Readiness**: The protocol and session management architecture will support future interactive screen attach and detach capabilities, while full interactive TUI client attachment is deferred until explicitly needed.

## Capabilities

### New Capabilities
- `session-management`: Defines requirements for managing persistent named terminal sessions, background daemon lifecycle, local cross-process IPC, synchronous command dispatch/output retrieval with OSC 133 sentinel protocol, script execution on active sessions, and `<name>_ddmmyyyy_hhmmss.log` transcript file generation.

### Modified Capabilities
- `cli`: Adds `session` and `daemon` subcommands and flags to `autoterm` CLI for controlling background sessions, running scripts against active sessions, and managing daemon processes.

## Impact

- **Core Library (`libautoterm`)**: New IPC transport layer (`ipc_win.cpp` / `ipc_posix.cpp`), Session Manager, Daemon Coordinator, and OSC 133/633 semantic sentinel parser in `ExpectEngine`.
- **Script Runners (`ScriptRunner`, `LuaScriptRunner`)**: Enhanced to support binding to an existing live `HostedSession` in addition to spawning new sessions.
- **CLI (`cli/main.cpp`)**: Added subcommands `session` and `daemon` with options for session naming, command execution, script execution, and logging.
- **Zero External Runtime Dependencies**: Uses native Win32 Named Pipes on Windows and standard POSIX domain sockets on Linux.
- **Cross-Platform**: Operates with full parity on Windows (MSVC) and Linux (GCC / Clang).
