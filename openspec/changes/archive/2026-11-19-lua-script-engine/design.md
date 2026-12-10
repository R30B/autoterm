# Design: Embedded Lua Scripting Engine

## Context

See `proposal.md` for motivation. Currently, `winexpect` automates terminal workflows using declarative YAML scripts via `ScriptRunner`. However, as workflows scale to multi-hop SSH routing, credential negotiation, and privilege elevation, the lack of first-class functions and parameter passing causes severe code duplication.

`libwinexpect` already provides complete C++ abstractions for ConPTY lifecycle management (`ConPtySession`) and pattern matching / interactive passthrough (`ExpectEngine`). This design embeds Lua 5.4 into `libwinexpect` and exposes an idiomatic object-oriented Lua API.

## Goals / Non-Goals

**Goals:**
- Embed Lua 5.4 statically into `libwinexpect` via CMake `FetchContent` with zero external runtime or DLL requirements.
- Implement `LuaScriptRunner` in `include/winexpect/lua_engine.h` and `src/lua_engine.cpp`.
- Expose the `winexpect` module in Lua with an object-oriented session interface (`session:expect()`, `session:sendline()`, `session:interact()`, etc.).
- Ensure robust RAII handle cleanup via Lua userdata `__gc` metamethods.
- Update `winexpect run <file>` to automatically execute `.lua` scripts.
- Support full multi-key detachment and clean terminal restoration during `session:interact()`.

**Non-Goals:**
- Implementing or bundling external Lua package managers (such as Luarocks).
- Full Tcl or Python script interpreters inside this change (keeping `winexpect.exe` lean and self-contained).

## Decisions

### D1: Lua 5.4 as Static Core Dependency

**Decision**: Embed the official Lua 5.4 release statically using CMake `FetchContent`.

**Rationale**:
- Lua 5.4 is tiny (< 250 KB binary impact), ANSI C compliant, and compiles cleanly with MSVC x64 in seconds.
- It requires no external runtime dependencies on the target machine, preserving `winexpect.exe` as a single, portable executable.
- Compared to LuaJIT (which is locked to Lua 5.1 and requires complex MASM/dasm build steps on Windows x64) and Sol2 (which inflates compile times with heavy template metaprogramming), standard C Lua 5.4 is robust, predictable, and maintainable.

### D2: Userdata and RAII Resource Management

**Decision**: Wrap `ConPtySession` and `ExpectEngine` inside a Lua full userdata (`winexpect_session`) with a metatable and `__gc` metamethod.

**Structure**:
```
Lua Script (my_script.lua)
       │
       ▼
winexpect.spawn("cmd.exe")
       │
       ▼
Lua Userdata (winexpect_session)
 ├── ConPtySession (owned std::unique_ptr)
 └── ExpectEngine  (owned std::unique_ptr)
```

**Metatable methods**:
- `session:expect(pattern | {patterns}, [timeout_ms])` -> returns matched string, index (1-based), and regex captures.
- `session:send(text)` -> sends raw text without newline.
- `session:sendline(text)` -> sends text with `\r\n`.
- `session:sendcontrol(char)` -> sends control character (`'c'`, `'d'`, etc.).
- `session:sleep(ms)` -> pauses execution.
- `session:interact([opts])` -> live console passthrough mode.
- `session:readall()` -> non-blocking buffer drain.
- `session:is_running()` -> checks process execution state.
- `session:exit_code()` -> returns process exit status.
- `session:close()` -> explicitly terminates child process and closes ConPTY handles.
- `__gc` -> automatically invokes `close()` if garbage-collected, preventing Win32 handle leaks.

### D3: Error Handling and Stack Tracing

**Decision**: Wrap script execution in `lua_pcall` with a custom message handler calling `debug.traceback`.

**Rationale**:
If a script fails (e.g. timeout error, unmatched pattern, syntax bug), Lua produces a clear stack trace with exact file names and line numbers written to `stderr`, and exits with code 1.

### D4: CLI Integration

**Decision**: Inspect the file extension in `winexpect run <path>`:
- `.lua`: Dispatches to `LuaScriptRunner`.
- `.yaml` / `.yml`: Dispatches to `ScriptRunner`.

## Risks / Trade-offs

- **[Risk] Terminal corruption on unhandled Lua error during `session:interact()`**:
  - *Mitigation*: `ExpectEngine::interact` uses RAII `ConsoleStateGuard`. Even if Lua raises an error, the destructor automatically restores original console flags.
- **[Risk] Script timeout hanging**:
  - *Mitigation*: `session:expect()` inherits default 30-second timeout, configurable per call.
