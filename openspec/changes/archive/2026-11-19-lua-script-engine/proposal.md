# Proposal: Embedded Lua Scripting Engine

## Why

Complex terminal automation workflows (such as multi-hop SSH routing, bastion traversal, dynamic credential handling, and privilege escalation) become highly repetitive and cumbersome in declarative YAML DSLs because YAML lacks first-class functions, parameters, and dynamic scoping. 

To solve "YAML fatigue" while preserving `winexpect`'s defining feature—a **single, self-contained standalone executable on Windows with zero external runtime dependencies**—we introduce an embedded **Lua 5.4 scripting engine**. Lua gives developers full programming language power (reusable functions, loops, variables, tables, string interpolation, and error handling) in a clean, readable syntax that runs directly inside `winexpect.exe`.

## What Changes

- **Embedded Lua 5.4 Runtime**: Fetch and compile Lua 5.4 statically into `libwinexpect` via CMake with zero external DLL requirements.
- **Lua Script Engine (`LuaScriptRunner`)**:
  - Add `include/winexpect/lua_engine.h` and `src/lua_engine.cpp` wrapping the Lua C API.
  - Provide safe Lua state initialization, standard library loading (string, table, math, os), and error handling.
- **`winexpect` Lua Module API**:
  - `winexpect.spawn(command, [args])` -> creates and returns a `ConPtySession` / `ExpectEngine` wrapper object.
  - `session:expect(pattern | {patterns}, [timeout_ms])` -> waits for string or regex patterns, returns matched text and pattern index.
  - `session:send(text)` -> sends raw text without newline.
  - `session:sendline(text)` -> sends text with carriage return / newline.
  - `session:sendcontrol(char)` -> sends control characters (e.g. `'c'` for `0x03`, `'d'` for `0x04`).
  - `session:sleep(ms)` -> pauses execution.
  - `session:interact([options])` -> yields live bidirectional console passthrough to the operator with multi-key detachment.
  - `session:readall()` -> drains and returns available buffered output.
  - `session:is_running()` & `session:exit_code()` -> checks process lifecycle.
  - `session:close()` -> terminates the child process and cleans up ConPTY resources.
- **CLI Integration**:
  - Update `winexpect run` in `cli/main.cpp` to inspect file extension: `.lua` files run via `LuaScriptRunner`, while `.yaml`/`.yml` continue to run via `ScriptRunner`.
- **Examples & Tests**:
  - Add `examples/multihop_ssh.lua` showing clean reusable `ssh_hop()` and `sudo_elevate()` functions.
  - Add unit and integration tests in `tests/test_lua.cpp`.

## Capabilities

### New Capabilities
None.

### Modified Capabilities
- `script-engine`: Add support for executing Lua scripts (`.lua`) with first-class functions, control flow, and ConPTY session bindings.
- `cli`: Enable `winexpect run` to execute `.lua` script files with optional verbose and debug logging.

## Impact

- **Dependencies**: Fetches official Lua 5.4 source via CMake FetchContent (compiled statically, < 250 KB binary overhead).
- **APIs exposed**: New C++ class `LuaScriptRunner` in `libwinexpect` and new Lua module `winexpect` accessible in Lua scripts.
- **Binary Size & Portability**: Remains a 100% self-contained Windows executable (`build/bin/winexpect.exe`) with no runtime dependencies.
- **Backward Compatibility**: Fully backward-compatible; existing YAML scripts and one-shot `exec` commands remain functional.
