# Proposal

## Why

Currently, `autoterm` models each persistent hosted session as a single terminal (`TerminalSession`, `ExpectEngine`, and `TranscriptLogger`). In multi-terminal test scenarios (such as client/server validation, packet capture + traffic generation, or multi-node jumpbox orchestration), spawning separate flat sessions per terminal scatters scenario tracking across `session list`, requires tearing down each terminal manually, and prevents `session run` scripts from coordinating multiple terminals within a single scenario.

Adding a 2-level **Session → Window** hierarchy with `tmux`-style CLI commands and Lua cross-window scripting lets each session cleanly encapsulate one test scenario containing multiple named terminal windows.

## What Changes

- **2-Level `Session → Window` Architecture**:
  - Refactor `HostedSession` in `SessionManager` from a single-terminal container into a scenario container managing one or more `SessionWindow` instances (`std::shared_ptr<SessionWindow>` for thread-safe concurrent access) and an active window pointer.
  - Each `SessionWindow` owns its own `TerminalSession`, `ExpectEngine`, `TranscriptLogger`, command, rolling output buffer, and prompt detection mode (`quiescence` default or `sentinel`).
  - When a session is created without a window name, it automatically creates an initial default window named `"0"`. Creating additional windows without `-n` assigns sequential index names (`"1"`, `"2"`, ...), mirroring `tmux`.
  - Stopping or killing a session (`kill-session` / `session stop`) atomically terminates and cleans up every window inside that session.
  - Transcript logs for windows are written cleanly as `<session>_<window>_ddmmyyyy_hhmmss.log`.
- **`tmux`-Style Target Addressing (`<session>[:<window>]`)**:
  - Support `-t <session>:<window>` to address a specific window and `-t <session>` to address the session's active window. Existing `--name <session>` (and optional `--window <window>`) flags continue to work for full backward compatibility.
- **`tmux`-Style Session & Window CLI Commands**:
  - Session lifecycle: `new-session` (`-s <session> [-n <window>] [-c "<cmd>"] [--script <path>] [--prompt-detection ...]`), `kill-session` (`-t <session>`), `list-sessions` (alias `ls`), `has-session` (`-t <session>`), `rename-session` (`-t <session> <new-name>`).
  - Window lifecycle: `new-window` (`-t <session> [-n <window>] [-d] [-c "<cmd>"] [--script <path>] [--prompt-detection ...]`), `kill-window` (alias `killw`, `-t <session>[:<window>]`), `list-windows` (alias `lsw`, `-t <session>`), `select-window` (alias `selectw`, `-t <session>:<window>`), `rename-window` (alias `renamew`, `-t <session>[:<window>] <new-name>`).
  - Input/Execution: `send-keys` (`-t <session>[:<window>] "<keys>"`), plus `-t <session>[:<window>]` support on `session exec`, `session run`, and a new `session expect` subcommand (`session expect -t <session>[:<window>] "<pattern>"`).
  - Existing `autoterm session start|exec|run|send|list|stop` commands remain fully supported for backward compatibility.
- **Cross-Window Lua Scripting (YAML Remains Single-Window)**:
  - Extend `LuaScriptRunner` (when executed via `session run`) with cross-window bindings: `autoterm.new_window()`, `autoterm.window()`, `autoterm.select_window()`, `autoterm.kill_window()`, `autoterm.rename_window()`, `autoterm.list_windows()`, plus `wait_quiescence()` on session/window handles.
  - Keep `session` / `autoterm.session` bound to the active/initial window so existing single-window Lua scripts work unchanged.
  - Intentionally keep YAML `steps:` single-window (linear workflows) to avoid verbose imperative tag clutter.

## Capabilities

### New Capabilities
- `session-windows`: Defines the 2-level `Session → Window` lifecycle model, `<session>[:<window>]` target resolution, default `"0"`/sequential window naming, atomic multi-window teardown, per-window transcript logging (`<session>_<window>_ddmmyyyy_hhmmss.log`), thread-safe window lifetime, and cross-window IPC operations.

### Modified Capabilities
- `cli`: Adds `tmux`-style session and window management commands (`new-session`, `kill-session`, `list-sessions`/`ls`, `has-session`, `rename-session`, `new-window`, `kill-window`/`killw`, `list-windows`/`lsw`, `select-window`/`selectw`, `rename-window`/`renamew`, `send-keys`), adds `-t <session>[:<window>]` targeting to `session` subcommands, adds `session expect`, and retains existing `session start|stop|list|send` aliases.
- `script-engine`: Extends embedded Lua `session run` API bindings with cross-window creation, lookup, switching, listing, renaming, removal, and quiescence waiting via persistent daemon-hosted window handles, while keeping YAML `steps:` single-window.

## Impact

- **Core Library (`libautoterm`)**:
  - `include/autoterm/session_manager.h`, `src/session_manager.cpp`: Introduce `SessionWindow`, refactor `HostedSession` to host multiple windows, add target parsing and window CRUD/expect/exec/run methods.
  - `include/autoterm/ipc.h`, `src/ipc.cpp`, `src/daemon.cpp`: Extend `IpcRequest`, `IpcResponse`, `SessionInfo` / `WindowInfo`, and `DaemonServer` handlers with window targeting and `new_window`, `kill_window`, `list_windows`, `select_window`, `rename_window`, `rename_session`, `has_session`, and `expect` actions.
  - `include/autoterm/lua_engine.h`, `src/lua_engine.cpp`: Support binding `SessionManager` + session context so Lua scripts can open, target, switch, and coordinate across windows sharing persistent `ExpectEngine` state.
- **CLI (`cli/main.cpp`)**: Add `tmux`-style top-level subcommands and update `session` subcommands with `-t <session>[:<window>]` targeting and `session expect`.
- **Tests & Docs**: Extend unit and integration tests (`tests/test_session_manager.cpp`, `tests/test_ipc.cpp`, `tests/test_cli_session.cpp`, `tests/test_lua.cpp`), and update `.agents/skills/autoterm-session/SKILL.md`.
- **Backward Compatibility**: All existing CLI flags, YAML/Lua scripts, and tests remain backward-compatible.
