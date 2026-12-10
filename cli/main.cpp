#include <CLI/CLI.hpp>
#include "autoterm/types.h"
#include "autoterm/session.h"
#include "autoterm/expect.h"
#include "autoterm/script.h"
#include "autoterm/lua_engine.h"
#include "autoterm/ipc.h"
#include "autoterm/daemon.h"
#include <iostream>
#include <fstream>
#include <memory>
#include <chrono>
#include <iomanip>

using namespace autoterm;

static std::string getTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);
    std::stringstream ss;
    struct tm tmBuf;
#ifdef _WIN32
    localtime_s(&tmBuf, &in_time_t);
#else
    localtime_r(&in_time_t, &tmBuf);
#endif
    ss << std::put_time(&tmBuf, "%H:%M:%S");
    return ss.str();
}

static bool isLuaFile(const std::string& path) {
    if (path.length() >= 4) {
        std::string ext = path.substr(path.length() - 4);
        for (char& c : ext) c = static_cast<char>(std::tolower(c));
        return ext == ".lua";
    }
    return false;
}

static std::string translateKeyToken(const std::string& token) {
    if (token == "^C" || token == "^c" || token == "C-c" || token == "C-C") return "\x03";
    if (token == "^D" || token == "^d" || token == "C-d" || token == "C-D") return "\x04";
    if (token == "^Z" || token == "^z" || token == "C-z" || token == "C-Z") return "\x1A";
    if (token == "^]" || token == "^\\]" || token == "C-]") return "\x1D";
    if (token == "^\\" || token == "C-\\") return "\x1C";
    if (token == "Enter" || token == "ENTER" || token == "Return") return "\r";
    if (token == "Tab" || token == "TAB") return "\t";
    if (token == "Space" || token == "SPACE") return " ";
    if (token == "Escape" || token == "ESCAPE" || token == "Esc") return "\x1B";
    return token;
}

static bool resolveCliTarget(const std::string& targetOpt, const std::string& nameOpt, const std::string& winOpt, std::string& outSessionTarget, std::string& outWindowName, std::string& errOut) {
    if (!targetOpt.empty() && !nameOpt.empty()) {
        errOut = "Specify either --target (-t) or --name (-n), not both";
        return false;
    }
    if (targetOpt.empty() && nameOpt.empty()) {
        errOut = "Target session is required (-t <session[:window]> or -n <session>)";
        return false;
    }
    outSessionTarget = !targetOpt.empty() ? targetOpt : nameOpt;
    outWindowName = winOpt;
    return true;
}

static bool sendDaemonRequest(const std::string& endpoint, const IpcRequest& req, IpcResponse& resp, uint32_t timeoutMs, bool autoStart = true) {
    if (autoStart) {
        if (!DaemonServer::ensureDaemonRunning(endpoint, 5000)) {
            std::cerr << "Error: Could not connect to or auto-start background daemon." << std::endl;
            return false;
        }
    } else if (!DaemonServer::isDaemonRunning(endpoint)) {
        return false;
    }

    IpcClient client;
    if (!client.connect(endpoint, 3000)) {
        if (autoStart) {
            std::cerr << "Error: Failed to connect to background daemon IPC." << std::endl;
        }
        return false;
    }
    if (!client.sendRequest(req, resp, timeoutMs)) {
        if (autoStart) {
            std::cerr << "Error: IPC request timed out" << std::endl;
        }
        return false;
    }
    return true;
}

static void printSessionsTable(const std::vector<SessionInfo>& sessions) {
    if (sessions.empty()) {
        std::cout << "No active sessions." << std::endl;
        return;
    }

    std::cout << std::left
              << std::setw(20) << "SESSION"
              << std::setw(10) << "WINDOWS"
              << std::setw(12) << "ACTIVE"
              << std::setw(10) << "PID"
              << std::setw(10) << "STATUS"
              << std::setw(12) << "UPTIME(s)"
              << "LOG FILE" << std::endl;
    std::cout << std::string(90, '-') << std::endl;

    for (const auto& s : sessions) {
        std::string winCount = std::to_string(s.windows.empty() ? 1 : s.windows.size());
        std::string activeWin = s.activeWindow.empty() ? "0" : s.activeWindow;
        std::cout << std::left
                  << std::setw(20) << s.name
                  << std::setw(10) << winCount
                  << std::setw(12) << activeWin
                  << std::setw(10) << s.pid
                  << std::setw(10) << s.status
                  << std::setw(12) << s.uptimeSec
                  << s.logFile << std::endl;
    }
}

static void printWindowsTable(const std::vector<WindowInfo>& windows) {
    if (windows.empty()) {
        std::cout << "No windows in session." << std::endl;
        return;
    }

    std::cout << std::left
              << std::setw(20) << "WINDOW"
              << std::setw(10) << "PID"
              << std::setw(10) << "STATUS"
              << std::setw(14) << "MODE"
              << std::setw(12) << "UPTIME(s)"
              << "LOG FILE" << std::endl;
    std::cout << std::string(84, '-') << std::endl;

    for (const auto& w : windows) {
        std::string label = w.name + (w.active ? "*" : "");
        std::cout << std::left
                  << std::setw(20) << label
                  << std::setw(10) << w.pid
                  << std::setw(10) << w.status
                  << std::setw(14) << w.promptDetection
                  << std::setw(12) << w.uptimeSec
                  << w.logFile << std::endl;
    }
}

int main(int argc, char** argv) {
    CLI::App app{"autoterm - Windows Terminal Automation & Headless Execution"};
    app.set_version_flag("--version", std::string(AUTOTERM_VERSION));
    app.fallthrough();

    // Global flags on root
    bool debug = false;
    bool verbose = false;
    std::string logFile;
    app.add_flag("-d,--debug", debug, "Enable debug logging to stderr");
    app.add_flag("-v,--verbose", verbose, "Echo process output to stdout in real time");
    auto* logOpt = app.add_option("-l,--log", logFile, "Print script log steps, or write transcript to file if path specified")->expected(0, 1);

    // Subcommand: run
    auto* runCmd = app.add_subcommand("run", "Execute an automation script (.lua or .yaml)");
    std::string scriptPath;
    std::vector<std::string> varList;
    runCmd->add_option("script", scriptPath, "Path to script file (.lua or .yaml)")->required();
    runCmd->add_option("--var", varList, "Set variable override (format: key=value)");

    // Subcommand: exec
    auto* execCmd = app.add_subcommand("exec", "Run inline expect/send commands");
    std::string commandToSpawn;
    uint32_t timeoutSec = 30;
    std::vector<std::string> expectPatterns;
    std::vector<std::string> sendTexts;
    execCmd->add_option("command", commandToSpawn, "Command to spawn")->required();
    execCmd->add_option("-e,--expect", expectPatterns, "Pattern to expect");
    execCmd->add_option("-s,--send", sendTexts, "Text to send");
    execCmd->add_option("-t,--timeout", timeoutSec, "Timeout in seconds (default: 30)");

    // Subcommand: daemon
    auto* daemonCmd = app.add_subcommand("daemon", "Manage background session daemon");
    auto* daemonStartCmd = daemonCmd->add_subcommand("start", "Start background daemon");
    auto* daemonStopCmd = daemonCmd->add_subcommand("stop", "Stop background daemon");
    auto* daemonStatusCmd = daemonCmd->add_subcommand("status", "Check daemon status");
    auto* daemonRunCmd = daemonCmd->add_subcommand("run", "Run daemon foreground worker");
    std::string daemonEndpoint;
    std::string daemonLogsDir = "logs";
    daemonCmd->add_option("--endpoint", daemonEndpoint, "Custom IPC endpoint");
    daemonCmd->add_option("--logs-dir", daemonLogsDir, "Directory to store session logs");

    // Subcommand: session
    auto* sessionCmd = app.add_subcommand("session", "Manage persistent terminal sessions");

    // session start (legacy alias)
    auto* sessionStartCmd = sessionCmd->add_subcommand("start", "Start a new named session");
    std::string startSessionName;
    std::string startWindowName;
    std::string startCommand;
    std::string startScript;
    std::string startPromptDetection = "quiescence";
    sessionStartCmd->add_option("-n,--name", startSessionName, "Unique session name")->required();
    sessionStartCmd->add_option("-w,--window", startWindowName, "Initial window name (default: 0)");
    sessionStartCmd->add_option("-c,--command", startCommand, "Command to spawn in session");
    sessionStartCmd->add_option("-s,--script", startScript, "Script to initialize session");
    sessionStartCmd->add_option("--prompt-detection", startPromptDetection, "Default prompt detection mode (quiescence, sentinel)")->default_val("quiescence");

    // session exec
    auto* sessionExecCmd = sessionCmd->add_subcommand("exec", "Execute a command in an active session/window");
    std::string execTarget;
    std::string execSessionName;
    std::string execWindowName;
    std::string execCommandStr;
    std::string execSentinel = "osc133";
    std::string execShell = "auto";
    std::string execMode = "default";
    uint32_t execQuietMs = 200;
    uint32_t execTimeoutSec = 30;
    sessionExecCmd->add_option("-t,--target", execTarget, "Target (<session>[:<window>])");
    sessionExecCmd->add_option("-n,--name", execSessionName, "Session name");
    sessionExecCmd->add_option("-w,--window", execWindowName, "Window name");
    sessionExecCmd->add_option("command", execCommandStr, "Command to execute")->required();
    sessionExecCmd->add_option("-m,--mode", execMode, "Execution completion mode (quiescence, sentinel)")->default_val("default");
    sessionExecCmd->add_option("--quiet-ms", execQuietMs, "Settling window duration in ms for quiescence mode (default: 200)")->default_val(200);
    sessionExecCmd->add_option("--sentinel", execSentinel, "Sentinel protocol (osc133, token, none)")->default_val("osc133");
    sessionExecCmd->add_option("--shell", execShell, "Shell dialect (auto, bash, posix, powershell, pwsh, cmd)")->default_val("auto");
    sessionExecCmd->add_option("--timeout", execTimeoutSec, "Timeout in seconds")->default_val(30);

    // session run
    auto* sessionRunCmd = sessionCmd->add_subcommand("run", "Execute an automation script on an active session/window");
    std::string runTarget;
    std::string runSessionName;
    std::string runWindowName;
    std::string runScriptPath;
    uint32_t runTimeoutSec = 30;
    sessionRunCmd->add_option("-t,--target", runTarget, "Target (<session>[:<window>])");
    sessionRunCmd->add_option("-n,--name", runSessionName, "Session name");
    sessionRunCmd->add_option("-w,--window", runWindowName, "Window name");
    sessionRunCmd->add_option("script", runScriptPath, "Path to script file (.yaml or .lua)")->required();
    sessionRunCmd->add_option("--timeout", runTimeoutSec, "Timeout in seconds")->default_val(30);

    // session send
    auto* sessionSendCmd = sessionCmd->add_subcommand("send", "Send raw keystrokes/input to an active session/window");
    std::string sendTarget;
    std::string sendSessionName;
    std::string sendWindowName;
    std::string sendKeysStr;
    sessionSendCmd->add_option("-t,--target", sendTarget, "Target (<session>[:<window>])");
    sessionSendCmd->add_option("-n,--name", sendSessionName, "Session name");
    sessionSendCmd->add_option("-w,--window", sendWindowName, "Window name");
    sessionSendCmd->add_option("keys", sendKeysStr, "Keystrokes to send")->required();

    // session expect
    auto* sessionExpectCmd = sessionCmd->add_subcommand("expect", "Wait synchronously for a pattern in an active session/window");
    std::string expectTarget;
    std::string expectSessionName;
    std::string expectWindowName;
    std::string expectPatternStr;
    bool expectRegex = false;
    uint32_t expectTimeoutSec = 30;
    sessionExpectCmd->add_option("-t,--target", expectTarget, "Target (<session>[:<window>])");
    sessionExpectCmd->add_option("-n,--name", expectSessionName, "Session name");
    sessionExpectCmd->add_option("-w,--window", expectWindowName, "Window name");
    sessionExpectCmd->add_option("pattern", expectPatternStr, "Literal or regex pattern to expect")->required();
    sessionExpectCmd->add_flag("--regex", expectRegex, "Treat pattern as ECMAScript regular expression");
    sessionExpectCmd->add_option("--timeout", expectTimeoutSec, "Timeout in seconds")->default_val(30);

    // session list
    auto* sessionListCmd = sessionCmd->add_subcommand("list", "List all active persistent sessions");

    // session stop
    auto* sessionStopCmd = sessionCmd->add_subcommand("stop", "Stop and terminate an active session");
    std::string stopTarget;
    std::string stopSessionName;
    sessionStopCmd->add_option("-t,--target", stopTarget, "Session name");
    sessionStopCmd->add_option("-n,--name", stopSessionName, "Session name");

    // ─── tmux-Style Top-Level Session & Window Subcommands ───────────────────

    auto* newSessionCmd = app.add_subcommand("new-session", "Create a new scenario session with an initial window");
    std::string nsName, nsWin, nsCmd, nsScript, nsPromptDetection = "quiescence";
    newSessionCmd->add_option("-s,--session", nsName, "Unique session name")->required();
    newSessionCmd->add_option("-n,--window", nsWin, "Initial window name (default: 0)");
    newSessionCmd->add_option("-c,--command", nsCmd, "Command to spawn in initial window");
    newSessionCmd->add_option("--script", nsScript, "Script to initialize window");
    newSessionCmd->add_option("--prompt-detection", nsPromptDetection, "Default prompt detection mode (quiescence, sentinel)")->default_val("quiescence");

    auto* killSessionCmd = app.add_subcommand("kill-session", "Terminate a session and all of its windows");
    std::string ksTarget;
    killSessionCmd->add_option("-t,--target", ksTarget, "Target session name")->required();

    auto* listSessionsCmd = app.add_subcommand("list-sessions", "List all active sessions");
    listSessionsCmd->alias("ls");

    auto* hasSessionCmd = app.add_subcommand("has-session", "Check if a named session exists (exit 0 if active)");
    std::string hsTarget;
    hasSessionCmd->add_option("-t,--target", hsTarget, "Target session name")->required();

    auto* renameSessionCmd = app.add_subcommand("rename-session", "Rename an active session");
    std::string rsTarget, rsNewName;
    renameSessionCmd->add_option("-t,--target", rsTarget, "Existing session name")->required();
    renameSessionCmd->add_option("new-name", rsNewName, "New session name")->required();

    auto* newWindowCmd = app.add_subcommand("new-window", "Create a new terminal window inside an existing session");
    std::string nwTarget, nwName, nwCmd, nwScript, nwPromptDetection = "quiescence";
    bool nwDetached = false;
    newWindowCmd->add_option("-t,--target", nwTarget, "Target session name")->required();
    newWindowCmd->add_option("-n,--name", nwName, "Window name (auto-assigned if omitted)");
    newWindowCmd->add_flag("-d,--detached", nwDetached, "Do not switch active window to the new window");
    newWindowCmd->add_option("-c,--command", nwCmd, "Command to spawn in window");
    newWindowCmd->add_option("--script", nwScript, "Script to initialize window");
    newWindowCmd->add_option("--prompt-detection", nwPromptDetection, "Prompt detection mode (quiescence, sentinel)")->default_val("quiescence");

    auto* killWindowCmd = app.add_subcommand("kill-window", "Terminate a specific window (or active window)");
    killWindowCmd->alias("killw");
    std::string kwTarget;
    killWindowCmd->add_option("-t,--target", kwTarget, "Target (<session>[:<window>])")->required();

    auto* listWindowsCmd = app.add_subcommand("list-windows", "List windows in a session");
    listWindowsCmd->alias("lsw");
    std::string lwTarget;
    listWindowsCmd->add_option("-t,--target", lwTarget, "Target session name")->required();

    auto* selectWindowCmd = app.add_subcommand("select-window", "Select the active window in a session");
    selectWindowCmd->alias("selectw");
    std::string swTarget;
    selectWindowCmd->add_option("-t,--target", swTarget, "Target (<session>:<window>)")->required();

    auto* renameWindowCmd = app.add_subcommand("rename-window", "Rename a window in a session");
    renameWindowCmd->alias("renamew");
    std::string rwTarget, rwNewName;
    renameWindowCmd->add_option("-t,--target", rwTarget, "Target (<session>[:<window>])")->required();
    renameWindowCmd->add_option("new-name", rwNewName, "New window name")->required();

    auto* sendKeysCmd = app.add_subcommand("send-keys", "Send keystrokes/control tokens to a session or window");
    std::string skTarget;
    std::vector<std::string> skTokens;
    sendKeysCmd->add_option("-t,--target", skTarget, "Target (<session>[:<window>])")->required();
    sendKeysCmd->add_option("keys", skTokens, "Keystrokes or control tokens (e.g. ^C, Enter)")->required();

    app.require_subcommand(0, 1);

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }

    if (argc <= 1) {
        std::cout << app.help() << std::endl;
        return 0;
    }

    auto logDebug = [&](const std::string& msg) {
        if (debug) {
            std::cerr << "[DEBUG " + getTimestamp() + "] " + msg << std::endl;
        }
    };

    // ─── Daemon Subcommands ──────────────────────────────────────────────────

    if (daemonCmd->parsed()) {
        if (daemonRunCmd->parsed()) {
            DaemonServer server(daemonEndpoint, daemonLogsDir);
            return server.run();
        }

        if (daemonStartCmd->parsed()) {
            if (DaemonServer::isDaemonRunning(daemonEndpoint)) {
                std::cout << "Daemon is already running." << std::endl;
                return 0;
            }
            if (DaemonServer::spawnDaemonProcess(daemonEndpoint)) {
                if (DaemonServer::ensureDaemonRunning(daemonEndpoint, 3000)) {
                    std::cout << "Daemon started successfully." << std::endl;
                    return 0;
                }
            }
            std::cerr << "Error: Failed to start background daemon." << std::endl;
            return 1;
        }

        if (daemonStopCmd->parsed()) {
            IpcClient client;
            if (!client.connect(daemonEndpoint, 2000)) {
                std::cout << "Daemon is not running." << std::endl;
                return 0;
            }
            IpcRequest req;
            req.action = "daemon_stop";
            IpcResponse resp;
            if (client.sendRequest(req, resp, 2000) && resp.success) {
                // Wait until the daemon has fully stopped and removed its endpoint
                auto startWait = std::chrono::steady_clock::now();
                while (DaemonServer::isDaemonRunning(daemonEndpoint)) {
                    if (std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - startWait).count() > 3000) {
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                }
                std::cout << "Daemon stopped." << std::endl;
                return 0;
            }
            std::cerr << "Error stopping daemon: " << resp.errorMessage << std::endl;
            return 1;
        }

        if (daemonStatusCmd->parsed()) {
            IpcClient client;
            if (!client.connect(daemonEndpoint, 2000)) {
                std::cout << "Daemon status: stopped" << std::endl;
                return 0;
            }
            IpcRequest req;
            req.action = "daemon_status";
            IpcResponse resp;
            if (client.sendRequest(req, resp, 2000) && resp.success) {
                std::cout << "Daemon status: running" << std::endl;
                std::cout << "Active sessions: " << resp.sessions.size() << std::endl;
                return 0;
            }
            std::cout << "Daemon status: unresponsive" << std::endl;
            return 1;
        }

        std::cout << daemonCmd->help() << std::endl;
        return 0;
    }

    // ─── Session Subcommands ─────────────────────────────────────────────────

    if (sessionCmd->parsed()) {
        if (sessionStartCmd->parsed()) {
            IpcRequest req;
            req.action = "start";
            req.sessionName = startSessionName;
            req.windowName = startWindowName;
            req.command = startCommand;
            req.scriptPath = startScript;
            req.promptDetection = startPromptDetection;

            IpcResponse resp;
            if (!sendDaemonRequest(daemonEndpoint, req, resp, 15000)) return 1;
            if (!resp.success) {
                std::cerr << "Error: " << resp.errorMessage << std::endl;
                return 1;
            }
            std::cout << "Started session '" << startSessionName << "'" << std::endl;
            if (!resp.output.empty()) {
                std::cout << "Transcript: " << resp.output << std::endl;
            }
            return 0;
        }

        if (sessionExecCmd->parsed()) {
            IpcRequest req;
            req.action = "exec";
            std::string err;
            if (!resolveCliTarget(execTarget, execSessionName, execWindowName, req.sessionName, req.windowName, err)) {
                std::cerr << "Error: " << err << std::endl;
                return 2;
            }
            req.command = execCommandStr;
            req.sentinel = execSentinel;
            req.shell = execShell;
            req.mode = execMode;
            req.quietMs = execQuietMs;
            req.timeoutMs = execTimeoutSec * 1000;

            IpcResponse resp;
            if (!sendDaemonRequest(daemonEndpoint, req, resp, (execTimeoutSec + 5) * 1000)) return 124;
            if (!resp.success) {
                std::cerr << "Error: " << resp.errorMessage << std::endl;
                return resp.exitCode != 0 ? resp.exitCode : 1;
            }
            if (!resp.output.empty()) {
                std::cout << resp.output;
                if (resp.output.back() != '\n') {
                    std::cout << std::endl;
                }
            }
            return resp.exitCode;
        }

        if (sessionRunCmd->parsed()) {
            IpcRequest req;
            req.action = "run";
            std::string err;
            if (!resolveCliTarget(runTarget, runSessionName, runWindowName, req.sessionName, req.windowName, err)) {
                std::cerr << "Error: " << err << std::endl;
                return 2;
            }
            req.scriptPath = runScriptPath;
            req.timeoutMs = runTimeoutSec * 1000;

            IpcResponse resp;
            if (!sendDaemonRequest(daemonEndpoint, req, resp, (runTimeoutSec + 5) * 1000)) return 124;
            if (!resp.success) {
                std::cerr << "Error: " << resp.errorMessage << std::endl;
                return resp.exitCode != 0 ? resp.exitCode : 1;
            }
            if (!resp.output.empty()) {
                std::cout << resp.output;
            }
            return resp.exitCode;
        }

        if (sessionSendCmd->parsed()) {
            IpcRequest req;
            req.action = "send";
            std::string err;
            if (!resolveCliTarget(sendTarget, sendSessionName, sendWindowName, req.sessionName, req.windowName, err)) {
                std::cerr << "Error: " << err << std::endl;
                return 2;
            }
            req.keys = translateKeyToken(sendKeysStr);

            IpcResponse resp;
            if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
            if (!resp.success) {
                std::cerr << "Error: " << resp.errorMessage << std::endl;
                return 1;
            }
            return 0;
        }

        if (sessionExpectCmd->parsed()) {
            IpcRequest req;
            req.action = "expect";
            std::string err;
            if (!resolveCliTarget(expectTarget, expectSessionName, expectWindowName, req.sessionName, req.windowName, err)) {
                std::cerr << "Error: " << err << std::endl;
                return 2;
            }
            req.command = expectPatternStr;
            req.isRegex = expectRegex;
            req.timeoutMs = expectTimeoutSec * 1000;

            IpcResponse resp;
            if (!sendDaemonRequest(daemonEndpoint, req, resp, (expectTimeoutSec + 5) * 1000)) return 124;
            if (!resp.success) {
                std::cerr << "Error: " << resp.errorMessage << std::endl;
                return resp.exitCode != 0 ? resp.exitCode : 1;
            }
            if (!resp.output.empty()) {
                std::cout << resp.output;
                if (resp.output.back() != '\n') {
                    std::cout << std::endl;
                }
            }
            return 0;
        }

        if (sessionListCmd->parsed()) {
            IpcRequest req;
            req.action = "list";
            IpcResponse resp;
            if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
            if (!resp.success) {
                std::cerr << "Error: " << resp.errorMessage << std::endl;
                return 1;
            }
            printSessionsTable(resp.sessions);
            return 0;
        }

        if (sessionStopCmd->parsed()) {
            std::string targetSess = !stopTarget.empty() ? stopTarget : stopSessionName;
            if (targetSess.empty()) {
                std::cerr << "Error: Session name is required (-t or -n)" << std::endl;
                return 2;
            }
            IpcRequest req;
            req.action = "stop";
            req.sessionName = targetSess;
            IpcResponse resp;
            if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
            if (!resp.success) {
                std::cerr << "Error: " << resp.errorMessage << std::endl;
                return 1;
            }
            std::cout << "Stopped session '" << targetSess << "'" << std::endl;
            return 0;
        }

        std::cout << sessionCmd->help() << std::endl;
        return 0;
    }

    // ─── tmux-Style Top-Level Subcommands ────────────────────────────────────

    if (newSessionCmd->parsed()) {
        IpcRequest req;
        req.action = "start";
        req.sessionName = nsName;
        req.windowName = nsWin;
        req.command = nsCmd;
        req.scriptPath = nsScript;
        req.promptDetection = nsPromptDetection;

        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 15000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        std::string wName = (!resp.windows.empty() ? resp.windows[0].name : (nsWin.empty() ? "0" : nsWin));
        std::cout << "Started session '" << nsName << "' (window '" << wName << "')" << std::endl;
        if (!resp.output.empty()) {
            std::cout << "Transcript: " << resp.output << std::endl;
        }
        return 0;
    }

    if (killSessionCmd->parsed()) {
        IpcRequest req;
        req.action = "stop";
        req.sessionName = ksTarget;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        std::cout << "Killed session '" << ksTarget << "'" << std::endl;
        return 0;
    }

    if (listSessionsCmd->parsed()) {
        IpcRequest req;
        req.action = "list";
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        printSessionsTable(resp.sessions);
        return 0;
    }

    if (hasSessionCmd->parsed()) {
        IpcRequest req;
        req.action = "has_session";
        req.sessionName = hsTarget;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 3000, false)) return 1;
        return resp.success ? 0 : 1;
    }

    if (renameSessionCmd->parsed()) {
        IpcRequest req;
        req.action = "rename_session";
        req.sessionName = rsTarget;
        req.newName = rsNewName;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        std::cout << "Renamed session '" << rsTarget << "' -> '" << rsNewName << "'" << std::endl;
        return 0;
    }

    if (newWindowCmd->parsed()) {
        IpcRequest req;
        req.action = "new_window";
        req.sessionName = nwTarget;
        req.windowName = nwName;
        req.detached = nwDetached;
        req.command = nwCmd;
        req.scriptPath = nwScript;
        req.promptDetection = nwPromptDetection;

        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 15000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        std::string wName = (!resp.windows.empty() ? resp.windows[0].name : nwName);
        std::cout << "Started window '" << nwTarget << ":" << wName << "'" << std::endl;
        if (!resp.output.empty()) {
            std::cout << "Transcript: " << resp.output << std::endl;
        }
        return 0;
    }

    if (killWindowCmd->parsed()) {
        IpcRequest req;
        req.action = "kill_window";
        req.sessionName = kwTarget;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        std::cout << "Killed window '" << kwTarget << "'" << std::endl;
        return 0;
    }

    if (listWindowsCmd->parsed()) {
        IpcRequest req;
        req.action = "list_windows";
        req.sessionName = lwTarget;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        printWindowsTable(resp.windows);
        return 0;
    }

    if (selectWindowCmd->parsed()) {
        IpcRequest req;
        req.action = "select_window";
        req.sessionName = swTarget;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        std::cout << "Selected window '" << swTarget << "'" << std::endl;
        return 0;
    }

    if (renameWindowCmd->parsed()) {
        IpcRequest req;
        req.action = "rename_window";
        req.sessionName = rwTarget;
        req.newName = rwNewName;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        std::cout << "Renamed window '" << rwTarget << "' -> '" << rwNewName << "'" << std::endl;
        return 0;
    }

    if (sendKeysCmd->parsed()) {
        std::string combinedKeys;
        for (const auto& tok : skTokens) {
            combinedKeys += translateKeyToken(tok);
        }
        IpcRequest req;
        req.action = "send";
        req.sessionName = skTarget;
        req.keys = combinedKeys;
        IpcResponse resp;
        if (!sendDaemonRequest(daemonEndpoint, req, resp, 5000)) return 1;
        if (!resp.success) {
            std::cerr << "Error: " << resp.errorMessage << std::endl;
            return 1;
        }
        return 0;
    }

    // ─── Existing run / exec Logic ───────────────────────────────────────────

    std::unique_ptr<std::ofstream> transcriptFile;
    if (!logFile.empty()) {
        transcriptFile = std::make_unique<std::ofstream>(logFile, std::ios::out | std::ios::trunc);
        if (!transcriptFile->is_open()) {
            std::cerr << "Error: Could not open log file: " << logFile << std::endl;
            return 2;
        }
    }

    if (runCmd->parsed()) {
        std::ostream* outputStream = transcriptFile ? transcriptFile.get() : nullptr;

        if (isLuaFile(scriptPath)) {
            LuaScriptRunner runner;
            for (const auto& varPair : varList) {
                size_t eqPos = varPair.find('=');
                if (eqPos != std::string::npos) {
                    runner.setVar(varPair.substr(0, eqPos), varPair.substr(eqPos + 1));
                } else {
                    std::cerr << "Error: Invalid var format: " << varPair << " (expected key=value)" << std::endl;
                    return 2;
                }
            }

            std::string loadErr;
            if (!runner.loadFile(scriptPath, &loadErr)) {
                std::cerr << "Error loading script: " << loadErr << std::endl;
                return 2;
            }

            logDebug("Running Lua script: " + scriptPath);
            if (verbose) {
                runner.setOutputCallback([transcript = transcriptFile.get()](const std::string& chunk) {
                    std::cout << chunk << std::flush;
                    if (transcript) {
                        *transcript << chunk << std::flush;
                    }
                });
            } else if (transcriptFile) {
                runner.setOutputCallback([transcript = transcriptFile.get()](const std::string& chunk) {
                    *transcript << chunk << std::flush;
                });
            }

            if (logOpt->count() > 0) {
                runner.setLogCallback([](const std::string& line) {
                    std::cout << "[autoterm] " << line << std::endl;
                });
            }

            ExpectResult res = runner.run(outputStream, debug);
            if (res.error != AutoTermError::Success) {
                std::cerr << "Execution error: " << res.message << std::endl;
                return 1;
            }
            return res.exitCode;
        } else {
            ScriptRunner runner;
            for (const auto& varPair : varList) {
                size_t eqPos = varPair.find('=');
                if (eqPos != std::string::npos) {
                    runner.setVar(varPair.substr(0, eqPos), varPair.substr(eqPos + 1));
                } else {
                    std::cerr << "Error: Invalid var format: " << varPair << " (expected key=value)" << std::endl;
                    return 2;
                }
            }

            std::string loadErr;
            if (!runner.loadFile(scriptPath, &loadErr)) {
                std::cerr << "Error loading script: " << loadErr << std::endl;
                return 2;
            }

            logDebug("Running script: " + scriptPath);
            if (verbose) {
                runner.setOutputCallback([transcript = transcriptFile.get()](const std::string& chunk) {
                    std::cout << chunk << std::flush;
                    if (transcript) {
                        *transcript << chunk << std::flush;
                    }
                });
            } else if (transcriptFile) {
                runner.setOutputCallback([transcript = transcriptFile.get()](const std::string& chunk) {
                    *transcript << chunk << std::flush;
                });
            }

            if (logOpt->count() > 0) {
                runner.setLogCallback([](const std::string& line) {
                    std::cout << "[autoterm] " << line << std::endl;
                });
            }

            ExpectResult res = runner.run(outputStream, debug);
            if (res.error != AutoTermError::Success) {
                std::cerr << "Execution error: " << res.message << std::endl;
                return 1;
            }
            return res.exitCode;
        }
    }

    if (execCmd->parsed()) {
        logDebug("Exec command: " + commandToSpawn);
        ConPtySession session(commandToSpawn);
        if (!session.isValid()) {
            std::cerr << "Error: Failed to spawn process: " << commandToSpawn << std::endl;
            return 2;
        }

        if (verbose) {
            session.setOutputCallback([transcript = transcriptFile.get()](const std::string& chunk) {
                std::cout << chunk << std::flush;
                if (transcript) {
                    *transcript << chunk << std::flush;
                }
            });
        } else if (transcriptFile) {
            session.setOutputCallback([transcript = transcriptFile.get()](const std::string& chunk) {
                *transcript << chunk << std::flush;
            });
        }

        ExpectEngine engine(session);
        uint32_t timeoutMs = timeoutSec * 1000;

        struct ExecAction {
            bool isExpect;
            std::string text;
        };
        std::vector<ExecAction> actions;

        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "-e" || arg == "--expect") {
                if (i + 1 < argc) {
                    actions.push_back({true, argv[++i]});
                }
            } else if (arg == "-s" || arg == "--send") {
                if (i + 1 < argc) {
                    actions.push_back({false, argv[++i]});
                }
            }
        }

        for (size_t i = 0; i < actions.size(); ++i) {
            const auto& act = actions[i];
            if (act.isExpect) {
                logDebug("Expecting pattern: " + act.text);
                MatchResult m = engine.expect(act.text, timeoutMs);
                if (!m.matched) {
                    logDebug("Expect failed for pattern: " + act.text);
                    std::cerr << "Error: Expected pattern '" << act.text << "' not found (error code "
                              << static_cast<int>(m.error) << ")" << std::endl;
                    return 1;
                }
            } else {
                logDebug("Sending text: " + act.text);
                engine.sendLine(act.text);
            }
        }

        return 0;
    }

    return 0;
}
