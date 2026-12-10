# script-engine Specification

## Purpose
Provides a YAML-based scripting DSL for defining multi-step expect/send automation workflows, supporting variables, conditionals, loops, human-in-the-loop interactive control, error handling, and timeouts for unattended console automation.

## Requirements

### Requirement: Parse and execute a YAML automation script
The system SHALL accept a YAML file defining a sequence of automation steps and execute them in order against a spawned process.

#### Scenario: Execute a simple script
- **WHEN** the system loads a YAML script containing: spawn `cmd.exe`, expect `">"`, send `"echo hello"`, expect `"hello"`
- **THEN** the system spawns `cmd.exe`, waits for `">"`, sends `"echo hello\n"`, and waits for `"hello"`
- **AND** the script completes successfully

#### Scenario: Script file not found
- **WHEN** the system is given a path to a YAML file that does not exist
- **THEN** the system reports an error indicating the file was not found

#### Scenario: Invalid YAML syntax
- **WHEN** the YAML file contains invalid syntax
- **THEN** the system reports a parse error with the line number and description

### Requirement: Support step types in scripts
The system SHALL support the following step types: `spawn`, `expect`, `send`, `sendline`, `sendcontrol`, `sleep`, `log`, `exit`, `if`, `repeat`, and `interact`.

#### Scenario: Sleep step
- **WHEN** a script includes a `sleep` step with duration `2s`
- **THEN** the system pauses execution for 2 seconds before proceeding to the next step

#### Scenario: Log step
- **WHEN** a script includes a `log` step with message `"Connected to bastion"`
- **THEN** the message is printed to stdout when logging is enabled and written to the session transcript if configured

#### Scenario: Exit step
- **WHEN** a script includes an `exit` step with code `0`
- **THEN** script execution stops and the system reports success with exit code 0

#### Scenario: Interact step
- **WHEN** a script includes an `interact` step
- **THEN** automated execution is suspended and live human console control is enabled until detachment or child process exit

### Requirement: YAML Script Interact Step
The script runner SHALL parse and execute an `interact` step that suspends automated expect/send execution and enters live console passthrough mode.

#### Scenario: Script execution yielding to human interaction
- **WHEN** the script runner reaches a step with action `interact`
- **THEN** it initiates the interactive passthrough loop, streaming console input and output until detachment or child process termination, then proceeds to the next step

#### Scenario: Configurable escape character in script
- **WHEN** an `interact` step defines a custom `escape` property
- **THEN** the specified character or key name is registered as the primary detachment trigger for that interactive phase

### Requirement: Variable substitution in scripts
The system SHALL support defining and referencing variables within scripts, with substitution in string fields using `${variable}` syntax.

#### Scenario: Define and use a variable
- **WHEN** a script defines variable `host` with value `"bastion.example.com"`
- **AND** a step uses `"ssh admin@${host}"`
- **THEN** the system substitutes to `"ssh admin@bastion.example.com"`

#### Scenario: Variable from environment
- **WHEN** a script references `${env.SSH_USER}`
- **THEN** the system substitutes the value of the `SSH_USER` environment variable

#### Scenario: Variable from command-line override
- **WHEN** the user passes `--var host=newhost.example.com` on the command line
- **AND** the script defines `host` with a default value
- **THEN** the command-line value overrides the script default

#### Scenario: Undefined variable
- **WHEN** a script references `${undefined_var}` and no default is provided
- **THEN** the system reports an error identifying the undefined variable

### Requirement: Variable capture from match results
The system SHALL support capturing matched text or regex groups into variables for use in subsequent steps.

#### Scenario: Capture regex group into variable
- **WHEN** an expect step matches pattern `"version (\d+\.\d+)"` and captures group 1 into variable `ver`
- **AND** a subsequent send step uses `"install app-${ver}"`
- **THEN** the captured version string is substituted into the send command

### Requirement: Conditional execution in scripts
The system SHALL support `if/else` conditional blocks based on which pattern matched or variable values.

#### Scenario: Branch on match result
- **WHEN** an expect step matches one of multiple patterns (e.g., `"Password:"` vs `"Permission denied"`)
- **THEN** the script executes the corresponding conditional branch

#### Scenario: Branch on variable value
- **WHEN** a script checks `if: "${os} == linux"`
- **AND** the variable `os` equals `"linux"`
- **THEN** the `if` branch is executed

### Requirement: Loop execution in scripts
The system SHALL support `repeat` loops with a count or `until` condition for retrying operations.

#### Scenario: Repeat with count
- **WHEN** a script specifies `repeat: 3` around a set of steps
- **THEN** the enclosed steps execute 3 times

#### Scenario: Repeat until pattern
- **WHEN** a script specifies `until: "ready"` around steps that expect and send
- **THEN** the steps repeat until the output contains `"ready"` or a maximum iteration limit is reached

### Requirement: Per-step and global timeout configuration
The system SHALL support setting a default timeout for all expect steps, overridable on a per-step basis.

#### Scenario: Global timeout
- **WHEN** a script sets `timeout: 10s` at the top level
- **THEN** all expect steps use 10-second timeouts unless individually overridden

#### Scenario: Per-step timeout override
- **WHEN** a script sets global timeout to `10s` but one expect step sets `timeout: 60s`
- **THEN** that specific step uses 60 seconds while others use 10 seconds

### Requirement: Error handling in scripts
The system SHALL support `on_error` blocks that execute when a step fails (timeout, unexpected output, process exit).

#### Scenario: Timeout triggers error handler
- **WHEN** an expect step times out
- **AND** the script defines an `on_error` block for that step
- **THEN** the error handler steps are executed (e.g., log error, send Ctrl+C, exit)

#### Scenario: No error handler defined
- **WHEN** a step fails and no `on_error` block is defined
- **THEN** the script aborts and reports the failure with step index, expected pattern, and error type

### Requirement: Embedded Lua Script Execution
The system SHALL support loading and executing Lua automation scripts (`.lua`) using an embedded Lua 5.4 interpreter.

#### Scenario: Execute a basic Lua script
- **WHEN** the system executes a Lua script defining functions and calling `autoterm` methods
- **THEN** the script executes using the embedded runtime with access to Lua control structures and standard libraries
- **AND** automation completes successfully

#### Scenario: Handle Lua syntax or runtime errors
- **WHEN** a Lua script contains a syntax error or encounters an unhandled runtime error
- **THEN** the system intercepts the error, writes the Lua error message and traceback to stderr, and terminates with non-zero exit status

### Requirement: Lua Expect API Bindings
The system SHALL expose a `autoterm` Lua module that binds ConPTY lifecycle management, pattern matching, input sending, and interactive passthrough directly to Lua scripts.

#### Scenario: Spawn process and match patterns in Lua
- **WHEN** a Lua script invokes `local session = autoterm.spawn("cmd.exe")` followed by `session:expect(">")`
- **THEN** the child process is spawned inside a ConPTY session and blocks until the pattern matches or timeout occurs

#### Scenario: Multi-pattern matching in Lua
- **WHEN** a Lua script calls `session:expect({"password:", "Are you sure"})`
- **THEN** the call returns the 1-based index of the matched pattern along with the matched string

#### Scenario: Live interaction handoff from Lua
- **WHEN** a Lua script calls `session:interact()`
- **THEN** the system yields live console passthrough to the operator with raw byte streaming and multi-key detachment until detached, then resumes the Lua script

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
