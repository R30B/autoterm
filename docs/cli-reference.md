# AutoTerm (`autoterm`) Usage & CLI Reference

Complete usage guide for the `autoterm` CLI, target syntax, prompt-detection modes, live transcripts, YAML DSL, and Lua 5.4 scripting API across **Windows (ConPTY)** and **Linux (POSIX PTY)**.

---

## Table of Contents

1. [Global Options & Exit Codes](#global-options--exit-codes)
2. [Standalone One-Shot Automation (`exec` & `run`)](#standalone-one-shot-automation-exec--run)
3. [Persistent Multi-Session & Multi-Window Concepts](#persistent-multi-session--multi-window-concepts)
4. [tmux-Style Session & Window Commands](#tmux-style-session--window-commands)
5. [`session` Subcommands](#session-subcommands)
6. [`daemon` Subcommands](#daemon-subcommands)
7. [Prompt Detection Modes (`quiescence` vs `sentinel`)](#prompt-detection-modes-quiescence-vs-sentinel)
8. [Live `libvterm` Transcript Logging](#live-libvterm-transcript-logging)
9. [YAML Automation DSL Reference](#yaml-automation-dsl-reference)
10. [Lua 5.4 Scripting & Cross-Window API](#lua-54-scripting--cross-window-api)

---

## Global Options & Exit Codes

```text
autoterm [GLOBAL OPTIONS] <SUBCOMMAND> [SUBCOMMAND OPTIONS]
```

| Option | Description |
| :--- | :--- |
| `-h, --help` | Print help and exit |
| `--version` | Print version (`0.1.0`) and exit |
| `-d, --debug` | Enable timestamped backend diagnostics on `stderr` |
| `-v, --verbose` | Echo child process terminal output to `stdout` in real time |
| `-l, --log [path]` | Print script `[autoterm]` progress logs, or write a standalone transcript if a file path is provided |

### Exit Codes

| Code | Meaning |
| :--- | :--- |
| `0` | Success (in `session exec --mode sentinel`, `0` or the remote command exit code is propagated) |
| `1` | Runtime automation error (pattern timeout, EOF, missing target, daemon error) |
| `2` | CLI argument / usage parse error |

---

## Standalone One-Shot Automation (`exec` & `run`)

Use `exec` or `run` when you do not need persistent background windows across multiple CLI calls.

### `autoterm exec`
Run inline expect/send pairs against a freshly spawned process.

```text
autoterm exec [OPTIONS] <command>
```

| Option | Description | Default |
| :--- | :--- | :--- |
| `command` (positional, required) | Executable/command string to spawn | — |
| `-e, --expect <pattern>` | Pattern to match in output (repeatable) | — |
| `-s, --send <text>` | Line of text (`text\n`) to send (repeatable) | — |
| `-t, --timeout <seconds>` | Per-expect timeout in seconds | `30` |

**Example (Windows & Linux):**
```powershell
# Windows
autoterm.exe exec "cmd.exe" --expect ">" --send "echo hello" --expect "hello" --timeout 10

# Linux
./autoterm exec "/bin/sh" --expect "$" --send "uname -a" --expect "Linux"
```

---

### `autoterm run`
Execute a standalone `.yaml` or `.lua` script file.

```text
autoterm run [OPTIONS] <script>
```

| Option | Description |
| :--- | :--- |
| `script` (positional, required) | Path to `.yaml` or `.lua` automation script |
| `--var <key=value>` | Override YAML variable or set entry in Lua `autoterm.vars` table (repeatable) |

**Examples:**
```powershell
autoterm.exe run examples/ssh_login.yaml --var host=192.168.1.12 --verbose
autoterm.exe run examples/multihop_ssh.lua --var user=bodhi --log run.log
```

---

## Persistent Multi-Session & Multi-Window Concepts

For multi-step workflows, SSH hopping, or parallel client/server test topologies driven by humans, scripts, or LLM agents, `autoterm` hosts live terminals inside a background daemon using a two-level hierarchy:

- **Session (`<session>`)**: Named scenario container (e.g., `ssh-lab`), owning an ordered list of windows and an active window pointer.
- **Window (`<window>`)**: Named terminal process inside a session (e.g., `vm1`, `server`, `client`; default `"0"`). Each window keeps its own PTY/ConPTY, `ExpectEngine` buffer, prompt-detection default, and live transcript file.
- **Target syntax (`-t <session>[:<window>]`)**:
  - `-t ssh-lab:vm2` targets window `vm2` explicitly inside session `ssh-lab`.
  - `-t ssh-lab` targets whichever window is currently active (`*`) in `ssh-lab`.

The background daemon starts automatically when creating a session (`new-session` or `session start`) if it is not already running.

---

## tmux-Style Session & Window Commands

### `autoterm new-session`
Create a new persistent scenario session and its initial window (auto-starts the daemon if needed).

```text
autoterm new-session [OPTIONS]
```

| Option | Description | Default |
| :--- | :--- | :--- |
| `-s, --session <name>` | Unique session name (required) | — |
| `-n, --window <name>` | Initial window name | `0` |
| `-c, --command <cmd>` | Shell/command to spawn in initial window | `powershell.exe` (Win) / `/bin/bash` (Linux) |
| `--script <path>` | Initialization script (`.yaml` or `.lua`) to run in initial window | — |
| `--prompt-detection <mode>` | Default `exec` completion mode (`quiescence`, `sentinel`) | `quiescence` |

```powershell
autoterm new-session -s ssh-lab -n vm1
```

---

### `autoterm kill-session`
Terminate all windows in a session, flush all window transcripts, and remove the session.

```text
autoterm kill-session -t <session>
```

---

### `autoterm list-sessions` / `autoterm ls`
Display all active sessions, window counts, active window, active PID, status, uptime, and active window log path.

```text
autoterm ls
```

---

### `autoterm has-session`
Check whether a session is active (exits `0` if active, `1` otherwise — useful in shell conditionals).

```text
autoterm has-session -t <session>
```

---

### `autoterm rename-session`
Rename an existing session without interrupting running child processes.

```text
autoterm rename-session -t <old-name> <new-name>
```

---

### `autoterm new-window`
Spawn an additional terminal window inside an existing session.

```text
autoterm new-window [OPTIONS]
```

| Option | Description | Default |
| :--- | :--- | :--- |
| `-t, --target <session>` | Existing session name (required) | — |
| `-n, --name <window>` | Window name | Auto-assigned sequential index (`"1"`, `"2"`, …) |
| `-d, --detached` | Keep the session's previous active window selected | `false` |
| `-c, --command <cmd>` | Command/shell to spawn | Session default shell |
| `--script <path>` | YAML/Lua script to run on window creation | — |
| `--prompt-detection <mode>` | Default completion mode for this window (`quiescence`, `sentinel`) | `quiescence` |

```powershell
autoterm new-window -t ssh-lab -n vm2 -d
```

---

### `autoterm kill-window` / `autoterm killw`
Terminate a specific window (or the session's active window if omitted). Killing the last remaining window automatically removes the session.

```text
autoterm kill-window -t <session>[:<window>]
```

---

### `autoterm list-windows` / `autoterm lsw`
List every window in a session with its PID, running state, prompt mode, uptime, and transcript log file (`*` marks the active window).

```text
autoterm lsw -t <session>
```

---

### `autoterm select-window` / `autoterm selectw`
Switch a session's active window.

```text
autoterm select-window -t <session>:<window>
```

---

### `autoterm rename-window` / `autoterm renamew`
Rename an active window cleanly without restarting its process.

```text
autoterm rename-window -t <session>[:<window>] <new-name>
```

---

### `autoterm send-keys`
Send raw keystrokes or control tokens directly to a window without locking `opMutex` (allowing interrupts such as `^C` even while `session exec` or `session expect` is running).

```text
autoterm send-keys -t <session>[:<window>] <keys>...
```

Each positional token is concatenated and translated:

| Token | Sent Bytes | Meaning |
| :--- | :--- | :--- |
| `^C`, `^c`, `C-c`, `C-C` | `0x03` | Ctrl+C (`ETX`) |
| `^D`, `^d`, `C-d`, `C-D` | `0x04` | Ctrl+D (`EOT`) |
| `^Z`, `^z`, `C-z`, `C-Z` | `0x1A` | Ctrl+Z (`SUB`) |
| `^]`, `^\]`, `C-]` | `0x1D` | Ctrl+] (`GS`) |
| `^\`, `C-\` | `0x1C` | Ctrl+\ (`FS`) |
| `Enter`, `ENTER`, `Return` | `\r` | Carriage Return |
| `Tab`, `TAB` | `\t` | Horizontal Tab |
| `Space`, `SPACE` | `' '` | Space |
| `Escape`, `ESCAPE`, `Esc` | `0x1B` | Escape |
| Any other string | Literal bytes | Raw text |

```powershell
autoterm send-keys -t ssh-lab:vm1 "uname -a" Enter
autoterm send-keys -t ssh-lab:vm1 C-c
```

---

## `session` Subcommands

### `autoterm session start`
Backward-compatible equivalent of `new-session`:

```text
autoterm session start -n <session> [-w <window>] [-c <command>] [-s <script>] [--prompt-detection <quiescence|sentinel>]
```

---

### `autoterm session exec`
Send a command to a live session/window, wait for completion, and print clean output to `stdout`.

```text
autoterm session exec [OPTIONS] <command>
```

| Option | Description | Default |
| :--- | :--- | :--- |
| `command` (positional, required) | Command line to execute | — |
| `-t, --target <session[:window]>` | Target session/window | Required (or `-n`) |
| `-n, --name <session>` | Session name | — |
| `-w, --window <window>` | Window override | Active window |
| `-m, --mode <mode>` | Completion mode (`default`, `quiescence`, `sentinel`) | `default` (uses window's configured mode) |
| `--quiet-ms <ms>` | Settling silence threshold for quiescence mode | `200` |
| `--sentinel <proto>` | Sentinel protocol in sentinel mode (`osc133`, `token`, `none`) | `osc133` |
| `--shell <dialect>` | Shell syntax hint (`auto`, `bash`, `posix`, `powershell`, `pwsh`, `cmd`) | `auto` |
| `--timeout <seconds>` | Maximum wait before timeout error | `30` |

```powershell
autoterm session exec -t ssh-lab:vm3 "hostname; id -un"
autoterm session exec -t ssh-lab:vm3 --quiet-ms 500 "sudo apt update"
autoterm session exec -t ssh-lab:vm3 --mode sentinel --shell bash "test -f /etc/hosts"
```

---

### `autoterm session run`
Execute a YAML or Lua script against a persistent daemon window (leaving all windows alive afterward).

```text
autoterm session run [OPTIONS] <script>
```

| Option | Description | Default |
| :--- | :--- | :--- |
| `script` (positional, required) | `.yaml` or `.lua` script path | — |
| `-t, --target <session[:window]>` | Target session/window | Required (or `-n`) |
| `-n, --name <session>` | Session name | — |
| `-w, --window <window>` | Window override | Active window |
| `--timeout <seconds>` | Global step timeout in seconds | `30` |

```powershell
autoterm session run -t ssh-lab examples/session_multiwindow_ssh.lua --timeout 60
```

---

### `autoterm session send`
Backward-compatible raw keystroke injection:

```text
autoterm session send -t <session[:window]> <keys>
```
*(Also accepts `-n <session>` and `-w <window>`.)*

---

### `autoterm session expect`
Wait synchronously for a pattern in a window's buffered output without sending any input.

```text
autoterm session expect [OPTIONS] <pattern>
```

| Option | Description | Default |
| :--- | :--- | :--- |
| `pattern` (positional, required) | Pattern to wait for | — |
| `-t, --target <session[:window]>` | Target session/window | Required (or `-n`) |
| `-n, --name <session>` | Session name | — |
| `-w, --window <window>` | Window override | Active window |
| `--regex` | Match using ECMAScript regex | `false` (literal substring) |
| `--timeout <seconds>` | Timeout in seconds | `30` |

---

### `autoterm session list` / `autoterm session stop`
Backward-compatible aliases for `list-sessions` and `kill-session`.

---

## `daemon` Subcommands

```text
autoterm daemon [--endpoint <path>] [--logs-dir <dir>] <start|stop|status|run>
```

| Option / Action | Description | Default |
| :--- | :--- | :--- |
| `--endpoint <path>` | Custom Named Pipe (Windows) or Unix socket (Linux) | `\\.\pipe\autoterm_<USER>` (Win) / `/tmp/autoterm_<USER>.sock` (Linux) |
| `--logs-dir <dir>` | Directory for `<session>_<window>_ddmmyyyy_hhmmss.log` files | `logs` |
| `start` | Launch detached background daemon and wait for IPC readiness | — |
| `stop` | Gracefully shut down daemon, flush logs, and terminate sessions | — |
| `status` | Report whether daemon is running and active session count | — |
| `run` | Run daemon loop in the foreground (internal / debugging) | — |

---

## Prompt Detection Modes (`quiescence` vs `sentinel`)

| Aspect | `quiescence` (Default) | `sentinel` |
| :--- | :--- | :--- |
| **Mechanism** | Sends raw command untouched; considers prompt ready once output pauses for `--quiet-ms` (`200ms` default) | Appends shell-specific exit marker (`OSC 133`/`633` or `__AUTOTERM_END_<id>_$?__` token) |
| **Works in** | Any shell, nested SSH, Python/MySQL/Cisco REPLs, `sudo`, interactive prompts | Local/remote `bash`, `posix` `/bin/sh`, `powershell`/`pwsh`, `cmd` |
| **Exit code fidelity** | Returns `0` when settled | Extracts exact remote exit code `$?` / `%ERRORLEVEL%` |
| **Overhead** | `+quietMs` settling latency | Zero settling wait; finishes immediately when sentinel arrives |

---

## Live `libvterm` Transcript Logging

Every hosted window automatically writes a clean UTF-8 log at:

```text
<logs-dir>/<session>_<window>_<ddmmyyyy>_<hhmmss>.log
```

Powered by static `neovim/libvterm`, the logger:
- Resolves Windows ConPTY cursor jumps (`CSI <r>;<c>H`, `CSI f`), cursor-forward spaces (`CSI <n>C`), `CSI K` line erasures, and `\r` progress overwrites onto a real terminal grid so MOTD URLs, prompts, and command outputs never merge onto one line.
- Flushes completed rows line-by-line immediately as cursor advances or lines scroll off the top (no 24-row batching and no duplicate scrolled lines).
- Mirrors active prompt typing and backspaces (`[prompt]#commands` → `[prompt]#comma`) in place without premature `\n`, using shared read/write OS file handles (`FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE` on Windows) so humans and LLMs can inspect logs concurrently while running.
- Suppresses alternate-screen UI redraws (`?1049h`/`?1049l`) and strips echoed sentinel markers.

---

## YAML Automation DSL Reference

Top-level structure:

```yaml
name: Workflow Name
timeout: 30s          # Accepts ms, s, m (default: 30s)
vars:
  host: 192.168.1.12
  user: bodhi
steps:
  - ...
```

### Variable Substitution
- `${var_name}`: Substitutes script `vars:` or `--var` override.
- `${env.ENV_NAME}`: Reads host environment variable `ENV_NAME`.

### Supported Step Keys

| Step | Syntax & Options | Description |
| :--- | :--- | :--- |
| `spawn` | `spawn: "ssh ${user}@${host}"` or map `{ command, args, working_dir }` | Launch process (standalone scripts only; ignored/unneeded in `session run`) |
| `expect` | `expect: "pat"` or list `["p1", "p2"]`, `regex: bool`, `timeout: "10s"`, `capture: { var: name, group: 1 }`, `on_error: [...]` | Wait for literal or ECMAScript regex match; sets `${match}` (`0`-based index on multi-pattern) |
| `send` | `send: "raw text"` | Send text without newline |
| `sendline` | `sendline: "whoami"` | Send text + `\n` |
| `sendcontrol` | `sendcontrol: "c"` | Send Ctrl character (`c` → `0x03`, etc.) |
| `sleep` | `sleep: 250ms` | Sleep (`ms`, `s`, `m`) |
| `log` | `log: "message"` | Log message to console/transcript |
| `if` | `if: "match == 0"` (or `!=`, `contains`, bare truthy), `then: [...]`, `else: [...]` | Conditional branching |
| `repeat` | `repeat: 3` or `{ count: 3, until: "pat" }`, `until: "pat"`, `steps: [...]` | Loop steps a fixed count or until output pattern matches |
| `interact` | `interact: true` or `{ escape: "ctrl+]", notice: "...", detach: "..." }` | Yield raw interactive host console passthrough until detach key or child exit (`ctrl+]`, `ctrl+e`, `ctrl+c`, `ctrl+d`, `ctrl+z`, `ctrl+\`, `ctrl+~`) |
| `resize` | `resize: { cols: 120, rows: 40 }` | Dynamically resize active ConPTY/PTY |
| `exit` | `exit: 0` | Stop script immediately with given exit code |

---

## Lua 5.4 Scripting & Cross-Window API

Available globally via `autoterm` (and alias `winexpect`, or `require("autoterm")`):

### Globals (when script executes)
- `autoterm.version`: `"0.1.0"`
- `autoterm.vars`: Table populated from `--var key=value`
- `session` / `autoterm.session`: Pre-bound handle when invoked inside `autoterm session run` (tracks active window across `select_window`)

### Module Functions

| Function | Description |
| :--- | :--- |
| `autoterm.spawn(cmd_or_table)` | Standalone scripts: spawns a new process (`string` or `{ command, args, working_dir, env, cols, rows }`) returning handle; destroyed on GC |
| `autoterm.sleep(ms)` | Sleep `ms` milliseconds |
| `autoterm.log(msg)` | Emit diagnostic log line via runner callback |
| `autoterm.new_window([name_or_opts])` | Hosted sessions: creates window (`"name"` or `{ name, command, script, prompt_detection, detached }`) and returns non-owning handle |
| `autoterm.window([name])` | Hosted sessions: returns handle to named window (or current active window if omitted) |
| `autoterm.select_window(name)` | Hosted sessions: switches active window and updates `session` / `autoterm.session`; returns handle |
| `autoterm.kill_window([name])` | Hosted sessions: terminates named (or active) window |
| `autoterm.rename_window([target], new_name)` | Hosted sessions: renames target (or active) window |
| `autoterm.list_windows()` | Hosted sessions: returns array of tables `{ name, pid, status, running, active, uptime_sec, prompt_detection, log_file }` |

### Session / Window Handle Methods

| Method | Signature & Return Value |
| :--- | :--- |
| `win:expect` | `win:expect(pattern_or_table [, timeout_ms [, regex]])` → raises Lua error on timeout/EOF; returns `matched_text, 1_based_idx, captures_table` |
| `win:try_expect` | Same arguments as `expect`; returns `nil, "timeout"|"eof"|"error"` on failure instead of throwing |
| `win:wait_quiescence` | `win:wait_quiescence([quiet_ms=200 [, timeout_ms=30000]])` → waits for output silence, clears engine buffer, returns captured output or throws |
| `win:try_wait_quiescence` | Same arguments as `wait_quiescence`; returns `nil, "timeout"|"error"` on failure |
| `win:send` | `win:send(text)` → sends raw text without newline |
| `win:sendline` / `win:send_line` | `win:sendline(text)` → sends `text\n` |
| `win:sendcontrol` / `win:send_control` | `win:sendcontrol(char_or_byte)` → sends control character (e.g. `"c"` → `0x03`) |
| `win:readall` / `win:read_all` | Drains currently available output bytes |
| `win:sleep` | `win:sleep(ms)` → sleeps `ms` milliseconds |
| `win:interact` | `win:interact([opts_table_or_escape_char])` → interactive console passthrough until detach or child exit |
| `win:resize` | `win:resize(cols, rows)` → resizes underlying PTY/ConPTY (and `TranscriptLogger`) |
| `win:is_running` | Returns boolean |
| `win:exit_code` | Returns integer exit code or `nil` |
| `win:window_name` | Returns window name string (empty for standalone `spawn`) |
| `win:close` | Explicitly closes standalone handle (non-owning daemon window handles detach cleanly on GC without killing the hosted window) |
