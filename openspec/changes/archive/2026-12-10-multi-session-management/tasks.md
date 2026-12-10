# Tasks

## 1. IPC Transport Layer (Windows Named Pipes & POSIX Sockets)

- [x] 1.1 Implement cross-platform local IPC channel (`IpcServer`, `IpcClient`) using Win32 Named Pipes on Windows (`\\.\pipe\autoterm_*`) and UNIX Domain Sockets on Linux (`/tmp/autoterm_*.sock`), and verify client-server connection succeeds.
- [x] 1.2 Implement message protocol serialization and framing for request and response envelopes (actions: `start`, `exec`, `run`, `send`, `list`, `stop`, `daemon_status`, `daemon_stop`).
- [x] 1.3 Add unit tests in `tests/test_ipc.cpp` verifying duplex communication, message framing, error handling, and disconnection cleanup across both Windows and Linux.

## 2. Session Manager, Transcript Logger & OSC 133 Engine

- [x] 2.1 Implement `TranscriptLogger` formatting and appending session output to `<session_name>_ddmmyyyy_hhmmss.log`, with ANSI escape sequences stripped using `stripAnsi()`.
- [x] 2.2 Implement `SessionManager` managing an in-memory registry of named `HostedSession` instances, validating unique session name constraints.
- [x] 2.3 Implement the OSC 133 semantic sentinel protocol (`printf "\033]133;D;%d\007\033]133;A\007\033]133;B\007" $?`) with dual OSC 133/633 regex extraction and token fallback, verifying clean stdout filtering and exit code parsing.
- [x] 2.4 Implement session-binding support in `ScriptRunner` and `LuaScriptRunner` to execute YAML and Lua scripts against an existing `HostedSession` without closing the session on completion.
- [x] 2.5 Add unit tests in `tests/test_session_manager.cpp` covering session registration, duplicate name rejection, OSC 133 parsing, script binding, transcript file generation, and ANSI stripping in transcripts.

## 3. Background Daemon Coordinator

- [x] 3.1 Implement `DaemonServer` process hosting `IpcServer` and `SessionManager`, supporting detached background execution (`CREATE_NO_WINDOW | DETACHED_PROCESS` on Windows, daemon/fork on Linux).
- [x] 3.2 Implement client-side auto-start logic to launch the daemon automatically if not running when a session command is executed.
- [x] 3.3 Implement graceful daemon shutdown unwinding all active child sessions, closing ConPTY/PTY handles, and removing IPC endpoints.

## 4. CLI Subcommands (`session` and `daemon`)

- [x] 4.1 Implement `autoterm daemon start|stop|status` subcommands in `cli/main.cpp`.
- [x] 4.2 Implement `autoterm session start --name <name> [--command <cmd>] [--script <path>]` in `cli/main.cpp`.
- [x] 4.3 Implement `autoterm session exec --name <name> "<cmd>" [--sentinel osc133|token|none]` and `autoterm session send --name <name> "<keys>"` in `cli/main.cpp`, verifying clean stdout output and exit code propagation.
- [x] 4.4 Implement `autoterm session run --name <name> <script_path>` in `cli/main.cpp` for executing YAML and Lua scripts on active sessions.
- [x] 4.5 Implement `autoterm session list` and `autoterm session stop --name <name>` in `cli/main.cpp`.
- [x] 4.6 Add integration tests in `tests/test_cli_session.cpp` verifying `session start`, `session exec` with OSC 133, `session run`, `session list`, and `session stop`.

## 5. Agent Skill & Verification

- [x] 5.1 Author `.agents/skills/autoterm-session/SKILL.md` documenting the LLM-friendly session workflow for multi-hop SSH testing, OSC 133 command dispatch, and active session script execution.
- [x] 5.2 Build and run all test suites on Windows (MSVC + Ninja) and Linux (WSL Fedora GCC), verifying all tests pass.

## 6. Dual Prompt Detection (Quiescence Default & Sentinel)

- [x] 6.1 Implement `waitForQuiescence(uint32_t quietMs, uint32_t timeoutMs)` in `ExpectEngine` / `TerminalSession` polling session stream and returning when output is silent for `quietMs`.
- [x] 6.2 Add `promptDetection` configuration to `HostedSession` and `SessionManager::createSession` (`"quiescence"` default vs `"sentinel"`).
- [x] 6.3 Update `execCommand` in `SessionManager` to execute via Quiescence Mode by default (or when mode is `"quiescence"`), sending raw command and waiting for quiescence, with Sentinel Mode available on request.
- [x] 6.4 Extend `IpcRequest` with `mode` (`quiescence|sentinel|default`) and `quietMs` fields, and update `DaemonServer` request handler.
- [x] 6.5 Update CLI in `cli/main.cpp` with `session start --prompt-detection` and `session exec --mode`, `--quiet-ms`.
- [x] 6.6 Add unit and integration tests verifying quiescence-based execution, quiet window settling, prompt detection, and `--mode` override.
