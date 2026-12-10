# AutoTerm (`autoterm`)

Cross-platform native `expect`-style console automation, persistent **tmux-style `Session → Window`** background orchestration, embedded **Lua 5.4 / YAML** scripting, and **headless `libvterm`** live transcript logging for **Windows (ConPTY)** and **Linux (POSIX PTY)**.

---

## Purpose

Automating interactive command-line software—such as **multi-hop SSH bastions**, `sudo`/password prompts, interactive installers, custom device CLIs, and database/language REPLs—has long been straightforward on Linux with `expect` and `tmux`, but fragile on Windows. Meanwhile, AI agents and test runners operating across Windows and Linux need a reliable way to run parallel multi-terminal scenarios asynchronously and observe live output cleanly without fighting raw terminal escape sequences.

**AutoTerm** was built to solve this for both **human operators and AI/LLM agents** in a single native C++17 tool and embeddable library (`libautoterm`):

- **Bring true `expect` + session multiplexing natively to Windows & Linux**: Run identical interactive automation workflows over native **Windows ConPTY** and **Linux POSIX PTY** with zero external drivers or scripting runtimes required.
- **Automate any shell—even non-POSIX and interactive prompts**: Default **quiescence detection** (idle-settling) works naturally on SSH logins, `sudo` prompts, routers, and custom shells where injecting exit-code sentinels fails, while **sentinel mode** extracts exact exit codes when automation shells support it.
- **Orchestrate multi-terminal scenarios (`Session → Window`)**: Keep named scenarios alive in a background daemon with multiple independent windows (`<session>:<window>`), enabling parallel client/server tests or nested multi-hop SSH labs coordinated via CLI, YAML, or Lua 5.4.
- **Provide clean real-time transcripts instead of polling scrollback**: Powered by an embedded **`libvterm`** headless terminal state machine, every window continuously writes clean, readable UTF-8 `.log` files—resolving ConPTY cursor jumps, mirroring waiting prompts (`password:`, `~$ `) and live edits in place—so developers and LLMs can inspect exact terminal output directly from disk.
- **Hand off cleanly between automation and humans (`interact`)**: Yield raw keyboard/resize control of a live session to a human operator and detach seamlessly back to automation (`Ctrl+]`, `Ctrl+\`, `Ctrl+E`).

---

## Documentation

- **[CLI Usage & Complete Subcommand / Scripting Reference](docs/cli-reference.md)** — Full command reference (`exec`, `run`, `new-session`, `new-window`, `session`, `daemon`, `send-keys`, `quiescence` vs `sentinel`, YAML DSL, and Lua 5.4 cross-window API).
- **[System Architecture](docs/architecture.md)** — Component diagrams, ConPTY/PTY abstraction, `IpcChannel` framing, concurrency model, dual prompt-detection pipeline, and `libvterm` live-transcript engine design.

---

## Key Features

- **Cross-Platform Native Pseudo-Terminals**: Native **ConPTY** (`CreatePseudoConsole`, Windows 10 1809+) on Windows and **POSIX PTY** (`openpty`/`fork`) on Linux with zero external runtime drivers.
- **Persistent Multi-Window Daemon**: Two-level `<session>[:<window>]` hierarchy hosted in a background daemon over local IPC (`\\.\pipe\autoterm_<USER>` on Windows, `/tmp/autoterm_<USER>.sock` on Linux) with tmux-style CLI commands (`new-session`, `new-window`, `ls`, `lsw`, `select-window`, `rename-session`, `rename-window`, `kill-window`, `kill-session`, `send-keys`).
- **Dual Prompt-Detection Modes**:
  - **Quiescence Mode (default)**: Settling-silence detection (`--quiet-ms`, default `200ms`) works on nested SSH, interactive installers, `sudo`, and non-standard REPLs without injecting syntax.
  - **Sentinel Mode (`--mode sentinel`)**: Injects OSC 133/633 or token sentinels across PowerShell, CMD, Bash, and POSIX `/bin/sh` to extract exact exit codes cleanly.
- **Headless `libvterm` Live Transcripts**: Compiles `neovim/libvterm` statically (C99) to turn raw ConPTY cursor positioning (`CSI H`, `CSI C`, `CSI K`, `\r`) into clean line-broken UTF-8 `.log` files in real time, including in-place active prompt typing & backspace mirroring.
- **Embedded Lua 5.4 & YAML DSL**: Script single processes or coordinate multiple daemon windows concurrently (`autoterm.new_window`, `win:wait_quiescence`, `win:expect`, `win:interact`, `win:resize`).
- **Dynamic Window Resize & Human Handoff**: Propagates terminal resize (`SIGWINCH` / Win32 buffer events) automatically and supports raw interactive console passthrough (`interact`) with configurable multi-key detach (`Ctrl+]`, `Ctrl+\`, `Ctrl+E`).

---

## System Requirements & Build Dependencies

- **Windows**: Windows 10 (1809+) / Windows 11, Visual Studio 2019+ (MSVC C++17) or `clang-cl`, CMake 3.20+.
- **Linux**: GCC/Clang with C++17 & C99 support, `libutil` (`openpty`), `pthread`, CMake 3.20+.
- **Fetched Automatically by CMake (`FetchContent`)**: `yaml-cpp` (`0.8.0`), `CLI11` (`v2.4.2`), `googletest` (`v1.15.2`), `lua` (`v5.4.7`), and `neovim/libvterm` (static C99, no Perl needed).

---

## Building from Source

### Windows (MSVC + Ninja)

```powershell
# Load Visual Studio Developer PowerShell / vcvars64
& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64

cmake -B build -G "Ninja"
cmake --build build
ctest --test-dir build --output-on-failure
```

### Linux

```bash
cmake -B build-linux -S .
cmake --build build-linux -j
ctest --test-dir build-linux --output-on-failure
```

Artifacts produced under `build/` (or `build-linux/`):
- CLI binary: `bin/autoterm.exe` / `bin/autoterm`
- Test runner: `bin/autoterm_tests.exe` / `bin/autoterm_tests`
- Core library: `lib/autoterm_lib.lib` / `lib/libautoterm_lib.a` (aliases: `libautoterm`, `winexpect_lib`, `libwinexpect`)

---

## Quick-Start Examples

### 1. Multi-Window & Multi-Hop SSH Session (`new-session` + Lua)

```powershell
# Start a persistent session with initial window 'vm1'
autoterm new-session -s ssh-lab -n vm1

# Run a Lua script that spawns 'vm2' and 'vm3' inside 'ssh-lab' and hops across hosts
autoterm session run -t ssh-lab examples/session_multiwindow_ssh.lua --timeout 60

# Inspect windows and run commands synchronously in any window
autoterm lsw -t ssh-lab
autoterm session exec -t ssh-lab:vm3 "hostname; id -un"

# Inject keystrokes cleanly without blocking sibling windows
autoterm send-keys -t ssh-lab:vm1 "uptime" Enter

# Tear down the whole scenario session atomically
autoterm kill-session -t ssh-lab
```

Every window streams a clean real-time transcript into `logs/<session>_<window>_<ddmmyyyy>_<hhmmss>.log`.

### 2. Standalone Inline Execution (`exec`) & Scripts (`run`)

```powershell
# One-shot expect/send
autoterm exec "cmd.exe" --expect ">" --send "echo hello" --expect "hello"

# Run YAML or Lua workflow with CLI variable overrides and live verbose streaming
autoterm run examples/ssh_login.yaml --var host=10.0.0.10 --verbose
autoterm run examples/multihop_ssh.lua --var host=10.0.0.10 --log session.log
```

### 3. C++ Library Quick-Start (`libautoterm`)

```cpp
#include <autoterm/session.h>
#include <autoterm/expect.h>
#include <iostream>

int main() {
    using namespace autoterm;

    TerminalSession session("cmd.exe");
    if (!session.isValid()) {
        std::cerr << "Failed to spawn process\n";
        return 1;
    }

    ExpectEngine engine(session);
    if (!engine.expect(">", 5000).matched) return 1;

    engine.sendLine("echo Automated via AutoTerm");
    MatchResult res = engine.expect("Automated via AutoTerm", 5000);
    if (res.matched) {
        std::cout << "Matched cleanly!\n";
    }

    engine.sendLine("exit");
    session.waitForExit(2000);
    return 0;
}
```

---

## Examples Directory

- [`examples/session_multiwindow.lua`](examples/session_multiwindow.lua) — Multi-window coordination (`server` & detached `client`) inside a hosted scenario session.
- [`examples/session_multiwindow_ssh.lua`](examples/session_multiwindow_ssh.lua) — 1-hop, 2-hop, and 3-hop + `sudo su -` SSH orchestration across `vm1`, `vm2`, `vm3`.
- [`examples/session_multihop_ssh.lua`](examples/session_multihop_ssh.lua) & [`examples/session_multihop_ssh.yaml`](examples/session_multihop_ssh.yaml) — Persistent single-window multi-hop SSH setup.
- [`examples/multihop_ssh.lua`](examples/multihop_ssh.lua), [`examples/multihop_ssh.yaml`](examples/multihop_ssh.yaml), [`examples/multihop_ssh_interact.yaml`](examples/multihop_ssh_interact.yaml) — Standalone multi-hop Lua/YAML and human-handoff (`interact`) scripts.
- [`examples/ssh_login.yaml`](examples/ssh_login.yaml) & [`examples/ssh_hop.yaml`](examples/ssh_hop.yaml) — Single- and two-hop YAML recipes.
- [`examples/installer_automation.yaml`](examples/installer_automation.yaml) — Automated prompt-response workflow for console installers.
- [`examples/interactive_demo.yaml`](examples/interactive_demo.yaml) — YAML `interact` passthrough demonstration.
- [`examples/wsl_fedora.yaml`](examples/wsl_fedora.yaml) — Driving WSL Fedora with `sudo bash` escalation.
