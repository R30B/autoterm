# Design

## Context

`autoterm` currently operates as a synchronous single-process execution tool. When an automation script or inline command completes, the process terminates and ConPTY / POSIX PTY handles are closed. For multi-hop SSH chains with authentication prompts, running successive commands requires re-authenticating through every jump host. 

To enable tools and LLM agents to perform testing, inspection, and multi-step script automation across multiple hops efficiently, `autoterm` requires a client-server daemon model similar to `tmux` or `zellij`, maintaining persistent sessions in the background while providing an instant command dispatch interface, support for running scripts on live sessions, and semantic shell integration.

## Goals / Non-Goals

**Goals:**
- Provide a persistent daemon service hosting multiple named ConPTY (Windows) and POSIX PTY (Linux) sessions.
- Expose a simple, high-speed local IPC interface (Named Pipes on Windows, UNIX domain sockets on Linux) with zero third-party dependencies.
- Enable `autoterm session exec --name <name> "<command>"` to execute commands within a running session and return clean output immediately (mimicking `ssh user@host <command>`).
- Implement the **OSC 133 Semantic Shell Integration Sentinel Protocol** to cleanly demarcate command boundaries, extract exit codes natively, and detect prompt readiness without fragile text heuristics, with dual OSC 133 and OSC 633 parse recognition.
- Support `autoterm session run --name <name> <script.yaml|script.lua>` to execute automation scripts against an existing active session without tearing down the connection.
- Persist real-time session transcripts automatically formatted as `<name>_ddmmyyyy_hhmmss.log`.
- Auto-start the background daemon transparently when a session command is executed.
- Ensure 100% cross-platform parity on Windows (MSVC) and Linux (GCC).

**Non-Goals:**
- Interactive full-screen TUI screen attachment (`autoterm session attach`) is explicitly out of scope for this change per user instruction, though the architecture leaves hook points for it.
- Network-accessible remote daemon control (IPC is strictly local machine only for security).
- Replacing standard terminal multiplexers for human visual window tiling.

## Decisions

### 1. IPC Mechanism: Win32 Named Pipes vs Unix Domain Sockets vs TCP
- **Decision**: Use Win32 Named Pipes (`\\.\pipe\autoterm_<username>`) on Windows and POSIX UNIX domain sockets (`/tmp/autoterm_<username>.sock`) on Linux.
- **Rationale**: Named Pipes and UNIX domain sockets provide high-throughput, duplex local IPC with native OS permission checks and no open TCP ports.
- **Alternatives Considered**: 
  - Local TCP socket (`127.0.0.1:<port>`): Risk of port collision, firewall interference, and requires local token authentication.
  - Shared memory / files: Unsuitable for duplex stream coordination and event notification.

### 2. Output Demarcation & Prompt Detection: Dual Mode (Quiescence Default & Sentinel)
- **Decision**: `SessionManager::execCommand` supports two distinct prompt/completion detection modes:
  1. **Quiescence Mode (Default)**:
     - The raw command `<command>\n` is transmitted without modifying or appending synthetic sentinel syntax.
     - The engine monitors output on the PTY stream. When output drops to zero for a settling window (`quietMs`, default **200 ms**), the terminal is considered to have settled into a resting state (prompt ready or asking for input).
     - The output preceding the final prompt line is returned, and echoed input is stripped.
     - **Prompt Heuristic**: Ordinary command output terminates in `\r\n`. Interactive prompts (`bodhi@virtual:~$ `, `root@vm3:# `, `Password: `, `(yes/no)? `, `mysql> `, `python >>>`) intentionally omit trailing newlines, keeping the cursor on the prompt line.
     - **Rationale**: Operates with 100% compatibility across any shell, REPL, database CLI, router prompt, or mid-command question where injected syntax causes command syntax errors or corrupts passwords.
  2. **Sentinel Mode (OSC 133 / Token)**:
     - Enabled via `--mode sentinel` on `session exec` or via session default `--prompt-detection sentinel`.
     - Injects standard OSC 133 semantic shell integration sequences:
       ```bash
       <command>; printf "\033]133;D;%d\007\033]133;A\007\033]133;B\007" $?
       ```
       (or PowerShell `; __at_end` / CMD token fallback).
     - **Completion Marker**: `\x1b]133;D;<exit_code>\x07` conveys command completion and numeric exit code.
     - **Dual Parsing**: `ExpectEngine`'s regex recognizes both OSC 133 and OSC 633 (VS Code): `\x1b\](?:133|633);D;(\d+)(?:\x07|\x1b\\)`.
- **Configurable Default**: Every session maintains a `promptDetection` configuration (`quiescence` or `sentinel`, defaulting to `quiescence`). When `autoterm session exec` is called without `--mode`, it respects the session's default mode. Specifying `--mode <quiescence|sentinel>` overrides it for that invocation. Settling duration is configurable via `--quiet-ms <ms>` (default 200).

### 3. Script Runner Session Binding (`session run`)
- **Decision**: Decouple `ScriptRunner` (YAML) and `LuaScriptRunner` (Lua) from mandatory process creation. Support binding the runners directly to an existing `HostedSession` reference owned by `SessionManager`.
- **Rationale**: Enables running complete test suites or multi-step expect scripts on an active session (such as a 3-hop SSH session) without re-authenticating. When the script finishes, the session remains active and in the exact terminal state left by the script.

### 4. Log File Naming and Formatting
- **Decision**: Session log files are named `<name>_ddmmyyyy_hhmmss.log` where `ddmmyyyy_hhmmss` is formatted using local time upon session creation (e.g. `target_jumpbox_24112026_153045.log`). In addition, `TranscriptLogger` pipes terminal data through `stripAnsi()` (`include/autoterm/ansi.h`) prior to file writing, removing CSI color/style codes, cursor positioning, and OSC sentinel sequences so the saved logs are clean, readable plain text.
- **Rationale**: Directly satisfies the user requirement, ensures unique file paths per session run, prevents log collisions across restarts, and produces clean human- and LLM-readable logs free of terminal escape noise.

### 5. Daemon Architecture & Session Registry
- **Decision**: Implement `SessionManager` inside `DaemonServer`:
  ```text
  DaemonServer (Background Worker)
    ├── LocalIpcServer (Named Pipe / Unix Socket)
    └── SessionRegistry
          ├── "dest-node": HostedSession (ConPTY / PTY, ExpectEngine, TranscriptWriter)
          └── "jumpbox": HostedSession (ConPTY / PTY, ExpectEngine, TranscriptWriter)
  ```
- **Rationale**: Encapsulates session lifecycles, guarantees RAII cleanup of child processes when sessions or the daemon stop, and centralizes transcript file writing.

## Risks / Trade-offs

- **[Risk]** Shells in non-standard modes might not execute injected `printf` properly.
  - **Mitigation**: Provide `--sentinel token` as a fallback, or `--sentinel none` for timeout-based raw streams.
- **[Risk]** Long-running scripts via `session run` disconnecting if client terminates.
  - **Mitigation**: The runner executes within the daemon context (or client streams updates), so even if the client disconnects, the hosted session remains intact.
