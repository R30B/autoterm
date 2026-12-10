# Design

## Context

This is a greenfield C++ project. See proposal.md for motivation. The project targets Windows 10 1809+ where the ConPTY (Pseudo Console) API is available. No existing codebase or constraints apply. The specs define five capabilities: process-spawning, pattern-matching, session-interaction, script-engine, and cli.

## Goals / Non-Goals

**Goals:**
- Deliver a native C++ library (`libwinexpect`) and CLI tool (`winexpect.exe`) that together replicate the core `expect` workflow on Windows
- Use ConPTY as the sole pseudo-terminal backend — no WinPTY or legacy console API fallbacks
- Support both programmatic C++ usage and YAML-scripted automation
- Provide clean RAII resource management for all Win32 handles
- Deliver a robust interactive console passthrough mode (`interact`) for hybrid human-in-the-loop workflows

**Non-Goals:**
- Cross-platform support (Linux/macOS) — this is a Windows-only tool
- GUI or interactive TUI mode
- Full VT100 terminal emulation — we strip/pass-through escape sequences but don't render them
- Tcl compatibility (not mimicking the original Expect's Tcl scripting language)
- Remote/network protocol implementation — we spawn local processes; SSH is just another spawned command

## Decisions

### D1: Project structure — library + CLI separation

**Decision**: Split the project into a core static library (`libwinexpect`) and a thin CLI wrapper (`winexpect.exe`).

**Rationale**: Separation allows the core automation engine (`ConPtySession`, `ExpectEngine`, `ScriptRunner`) to be directly embedded in other C++ applications, daemon services, or automated testing harnesses without pulling in CLI argument parsing or CLI-specific dependencies. The CLI (`winexpect.exe`) is purely a lightweight frontend that parses command-line arguments, translates flags, and invokes the library APIs.

**Implementation Details**:
- **Library (`libwinexpect`)**:
  - Headers: `include/winexpect/*.h` (`session.h`, `expect.h`, `script.h`, `ansi.h`, `types.h`).
  - Sources: `src/*.cpp` (`session.cpp`, `expect.cpp`, `script.cpp`, `ansi.cpp`).
  - CMake Target: Defined as static library `winexpect_lib` (with alias `libwinexpect`), compiling to `build/lib/winexpect_lib.lib`.
- **CLI Executable (`winexpect.exe`)**:
  - Entry point: `cli/main.cpp` with `cli/CMakeLists.txt`.
  - Links against `winexpect_lib` and `CLI11`.
  - Compiles to `build/bin/winexpect.exe`.
- **Test Suite (`winexpect_tests.exe`)**:
  - Tests: `tests/test_*.cpp` with `tests/CMakeLists.txt`.
  - Links against `winexpect_lib` and `GTest::gtest_main`.
  - Compiles to `build/bin/winexpect_tests.exe`.

**Alternatives considered**:
- *Monolithic executable*: Simpler build but prevents library reuse in external C++ projects. Rejected.
- *Header-only library*: Would avoid linking complexity, but ConPTY requires stateful handle management, background reader threads, and Win32 attribute coordination that benefit significantly from a compiled static library. Rejected.

**Directory Structure**:
```
expect-in-windows/
├── CMakeLists.txt              # Top-level CMake project & libwinexpect target
├── include/
│   └── winexpect/              # Public headers for libwinexpect
│       ├── ansi.h              # ANSI escape sequence stripper
│       ├── expect.h            # ExpectEngine — pattern matching, timeouts, interact
│       ├── script.h            # ScriptRunner — YAML script execution
│       ├── session.h           # ConPtySession — spawn, read, write, terminate
│       └── types.h             # Shared types, error codes, InteractOptions
├── src/                        # Implementation of libwinexpect (winexpect_lib.lib)
│   ├── ansi.cpp                # ANSI stripper implementation
│   ├── expect.cpp              # Pattern matching & interactive passthrough engine
│   ├── script.cpp              # YAML script parser and runner
│   └── session.cpp             # ConPTY session implementation
├── cli/                        # CLI frontend executable (winexpect.exe)
│   ├── CMakeLists.txt          # CLI executable build definition
│   └── main.cpp                # CLI entry point, argument parsing, streaming
├── tests/                      # Unit & integration test suite (winexpect_tests.exe)
│   ├── CMakeLists.txt          # Test runner build definition
│   ├── test_cli.cpp            # CLI command tests
│   ├── test_expect.cpp         # ExpectEngine unit tests
│   ├── test_script.cpp         # ScriptRunner unit tests
│   └── test_session.cpp        # ConPtySession unit tests
├── docs/                       # Architecture and analysis documentation
│   ├── CONPTY_VS_LINUX_EXPECT_WSL_ANALYSIS.md
│   └── VERIFICATION_REPORT.md
├── examples/                   # Pre-built YAML automation workflows
│   ├── installer_automation.yaml
│   ├── interactive_demo.yaml
│   ├── multihop_ssh.yaml
│   ├── multihop_ssh_interact.yaml
│   ├── ssh_hop.yaml
│   ├── ssh_login.yaml
│   └── wsl_fedora.yaml
└── build/                      # Build output directory
    ├── bin/                    # All executable binaries (LLVM / OpenCV convention)
    │   ├── winexpect.exe       # winexpect CLI binary
    │   └── winexpect_tests.exe # Test runner executable
    └── lib/                    # All compiled libraries
        ├── winexpect_lib.lib   # libwinexpect static library
        ├── yaml-cppd.lib       # Third-party YAML library
        └── gtest.lib           # GoogleTest library
```

### D2: ConPTY session architecture

**Decision**: Wrap ConPTY in a `ConPtySession` class with RAII semantics that owns all Win32 handles.

**Rationale**: ConPTY requires coordinating 4 handles (2 pipes, 1 pseudoconsole, 1 process). RAII ensures cleanup on all exit paths. The class exposes raw read/write on pipes while hiding the ConPTY setup boilerplate.

**Key implementation details**:
- Use `CreatePipe()` for input/output pipe pairs
- Use `CreatePseudoConsole()` to create the HPCON
- Use `InitializeProcThreadAttributeList()` + `UpdateProcThreadAttribute(PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE)` + `CreateProcessW()` to spawn the child
- The session owns a dedicated reader thread that continuously reads from the output pipe into a thread-safe buffer (producer-consumer with mutex + condition variable)
- Process exit is detected via `WaitForSingleObject` on the process handle, with a polling approach on a background thread

**Alternatives considered**:
- *Overlapped I/O instead of reader thread*: Would avoid a thread but overlapped pipes with ConPTY have known edge cases on older Windows builds. Reader thread is simpler and more reliable. Rejected for v1.
- *Boost.Asio for async I/O*: Too heavy a dependency for pipe reading. Rejected.

### D3: Pattern matching engine

**Decision**: Use a streaming approach — the `ExpectEngine` wraps a `ConPtySession` and accumulates output in a string buffer, checking patterns after each read chunk.

**Rationale**: Process output arrives in arbitrary chunks. We need to accumulate and re-check until a match or timeout. The engine supports both `std::string::find` for literals and `std::regex` for regex patterns.

**Architecture**:
```
ConPtySession (raw I/O) → ExpectEngine (buffering + matching)
```

- `expect(pattern, timeout)` — single pattern, returns matched text
- `expect(patterns[], timeout)` — multi-pattern, returns index + matched text
- After a match, unconsumed buffer content is retained for the next call
- Optional ANSI stripping via a pre-processing filter on the buffer (regex-based removal of `\x1b\[[0-9;]*[a-zA-Z]` sequences)

**Alternatives considered**:
- *Finite automaton for streaming regex*: More efficient but significantly more complex to implement and wouldn't support `std::regex` features. Rejected for v1.
- *RE2 instead of std::regex*: Better performance for pathological regexes but adds an external dependency. Will use `std::regex` for v1 and consider RE2 if performance is an issue.

### D4: YAML script engine

**Decision**: Use yaml-cpp for parsing. The script runner is a simple interpreter that walks a list of step objects.

**Rationale**: yaml-cpp is the de facto C++ YAML library, lightweight with no transitive dependencies. A tree-walk interpreter is sufficient for the scripting complexity we need (no JIT, no AST optimization needed).

**Script format**:
```yaml
name: SSH login example
timeout: 30s
vars:
  host: bastion.example.com
  user: admin

steps:
  - spawn: "ssh ${user}@${host}"
  - expect: "password:"
  - sendline: "${env.SSH_PASS}"
  - expect: "$"
  - sendline: "whoami"
  - expect: "${user}"
  - log: "Successfully logged in"
  - interact:
      escape: "ctrl+]"
```

**Supported step types**:
| Step | Fields | Description |
|------|--------|-------------|
| `spawn` | `command`, `args`, `cols`, `rows` | Spawn a process via ConPTY |
| `expect` | `pattern`/`patterns`, `timeout`, `capture` | Wait for pattern match |
| `send` | `text` | Send raw text |
| `sendline` | `text` | Send text + newline |
| `sendcontrol` | `key` | Send control character (e.g., `c` for Ctrl+C) |
| `sleep` | `duration` | Pause execution |
| `log` | `message` | Write to transcript and stdout (if logging enabled) |
| `exit` | `code` | Stop script with exit code |
| `if` | `condition`, `then`, `else` | Conditional branch |
| `repeat` | `count`/`until`, `steps` | Loop |
| `interact` | `escape`, `notice`, `detach` | Live interactive terminal passthrough |

**Variable substitution**: Scan for `${...}` tokens before executing each step. Resolve in order: command-line `--var` overrides → script `vars` → `env.*` for environment variables.

### D5: CLI argument parsing

**Decision**: Use CLI11 for command-line parsing with clear flag separation.

**Rationale**: CLI11 is header-only, permissively licensed, and handles subcommands, flags, and optional arguments cleanly.

**Command surface**:
```
winexpect run <script.yaml> [--var key=value]... [-l|--log [file]] [-v|--verbose] [-d|--debug]
winexpect exec <command> [--expect pattern --send text]... [--timeout secs]
winexpect --version
winexpect --help
```

### D6: Build system

**Decision**: CMake with FetchContent for dependencies (yaml-cpp, CLI11, GoogleTest).

**Rationale**: CMake is the standard C++ build system. FetchContent avoids requiring users to pre-install dependencies. Targets MSVC primarily (Visual Studio 2019+), with MinGW as a secondary target.

**Minimum requirements**: C++17 (for `std::optional`, `std::string_view`, structured bindings), Windows SDK 10.0.17763.0+ (ConPTY availability).

### D7: Interactive Console Passthrough Mode (interact)

**Decision**: Bridge host console standard I/O directly to ConPTY using raw byte stream `ReadFile` on `STD_INPUT_HANDLE`, protected by an RAII `ConsoleStateGuard`.

**Rationale**:
1. **Raw Mode Configuration**:
   - Console input mode strips `ENABLE_LINE_INPUT`, `ENABLE_ECHO_INPUT`, `ENABLE_PROCESSED_INPUT`, `ENABLE_WINDOW_INPUT`, `ENABLE_MOUSE_INPUT`, and critically `ENABLE_VIRTUAL_TERMINAL_INPUT`.
   - *Why strip `ENABLE_VIRTUAL_TERMINAL_INPUT`?* In modern Windows Terminal, enabling virtual terminal input activates `win32-input-mode`, encoding keypresses into sequences like `\x1b[13;28;13;1;0;1_`. Remote Linux shells (e.g. bash over SSH) fail to parse these, causing syntax errors (`bash: syntax error near unexpected token ';'`). Stripping it ensures standard ASCII bytes (<kbd>Enter</kbd> = `\r`, <kbd>Backspace</kbd> = `\x08`/`\x7f`) and native ANSI cursor sequences are emitted.
2. **Atomic Stream Passthrough**:
   - `ReadFile` delivers raw bytes directly into ConPTY's input pipe. This preserves Application Cursor Keys (`\x1bOA`..`\x1bOD` vs `\x1b[A`..`\x1b[D`), enabling arrow keys and history navigation in readline/bash without garbled text (`[A[B[D[C`).
3. **Multi-Key Detachment**:
   - Modern terminal emulators frequently intercept `Ctrl+]` globally (e.g., VS Code uses it for indentation; Windows Terminal binds it to tab navigation).
   - `ExpectEngine::interact` checks for:
     - Configured `options.escapeChar` (defaulting to `Ctrl+]` / `0x1D`)
     - `Ctrl+\` (`0x1C` — universal ASCII File Separator, immune to terminal interceptors)
     - `Ctrl+E` (`0x05` — ASCII ENQ)
   - Pressing any of these triggers immediate detachment, cleanly restoring host console state.
4. **Silent Banners**:
   - Banners default to empty strings (`""`) to match Linux `expect`'s silent interactive handoff and prevent text concatenation with subsequent automated script commands.

### D8: Decoupled CLI Verbosity and Logging Architecture

**Decision**: Strictly separate process streaming, script progress logging, and backend diagnostics across dedicated flags.

**Rationale**:
- `-v, --verbose`: Only streams raw live child process terminal output to stdout.
- `-l, --log [path]`: Configured with `expected(0, 1)`. When passed as a flag (`--log`), it enables `[winexpect]` automation step logs on stdout. When given a file path (`--log transcript.txt`), it also writes the session transcript to disk.
- `-d, --debug`: Strictly outputs internal engine diagnostic traces (`[DEBUG HH:MM:SS] ...`) to stderr.

## Risks / Trade-offs

- **[Risk] `std::regex` performance on complex patterns** → Mitigation: For v1, document that complex regex patterns may be slow. Plan to evaluate RE2 integration if users report issues.
- **[Risk] ConPTY behavior differences across Windows versions** → Mitigation: Test on Windows 10 1809, 21H2, and Windows 11. Document minimum supported version. ConPTY has matured significantly since initial release.
- **[Risk] Reader thread synchronization complexity** → Mitigation: Use a simple mutex + condition_variable design. Keep the critical section minimal (append to buffer, notify). Well-understood producer-consumer pattern.
- **[Risk] Terminal escape character collisions** → Mitigation: Multi-key detachment (`Ctrl+]`, `Ctrl+\`, `Ctrl+E`) guarantees reliable exit even when host terminal environments hijack single keybindings.
- **[Trade-off] No WinPTY fallback** → Simplifies codebase but drops support for Windows versions before 1809. Acceptable since 1809 is over 5 years old.
- **[Trade-off] YAML-only scripting (no Tcl)** → More approachable for modern users but not compatible with existing Linux expect scripts. This is a deliberate choice — we target Windows-native workflows, not Linux expect migration.
