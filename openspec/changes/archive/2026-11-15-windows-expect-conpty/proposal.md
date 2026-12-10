# Proposal

## Why

Windows lacks a native equivalent of Linux's `expect` command — a tool that spawns interactive console processes, pattern-matches on their output, and sends automated input in response. This forces Windows administrators and developers to rely on fragile SendKeys hacks, heavyweight PowerShell remoting, or third-party tools that don't leverage modern Windows APIs. The Windows ConPTY (Pseudo Console) API, available since Windows 10 1809, provides the proper foundation to build a first-class `expect` experience on Windows, enabling SSH session hopping, interactive installer automation, and console-driven workflow scripting.

## What Changes

- **New native C++ library (`libwinexpect`)**: Core library wrapping ConPTY for spawning processes, reading output with pattern matching (string and regex), and sending input. Provides timeout control, multi-pattern matching, and session management.
- **Interactive Console Passthrough Mode (`interact`)**: Real-time bidirectional console I/O streaming connecting the host console (`STD_INPUT_HANDLE` and `STD_OUTPUT_HANDLE`) directly to ConPTY with raw VT streaming, multi-key escape detachment (`Ctrl+]`, `Ctrl+\`, `Ctrl+E`), silent default banners, and process exit detection.
- **New CLI tool (`winexpect.exe`)**: Command-line interface for interactive and scripted automation. Supports one-shot expect/send sequences from command-line arguments and YAML-based automation scripts for multi-step workflows.
- **YAML-based scripting DSL**: A declarative scripting format for defining multi-step expect/send workflows, supporting variables, conditionals, loops, timeouts, human-in-the-loop `interact` steps, and error handling — enabling SSH hop chains and unattended installer automation without writing C++ code.
- **Logging and diagnostics**: Session transcript capture, script step execution logging (`--log [file]`), live terminal output streaming (`--verbose`), and debug logging (`--debug`) for troubleshooting automated interactions.

## Capabilities

### New Capabilities
- `process-spawning`: Spawning and managing child processes via ConPTY, including lifecycle management (start, signal, terminate) and pipe I/O setup.
- `pattern-matching`: Matching output from spawned processes against string literals and regular expressions, with support for multi-pattern matching, timeouts, and match extraction.
- `session-interaction`: Sending input to spawned processes (keystrokes, lines, special keys like Ctrl+C), managing interactive sessions, live console passthrough mode (`interact`) with multi-key detachment, and supporting chained sessions (e.g., SSH hopping through multiple hosts).
- `script-engine`: YAML-based scripting DSL for defining multi-step expect/send automation workflows, including variables, conditionals, loops, human-in-the-loop `interact` steps, error handling, and timeouts.
- `cli`: Command-line interface providing both one-shot expect/send commands and YAML script execution, with decoupled logging flags (`--verbose`, `--log`, `--debug`) and transcript output.

### Modified Capabilities
_(none — greenfield project)_

## Impact

- **Dependencies**: Windows SDK (ConPTY APIs — `CreatePseudoConsole`, `CreateProcess` with `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE`), a YAML parsing library (e.g., yaml-cpp), CLI11, and GoogleTest.
- **Platform**: Windows 10 version 1809+ required (ConPTY availability).
- **Build system**: CMake-based C++ project targeting MSVC and optionally MinGW/Clang.
- **APIs exposed**: C++ library API (`libwinexpect`) and CLI tool (`winexpect.exe`).
- **No existing code affected**: This is a greenfield project.
