# Design

## Context

`SessionManager` currently stores a flat map of `HostedSession` instances where each session equals one `TerminalSession`, one `ExpectEngine`, and one `TranscriptLogger`. Multi-terminal test scenarios force callers to track unrelated session names globally, clean up each terminal separately, and duplicate setup in shell scripts. See `proposal.md` for motivation and `specs/` for exact observable contracts.

## Goals / Non-Goals

**Goals:**
- Model each test scenario as one `HostedSession` owning multiple `SessionWindow` objects (`Session → Window`).
- Support `tmux`-style CLI verbs and `-t <session>[:<window>]` target addressing without breaking existing `autoterm run`, `autoterm exec`, or `autoterm session ...` commands.
- Enable clean, stateful cross-window orchestration in Lua (`autoterm session run`) while keeping persistent `ExpectEngine` buffers intact across CLI and script invocations.
- Keep YAML `steps:` single-window for clarity and simplicity.
- Guarantee thread-safe window lifetimes (`std::shared_ptr<SessionWindow>`) so concurrent operations across windows—and sending interrupts (`^C`) to a blocked window—never deadlock or dangle.

**Non-Goals:**
- **Panes (`Session → Window → Pane`)**: Visual screen splitting is unnecessary for headless expect/automation and adds CLI friction.
- **Cross-window YAML `steps:` DSL**: Adding per-step `window:` tags or `select_window` jumps inside YAML `steps:` degrades readability; Lua handles multi-window scripts cleanly.
- **Full-screen interactive TUI attach (`attach-session`)**: Deferred; operators can still invoke `session:interact()` inside Lua or inspect live transcripts.
- **Python Client SDK (`python/autoterm.py`)**: Deferred to Phase 2 follow-up (Note: adding `session expect` IPC here also cleanly supports Phase 2).

## Decisions

### 1. Internal Data Model: `HostedSession` Owning `SessionWindow` Objects
- **Decision**: Move `session`, `engine`, `logger`, `command`, `recentOutput`, `promptDetection`, `pid`, `startTime`, and a per-window `execMutex` into a `SessionWindow` struct managed via `std::shared_ptr<SessionWindow>`. Refactor `HostedSession` to hold `name`, `startTime`, `activeWindow`, `nextWindowIndex`, and `std::unordered_map<std::string, std::shared_ptr<SessionWindow>> windows`.
- **Default Naming**: When `windowName` is omitted on `newSession`, create window `"0"`. When `windowName` is omitted on `newWindow`, auto-assign the lowest unused numeric index string starting from `nextWindowIndex` (`"1"`, `"2"`, ...), mimicking `tmux`.
- **Last-Window Removal**: When `killWindow` stops the last remaining window in a session, automatically remove the empty `HostedSession` (matching `tmux kill-window` semantics). Calling `killSession` / `stopSession` terminates all windows atomically.
- **Alternatives Considered**: Keeping sessions flat and adding a `group` tag on `HostedSession`. Rejected because target syntax (`scenario:server`), sequential window indexes, active-window defaults, and Lua `autoterm.window("server")` lookup become awkward bolted-on metadata instead of first-class ownership.

### 2. Concurrency & Window Lifetime (`shared_ptr` + Separate I/O vs Exec Locks)
- **Decision**: Protect `SessionManager`'s maps (`sessions_`, `windows`, `activeWindow`, renaming) with `SessionManager::mutex_`. Lookup helpers resolve target `<session>[:<window>]` under `mutex_` and return a `std::shared_ptr<SessionWindow>`, then release `mutex_` before performing blocking calls (`execCommand`, `waitForMatch`, `runScript`, `waitForQuiescence`).
- **Interruptibility**: Do **not** hold a blocking window lock around `sendKeys` (`sendInput`), and rely on `TerminalSession`'s internal `bufferMutex_` for thread-safe writes. Use a per-window `std::mutex opMutex` only to serialize competing synchronous readers (`execCommand`, `expectPattern`, `runScript`) on the *same* window.
- **Rationale**: Prevents blocking window `client` while window `server` waits for a long command, prevents use-after-free if `kill-session` arrives mid-`exec`, and allows `send-keys -t lab:server "^C"` to interrupt a hung command immediately.

### 3. CLI Surface & Target Addressing (`<session>[:<window>]`)
- **Decision**: Add top-level `tmux`-named CLI subcommands via `CLI11`:
  - `new-session` (`-s,--session`, `-n,--window`, `-c,--command`, `--script`, `--prompt-detection`)
  - `kill-session` (`-t,--target`)
  - `list-sessions` / `ls`
  - `has-session` (`-t,--target`)
  - `rename-session` (`-t,--target`, `<new-name>`)
  - `new-window` (`-t,--target`, `-n,--name`, `-d,--detached`, `-c,--command`, `--script`, `--prompt-detection`)
  - `kill-window` / `killw` (`-t,--target`)
  - `list-windows` / `lsw` (`-t,--target`)
  - `select-window` / `selectw` (`-t,--target`)
  - `rename-window` / `renamew` (`-t,--target`, `<new-name>`)
  - `send-keys` (`-t,--target`, `<keys>`)
- **Session Subcommands**: Keep `autoterm session start|stop|list|send|exec|run` working and add `autoterm session expect`. Extend `exec`, `run`, `send`, and `expect` to accept `-t,--target <session>[:<window>]` as well as `-n,--name <session>` + optional `-w,--window <window>`.
- **Why not top-level `exec` / `run` for tmux targets?** Top-level `autoterm exec` and `autoterm run` already exist for standalone one-shot automation (`openspec/specs/cli/spec.md`). Overloading them with `-t` risks CLI ambiguity and breaks existing `CLI11` option parsing.

### 4. Shared Persistent `ExpectEngine` for Lua & Script Runners
- **Decision**: Previously `LuaScriptRunner::bindSession` and `ScriptRunner::bindSession` constructed a brand-new `ExpectEngine` wrapper around `TerminalSession*`, discarding unread buffered data when the script ended. Instead, store `std::shared_ptr<TerminalSession>` and `std::shared_ptr<ExpectEngine>` inside `SessionWindow` and bind `LuaScriptRunner` / `ScriptRunner` to those shared instances (plus a non-owning daemon flag so `LuaSessionWrapper` GC never terminates daemon windows).
- **Lua Cross-Window Host Interface**: Define a lightweight abstract callback/host interface (e.g., `SessionWindowHost` in `include/autoterm/lua_engine.h` implemented by `SessionManager`) so `autoterm_lib` avoids circular coupling while letting `session run` scripts call `autoterm.new_window`, `autoterm.window`, `autoterm.select_window`, `autoterm.kill_window`, `autoterm.rename_window`, and `autoterm.list_windows`.
- **Rationale**: Preserves exact carryover output buffers between `session exec`, `session expect`, and `session run`, and cleanly binds multiple windows inside a single scenario script.

### 5. Transcript Naming & IPC Envelope Extensions
- **Decision**:
  - Pass `sessionName + "_" + windowName` to `TranscriptLogger` so log files follow `<session>_<window>_ddmmyyyy_hhmmss.log` while preserving `TranscriptLogger::generateLogFileName` compatibility. On `rename-session` / `rename-window`, preserve existing open log file handle cleanly (or document path continuity) so mid-stream logging never loses bytes.
  - Extend `SessionInfo` with `activeWindow` and `std::vector<WindowInfo> windows` while keeping `pid`, `status`, and `logFile` populated from the active window for backward compatibility.
  - Extend `IpcRequest` with `windowName`, `newName`, `detached`, and `isRegex` (reusing `command` for the pattern on `expect`).

## Risks / Trade-offs

- **[Risk] Renaming a session or window updates identifiers while open transcript files keep their startup filename** → Document clearly in `list-sessions`/`list-windows` output (which always reports the live `logFile` path) rather than renaming open Windows `std::ofstream` handles, avoiding file-lock errors on Windows.
- **[Risk] Concurrent `session run` Lua script holds window handles while an external CLI `kill-window` terminates one of those windows** → Because `LuaSessionWrapper` checks `!session->isValid() || closed` via `std::shared_ptr<SessionWindow>` (and `killWindow` marks a `killed` flag or terminates the `TerminalSession`), Lua handles safely return an error instead of crashing on dangling pointers.
- **[Risk] Standalone `autoterm run` Lua scripts calling `autoterm.new_window()` outside a daemon session** → Explicitly fail with a clear Lua error (`"new_window requires an active hosted session (use 'autoterm session run')"`) while guiding single-script users to `autoterm.spawn()`.
