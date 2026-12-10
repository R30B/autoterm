# AutoTerm Architecture

Comprehensive technical overview of the **AutoTerm (`libautoterm` + `autoterm`)** system: cross-platform pseudo-terminal hosting, daemon IPC, multi-window concurrency, dual prompt detection, and real-time headless `libvterm` transcript logging.

---

## 1. High-Level System Architecture

```mermaid
flowchart TB
    subgraph Clients["CLI & Automation Frontends"]
        CLI["autoterm CLI (cli/main.cpp)<br/>new-session, new-window, send-keys,<br/>session exec/run/expect, exec, run"]
    end

    subgraph IPC["Local Bidirectional RPC Layer (IpcClient / IpcServer)"]
        Pipe["Windows: Named Pipes<br/>\\\\.\\pipe\\autoterm_&lt;user&gt;<br/>Linux: Unix Domain Socket<br/>/tmp/autoterm_&lt;user&gt;.sock"]
    end

    subgraph Daemon["Background Daemon (DaemonServer + SessionManager)"]
        DM["DaemonServer::handleRequest"]
        SM["SessionManager (sessionRegistryMutex_)"]
        HS["HostedSession (&lt;session&gt;)<br/>activeWindow, windowOrder"]
        SW["SessionWindow (&lt;window&gt;)<br/>opMutex, outputMutex, recentOutput"]
    end

    subgraph WindowCore["Per-Window Execution & VT Pipeline"]
        ENG["ExpectEngine<br/>pattern match, quiescence, raw interact"]
        LUA["LuaScriptRunner / ScriptRunner<br/>Lua 5.4 VM & YAML AST"]
        SESS["TerminalSession<br/>ConPTY (Win32) / POSIX PTY (Linux)"]
        VT["TranscriptLogger<br/>Pimpl: neovim/libvterm (VTerm + VTermScreen)"]
        LOG[("logs/&lt;sess&gt;_&lt;win&gt;_ddmmyyyy_hhmmss.log<br/>Live shared R/W + truncate")]
    end

    CLI -- "YAML-serialized IpcRequest / IpcResponse" --> Pipe --> DM
    DM --> SM --> HS --> SW
    SW --> ENG & LUA & SESS & VT
    LUA -- "SessionWindowHost" --> SM
    LUA --> ENG
    ENG -- "send / poll buffer" --> SESS
    SESS -- "outputCallback(chunk)" --> VT
    SESS -- "resizeCallback(cols, rows)" --> VT
    VT -- "WriteFile + SetEndOfFile / write + ftruncate" --> LOG
```

---

## 2. Core Components & Data Flows

### 2.1 Cross-Platform Terminal Hosting (`TerminalSession`)

Implemented cleanly behind one interface ([include/autoterm/session.h](../include/autoterm/session.h)):

| Concern | Windows (`src/platform/windows/session.cpp`) | Linux (`src/platform/linux/session.cpp`) |
| :--- | :--- | :--- |
| **Pseudo-Terminal Creation** | `CreatePseudoConsole` (`ConPTY`, Windows 10 1809+) + dual anonymous pipes + `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE` | `openpty` + `fork` + `setsid` + `TIOCSCTTY`, closing inherited pipe/socket FDs above stderr in child + `FD_CLOEXEC` |
| **Dimension Detection** | `GetConsoleScreenBufferInfo` when attached to TTY; fallback `80×24` | `ioctl(STDOUT_FILENO, TIOCGWINSZ)` when attached to TTY; fallback `80×24` |
| **Live Resizing** | `ResizePseudoConsole(hPC_, COORD)` | `ioctl(masterFd_, TIOCSWINSZ, &ws)` (triggers kernel `SIGWINCH`) |
| **Output Fan-Out** | Background reader thread appends under `bufferMutex_`, notifies `bufferCv_`, and invokes `outputCallback_(chunk)` | Same background reader architecture |
| **Resize Propagation** | Updates `cols_`/`rows_` and invokes optional `resizeCallback_(cols, rows)` outside `bufferMutex_` | Same `resizeCallback_` propagation |

Default shell selection in `SessionManager::spawnWindowInstance`:
- **Windows**: `powershell.exe` with `-NoLogo -NoProfile -ExecutionPolicy Bypass -NoExit` (plus PSReadLine removal + `__at_end` OSC 133 helper when shell/default args allow).
- **Linux**: `/bin/bash`.

---

### 2.2 Expect Engine, ANSI Normalization & Raw Interactive Mode (`ExpectEngine`)

Files: [include/autoterm/expect.h](../include/autoterm/expect.h), [src/expect.cpp](../src/expect.cpp), [src/ansi.cpp](../src/ansi.cpp)

- **Streaming Carryover Buffer (`buffer_`)**: Pulls chunks via `TerminalSession::waitForData()` / `readAvailable()`. Text **after** a matched token (`afterMatch`) stays preserved in `buffer_` so chained `expect` steps never lose interleaved bytes.
- **Cursor-Aware `stripAnsi()`**:
  1. Strips OSC sequences (`ESC ] ... (BEL | ST)`).
  2. `normalizeCursorCsi()` translates ConPTY `CSI <n>C` cursor-forward jumps into `min(n, 256)` ASCII spaces and `CSI <r>;<c>H` / `CSI f` cursor jumps into `\n` instead of deleting them into concatenated tokens.
  3. Strips remaining CSI, 2-byte ESC, and stray `0x1B` bytes.
- **Quiescence Settling (`waitForQuiescence`)**: Accumulates output until at least `quietMs` (default `200ms`) elapses with no new bytes, within overall `timeoutMs`.
- **Interactive Passthrough (`interact`)**:
  - Acquires RAII console state guard (`ConsoleStateGuard`: clears `ENABLE_LINE_INPUT`, `ENABLE_ECHO_INPUT`, `ENABLE_PROCESSED_INPUT`, `ENABLE_VIRTUAL_TERMINAL_INPUT` on Windows; `termios` raw mode on Linux).
  - Watches host console resize events (`WINDOW_BUFFER_SIZE_EVENT` / `SIGWINCH`) and propagates `session_->resize()`.
  - Intercepts detach sequences cleanly via raw control byte (`0x1D` `Ctrl+]`, `0x1C` `Ctrl+\`, `0x05` `Ctrl+E`) or CSI-u escape encoding without closing the child session.

---

### 2.3 Background Daemon, IPC & Locking Model

Files: [include/autoterm/daemon.h](../include/autoterm/daemon.h), [src/daemon.cpp](../src/daemon.cpp), [include/autoterm/ipc.h](../include/autoterm/ipc.h), [src/ipc.cpp](../src/ipc.cpp)

- **Transport Framing**: Length-prefixed binary messages (`uint32_t` payload length + YAML-serialized `IpcRequest` / `IpcResponse`) over OS-local endpoints:
  - Windows: `\\.\pipe\autoterm_<USER>` (`CreateNamedPipeA` / `CreateFileA`).
  - Linux: `/tmp/autoterm_<USER>.sock` (`AF_UNIX` `SOCK_STREAM` with self-pipe wakeup + `pollReadable` timeouts).
- **Daemon Process Spawn**:
  - Windows: `CreateProcessA` with `CREATE_NO_WINDOW | DETACHED_PROCESS`.
  - Linux: `fork()` + `setsid()`, closing/redirecting stdio to `/dev/null` so daemon survives terminal disconnect cleanly without orphaned FDs.
- **Fine-Grained Concurrency Hierarchy**:
  - `SessionManager::mutex_` protects only session/window dictionary topology (short map lookup, never held across blocking I/O).
  - Each `SessionWindow` owns an independent **`opMutex`**: blocking calls (`execCommand`, `expectPattern`, `runScript`) serialize *only* on that target window, so operations on sibling windows execute in parallel without head-of-line blocking.
  - **`sendKeys` intentionally bypasses `opMutex`**, allowing a client to inject `^C` or interactive answers while another client/thread is blocked waiting on `expectPattern` or `execCommand`.

---

### 2.4 Dual Command Completion Modes (`execCommand`)

Implemented in [src/session_manager.cpp](../src/session_manager.cpp):

```mermaid
flowchart LR
    CMD["session exec &lt;cmd&gt;"] --> CHECK{"mode == sentinel?"}
    CHECK -- "No (default: quiescence)" --> RAW["Send raw command (no injection)"]
    RAW --> QUIET["ExpectEngine::waitForQuiescence(quietMs)"]
    QUIET --> CLEAN["stripAnsi + stripEchoedLine + trim trailing prompt"]

    CHECK -- "Yes" --> DIALECT["ShellDialect auto-detect (PowerShell / Posix / Cmd)"]
    DIALECT --> WRAP["Inject OSC 133/633 or __AUTOTERM_END_ token"]
    WRAP --> WAIT["expect OSC regex / token until boundary"]
    WAIT --> CODE["Extract exitCode + cleanOutput"]
```

---

### 2.5 Headless `libvterm` Live Transcript Engine

Files: [include/autoterm/transcript.h](../include/autoterm/transcript.h), [src/transcript.cpp](../src/transcript.cpp), [CMakeLists.txt](../CMakeLists.txt)

Windows ConPTY frequently emits cursor-positioning frames (`CSI <row>;<col>H`), forward spacing (`CSI <n>C`), and screen clears (`CSI 2J`) rather than raw newline streams. Stripping escapes via regex caused distinct screen lines (e.g., MOTD URLs and `Last login:`) to collapse together.

`TranscriptLogger` embeds **`neovim/libvterm`** (C99 static library `vterm_lib` built without Perl) behind a private Pimpl:

```text
File layout at any live instant:
[ 0 ............... activeLineOffset ) [ activeLineOffset ... physicalFileSize ]
  Permanent '\n'-terminated history     Live mutable active prompt / command
                                        (rewritten + truncated on every edit/backspace)
```

1. **VT State Configuration**:
   - Initializes `VTerm` (`cols × rows` synced to `TerminalSession::getCols()/getRows()`, plus runtime `resizeCallback_` updates), enables UTF-8, alternate screen (`?1049h`/`?1049l`), reflow disabled (`false`), and sends ANSI `LNM` (`\x1b[20h`) so bare `\n` also returns cursor to column `0`.
2. **Real-Time Row Commit (`committedRow` + `highWaterRow` + `dirtyRows`)**:
   - `onMoveCursor(pos, oldpos)`: While not in altscreen and `pos.row` is not a soft-wrap `continuation`, immediately commits rows `[committedRow .. pos.row)` **before** subsequent clears in the same chunk can erase them; sets `committedRow = pos.row` when moving backward, using `dirtyRows` vs `highWaterRow` so hover-without-edit cursor motion never duplicates committed lines.
   - `onSbPushLine` & `onMoveRect`: When bottom-row `\n` scrolls rows upward (cursor row stays at `rows - 1` so `movecursor` does not fire), `onSbPushLine` emits row `0` only if `committedRow == 0` (otherwise decrements `committedRow` and `highWaterRow` to avoid duplicates), while `onMoveRect` shifts `dirtyRows` cleanly and immediately flushes the newly scrolled row (`committedRow` up to `cursor.row`) right away.
3. **In-Place Active Prompt & Soft-Wrap Mirroring (`syncTrailingPreview()`)**:
   - Runs at the end of every `TranscriptLogger::log(chunk)` (once per chunk, after burst commits).
   - Reads the logical active line from `committedRow` through `cursor.row` (joining `VTermLineInfo::continuation == 1` soft-wrapped rows), strips echoed sentinel patterns (`sanitizeTranscriptLine`), writes the active prompt/input at `activeLineOffset` without `\n`, and truncates EOF (`SetEndOfFile` on Windows, `ftruncate` on Linux) whenever `physicalFileSize != activeLineOffset + preview.size()`.
   - Opens files with Windows `FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE` (and POSIX `O_RDWR | O_CREAT`) so editors, shells, and LLMs can inspect live transcripts safely during active sessions.

---

### 2.6 Multi-Window Scenario Execution Sequence

```mermaid
sequenceDiagram
    participant C as CLI (session run)
    participant D as DaemonServer / SessionManager
    participant W1 as Window 'vm1' (TerminalSession + VT)
    participant W2 as Window 'vm2' (TerminalSession + VT)
    participant F1 as logs/ssh-lab_vm1_*.log

    C->>D: IpcRequest { action: "run", sessionName: "ssh-lab", scriptPath }
    D->>W1: Resolve 'vm1' lock (opMutex)
    D->>D: Bind LuaScriptRunner -> SessionWindowHost ('ssh-lab')
    W1-->>F1: Wait quiescence -> live prompt written at activeLineOffset
    D->>W2: autoterm.new_window({ name="vm2", detached=true })
    D->>W1: vm1:sendline("ssh bodhi@192.168.1.12") + password
    W1-->>W1: ConPTY emits CSI 2J + CSI 11;1H + CSI 14;1H
    W1->>F1: VTerm commits password prompt, MOTD, Last login on separate lines
    D->>W2: vm2:sendline("ssh ...") (independent window & VTerm log)
    C<<--D: IpcResponse { success: true } (windows stay alive in daemon)
```

---

## 3. Repository Component Map

| Layer | Headers (`include/autoterm/`) | Sources (`src/`, `cli/`) |
| :--- | :--- | :--- |
| **Core Types & Errors** | [types.h](../include/autoterm/types.h) | — |
| **Platform PTY/ConPTY** | [session.h](../include/autoterm/session.h) | [src/platform/windows/session.cpp](../src/platform/windows/session.cpp), [src/platform/linux/session.cpp](../src/platform/linux/session.cpp) |
| **Expect & ANSI Helpers** | [expect.h](../include/autoterm/expect.h), [ansi.h](../include/autoterm/ansi.h) | [src/expect.cpp](../src/expect.cpp), [src/ansi.cpp](../src/ansi.cpp) |
| **YAML & Lua Engines** | [script.h](../include/autoterm/script.h), [lua_engine.h](../include/autoterm/lua_engine.h) | [src/script.cpp](../src/script.cpp), [src/lua_engine.cpp](../src/lua_engine.cpp) |
| **Session & Window Manager** | [session_manager.h](../include/autoterm/session_manager.h) | [src/session_manager.cpp](../src/session_manager.cpp) |
| **Headless VT Logger** | [transcript.h](../include/autoterm/transcript.h) | [src/transcript.cpp](../src/transcript.cpp) |
| **IPC & Daemon Host** | [ipc.h](../include/autoterm/ipc.h), [daemon.h](../include/autoterm/daemon.h) | [src/ipc.cpp](../src/ipc.cpp), [src/daemon.cpp](../src/daemon.cpp) |
| **CLI Binary** | — | [cli/main.cpp](../cli/main.cpp) |
