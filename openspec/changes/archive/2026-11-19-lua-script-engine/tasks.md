# Tasks

## 1. Lua 5.4 Build System Integration

- [x] 1.1 Add Lua 5.4 to `CMakeLists.txt` using `FetchContent` configured as a static library, and link it to `winexpect_lib`. Verify project configures and compiles cleanly.

## 2. Lua Script Engine Implementation

- [x] 2.1 Declare `LuaScriptRunner` class in `include/winexpect/lua_engine.h` and implement initialization, standard library loading, error traceback formatting, and script execution in `src/lua_engine.cpp`. Verify execution of basic arithmetic/string Lua scripts.
- [x] 2.2 Implement the `winexpect` Lua module and userdata bindings in `src/lua_engine.cpp`:
  - `winexpect.spawn(command)` creates and returns a `winexpect_session` userdata.
  - `session:expect(pattern | {patterns}, [timeout])` supports literal strings and pattern tables.
  - `session:send(text)`, `session:sendline(text)`, `session:sendcontrol(char)`.
  - `session:sleep(ms)`, `session:readall()`, `session:is_running()`, `session:exit_code()`, `session:close()`.
  - `__gc` metamethod ensuring automatic cleanup on garbage collection.
  - Verify with unit tests in `tests/test_lua.cpp`.
- [x] 2.3 Implement `session:interact([options])` Lua binding delegating to `ExpectEngine::interact`, supporting escape key configuration and silent default banners. Verify detachment and resumption of Lua script execution.

## 3. CLI and Verification

- [x] 3.1 Update `cli/main.cpp` in `winexpect run` to detect `.lua` extensions and dispatch to `LuaScriptRunner`. Verify execution of sample Lua script from command line.
- [x] 3.2 Create `examples/multihop_ssh.lua` demonstrating reusable `ssh_hop` and `sudo_elevate` functions with human handoff via `session:interact()`.
- [x] 3.3 Run full test suite (`ctest --test-dir build`) to verify 100% test pass rate with zero regressions.

## Workflow follow-up

- Archive the change after the project's review requirements are satisfied.
- Verify the archived result.
