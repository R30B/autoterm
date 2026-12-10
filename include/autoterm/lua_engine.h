#pragma once

#include "autoterm/types.h"
#include "autoterm/ipc.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <functional>
#include <iostream>
#include <atomic>

struct lua_State;

namespace autoterm {

class TerminalSession;
class ExpectEngine;

struct LuaWindowRef {
    std::string name;
    std::shared_ptr<TerminalSession> session;
    std::shared_ptr<ExpectEngine> engine;
    std::shared_ptr<std::atomic<bool>> closedFlag;
};

class SessionWindowHost {
public:
    virtual ~SessionWindowHost() = default;
    virtual bool luaNewWindow(const std::string& sessionName, const std::string& windowName, const std::string& command, const std::string& scriptPath, const std::string& promptDetection, bool detached, LuaWindowRef& outWindow, std::string& errOut) = 0;
    virtual bool luaGetWindow(const std::string& sessionName, const std::string& windowName, LuaWindowRef& outWindow, std::string& errOut) = 0;
    virtual bool luaSelectWindow(const std::string& sessionName, const std::string& windowName, LuaWindowRef& outWindow, std::string& errOut) = 0;
    virtual bool luaKillWindow(const std::string& sessionName, const std::string& windowName, std::string& errOut) = 0;
    virtual bool luaRenameWindow(const std::string& sessionName, const std::string& targetWindow, const std::string& newName, std::string& errOut) = 0;
    virtual std::vector<WindowInfo> luaListWindows(const std::string& sessionName, std::string& errOut) = 0;
};

class LuaScriptRunner {
public:
    LuaScriptRunner();
    ~LuaScriptRunner();

    // Non-copyable, movable
    LuaScriptRunner(const LuaScriptRunner&) = delete;
    LuaScriptRunner& operator=(const LuaScriptRunner&) = delete;
    LuaScriptRunner(LuaScriptRunner&& other) noexcept;
    LuaScriptRunner& operator=(LuaScriptRunner&& other) noexcept;

    // Loading & Execution
    bool loadFile(const std::string& filePath, std::string* errorMsg = nullptr);
    bool loadString(const std::string& scriptContent, std::string* errorMsg = nullptr);
    void bindSession(TerminalSession* session, std::shared_ptr<ExpectEngine> sharedEngine = nullptr);
    void bindSessionHost(SessionWindowHost* host, const std::string& sessionName, const LuaWindowRef& initialWindow);
    ExpectResult run(std::ostream* logStream = nullptr, bool debug = false);

    // Callbacks & Logging
    void setOutputCallback(std::function<void(const std::string&)> cb) { outputCallback_ = std::move(cb); }
    const std::function<void(const std::string&)>& getOutputCallback() const { return outputCallback_; }
    void setLogCallback(std::function<void(const std::string&)> cb) { logCallback_ = std::move(cb); }
    const std::function<void(const std::string&)>& getLogCallback() const { return logCallback_; }

    // Variable management (CLI --var overrides)
    void setVar(const std::string& key, const std::string& value);
    std::string getVar(const std::string& key) const;

    // Direct access to state (for testing / advanced embedding)
    lua_State* state() const { return L_; }
    const std::string& getLastError() const { return lastError_; }
    SessionWindowHost* windowHost() const { return windowHost_; }
    const std::string& hostedSessionName() const { return hostedSessionName_; }

private:
    void initLuaState();
    void closeLuaState();

    lua_State* L_ = nullptr;
    std::string scriptPath_;
    std::string scriptContent_;
    bool isString_ = false;
    std::string lastError_;
    std::unordered_map<std::string, std::string> vars_;
    TerminalSession* externalSession_ = nullptr;
    std::shared_ptr<ExpectEngine> sharedEngine_;
    SessionWindowHost* windowHost_ = nullptr;
    std::string hostedSessionName_;
    LuaWindowRef initialWindow_;
    std::function<void(const std::string&)> logCallback_;
    std::function<void(const std::string&)> outputCallback_;
};

} // namespace autoterm
