# Spec Delta

## ADDED Requirements

### Requirement: Run a Lua automation script via CLI
The system SHALL accept a Lua script file path as an argument to `autoterm run` and execute it using the embedded Lua engine.

#### Scenario: Execute a Lua script file
- **WHEN** the user runs `autoterm run script.lua`
- **THEN** the system detects the `.lua` extension, executes the file using the embedded Lua engine, and returns exit code 0 on success or non-zero on failure

#### Scenario: Script execution with logging flags
- **WHEN** the user runs `autoterm run script.lua --verbose` or `--debug`
- **THEN** child process output is streamed in real time to stdout and backend engine diagnostics are logged to stderr
