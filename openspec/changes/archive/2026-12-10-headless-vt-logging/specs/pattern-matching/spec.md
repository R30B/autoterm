## MODIFIED Requirements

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
