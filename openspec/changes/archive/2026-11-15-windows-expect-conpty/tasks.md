# Tasks

## 1. Project Scaffolding and Build System

- [x] 1.1 Create the top-level `CMakeLists.txt` with C++17, Windows SDK 10.0.17763.0+ requirement, and FetchContent declarations for yaml-cpp, CLI11, and GoogleTest. Verify: `cmake -B build` configures without errors.
- [x] 1.2 Create the directory structure: `include/winexpect/`, `src/`, `cli/`, `tests/`, `examples/`. Create `include/winexpect/types.h` with shared types (error codes enum `WinExpectError`, result types `ExpectResult`, `MatchResult`). Create stub files `include/winexpect/session.h`, `include/winexpect/expect.h`, `include/winexpect/script.h` with empty class declarations. Verify: `cmake --build build` compiles the library target (even if empty).
- [x] 1.3 Create `cli/CMakeLists.txt` for the `winexpect.exe` target linking to `libwinexpect` and CLI11. Create `cli/main.cpp` with a skeleton `main()` that parses `--version` and `--help`. Verify: `winexpect --version` prints a version string and exits 0.

## 2. ConPTY Session (process-spawning capability)

- [x] 2.1 Implement `ConPtySession` class in `include/winexpect/session.h` and `src/session.cpp`: constructor takes a command string, optional args, optional environment variables, optional working directory, and optional console dimensions (default 80×24). Internally creates pipe pairs with `CreatePipe()`, creates the pseudo-console with `CreatePseudoConsole()`, and spawns the child process with `CreateProcessW()` using `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE`. Verify: unit test in `tests/test_session.cpp` spawns `cmd.exe /c echo hello` and the process handle is valid.
- [x] 2.2 Implement the background reader thread in `ConPtySession` that continuously reads from the output pipe into a thread-safe `std::string` buffer (mutex + condition_variable). Expose `readAvailable()` (non-blocking drain) and `waitForData(timeout)` methods. Verify: unit test spawns `cmd.exe /c echo hello`, calls `waitForData(5000)`, and the buffer contains `"hello"`.
- [x] 2.3 Implement process exit detection: a background waiter thread calls `WaitForSingleObject` on the process handle and sets an `exited` flag with the exit code. Expose `isRunning()`, `exitCode()`, and `waitForExit(timeout)`. Verify: unit test spawns `cmd.exe /c exit 42`, waits for exit, and confirms exit code is 42.
- [x] 2.4 Implement `sendInput(string)` that writes to the output-side pipe (the process's stdin). Verify: unit test spawns `cmd.exe`, sends `"echo test_marker\r\n"`, reads output, and confirms `"test_marker"` appears.
- [x] 2.5 Implement `terminate()` and RAII destructor: close all handles (HPCON via `ClosePseudoConsole`, pipes via `CloseHandle`, process/thread handles). Verify: unit test spawns a long-running process (`cmd.exe`), destroys the session, and confirms no handle leaks (process is no longer running).
- [x] 2.6 Implement error handling for spawn failures: non-existent executable returns `WinExpectError::ProcessNotFound`, invalid working directory returns `WinExpectError::InvalidDirectory`. Verify: unit test attempts to spawn `nonexistent.exe` and gets the expected error.

## 3. Pattern Matching Engine (pattern-matching capability)

- [x] 3.1 Implement `ExpectEngine` class in `include/winexpect/expect.h` and `src/expect.cpp`: wraps a `ConPtySession`, maintains an output buffer. Implement `expect(stringPattern, timeoutMs)` that accumulates output and uses `std::string::find` to detect the pattern. Returns `MatchResult` with matched text, output before match, and output after match. Verify: unit test spawns `cmd.exe`, sends `"echo hello_world"`, and `expect("hello_world", 5000)` succeeds.
- [x] 3.2 Implement regex matching: `expect(regexPattern, timeoutMs)` using `std::regex_search`. Support capture groups accessible via `MatchResult::captures`. Verify: unit test sends a command producing `"version 1.2.3"` and `expect(regex("version (\\d+\\.\\d+\\.\\d+)"), 5000)` returns capture group `"1.2.3"`.
- [x] 3.3 Implement multi-pattern matching: `expect(vector<Pattern>, timeoutMs)` returns the index of the first pattern that matches. Verify: unit test with patterns `["error", "success", "timeout"]` where process outputs `"operation success"` — returns index 1.
- [x] 3.4 Implement timeout behavior: default 30s timeout, configurable per call. Return `WinExpectError::Timeout` when no match within the specified duration. Implement infinite timeout (value 0). Verify: unit test with a 1-second timeout on a pattern that never appears confirms timeout error within ~1s.
- [x] 3.5 Implement output buffer carry-forward: after a match, unconsumed data remains in the buffer for the next `expect()` call. Verify: unit test sends two lines rapidly, first `expect()` matches line 1, second `expect()` matches line 2 from the carried-over buffer without re-reading.
- [x] 3.6 Implement ANSI escape sequence stripping in `src/ansi.cpp`: `stripAnsi(string)` removes VT100 CSI sequences (`\x1b\[[0-9;]*[a-zA-Z]`). Add `setAnsiStripping(bool)` to `ExpectEngine`. Verify: unit test with input `"\x1b[32mSuccess\x1b[0m"` and stripping enabled matches pattern `"Success"`.
- [x] 3.7 Implement EOF detection: when the process exits and the pipe is drained, `expect()` returns `WinExpectError::Eof` with the output read so far. Verify: unit test spawns `cmd.exe /c echo done`, process exits, and `expect("never_matches", 5000)` returns EOF with buffer containing `"done"`.

## 4. Session Interaction (session-interaction capability)

- [x] 4.1 Add `sendLine(string)` to `ExpectEngine` (sends text + `"\r\n"`) and `send(string)` (raw text, no newline). Verify: unit test sends raw `"y"` (no newline) and process receives exactly `"y"`.
- [x] 4.2 Add `sendControl(char)` to `ExpectEngine` for control characters: maps `'c'` → `0x03` (Ctrl+C), `'d'` → `0x04` (Ctrl+D), `'z'` → `0x1A` (Ctrl+Z), etc. Add `sendSpecialKey(Key)` for arrow keys, Tab, Escape using VT escape sequences. Verify: unit test sends Ctrl+C to a running `cmd.exe` process and the process receives the interrupt.
- [x] 4.3 Implement expect-send chaining: `interact(vector<Step>)` where each step is an expect-then-send pair. Halts on first failure with step index and error details. Verify: unit test chains: expect `">"` → send `"echo marker"` → expect `"marker"`, all succeed.
- [x] 4.4 Add inter-character send delay: `setSendDelay(milliseconds)` that inserts a delay between each character in `send()`/`sendLine()`. Verify: unit test with 50ms delay sends `"abc"` and total elapsed time is >= 100ms (2 inter-character gaps).
- [x] 4.5 Implement `readAll()` (non-blocking drain of the current output buffer). Verify: unit test spawns a process that outputs text, calls `readAll()`, and gets all buffered output immediately.

## 5. YAML Script Engine (script-engine capability)

- [x] 5.1 Implement YAML script parser in `src/script.cpp` using yaml-cpp: parse the top-level fields (`name`, `timeout`, `vars`, `steps`). Define internal `ScriptStep` struct hierarchy for each step type. Verify: unit test parses a sample YAML string and produces the correct step list.
- [x] 5.2 Implement variable substitution: `substituteVars(string, context)` replaces `${var}`, `${env.VAR}` tokens. Resolution order: CLI overrides → script vars → environment. Undefined variable without default → error. Verify: unit tests for substitution with defaults, env vars, and undefined var error.
- [x] 5.3 Implement `ScriptRunner` that walks the step list and dispatches to `ExpectEngine` methods: `spawn` → create session, `expect` → call expect, `sendline`/`send`/`sendcontrol` → call send methods, `sleep` → `std::this_thread::sleep_for`, `log` → write to transcript, `exit` → stop with code. Verify: unit test runs a script that spawns `cmd.exe`, expects `">"`, sends `"echo hello"`, expects `"hello"`, and completes successfully.
- [x] 5.4 Implement variable capture from match results: `capture` field on expect steps stores regex group values into the variable context for use in subsequent steps. Verify: unit test script captures a value from output and uses it in a subsequent send step.
- [x] 5.5 Implement conditional execution (`if` step): evaluate conditions based on last match index or variable comparisons. Execute `then` or `else` step blocks. Verify: unit test script with an `if` branch on match index executes the correct branch.
- [x] 5.6 Implement loop execution (`repeat` step): `count` for fixed iterations, `until` for pattern-based termination (with a max iteration safety limit of 1000). Verify: unit test script repeats 3 times and confirms the step block executed 3 times.
- [x] 5.7 Implement per-step and global timeout: global `timeout` field sets the default, individual expect steps can override with their own `timeout` field. Verify: unit test script with 1s global timeout and one step with 5s override confirms the override is used.
- [x] 5.8 Implement error handling (`on_error` blocks): when a step fails, execute the error handler steps if defined; otherwise abort with a descriptive error (step index, expected pattern, error type). Verify: unit test script with a deliberately failing expect step and `on_error` block confirms the handler runs.
- [x] 5.9 Handle script parse errors: invalid YAML syntax reports line number and description. Missing required fields (e.g., `steps`) report the field name. Non-existent script file reports the path. Verify: unit tests for each error case.

## 6. CLI Interface (cli capability)

- [x] 6.1 Implement `winexpect run <script.yaml>` command: load YAML file, create `ScriptRunner`, execute. Support `--var key=value` (repeatable), `--log [file]`, `--verbose`, `--debug`. Verify: run a simple YAML script that spawns `cmd.exe /c echo hello` and exits 0.
- [x] 6.2 Implement `winexpect exec <command>` command: parse inline `--expect`/`--send` pairs and `--timeout`. Create an `ExpectEngine` and execute the sequence. Verify: `winexpect exec "cmd.exe" --expect ">" --send "echo test" --expect "test"` exits 0.
- [x] 6.3 Implement transcript and script step logging: `--log [file]` enables step logs to stdout; if a path is provided, writes all process output to that file. `--verbose` echoes live output to stdout in real time. Verify: run with `--log transcript.txt` and confirm the file contains process output.
- [x] 6.4 Implement debug logging: `--debug` writes timestamped internal operations to stderr. Verify: run with `--debug` and confirm stderr contains `[DEBUG ...]` lines for spawn, expect, send operations.
- [x] 6.5 Implement exit codes: 0 for success, 1 for script/expect failure, 2 for argument/usage errors. Verify: unit tests confirm each exit code scenario.

## 7. Examples and Integration Verification

- [x] 7.1 Create example YAML scripts: `examples/ssh_login.yaml` (single SSH login), `examples/ssh_hop.yaml` (two-hop SSH via bastion), `examples/installer_automation.yaml` (unattended installer with prompts), `examples/multihop_ssh_interact.yaml` (multi-hop SSH interactive session), and `examples/interactive_demo.yaml`. Verify: each file is valid YAML and parseable by the script engine (dry-run parse test).
- [x] 7.2 Create a `README.md` with project overview, build instructions (`cmake -B build && cmake --build build`), usage examples for both CLI modes (`run` and `exec`), YAML script format reference, and library API quick-start. Verify: build instructions in README produce a working `winexpect.exe` when followed on a clean checkout.
- [x] 7.3 Run the full test suite (`ctest --test-dir build` or `winexpect_tests.exe`) and confirm all tests pass. Run `winexpect exec "cmd.exe /c echo integration_test" --expect "integration_test"` end-to-end and confirm exit code 0.

## 8. Interactive Terminal Passthrough Mode (interact)

- [x] 8.1 Define `InteractOptions` struct in `include/winexpect/types.h` and declare `ExpectEngine::interact(const InteractOptions&)` in `include/winexpect/expect.h`. Verify compilation of declarations.
- [x] 8.2 Implement `ConsoleStateGuard` in `src/expect.cpp` for RAII console mode management, ensuring host console flags are cleanly restored on detachment or exception.
- [x] 8.3 Implement raw stream passthrough in `ExpectEngine::interact`: strip `ENABLE_VIRTUAL_TERMINAL_INPUT`, `ENABLE_LINE_INPUT`, `ENABLE_ECHO_INPUT`, etc., and stream bytes atomically via `ReadFile` directly into ConPTY's input pipe without `win32-input-mode` pollution.
- [x] 8.4 Support multi-key detachment recognizing configured escape char (`Ctrl+]` / `0x1D`), `Ctrl+\` (`0x1C`), and `Ctrl+E` (`0x05`), with silent banners by default.
- [x] 8.5 Integrate `StepType::Interact` into YAML parser and `ScriptRunner::executeSteps()` in `src/script.cpp`.
- [x] 8.6 Decouple CLI logging flags in `cli/main.cpp`: `-v`/`--verbose` for process streaming, `-l`/`--log` for step logs/transcripts, and `-d`/`--debug` for engine traces.
- [x] 8.7 Verify full test suite passes (35/35 GoogleTests in `build/bin/winexpect_tests.exe`).
