# pattern-matching Specification

## Purpose
Matches output from spawned processes against string literals and regular expressions, supporting multi-pattern matching, timeouts, and captured match groups for driving automated interactions.

## Requirements

### Requirement: Match output against a string literal
The system SHALL read output from a spawned process and detect when a specified string literal appears in the output stream.

#### Scenario: String found in output
- **WHEN** the caller expects the string `"Password:"`
- **AND** the spawned process outputs `"Enter Password:"`
- **THEN** the match succeeds
- **AND** the system returns the full output read up to and including the match

#### Scenario: String not found before timeout
- **WHEN** the caller expects the string `"Password:"` with a 5-second timeout
- **AND** the spawned process does not output that string within 5 seconds
- **THEN** the match fails with a timeout error
- **AND** the output read so far is available to the caller

### Requirement: Match output against a regular expression
The system SHALL support matching process output against ECMAScript-compatible regular expressions, including capture groups.

#### Scenario: Regex match with capture group
- **WHEN** the caller expects the pattern `"version (\d+\.\d+\.\d+)"`
- **AND** the process outputs `"Application version 2.1.0 ready"`
- **THEN** the match succeeds
- **AND** the captured group `"2.1.0"` is available to the caller

#### Scenario: Regex with no match
- **WHEN** the caller expects a regex pattern that does not appear in process output before timeout
- **THEN** the match fails with a timeout error

### Requirement: Multi-pattern matching
The system SHALL support waiting for any one of multiple patterns simultaneously, returning which pattern matched first.

#### Scenario: First of multiple patterns matches
- **WHEN** the caller provides patterns `["Password:", "Permission denied", "Connection refused"]`
- **AND** the process outputs `"Permission denied (publickey)."`
- **THEN** the system returns that pattern index 1 (`"Permission denied"`) matched
- **AND** the full output read up to the match is available

#### Scenario: EOF before any pattern matches
- **WHEN** the caller provides multiple patterns
- **AND** the process exits (EOF) before any pattern is found
- **THEN** the system reports an EOF condition
- **AND** the output read so far is available

### Requirement: Configurable match timeout
The system SHALL allow the caller to specify a timeout duration for each match operation, defaulting to 30 seconds if not specified.

#### Scenario: Custom timeout
- **WHEN** the caller specifies a 60-second timeout for a match operation
- **THEN** the system waits up to 60 seconds for the pattern to appear

#### Scenario: Default timeout
- **WHEN** the caller does not specify a timeout
- **THEN** the system uses the default timeout of 30 seconds

#### Scenario: Infinite timeout
- **WHEN** the caller specifies an infinite timeout (0 or a sentinel value)
- **THEN** the system waits indefinitely until the pattern appears or EOF occurs

### Requirement: Output buffering across match operations
The system SHALL maintain an output buffer so that data read but not consumed by a match operation remains available for subsequent matches.

#### Scenario: Unconsumed output carries forward
- **WHEN** a match for `"login:"` consumes output up to `"login:"`
- **AND** additional data `" Last login: Mon Nov 10"` was already read
- **THEN** the unconsumed portion is available for the next match operation without re-reading from the process

### Requirement: Strip ANSI escape sequences from match input
The system SHALL optionally strip VT100/ANSI escape sequences from process output before pattern matching, to handle programs that emit colored or formatted output.

#### Scenario: ANSI stripping enabled
- **WHEN** ANSI stripping is enabled
- **AND** the process outputs `"\x1b[32mSuccess\x1b[0m"`
- **THEN** the pattern `"Success"` matches against the stripped text `"Success"`

#### Scenario: ConPTY cursor row jump and cursor forward normalized
- **WHEN** ANSI stripping is enabled
- **AND** process output contains `"\x1b[11;1HlineA\x1b[14;1HlineB\x1b[2Cend"`
- **THEN** cursor-position jumps normalize to newlines and cursor-forward sequences normalize to spaces (`"\nlineA\nlineB  end"`) rather than concatenating adjacent tokens

#### Scenario: ANSI stripping disabled
- **WHEN** ANSI stripping is disabled
- **AND** the process outputs `"\x1b[32mSuccess\x1b[0m"`
- **THEN** the pattern `"Success"` still matches (it is a substring)
- **BUT** a pattern matching the raw escape codes also matches
