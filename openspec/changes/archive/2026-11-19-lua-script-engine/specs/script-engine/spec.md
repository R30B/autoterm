# Spec Delta

## ADDED Requirements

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
