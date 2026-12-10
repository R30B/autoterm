# Spec Delta: cli

## ADDED Requirements

### Requirement: Cross-platform command execution on Linux
The CLI executable SHALL compile and execute natively on Linux systems, providing identical subcommands, flags, exit codes, and output streaming behavior as the Windows version.

#### Scenario: Inline execution on Linux
- **WHEN** the user runs `autoterm exec "/bin/sh" --expect "$" --send "echo hello" --expect "hello"` on Linux
- **THEN** the system executes `/bin/sh`, sends input, matches expected patterns, and exits with code 0 on success

#### Scenario: Script execution on Linux
- **WHEN** the user runs `autoterm run script.lua` or `autoterm run script.yaml` on Linux
- **THEN** the system loads and executes the script, returning identical exit codes and log output
