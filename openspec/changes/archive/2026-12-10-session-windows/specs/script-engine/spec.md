# Spec Delta

## ADDED Requirements

### Requirement: Cross-window Lua scripting within hosted sessions
When executing a Lua script against a daemon-hosted session (`autoterm session run`), the system SHALL expose cross-window creation, lookup, switching, renaming, listing, and removal APIs returning persistent window handles while keeping existing `session` single-window bindings and YAML `steps:` backward compatible.

#### Scenario: Create and coordinate multiple windows in Lua
- **WHEN** a Lua script executed via `autoterm session run -t vpn-lab test.lua` calls `local srv = autoterm.new_window("server")` and `local cli = autoterm.new_window("client")` followed by `srv:sendline(...)`, `cli:sendline(...)`, and `srv:expect(...)`
- **THEN** each handle interacts independently with its respective daemon window using that window's persistent `TerminalSession` and `ExpectEngine`, preserves carryover buffers across calls, and leaves the windows open after the script finishes

#### Scenario: Lookup, switch, list, rename, and kill windows from Lua
- **WHEN** a bound Lua script calls `autoterm.window("server")`, `autoterm.select_window("client")`, `autoterm.list_windows()`, `autoterm.rename_window("client", "loadgen")`, or `autoterm.kill_window("loadgen")`
- **THEN** the session's active window and window registry update accordingly, `session` / `autoterm.session` tracks the active window when `select_window` is called, and window handles never terminate daemon-owned processes during Lua garbage collection

#### Scenario: Existing single-window Lua and YAML scripts run unchanged
- **WHEN** an existing single-window script (`session:sendline(...)` in Lua or `steps:` in YAML) runs via `autoterm session run`
- **THEN** it operates on the targeted (or active) window using that window's persistent `ExpectEngine` and `TerminalSession` without requiring window syntax

### Requirement: Quiescence waiting on Lua session handles
The system SHALL expose `wait_quiescence([quiet_ms], [timeout_ms])` on Lua session and window handles so scripts can settle interactive prompts, REPLs, and SSH output without static pattern matching or sentinel injection.

#### Scenario: Wait for prompt quiescence in Lua
- **WHEN** a Lua script calls `local settled = win:wait_quiescence(200, 5000)` after sending a command
- **THEN** the call waits until output stops changing for 200ms (up to 5000ms) and returns the captured clean output string (or raises an error / returns nil on timeout)
