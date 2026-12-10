#pragma once

#include "autoterm/types.h"
#include "autoterm/session.h"
#include "autoterm/expect.h"
#include "autoterm/transcript.h"
#include "autoterm/ipc.h"
#include "autoterm/lua_engine.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <chrono>
#include <atomic>

namespace autoterm {

struct SentinelResult {
    bool found = false;
    int exitCode = 0;
    std::string cleanOutput;
};

enum class ShellDialect {
    Auto,
    PowerShell,
    Posix,
    Cmd
};

ShellDialect parseShellDialect(const std::string& str);
ShellDialect detectShellDialect(const std::string& buffer, const std::string& fallbackCommand = "");
SentinelResult parseSentinelOutput(const std::string& rawOutput, const std::string& sentinelType, const std::string& token = "");
std::string formatCommandWithSentinel(const std::string& command, const std::string& sentinelType, std::string* outToken = nullptr, const std::string& sessionCommand = "", const std::string& recentBuffer = "", const std::string& explicitShell = "auto");

struct SessionWindow {
    std::string name;
    std::shared_ptr<TerminalSession> session;
    std::shared_ptr<ExpectEngine> engine;
    std::unique_ptr<TranscriptLogger> logger;
    std::chrono::steady_clock::time_point startTime;
    std::string command;
    std::string promptDetection = "quiescence";
    int pid = 0;

    std::mutex outputMutex;
    std::string recentOutput;
    std::mutex opMutex; // Serializes synchronous exec/expect/run on this window only
    std::shared_ptr<std::atomic<bool>> closedFlag = std::make_shared<std::atomic<bool>>(false);

    bool isClosed() const { return closedFlag && closedFlag->load(); }
    void markClosed() { if (closedFlag) closedFlag->store(true); }
};

struct HostedSession {
    std::string name;
    std::chrono::steady_clock::time_point startTime;
    std::string activeWindow;
    uint32_t nextWindowIndex = 0;
    std::vector<std::string> windowOrder;
    std::unordered_map<std::string, std::shared_ptr<SessionWindow>> windows;

    std::shared_ptr<SessionWindow> getActiveWindow() const {
        auto it = windows.find(activeWindow);
        return (it != windows.end()) ? it->second : nullptr;
    }

    std::shared_ptr<SessionWindow> getWindow(const std::string& windowName) const {
        if (windowName.empty()) {
            return getActiveWindow();
        }
        auto it = windows.find(windowName);
        return (it != windows.end()) ? it->second : nullptr;
    }
};

class SessionManager : public SessionWindowHost {
public:
    explicit SessionManager(const std::string& logsDir = ".");
    ~SessionManager() override;

    // SessionWindowHost interface for cross-window Lua scripting
    bool luaNewWindow(const std::string& sessionName, const std::string& windowName, const std::string& command, const std::string& scriptPath, const std::string& promptDetection, bool detached, LuaWindowRef& outWindow, std::string& errOut) override;
    bool luaGetWindow(const std::string& sessionName, const std::string& windowName, LuaWindowRef& outWindow, std::string& errOut) override;
    bool luaSelectWindow(const std::string& sessionName, const std::string& windowName, LuaWindowRef& outWindow, std::string& errOut) override;
    bool luaKillWindow(const std::string& sessionName, const std::string& windowName, std::string& errOut) override;
    bool luaRenameWindow(const std::string& sessionName, const std::string& targetWindow, const std::string& newName, std::string& errOut) override;
    std::vector<WindowInfo> luaListWindows(const std::string& sessionName, std::string& errOut) override;

    // Session & Window Lifecycle
    bool createSession(const std::string& name, const std::string& command = "", const std::string& scriptPath = "", std::string* errorMsg = nullptr, const std::string& promptDetection = "quiescence", const std::string& windowName = "");
    bool newWindow(const std::string& sessionName, const std::string& windowName = "", const std::string& command = "", const std::string& scriptPath = "", std::string* errorMsg = nullptr, const std::string& promptDetection = "quiescence", bool detached = false, std::string* outAssignedName = nullptr);
    bool stopSession(const std::string& name, std::string* errorMsg = nullptr);
    bool killWindow(const std::string& target, std::string* errorMsg = nullptr, const std::string& windowOverride = "");
    bool selectWindow(const std::string& target, std::string* errorMsg = nullptr, const std::string& windowOverride = "");
    bool renameSession(const std::string& oldName, const std::string& newName, std::string* errorMsg = nullptr);
    bool renameWindow(const std::string& target, const std::string& newWindowName, std::string* errorMsg = nullptr, const std::string& windowOverride = "");
    void stopAllSessions();

    bool hasSession(const std::string& name) const;
    bool hasWindow(const std::string& target, const std::string& windowOverride = "") const;
    HostedSession* getSession(const std::string& name);
    std::shared_ptr<SessionWindow> resolveWindow(const std::string& target, std::string* outSessionName = nullptr, std::string* errorMsg = nullptr, const std::string& windowOverride = "");

    std::vector<SessionInfo> listSessions() const;
    std::vector<WindowInfo> listWindows(const std::string& sessionName, std::string* errorMsg = nullptr) const;

    // Window Execution & Interaction
    ExpectResult execCommand(const std::string& target, const std::string& command, const std::string& sentinel = "osc133", uint32_t timeoutMs = 30000, const std::string& shell = "auto", const std::string& mode = "default", uint32_t quietMs = 200, const std::string& windowOverride = "");
    ExpectResult expectPattern(const std::string& target, const std::string& pattern, bool isRegex = false, uint32_t timeoutMs = 30000, const std::string& windowOverride = "");
    ExpectResult runScript(const std::string& target, const std::string& scriptPath, uint32_t timeoutMs = 30000, std::ostream* logStream = nullptr, const std::string& windowOverride = "");
    bool sendKeys(const std::string& target, const std::string& keys, std::string* errorMsg = nullptr, const std::string& windowOverride = "");

    static bool isValidSessionName(const std::string& name);
    static bool isValidWindowName(const std::string& name);
    static bool parseTarget(const std::string& target, std::string& outSession, std::string& outWindow);

private:
    bool resolveTargetNames(const std::string& target, const std::string& windowOverride, std::string& outSession, std::string& outWindow, std::string* errorMsg = nullptr) const;
    std::shared_ptr<SessionWindow> spawnWindowInstance(const std::string& sessionName, const std::string& windowName, const std::string& command, const std::string& promptDetection, std::string* errorMsg);
    ExpectResult executeInitScript(const std::string& sessionName, const std::shared_ptr<SessionWindow>& win, const std::string& scriptPath);
    static void terminateWindow(const std::shared_ptr<SessionWindow>& win);
    static LuaWindowRef toLuaWindowRef(const std::shared_ptr<SessionWindow>& win);

    mutable std::mutex mutex_;
    std::string logsDir_;
    std::unordered_map<std::string, std::unique_ptr<HostedSession>> sessions_;
};

} // namespace autoterm
