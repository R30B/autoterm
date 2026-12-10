#include "autoterm/session_manager.h"
#include "autoterm/script.h"
#include "autoterm/lua_engine.h"
#include "autoterm/ansi.h"
#include <regex>
#include <atomic>
#include <sstream>
#include <algorithm>
#include <cctype>

namespace autoterm {

namespace {

bool isValidIdentifier(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') {
            return false;
        }
    }
    return true;
}

} // namespace

bool SessionManager::isValidSessionName(const std::string& name) {
    return isValidIdentifier(name);
}

bool SessionManager::isValidWindowName(const std::string& name) {
    return isValidIdentifier(name);
}

bool SessionManager::parseTarget(const std::string& target, std::string& outSession, std::string& outWindow) {
    if (target.empty()) {
        return false;
    }
    size_t colonPos = target.find(':');
    if (colonPos == std::string::npos) {
        outSession = target;
        outWindow.clear();
        return isValidSessionName(outSession);
    }
    outSession = target.substr(0, colonPos);
    outWindow = target.substr(colonPos + 1);
    return isValidSessionName(outSession) && isValidWindowName(outWindow);
}

ShellDialect parseShellDialect(const std::string& str) {
    std::string s = str;
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s == "powershell" || s == "pwsh") return ShellDialect::PowerShell;
    if (s == "cmd" || s == "cmd.exe") return ShellDialect::Cmd;
    if (s == "bash" || s == "sh" || s == "zsh" || s == "posix") return ShellDialect::Posix;
    return ShellDialect::Auto;
}

ShellDialect detectShellDialect(const std::string& buffer, const std::string& fallbackCommand) {
    std::string clean = stripAnsi(buffer);
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '\t' || clean.back() == '\r' || clean.back() == '\n')) {
        clean.pop_back();
    }

    if (!clean.empty()) {
        size_t lastNl = clean.find_last_of("\r\n");
        std::string lastLine = (lastNl == std::string::npos) ? clean : clean.substr(lastNl + 1);
        size_t firstNonSpace = lastLine.find_first_not_of(" \t");
        if (firstNonSpace != std::string::npos) {
            lastLine = lastLine.substr(firstNonSpace);
        }

        if (!lastLine.empty()) {
            char lastChar = lastLine.back();
            if (lastChar == '#' || lastChar == '$' || lastChar == '%') {
                return ShellDialect::Posix;
            }

            if (lastChar == '>') {
                if (lastLine.rfind("PS ") != std::string::npos || lastLine.find("PS>") != std::string::npos) {
                    return ShellDialect::PowerShell;
                }
                if (lastLine.size() >= 3 && std::isalpha(static_cast<unsigned char>(lastLine[0])) && lastLine[1] == ':' && lastLine[2] == '\\') {
                    return ShellDialect::Cmd;
                }
            }
        }
    }

    std::string lowerCmd = fallbackCommand;
    for (char& c : lowerCmd) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lowerCmd.find("powershell") != std::string::npos || lowerCmd.find("pwsh") != std::string::npos) {
        return ShellDialect::PowerShell;
    }
    if (lowerCmd.find("cmd.exe") != std::string::npos || lowerCmd.find("cmd") != std::string::npos) {
        return ShellDialect::Cmd;
    }
    return ShellDialect::Posix;
}

std::string formatCommandWithSentinel(const std::string& command, const std::string& sentinelType, std::string* outToken, const std::string& sessionCommand, const std::string& recentBuffer, const std::string& explicitShell) {
    ShellDialect dialect = parseShellDialect(explicitShell);
    if (dialect == ShellDialect::Auto) {
        dialect = detectShellDialect(recentBuffer, sessionCommand);
    }

    if (sentinelType == "osc133") {
        if (dialect == ShellDialect::PowerShell) {
            return command + "; __at_end";
        } else if (dialect == ShellDialect::Cmd) {
            static std::atomic<uint64_t> tokenCounter{1000};
            std::string token = "__AUTOTERM_END_" + std::to_string(tokenCounter++) + "_";
            if (outToken) *outToken = token;
            return command + " & echo " + token + "%ERRORLEVEL%__";
        } else {
            return command + "; printf \"\\033]133;D;%d\\007\\033]133;A\\007\\033]133;B\\007\" $?";
        }
    } else if (sentinelType == "token") {
        static std::atomic<uint64_t> tokenCounter{1000};
        std::string token = "__AUTOTERM_END_" + std::to_string(tokenCounter++) + "_";
        if (outToken) *outToken = token;
        if (dialect == ShellDialect::PowerShell) {
            return command + "; Write-Host \"" + token + "$(if ($?) {0} else {1})__\"";
        } else if (dialect == ShellDialect::Cmd) {
            return command + " & echo " + token + "%ERRORLEVEL%__";
        } else {
            return command + "; echo \"" + token + "$?__\"";
        }
    }
    return command;
}

SentinelResult parseSentinelOutput(const std::string& rawOutput, const std::string& sentinelType, const std::string& token) {
    SentinelResult result;
    if (sentinelType == "osc133") {
        static const std::regex oscRegex(R"(\x1b\](?:133|633);D;(\d+)(?:\x07|\x1b\\))");
        std::smatch m;
        if (std::regex_search(rawOutput, m, oscRegex)) {
            result.found = true;
            result.exitCode = std::stoi(m.str(1));
            result.cleanOutput = rawOutput.substr(0, m.position());
            static const std::regex trailingOsc(R"(\x1b\](?:133|633);[AB](?:\x07|\x1b\\))");
            result.cleanOutput = std::regex_replace(result.cleanOutput, trailingOsc, "");
            return result;
        }
    } else if (sentinelType == "token" && !token.empty()) {
        std::string pat = token + R"((\d+)__)";
        std::regex tokRegex(pat);
        std::smatch m;
        if (std::regex_search(rawOutput, m, tokRegex)) {
            result.found = true;
            result.exitCode = std::stoi(m.str(1));
            result.cleanOutput = rawOutput.substr(0, m.position());
            return result;
        }
    }
    return result;
}

SessionManager::SessionManager(const std::string& logsDir) : logsDir_(logsDir) {}

SessionManager::~SessionManager() {
    stopAllSessions();
}

bool SessionManager::resolveTargetNames(const std::string& target, const std::string& windowOverride, std::string& outSession, std::string& outWindow, std::string* errorMsg) const {
    if (!parseTarget(target, outSession, outWindow)) {
        if (errorMsg) *errorMsg = "Invalid target format (expected <session>[:<window>]): " + target;
        return false;
    }
    if (!windowOverride.empty()) {
        if (!isValidWindowName(windowOverride)) {
            if (errorMsg) *errorMsg = "Invalid window name: must be alphanumeric, hyphen, or underscore";
            return false;
        }
        if (!outWindow.empty() && outWindow != windowOverride) {
            if (errorMsg) *errorMsg = "Conflicting window names in target '" + target + "' and --window '" + windowOverride + "'";
            return false;
        }
        outWindow = windowOverride;
    }
    return true;
}

std::shared_ptr<SessionWindow> SessionManager::spawnWindowInstance(const std::string& sessionName, const std::string& windowName, const std::string& command, const std::string& promptDetection, std::string* errorMsg) {
    std::string spawnCmd = command;
    std::string spawnArgs;
    if (spawnCmd.empty()) {
#ifdef _WIN32
        spawnCmd = "powershell.exe";
        spawnArgs = "-NoLogo -NoProfile -ExecutionPolicy Bypass -NoExit -Command \"Remove-Module PSReadLine -ErrorAction SilentlyContinue; function __at_end { $c = 0; if (-not $?) { $c = 1 }; [Console]::Write([char]27 + ']133;D;' + $c + [char]7) }\"";
#else
        spawnCmd = "/bin/bash";
#endif
    } else {
#ifdef _WIN32
        if ((spawnCmd.find("powershell") != std::string::npos || spawnCmd.find("pwsh") != std::string::npos) && spawnArgs.empty()) {
            spawnArgs = "-NoLogo -NoProfile -ExecutionPolicy Bypass -NoExit -Command \"Remove-Module PSReadLine -ErrorAction SilentlyContinue; function __at_end { $c = 0; if (-not $?) { $c = 1 }; [Console]::Write([char]27 + ']133;D;' + $c + [char]7) }\"";
        }
#endif
    }

    auto win = std::make_shared<SessionWindow>();
    win->name = windowName;
    win->command = spawnCmd;
    win->startTime = std::chrono::steady_clock::now();
    win->promptDetection = promptDetection.empty() ? "quiescence" : promptDetection;
    win->logger = std::make_unique<TranscriptLogger>(sessionName + "_" + windowName, logsDir_);

    try {
        win->session = std::make_shared<TerminalSession>(spawnCmd, spawnArgs);
        if (!win->session->isValid()) {
            if (errorMsg) *errorMsg = "Failed to spawn process for window '" + windowName + "': " + spawnCmd;
            return nullptr;
        }

        win->pid = static_cast<int>(win->session->getProcessId());
        if (win->logger) {
            win->logger->resize(win->session->getCols(), win->session->getRows());
        }

        win->session->setResizeCallback([winWeak = std::weak_ptr<SessionWindow>(win)](uint16_t cols, uint16_t rows) {
            if (auto w = winWeak.lock()) {
                if (w->logger) {
                    w->logger->resize(cols, rows);
                }
            }
        });

        win->session->setOutputCallback([winWeak = std::weak_ptr<SessionWindow>(win)](const std::string& chunk) {
            if (auto w = winWeak.lock()) {
                if (w->logger) {
                    w->logger->log(chunk);
                }
                std::lock_guard<std::mutex> lock(w->outputMutex);
                w->recentOutput.append(chunk);
                if (w->recentOutput.size() > 4096) {
                    w->recentOutput.erase(0, w->recentOutput.size() - 4096);
                }
            }
        });

        win->engine = std::make_shared<ExpectEngine>(win->session);
        return win;
    } catch (const std::exception& e) {
        if (errorMsg) *errorMsg = std::string("Exception spawning window: ") + e.what();
        return nullptr;
    }
}

ExpectResult SessionManager::executeInitScript(const std::string& sessionName, const std::shared_ptr<SessionWindow>& win, const std::string& scriptPath) {
    if (!win || !win->session) {
        return {AutoTermError::Unknown, "Invalid window for init script", 1, ""};
    }

    if (scriptPath.size() > 4 && scriptPath.substr(scriptPath.size() - 4) == ".lua") {
        LuaScriptRunner runner;
        std::string err;
        if (!runner.loadFile(scriptPath, &err)) {
            return {AutoTermError::ScriptParseError, "Failed to load initial Lua script: " + err, 1, ""};
        }
        runner.bindSessionHost(this, sessionName, toLuaWindowRef(win));
        ExpectResult res = runner.run();
        if (res.error != AutoTermError::Success) {
            return {res.error, "Initial script execution failed: " + res.message, res.exitCode != 0 ? res.exitCode : 1, res.output};
        }
        return res;
    } else {
        ScriptRunner runner;
        std::string err;
        if (!runner.loadFile(scriptPath, &err)) {
            return {AutoTermError::ScriptParseError, "Failed to load initial YAML script: " + err, 1, ""};
        }
        runner.bindSession(win->session.get(), win->engine);
        ExpectResult res = runner.run();
        if (res.error != AutoTermError::Success) {
            return {res.error, "Initial script execution failed: " + res.message, res.exitCode != 0 ? res.exitCode : 1, res.output};
        }
        return res;
    }
}

void SessionManager::terminateWindow(const std::shared_ptr<SessionWindow>& win) {
    if (!win) return;
    win->markClosed();
    if (win->session) {
        win->session->terminate();
    }
    if (win->logger) {
        win->logger->flush();
    }
}

LuaWindowRef SessionManager::toLuaWindowRef(const std::shared_ptr<SessionWindow>& win) {
    LuaWindowRef ref;
    if (win) {
        ref.name = win->name;
        ref.session = win->session;
        ref.engine = win->engine;
        ref.closedFlag = win->closedFlag;
    }
    return ref;
}

bool SessionManager::luaNewWindow(const std::string& sessionName, const std::string& windowName, const std::string& command, const std::string& scriptPath, const std::string& promptDetection, bool detached, LuaWindowRef& outWindow, std::string& errOut) {
    std::string assignedName;
    if (!newWindow(sessionName, windowName, command, scriptPath, &errOut, promptDetection, detached, &assignedName)) {
        return false;
    }
    auto win = resolveWindow(sessionName, nullptr, &errOut, assignedName);
    if (!win) {
        return false;
    }
    outWindow = toLuaWindowRef(win);
    return true;
}

bool SessionManager::luaGetWindow(const std::string& sessionName, const std::string& windowName, LuaWindowRef& outWindow, std::string& errOut) {
    auto win = resolveWindow(sessionName, nullptr, &errOut, windowName);
    if (!win) {
        return false;
    }
    outWindow = toLuaWindowRef(win);
    return true;
}

bool SessionManager::luaSelectWindow(const std::string& sessionName, const std::string& windowName, LuaWindowRef& outWindow, std::string& errOut) {
    if (!selectWindow(sessionName, &errOut, windowName)) {
        return false;
    }
    auto win = resolveWindow(sessionName, nullptr, &errOut, windowName);
    if (!win) {
        return false;
    }
    outWindow = toLuaWindowRef(win);
    return true;
}

bool SessionManager::luaKillWindow(const std::string& sessionName, const std::string& windowName, std::string& errOut) {
    return killWindow(sessionName, &errOut, windowName);
}

bool SessionManager::luaRenameWindow(const std::string& sessionName, const std::string& targetWindow, const std::string& newName, std::string& errOut) {
    return renameWindow(sessionName, newName, &errOut, targetWindow);
}

std::vector<WindowInfo> SessionManager::luaListWindows(const std::string& sessionName, std::string& errOut) {
    return listWindows(sessionName, &errOut);
}

bool SessionManager::hasSession(const std::string& name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sessions_.find(name) != sessions_.end();
}

bool SessionManager::hasWindow(const std::string& target, const std::string& windowOverride) const {
    std::string sessName, winName;
    if (!resolveTargetNames(target, windowOverride, sessName, winName, nullptr)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(sessName);
    if (it == sessions_.end()) return false;
    if (winName.empty()) {
        return it->second->getActiveWindow() != nullptr;
    }
    return it->second->windows.find(winName) != it->second->windows.end();
}

HostedSession* SessionManager::getSession(const std::string& name) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(name);
    if (it != sessions_.end()) {
        return it->second.get();
    }
    return nullptr;
}

std::shared_ptr<SessionWindow> SessionManager::resolveWindow(const std::string& target, std::string* outSessionName, std::string* errorMsg, const std::string& windowOverride) {
    std::string sessName, winName;
    if (!resolveTargetNames(target, windowOverride, sessName, winName, errorMsg)) {
        return nullptr;
    }
    if (outSessionName) {
        *outSessionName = sessName;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(sessName);
    if (it == sessions_.end()) {
        if (errorMsg) *errorMsg = "Session not found: " + sessName;
        return nullptr;
    }

    auto win = it->second->getWindow(winName);
    if (!win) {
        std::string missingWin = winName.empty() ? "<active>" : winName;
        if (errorMsg) *errorMsg = "Window not found: " + sessName + ":" + missingWin;
        return nullptr;
    }
    return win;
}

bool SessionManager::createSession(const std::string& name, const std::string& command, const std::string& scriptPath, std::string* errorMsg, const std::string& promptDetection, const std::string& windowName) {
    if (!isValidSessionName(name)) {
        if (errorMsg) *errorMsg = "Invalid session name: must be alphanumeric, hyphen, or underscore";
        return false;
    }

    std::string initWin = windowName.empty() ? "0" : windowName;
    if (!isValidWindowName(initWin)) {
        if (errorMsg) *errorMsg = "Invalid window name: must be alphanumeric, hyphen, or underscore";
        return false;
    }

    std::shared_ptr<SessionWindow> win;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (sessions_.find(name) != sessions_.end()) {
            if (errorMsg) *errorMsg = "Session with name '" + name + "' already exists";
            return false;
        }

        win = spawnWindowInstance(name, initWin, command, promptDetection, errorMsg);
        if (!win) {
            return false;
        }

        auto hs = std::make_unique<HostedSession>();
        hs->name = name;
        hs->startTime = std::chrono::steady_clock::now();
        hs->activeWindow = initWin;
        hs->nextWindowIndex = 1;
        hs->windowOrder.push_back(initWin);
        hs->windows[initWin] = win;
        sessions_[name] = std::move(hs);
    }

    if (!scriptPath.empty()) {
        ExpectResult res = executeInitScript(name, win, scriptPath);
        if (res.error != AutoTermError::Success) {
            if (errorMsg) *errorMsg = res.message;
            stopSession(name);
            return false;
        }
    }

    return true;
}

bool SessionManager::newWindow(const std::string& sessionName, const std::string& windowName, const std::string& command, const std::string& scriptPath, std::string* errorMsg, const std::string& promptDetection, bool detached, std::string* outAssignedName) {
    if (!isValidSessionName(sessionName)) {
        if (errorMsg) *errorMsg = "Invalid session name: " + sessionName;
        return false;
    }
    if (!windowName.empty() && !isValidWindowName(windowName)) {
        if (errorMsg) *errorMsg = "Invalid window name: must be alphanumeric, hyphen, or underscore";
        return false;
    }

    std::string assignedName;
    std::string prevActive;
    std::shared_ptr<SessionWindow> win;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionName);
        if (it == sessions_.end()) {
            if (errorMsg) *errorMsg = "Session not found: " + sessionName;
            return false;
        }
        HostedSession* hs = it->second.get();

        if (!windowName.empty()) {
            if (hs->windows.find(windowName) != hs->windows.end()) {
                if (errorMsg) *errorMsg = "Window '" + windowName + "' already exists in session '" + sessionName + "'";
                return false;
            }
            assignedName = windowName;
        } else {
            while (hs->windows.find(std::to_string(hs->nextWindowIndex)) != hs->windows.end()) {
                hs->nextWindowIndex++;
            }
            assignedName = std::to_string(hs->nextWindowIndex++);
        }

        win = spawnWindowInstance(sessionName, assignedName, command, promptDetection, errorMsg);
        if (!win) {
            return false;
        }

        prevActive = hs->activeWindow;
        hs->windows[assignedName] = win;
        hs->windowOrder.push_back(assignedName);
        if (!detached) {
            hs->activeWindow = assignedName;
        }
    }

    if (outAssignedName) {
        *outAssignedName = assignedName;
    }

    if (!scriptPath.empty()) {
        ExpectResult res = executeInitScript(sessionName, win, scriptPath);
        if (res.error != AutoTermError::Success) {
            if (errorMsg) *errorMsg = res.message;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                auto it = sessions_.find(sessionName);
                if (it != sessions_.end()) {
                    HostedSession* hs = it->second.get();
                    hs->windows.erase(assignedName);
                    hs->windowOrder.erase(
                        std::remove(hs->windowOrder.begin(), hs->windowOrder.end(), assignedName),
                        hs->windowOrder.end());
                    if (!detached && hs->activeWindow == assignedName) {
                        if (!prevActive.empty() && hs->windows.count(prevActive)) {
                            hs->activeWindow = prevActive;
                        } else if (!hs->windowOrder.empty()) {
                            hs->activeWindow = hs->windowOrder.front();
                        }
                    }
                }
            }
            terminateWindow(win);
            return false;
        }
    }

    return true;
}

bool SessionManager::stopSession(const std::string& name, std::string* errorMsg) {
    std::unique_ptr<HostedSession> removed;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(name);
        if (it == sessions_.end()) {
            if (errorMsg) *errorMsg = "Session not found: " + name;
            return false;
        }
        removed = std::move(it->second);
        sessions_.erase(it);
    }

    if (removed) {
        for (const auto& wName : removed->windowOrder) {
            auto wIt = removed->windows.find(wName);
            if (wIt != removed->windows.end()) {
                terminateWindow(wIt->second);
            }
        }
        removed->windows.clear();
    }
    return true;
}

bool SessionManager::killWindow(const std::string& target, std::string* errorMsg, const std::string& windowOverride) {
    std::string sessName, winName;
    if (!resolveTargetNames(target, windowOverride, sessName, winName, errorMsg)) {
        return false;
    }

    std::shared_ptr<SessionWindow> doomed;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessName);
        if (it == sessions_.end()) {
            if (errorMsg) *errorMsg = "Session not found: " + sessName;
            return false;
        }
        HostedSession* hs = it->second.get();

        std::string targetWin = winName.empty() ? hs->activeWindow : winName;
        auto wIt = hs->windows.find(targetWin);
        if (wIt == hs->windows.end()) {
            if (errorMsg) *errorMsg = "Window not found: " + sessName + ":" + targetWin;
            return false;
        }

        doomed = wIt->second;
        hs->windows.erase(wIt);
        hs->windowOrder.erase(
            std::remove(hs->windowOrder.begin(), hs->windowOrder.end(), targetWin),
            hs->windowOrder.end());

        if (hs->windows.empty()) {
            sessions_.erase(it);
        } else if (hs->activeWindow == targetWin) {
            hs->activeWindow = hs->windowOrder.front();
        }
    }

    terminateWindow(doomed);
    return true;
}

bool SessionManager::selectWindow(const std::string& target, std::string* errorMsg, const std::string& windowOverride) {
    std::string sessName, winName;
    if (!resolveTargetNames(target, windowOverride, sessName, winName, errorMsg)) {
        return false;
    }
    if (winName.empty()) {
        if (errorMsg) *errorMsg = "Window name is required for selectWindow";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(sessName);
    if (it == sessions_.end()) {
        if (errorMsg) *errorMsg = "Session not found: " + sessName;
        return false;
    }
    if (it->second->windows.find(winName) == it->second->windows.end()) {
        if (errorMsg) *errorMsg = "Window not found: " + sessName + ":" + winName;
        return false;
    }
    it->second->activeWindow = winName;
    return true;
}

bool SessionManager::renameSession(const std::string& oldName, const std::string& newName, std::string* errorMsg) {
    if (!isValidSessionName(newName)) {
        if (errorMsg) *errorMsg = "Invalid new session name: must be alphanumeric, hyphen, or underscore";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(oldName);
    if (it == sessions_.end()) {
        if (errorMsg) *errorMsg = "Session not found: " + oldName;
        return false;
    }
    if (oldName == newName) {
        return true;
    }
    if (sessions_.find(newName) != sessions_.end()) {
        if (errorMsg) *errorMsg = "Session with name '" + newName + "' already exists";
        return false;
    }

    auto hs = std::move(it->second);
    sessions_.erase(it);
    hs->name = newName;
    sessions_[newName] = std::move(hs);
    return true;
}

bool SessionManager::renameWindow(const std::string& target, const std::string& newWindowName, std::string* errorMsg, const std::string& windowOverride) {
    if (!isValidWindowName(newWindowName)) {
        if (errorMsg) *errorMsg = "Invalid new window name: must be alphanumeric, hyphen, or underscore";
        return false;
    }

    std::string sessName, winName;
    if (!resolveTargetNames(target, windowOverride, sessName, winName, errorMsg)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(sessName);
    if (it == sessions_.end()) {
        if (errorMsg) *errorMsg = "Session not found: " + sessName;
        return false;
    }
    HostedSession* hs = it->second.get();

    std::string oldWin = winName.empty() ? hs->activeWindow : winName;
    auto wIt = hs->windows.find(oldWin);
    if (wIt == hs->windows.end()) {
        if (errorMsg) *errorMsg = "Window not found: " + sessName + ":" + oldWin;
        return false;
    }
    if (oldWin == newWindowName) {
        return true;
    }
    if (hs->windows.find(newWindowName) != hs->windows.end()) {
        if (errorMsg) *errorMsg = "Window '" + newWindowName + "' already exists in session '" + sessName + "'";
        return false;
    }

    auto win = wIt->second;
    hs->windows.erase(wIt);
    win->name = newWindowName;
    hs->windows[newWindowName] = win;

    for (auto& orderEntry : hs->windowOrder) {
        if (orderEntry == oldWin) {
            orderEntry = newWindowName;
            break;
        }
    }
    if (hs->activeWindow == oldWin) {
        hs->activeWindow = newWindowName;
    }
    return true;
}

void SessionManager::stopAllSessions() {
    std::vector<std::unique_ptr<HostedSession>> all;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        all.reserve(sessions_.size());
        for (auto& [name, hs] : sessions_) {
            all.push_back(std::move(hs));
        }
        sessions_.clear();
    }

    for (auto& hs : all) {
        if (!hs) continue;
        for (const auto& wName : hs->windowOrder) {
            auto wIt = hs->windows.find(wName);
            if (wIt != hs->windows.end()) {
                terminateWindow(wIt->second);
            }
        }
        hs->windows.clear();
    }
}

std::vector<SessionInfo> SessionManager::listSessions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<SessionInfo> list;
    auto now = std::chrono::steady_clock::now();

    for (const auto& [name, hs] : sessions_) {
        SessionInfo info;
        info.name = name;
        info.activeWindow = hs->activeWindow;
        info.uptimeSec = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(now - hs->startTime).count());

        bool anyRunning = false;
        for (const auto& wName : hs->windowOrder) {
            auto wIt = hs->windows.find(wName);
            if (wIt == hs->windows.end()) continue;
            const auto& win = wIt->second;

            WindowInfo wInfo;
            wInfo.name = win->name;
            wInfo.pid = win->pid;
            bool running = (win->session && win->session->isRunning());
            if (running) anyRunning = true;
            wInfo.status = running ? "running" : "stopped";
            wInfo.active = (win->name == hs->activeWindow);
            wInfo.uptimeSec = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::seconds>(now - win->startTime).count());
            wInfo.promptDetection = win->promptDetection;
            if (win->logger) {
                wInfo.logFile = win->logger->getFilePath();
            }
            info.windows.push_back(std::move(wInfo));
        }

        auto activeWin = hs->getActiveWindow();
        if (activeWin) {
            info.pid = activeWin->pid;
            if (activeWin->logger) {
                info.logFile = activeWin->logger->getFilePath();
            }
        }
        info.status = anyRunning ? "running" : "stopped";
        list.push_back(std::move(info));
    }
    return list;
}

std::vector<WindowInfo> SessionManager::listWindows(const std::string& sessionName, std::string* errorMsg) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<WindowInfo> list;
    auto it = sessions_.find(sessionName);
    if (it == sessions_.end()) {
        if (errorMsg) *errorMsg = "Session not found: " + sessionName;
        return list;
    }

    auto now = std::chrono::steady_clock::now();
    const auto& hs = it->second;
    for (const auto& wName : hs->windowOrder) {
        auto wIt = hs->windows.find(wName);
        if (wIt == hs->windows.end()) continue;
        const auto& win = wIt->second;

        WindowInfo wInfo;
        wInfo.name = win->name;
        wInfo.pid = win->pid;
        wInfo.status = (win->session && win->session->isRunning()) ? "running" : "stopped";
        wInfo.active = (win->name == hs->activeWindow);
        wInfo.uptimeSec = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(now - win->startTime).count());
        wInfo.promptDetection = win->promptDetection;
        if (win->logger) {
            wInfo.logFile = win->logger->getFilePath();
        }
        list.push_back(std::move(wInfo));
    }
    return list;
}

ExpectResult SessionManager::execCommand(const std::string& target, const std::string& command, const std::string& sentinel, uint32_t timeoutMs, const std::string& shell, const std::string& mode, uint32_t quietMs, const std::string& windowOverride) {
    std::string err;
    std::shared_ptr<SessionWindow> win = resolveWindow(target, nullptr, &err, windowOverride);
    if (!win) {
        return {AutoTermError::ProcessNotFound, err, 1, ""};
    }
    if (win->isClosed() || !win->session || !win->engine) {
        return {AutoTermError::ProcessNotFound, "Window is closed or invalid: " + win->name, 1, ""};
    }

    std::lock_guard<std::mutex> opLock(win->opMutex);

    // Drain any pending data from session to update recentOutput buffer
    std::string pending = win->session->readAvailable();
    std::string recentSnapshot;
    {
        std::lock_guard<std::mutex> outLock(win->outputMutex);
        if (!pending.empty()) {
            win->recentOutput.append(pending);
            if (win->recentOutput.size() > 4096) {
                win->recentOutput.erase(0, win->recentOutput.size() - 4096);
            }
        }
        recentSnapshot = win->recentOutput;
    }

    std::string effectiveMode = mode;
    if (effectiveMode == "default" || effectiveMode.empty()) {
        effectiveMode = win->promptDetection.empty() ? "quiescence" : win->promptDetection;
    }

    auto stripEchoedLine = [&](std::string& output) {
        while (!output.empty()) {
            size_t firstNl = output.find('\n');
            if (firstNl == std::string::npos) {
                if (output.find(command) != std::string::npos ||
                    output.find("__at_end") != std::string::npos ||
                    output.find("printf") != std::string::npos ||
                    output.find("133;D") != std::string::npos ||
                    output.find("[Console]::Write") != std::string::npos) {
                    output.clear();
                }
                break;
            }
            std::string firstLine = output.substr(0, firstNl);
            if (!firstLine.empty() && firstLine.back() == '\r') {
                firstLine.pop_back();
            }
            if (firstLine.find(command) != std::string::npos ||
                firstLine.find("__at_end") != std::string::npos ||
                firstLine.find("printf") != std::string::npos ||
                firstLine.find("133;D") != std::string::npos ||
                firstLine.find("[Console]::Write") != std::string::npos ||
                firstLine.empty()) {
                output = output.substr(firstNl + 1);
            } else {
                break;
            }
        }
        std::string normalized;
        normalized.reserve(output.size());
        for (size_t i = 0; i < output.size(); ++i) {
            if (output[i] == '\r' && i + 1 < output.size() && output[i + 1] == '\n') {
                continue;
            }
            normalized += output[i];
        }
        output = normalized;
    };

    if (effectiveMode == "quiescence") {
        win->engine->clearBuffer();
        win->engine->sendLine(command);

        MatchResult mr = win->engine->waitForQuiescence(quietMs > 0 ? quietMs : 200, timeoutMs);
        if (!mr.matched) {
            return {AutoTermError::Timeout, "Command execution timed out waiting for output quiescence", 124, win->engine->getBuffer()};
        }

        std::string clean = mr.beforeMatch;
        stripEchoedLine(clean);

        // Strip trailing prompt line if output ends with a prompt
        size_t lastNl = clean.find_last_of('\n');
        if (lastNl != std::string::npos) {
            std::string tail = clean.substr(lastNl + 1);
            std::string trimmedTail = tail;
            while (!trimmedTail.empty() && (trimmedTail.back() == ' ' || trimmedTail.back() == '\t')) {
                trimmedTail.pop_back();
            }
            if (!trimmedTail.empty()) {
                char lastC = trimmedTail.back();
                if (lastC == '#' || lastC == '$' || lastC == '%' || lastC == '>') {
                    clean = clean.substr(0, lastNl);
                }
            }
        }

        while (!clean.empty() && (clean.front() == '\r' || clean.front() == '\n')) {
            clean.erase(0, 1);
        }
        return {AutoTermError::Success, "", 0, clean};
    }

    // Sentinel Mode
    std::string token;
    std::string wrappedCmd = formatCommandWithSentinel(command, sentinel, &token, win->command, recentSnapshot, shell);

    win->engine->clearBuffer();
    win->engine->sendLine(wrappedCmd);

    if (!token.empty()) {
        std::regex tokRegex(token + R"((\d+)__)");
        MatchResult mr = win->engine->expect(tokRegex, timeoutMs);
        if (!mr.matched) {
            return {AutoTermError::Timeout, "Command execution timed out waiting for sentinel", 124, win->engine->getBuffer()};
        }
        int exitCode = mr.captures.size() >= 1 ? std::stoi(mr.captures[0]) : 0;
        std::string clean = mr.beforeMatch;
        clean = stripAnsi(clean);
        stripEchoedLine(clean);
        while (!clean.empty() && (clean.front() == '\r' || clean.front() == '\n')) {
            clean.erase(0, 1);
        }
        return {AutoTermError::Success, "", exitCode, clean};
    } else if (sentinel == "osc133") {
        win->engine->setAnsiStripping(false);
        std::regex oscRegex(R"(\x1b\](?:133|633);D;(\d+)(?:\x07|\x1b\\))");
        MatchResult mr = win->engine->expect(oscRegex, timeoutMs);
        win->engine->setAnsiStripping(true);
        if (!mr.matched) {
            return {AutoTermError::Timeout, "Command execution timed out waiting for OSC 133 sentinel", 124, win->engine->getBuffer()};
        }
        std::string raw = mr.beforeMatch;
        int exitCode = mr.captures.size() >= 1 ? std::stoi(mr.captures[0]) : 0;
        static const std::regex trailingOsc(R"(\x1b\](?:133|633);[AB](?:\x07|\x1b\\))");
        std::string clean = std::regex_replace(raw, trailingOsc, "");
        clean = stripAnsi(clean);
        stripEchoedLine(clean);
        while (!clean.empty() && (clean.front() == '\r' || clean.front() == '\n')) {
            clean.erase(0, 1);
        }
        return {AutoTermError::Success, "", exitCode, clean};
    } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        std::string out = win->engine->readAll();
        stripEchoedLine(out);
        return {AutoTermError::Success, "", 0, out};
    }
}

ExpectResult SessionManager::expectPattern(const std::string& target, const std::string& pattern, bool isRegex, uint32_t timeoutMs, const std::string& windowOverride) {
    std::string err;
    std::shared_ptr<SessionWindow> win = resolveWindow(target, nullptr, &err, windowOverride);
    if (!win) {
        return {AutoTermError::ProcessNotFound, err, 1, ""};
    }
    if (win->isClosed() || !win->session || !win->engine) {
        return {AutoTermError::ProcessNotFound, "Window is closed or invalid: " + win->name, 1, ""};
    }

    std::lock_guard<std::mutex> opLock(win->opMutex);
    MatchResult mr;
    if (isRegex) {
        try {
            std::regex re(pattern);
            mr = win->engine->expect(re, timeoutMs);
        } catch (const std::regex_error& e) {
            return {AutoTermError::InvalidArgument, std::string("Invalid regex pattern: ") + e.what(), 2, ""};
        }
    } else {
        mr = win->engine->expect(pattern, timeoutMs);
    }

    if (!mr.matched) {
        std::string msg = (mr.error == AutoTermError::Timeout)
            ? ("Timed out waiting for pattern: " + pattern)
            : ("EOF reached before matching pattern: " + pattern);
        return {mr.error, msg, (mr.error == AutoTermError::Timeout ? 124 : 1), mr.beforeMatch};
    }

    return {AutoTermError::Success, "", 0, mr.beforeMatch + mr.matchedText};
}

ExpectResult SessionManager::runScript(const std::string& target, const std::string& scriptPath, uint32_t timeoutMs, std::ostream* logStream, const std::string& windowOverride) {
    std::string err;
    std::string sessName;
    std::shared_ptr<SessionWindow> win = resolveWindow(target, &sessName, &err, windowOverride);
    if (!win) {
        return {AutoTermError::ProcessNotFound, err, 1, ""};
    }
    if (win->isClosed() || !win->session || !win->engine) {
        return {AutoTermError::ProcessNotFound, "Window is closed or invalid: " + win->name, 1, ""};
    }

    std::lock_guard<std::mutex> opLock(win->opMutex);

    if (scriptPath.size() > 4 && scriptPath.substr(scriptPath.size() - 4) == ".lua") {
        LuaScriptRunner runner;
        std::string loadErr;
        if (!runner.loadFile(scriptPath, &loadErr)) {
            return {AutoTermError::ScriptParseError, "Failed to load Lua script: " + loadErr, 1, ""};
        }
        runner.bindSessionHost(this, sessName, toLuaWindowRef(win));
        return runner.run(logStream, false);
    } else {
        ScriptRunner runner;
        std::string loadErr;
        if (!runner.loadFile(scriptPath, &loadErr)) {
            return {AutoTermError::ScriptParseError, "Failed to load YAML script: " + loadErr, 1, ""};
        }
        runner.bindSession(win->session.get(), win->engine);
        return runner.run(logStream, false);
    }
}

bool SessionManager::sendKeys(const std::string& target, const std::string& keys, std::string* errorMsg, const std::string& windowOverride) {
    std::shared_ptr<SessionWindow> win = resolveWindow(target, nullptr, errorMsg, windowOverride);
    if (!win) {
        return false;
    }
    if (win->isClosed() || !win->session) {
        if (errorMsg) *errorMsg = "Window is closed or invalid: " + win->name;
        return false;
    }

    // Intentionally does NOT lock win->opMutex so sendKeys (e.g., ^C) can interrupt a blocked exec/expect
    return win->session->sendInput(keys);
}

} // namespace autoterm
