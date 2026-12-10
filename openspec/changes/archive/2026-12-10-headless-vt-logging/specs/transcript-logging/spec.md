# transcript-logging Specification

## Purpose
Captures real-time, cleanly formatted UTF-8 session transcripts into log files by resolving virtual terminal screen updates across Windows ConPTY and POSIX PTYs without batch delays or escape-induced line corruption.

## ADDED Requirements

### Requirement: Resolve terminal cursor positioning into separated transcript lines
The system SHALL resolve absolute cursor positioning sequences (`CSI H` / `CSI f`), cursor movement sequences, and cursor-forward (`CSI C`) spacing against a virtual screen grid so each distinct visual row becomes a separate clean line in the transcript file.

#### Scenario: ConPTY cursor jumps separate MOTD and Last login lines
- **WHEN** a spawned SSH session outputs text on one screen row followed by `\x1b[11;1H` (URL line) and `\x1b[14;1H` (`Last login:` line) without explicit `\n` separators
- **THEN** each visual row is written to the transcript on its own line rather than concatenated onto one line

#### Scenario: Cursor-forward sequences render as spaces
- **WHEN** terminal output emits `\x1b[1C` or `\x1b[3C` between non-empty characters on the same row
- **THEN** the emitted transcript line preserves the exact gap using ASCII space characters

### Requirement: Stream completed and active transcript lines in real time
The system SHALL flush completed lines immediately to disk upon line advance or scroll eviction without duplicates, and SHALL mirror edits on the active uncommitted cursor line in place without adding a premature newline.

#### Scenario: Single completed line flushes immediately
- **WHEN** raw terminal chunks produce row 0 (`"First prompt\r\n"`) and move the cursor to row 1 while the viewport height is 24 rows
- **THEN** `"First prompt\n"` is immediately written and flushed to disk without waiting for 24 rows or session exit

#### Scenario: Active prompt and in-place backspaces reflect live without newline
- **WHEN** an active terminal session outputs `"[prompt]#commands"` without a newline and then echoes 3 backspaces (`"\b \b\b \b\b \b"`)
- **THEN** the transcript log updates in place from `"[prompt]#commands"` to `"[prompt]#comma"` on the same line immediately before Enter or session teardown

#### Scenario: Bottom-row scrolling emits each scrolled line exactly once
- **WHEN** more than 24 lines are written across the bottom scroll boundary of a 24-row virtual screen
- **THEN** lines already flushed live via cursor progression are not duplicated upon scrollback eviction
- **AND** all lines appear in exact chronological order in the transcript file

### Requirement: Handle line edits, carriage returns, and screen erasures cleanly
The system SHALL apply in-place `\r` overwrites, backspaces, `CSI K` line erasures, and full-screen erasures before flushing completed rows, while preserving rows already finalized prior to a clear-screen sequence.

#### Scenario: Carriage return progress overwrite keeps final state
- **WHEN** a command writes `"Downloading 10%\rDownloading 100%\r\n"`
- **THEN** only `"Downloading 100%"` is written for that completed row

#### Scenario: Prompt flushed before screen clear is retained
- **WHEN** a password prompt row advances onto a new line via `\r\n` and the remote host immediately emits `\x1b[2J\x1b[HWelcome`
- **THEN** both the password prompt line and `"Welcome"` appear in order without dropping the cleared pre-login prompt

### Requirement: Suppress alternate screen frames and strip command sentinels
The system SHALL suppress frame redraw noise while the alternate screen buffer (`?1049h`) is active, normalize bare `\n` newlines, and remove internal command completion sentinel echoes from written lines.

#### Scenario: Color SGR and sentinel suffixes removed
- **WHEN** terminal output contains `"\x1b[31;1mColorAndSentinel\x1b[0m\x1b]133;D;0\x07\n"`
- **THEN** the transcript contains `"ColorAndSentinel\n"`

#### Scenario: Alternate screen updates omitted from log
- **WHEN** a program switches to the alternate screen (`\x1b[?1049h`), draws full-screen UI rows, and returns to the primary screen (`\x1b[?1049l`)
- **THEN** alternate-screen frames are omitted while normal primary-screen output continues cleanly

### Requirement: Synchronize transcript grid dimensions with terminal session
The system SHALL match its initial virtual screen width and height to the active PTY/ConPTY session dimensions and accept runtime dimension updates when the session resizes.

#### Scenario: Wide output wraps using session column width
- **WHEN** a window session starts with explicit column and row dimensions or resizes at runtime
- **THEN** the virtual screen updates to those dimensions without losing or duplicating already-committed rows
