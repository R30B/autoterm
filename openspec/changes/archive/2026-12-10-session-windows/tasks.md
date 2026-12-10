# Tasks

## 1. Two-Level Session and Window Core Model

- [x] 1.1 Extract `SessionWindow` (`std::shared_ptr<SessionWindow>` owning `TerminalSession`, `std::shared_ptr<ExpectEngine>`, `TranscriptLogger`, `command`, `recentOutput`, `promptDetection`, `pid`, `startTime`, and `opMutex`) and refactor `HostedSession` in `include/autoterm/session_manager.h` and `src/session_manager.cpp` to host named windows, `activeWindow`, and `nextWindowIndex`, verified by compiling `autoterm_lib` and running existing `SessionManagerTest` unit tests.
- [x] 1.2 Implement `<session>[:<window>]` target parsing (`parseTarget`), default `"0"` initial window creation, sequential `"1"`/`"2"` auto-naming when omitted, detached `newWindow` creation, `selectWindow`, `renameSession`, `renameWindow`, `hasSession`, `listWindows`, `killWindow` (removing session when last window closes), atomic `stopSession`, and `<session>_<window>_ddmmyyyy_hhmmss.log` transcript naming, verified by unit tests in `tests/test_session_manager.cpp` covering multi-window CRUD, target resolution, and atomic teardown.
- [x] 1.3 Add `expectPattern(target, pattern, isRegex, timeoutMs)` to `SessionManager`, keep `sendKeys` lock-free with respect to blocking `execCommand`/`expectPattern` calls, and bind `ScriptRunner` / `LuaScriptRunner` to the window's persistent `ExpectEngine`, verified by unit tests in `tests/test_session_manager.cpp` checking buffer continuity and concurrent sibling-window execution/interruptibility.

## 2. IPC Protocol & Background Daemon Handlers

- [x] 2.1 Add `WindowInfo` and extend `SessionInfo` (adding `activeWindow` and `windows` while keeping active-window `pid`, `status`, and `logFile` populated) and extend `IpcRequest` (`windowName`, `newName`, `detached`, `isRegex`) in `include/autoterm/ipc.h` and `src/ipc.cpp`, verified by round-trip serialization assertions in `tests/test_ipc.cpp`.
- [x] 2.2 Implement `DaemonServer::handleRequest` actions for `new_window`, `kill_window`, `list_windows`, `select_window`, `rename_window`, `rename_session`, `has_session`, and `expect` alongside updated `start`, `exec`, `run`, `send`, `list`, and `stop` target resolution in `src/daemon.cpp`, verified by daemon IPC lifecycle tests in `tests/test_session_manager.cpp`.

## 3. tmux-Style CLI Commands & Target Addressing

- [x] 3.1 Add tmux-style subcommands in `cli/main.cpp` (`new-session`, `kill-session`, `list-sessions`/`ls`, `has-session`, `rename-session`, `new-window`, `kill-window`/`killw`, `list-windows`/`lsw`, `select-window`/`selectw`, `rename-window`/`renamew`, `send-keys`), ensuring existing `run`, `exec`, and `session start|stop|list|send` aliases continue to pass existing tests.
- [x] 3.2 Extend `session exec`, `session run`, and `session send` with `-t,--target <session>[:<window>]` and `-w,--window <window>` support, and implement `autoterm session expect -t <session>[:<window>] "<pattern>" [--regex] [--timeout <sec>]` in `cli/main.cpp`, verified by CLI integration tests in `tests/test_cli_session.cpp`.

## 4. Cross-Window Lua Scripting Bindings

- [x] 4.1 Define the `SessionWindowHost` interface in `include/autoterm/lua_engine.h`, implement it in `SessionManager` (`src/session_manager.cpp`), and extend `LuaScriptRunner` (`src/lua_engine.cpp`) with non-owning `std::shared_ptr<ExpectEngine>` / window handle storage plus `autoterm.new_window`, `autoterm.window`, `autoterm.select_window`, `autoterm.kill_window`, `autoterm.rename_window`, `autoterm.list_windows`, and `wait_quiescence` / `window_name` methods while keeping `session` synced on `select_window` and single-window Lua/YAML scripts intact, verified by unit tests in `tests/test_lua.cpp` and `tests/test_session_manager.cpp`.

## 5. End-to-End Integration, Documentation & Cross-Platform Verification

- [x] 5.1 Update `.agents/skills/autoterm-session/SKILL.md` and add a cross-window Lua multi-terminal example script (`examples/session_multiwindow.lua`), verifying the documented tmux-style commands run end-to-end against `autoterm`.
- [x] 5.2 Add end-to-end CLI and daemon integration tests in `tests/test_cli_session.cpp` exercising multi-window scenarios (`new-session`, `new-window`, `select-window`, `session exec -t sess:win`, `session expect -t sess:win`, cross-window `session run` Lua script, and atomic `kill-session`), and verify full `ctest` test suite passes on both Windows (MSVC) and Linux (WSL Fedora GCC).
