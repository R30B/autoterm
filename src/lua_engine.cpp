#include "autoterm/lua_engine.h"
#include "autoterm/session.h"
#include "autoterm/expect.h"

extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}

#include <fstream>
#include <sstream>
#include <chrono>
#include <thread>
#include <cctype>
#include <regex>
#include <iostream>

namespace autoterm {

namespace {

const char* const AUTOTERM_SESSION_METATABLE = "autoterm.Session";
const char* const WINEXPECT_SESSION_METATABLE = AUTOTERM_SESSION_METATABLE;

struct LuaSessionWrapper {
    std::unique_ptr<ConPtySession> session;
    std::unique_ptr<ExpectEngine> engine;
    ConPtySession* nonOwningSession = nullptr;
    std::shared_ptr<TerminalSession> sharedSession;
    std::shared_ptr<ExpectEngine> sharedEngine;
    std::shared_ptr<std::atomic<bool>> closedFlag;
    std::unique_ptr<ExpectEngine> nonOwningEngine;
    std::string windowName;
    bool isDaemonWindow = false;
    bool closed = false;

    bool isClosed() const {
        return closed || (closedFlag && closedFlag->load());
    }

    ConPtySession* getSession() const {
        if (sharedSession) return sharedSession.get();
        return nonOwningSession ? nonOwningSession : session.get();
    }
    ExpectEngine* getEngine() const {
        if (sharedEngine) return sharedEngine.get();
        return nonOwningEngine ? nonOwningEngine.get() : engine.get();
    }
};

static LuaScriptRunner* getRunnerFromRegistry(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, "autoterm_runner");
    auto* runner = lua_islightuserdata(L, -1) ? static_cast<LuaScriptRunner*>(lua_touserdata(L, -1)) : nullptr;
    lua_pop(L, 1);
    return runner;
}

static void pushWindowUserdata(lua_State* L, const LuaWindowRef& ref) {
    void* ud = lua_newuserdatauv(L, sizeof(LuaSessionWrapper), 0);
    auto* wrapper = new (ud) LuaSessionWrapper();
    wrapper->sharedSession = ref.session;
    wrapper->sharedEngine = ref.engine;
    wrapper->closedFlag = ref.closedFlag;
    wrapper->windowName = ref.name;
    wrapper->isDaemonWindow = true;
    luaL_getmetatable(L, AUTOTERM_SESSION_METATABLE);
    lua_setmetatable(L, -2);
}

static void setActiveGlobalSessionFromRef(lua_State* L, const LuaWindowRef& ref) {
    pushWindowUserdata(L, ref);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "session");
    for (const char* modName : {"autoterm", "winexpect"}) {
        lua_getglobal(L, modName);
        if (lua_istable(L, -1)) {
            lua_pushvalue(L, -2);
            lua_setfield(L, -2, "session");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

static SessionWindowHost* requireHost(lua_State* L, const char* funcName, std::string& outSessName) {
    auto* runner = getRunnerFromRegistry(L);
    if (!runner || !runner->windowHost() || runner->hostedSessionName().empty()) {
        luaL_error(L, "%s requires an active hosted session (use 'autoterm session run')", funcName);
        return nullptr;
    }
    outSessName = runner->hostedSessionName();
    return runner->windowHost();
}

LuaSessionWrapper* checkSession(lua_State* L, int arg = 1) {
    void* ud = luaL_checkudata(L, arg, AUTOTERM_SESSION_METATABLE);
    luaL_argcheck(L, ud != nullptr, arg, "autoterm.Session expected");
    return static_cast<LuaSessionWrapper*>(ud);
}

int tracebackErrorHandler(lua_State* L) {
    const char* msg = lua_tostring(L, 1);
    luaL_traceback(L, L, msg, 1);
    return 1;
}

int l_autoterm_spawn(lua_State* L) {
    const char* cmd = luaL_checkstring(L, 1);
    std::string args;
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) {
        args = luaL_checkstring(L, 2);
    }

    void* ud = lua_newuserdatauv(L, sizeof(LuaSessionWrapper), 0);
    auto* wrapper = new (ud) LuaSessionWrapper();

    try {
        wrapper->session = std::make_unique<ConPtySession>(cmd, args);
        if (!wrapper->session->isValid()) {
            std::string errStr = "Failed to spawn process '" + std::string(cmd) + "'";
            return luaL_error(L, "%s", errStr.c_str());
        }

        // Attach runner's output callback (for --verbose real-time console streaming)
        lua_getfield(L, LUA_REGISTRYINDEX, "autoterm_runner");
        if (lua_islightuserdata(L, -1)) {
            auto* runner = static_cast<LuaScriptRunner*>(lua_touserdata(L, -1));
            if (runner && runner->getOutputCallback()) {
                wrapper->session->setOutputCallback(runner->getOutputCallback());
            }
        }
        lua_pop(L, 1);

        wrapper->engine = std::make_unique<ExpectEngine>(*wrapper->session);
    } catch (const std::exception& e) {
        return luaL_error(L, "Exception while spawning process: %s", e.what());
    }

    luaL_getmetatable(L, AUTOTERM_SESSION_METATABLE);
    lua_setmetatable(L, -2);
    return 1;
}

int l_autoterm_sleep(lua_State* L) {
    lua_Integer ms = luaL_checkinteger(L, 1);
    if (ms > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
    return 0;
}

int l_autoterm_log(lua_State* L) {
    const char* msg = luaL_optstring(L, 1, "");
    lua_getfield(L, LUA_REGISTRYINDEX, "autoterm_runner");
    if (lua_islightuserdata(L, -1)) {
        auto* runner = static_cast<LuaScriptRunner*>(lua_touserdata(L, -1));
        if (runner && runner->getLogCallback()) {
            runner->getLogCallback()(msg);
        }
    }
    lua_pop(L, 1);
    return 0;
}

int executeExpect(lua_State* L, bool raiseError) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->isClosed() || !wrapper->getSession() || !wrapper->getEngine()) {
        return luaL_error(L, "session is closed or invalid");
    }

    uint32_t timeoutMs = 30000;
    if (lua_gettop(L) >= 3 && (lua_isinteger(L, 3) || lua_isnumber(L, 3))) {
        timeoutMs = static_cast<uint32_t>(lua_tointeger(L, 3));
    }

    MatchResult result;

    if (lua_istable(L, 2)) {
        std::vector<std::string> patterns;
        lua_Integer len = luaL_len(L, 2);
        for (lua_Integer i = 1; i <= len; ++i) {
            lua_geti(L, 2, i);
            if (lua_isstring(L, -1)) {
                patterns.push_back(lua_tostring(L, -1));
            }
            lua_pop(L, 1);
        }

        result = wrapper->getEngine()->expect(patterns, timeoutMs);
        if (!result.matched) {
            if (!raiseError) {
                lua_pushnil(L);
                if (result.error == AutoTermError::Timeout) {
                    lua_pushstring(L, "timeout");
                } else if (result.error == AutoTermError::Eof) {
                    lua_pushstring(L, "eof");
                } else {
                    lua_pushstring(L, "error");
                }
                return 2;
            }
            if (result.error == AutoTermError::Timeout) {
                return luaL_error(L, "autoterm timeout: none of the %d patterns matched within %d ms",
                                  static_cast<int>(patterns.size()), static_cast<int>(timeoutMs));
            } else if (result.error == AutoTermError::Eof) {
                return luaL_error(L, "autoterm eof: process terminated before any pattern matched");
            } else {
                return luaL_error(L, "autoterm error during expect: %d", static_cast<int>(result.error));
            }
        }

        lua_pushlstring(L, result.matchedText.data(), result.matchedText.size());
        lua_pushinteger(L, result.matchIndex + 1); // 1-based index
        lua_newtable(L);
        return 3;
    } else if (lua_isstring(L, 2)) {
        std::string pattern = lua_tostring(L, 2);

        bool forceRegex = false;
        if (lua_gettop(L) >= 4 && lua_isboolean(L, 4)) {
            forceRegex = lua_toboolean(L, 4);
        }

        if (forceRegex) {
            try {
                std::regex reg(pattern);
                result = wrapper->getEngine()->expect(reg, timeoutMs);
            } catch (const std::regex_error&) {
                return luaL_error(L, "invalid regular expression pattern: %s", pattern.c_str());
            }
        } else {
            result = wrapper->getEngine()->expect(pattern, timeoutMs);
        }

        if (!result.matched) {
            if (!raiseError) {
                lua_pushnil(L);
                if (result.error == AutoTermError::Timeout) {
                    lua_pushstring(L, "timeout");
                } else if (result.error == AutoTermError::Eof) {
                    lua_pushstring(L, "eof");
                } else {
                    lua_pushstring(L, "error");
                }
                return 2;
            }
            if (result.error == AutoTermError::Timeout) {
                return luaL_error(L, "autoterm timeout: pattern '%s' not found within %d ms", pattern.c_str(), static_cast<int>(timeoutMs));
            } else if (result.error == AutoTermError::Eof) {
                return luaL_error(L, "autoterm eof: process terminated before pattern '%s' was matched", pattern.c_str());
            } else {
                return luaL_error(L, "autoterm error during expect: %d", static_cast<int>(result.error));
            }
        }

        lua_pushlstring(L, result.matchedText.data(), result.matchedText.size());
        lua_pushinteger(L, 1);
        lua_newtable(L);
        for (size_t i = 0; i < result.captures.size(); ++i) {
            lua_pushlstring(L, result.captures[i].data(), result.captures[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 3;
    } else {
        return luaL_error(L, "expect expects pattern string or table of strings as argument 1");
    }
}

int l_session_expect(lua_State* L) {
    return executeExpect(L, true);
}

int l_session_try_expect(lua_State* L) {
    return executeExpect(L, false);
}

int l_session_send(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->isClosed() || !wrapper->getSession() || !wrapper->getEngine()) {
        return luaL_error(L, "session is closed or invalid");
    }
    const char* text = luaL_checkstring(L, 2);
    bool ok = wrapper->getEngine()->send(text);
    lua_pushboolean(L, ok);
    return 1;
}

int l_session_sendline(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->isClosed() || !wrapper->getSession() || !wrapper->getEngine()) {
        return luaL_error(L, "session is closed or invalid");
    }
    const char* text = luaL_optstring(L, 2, "");
    bool ok = wrapper->getEngine()->sendLine(text);
    lua_pushboolean(L, ok);
    return 1;
}

int l_session_sendcontrol(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->isClosed() || !wrapper->getSession() || !wrapper->getEngine()) {
        return luaL_error(L, "session is closed or invalid");
    }
    char c = 0;
    if (lua_isinteger(L, 2)) {
        c = static_cast<char>(lua_tointeger(L, 2));
    } else if (lua_isstring(L, 2)) {
        const char* str = lua_tostring(L, 2);
        if (str && str[0] != '\0') {
            c = str[0];
        }
    }
    if (c == 0) {
        return luaL_error(L, "sendcontrol expects character or ascii code");
    }
    bool ok = wrapper->getEngine()->sendControl(c);
    lua_pushboolean(L, ok);
    return 1;
}

int l_session_sleep(lua_State* L) {
    lua_Integer ms = luaL_checkinteger(L, 2);
    if (ms > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
    lua_pushboolean(L, true);
    return 1;
}

int l_session_readall(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->isClosed() || !wrapper->getSession() || !wrapper->getEngine()) {
        return luaL_error(L, "session is closed or invalid");
    }
    std::string data = wrapper->getEngine()->readAll();
    lua_pushlstring(L, data.data(), data.size());
    return 1;
}

int l_session_is_running(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->closed || !wrapper->getSession()) {
        lua_pushboolean(L, false);
        return 1;
    }
    lua_pushboolean(L, wrapper->getSession()->isRunning());
    return 1;
}

int l_session_exit_code(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->closed || !wrapper->getSession()) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, wrapper->getSession()->exitCode());
    return 1;
}

int l_session_close(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (!wrapper->closed) {
        if (!wrapper->isDaemonWindow && wrapper->session) {
            wrapper->session->terminate();
        }
        wrapper->closed = true;
    }
    lua_pushboolean(L, true);
    return 1;
}

int l_session_interact(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->isClosed() || !wrapper->getSession() || !wrapper->getEngine()) {
        return luaL_error(L, "session is closed or invalid");
    }

    InteractOptions options;
    options.escapeChar = 0x1D; // Default: Ctrl+]
    options.noticeMessage = "";
    options.detachMessage = "";

    if (lua_gettop(L) >= 2 && lua_istable(L, 2)) {
        lua_getfield(L, 2, "escape");
        if (lua_isstring(L, -1)) {
            std::string esc = lua_tostring(L, -1);
            if (esc.size() == 1) {
                options.escapeChar = esc[0];
            } else if (esc.size() == 2 && esc[0] == '^') {
                options.escapeChar = static_cast<char>(std::toupper(esc[1]) - '@');
            } else if (esc == "^]") {
                options.escapeChar = 0x1D;
            } else if (esc == "^\\") {
                options.escapeChar = 0x1C;
            } else if (esc == "^e" || esc == "^E") {
                options.escapeChar = 0x05;
            }
        } else if (lua_isinteger(L, -1)) {
            options.escapeChar = static_cast<char>(lua_tointeger(L, -1));
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "notice");
        if (lua_isstring(L, -1)) {
            options.noticeMessage = lua_tostring(L, -1);
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "detach");
        if (lua_isstring(L, -1)) {
            options.detachMessage = lua_tostring(L, -1);
        }
        lua_pop(L, 1);
    }

    ExpectResult res = wrapper->getEngine()->interact(options);
    lua_pushboolean(L, res.error == AutoTermError::Success);
    return 1;
}

int l_session_resize(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->closed || !wrapper->getSession()) {
        return luaL_error(L, "session is closed or invalid");
    }
    lua_Integer cols = luaL_checkinteger(L, 2);
    lua_Integer rows = luaL_checkinteger(L, 3);
    if (cols <= 0 || rows <= 0) {
        return luaL_error(L, "cols and rows must be positive integers");
    }
    bool ok = wrapper->getSession()->resize(static_cast<uint16_t>(cols), static_cast<uint16_t>(rows));
    lua_pushboolean(L, ok);
    return 1;
}

int l_session_gc(lua_State* L) {
    auto* wrapper = static_cast<LuaSessionWrapper*>(luaL_checkudata(L, 1, AUTOTERM_SESSION_METATABLE));
    if (wrapper) {
        if (!wrapper->isDaemonWindow && !wrapper->closed && wrapper->session) {
            wrapper->session->terminate();
            wrapper->closed = true;
        }
        wrapper->~LuaSessionWrapper();
    }
    return 0;
}

int l_session_tostring(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    std::string str = "autoterm.Session(";
    ConPtySession* sess = wrapper->getSession();
    if (wrapper->isClosed() || !sess) {
        str += "closed)";
    } else {
        if (!wrapper->windowName.empty()) {
            str += "window=" + wrapper->windowName + ", ";
        }
        str += "pid=" + std::to_string(sess->getProcessId());
        str += ", running=" + std::string(sess->isRunning() ? "true" : "false") + ")";
    }
    lua_pushlstring(L, str.data(), str.size());
    return 1;
}

int executeWaitQuiescence(lua_State* L, bool raiseError) {
    auto* wrapper = checkSession(L, 1);
    if (wrapper->isClosed() || !wrapper->getSession() || !wrapper->getEngine()) {
        return luaL_error(L, "session is closed or invalid");
    }
    uint32_t quietMs = 200;
    uint32_t timeoutMs = 30000;
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) {
        quietMs = static_cast<uint32_t>(luaL_checkinteger(L, 2));
    }
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3)) {
        timeoutMs = static_cast<uint32_t>(luaL_checkinteger(L, 3));
    }

    MatchResult res = wrapper->getEngine()->waitForQuiescence(quietMs, timeoutMs);
    if (!res.matched) {
        if (!raiseError) {
            lua_pushnil(L);
            lua_pushstring(L, res.error == AutoTermError::Timeout ? "timeout" : "error");
            return 2;
        }
        return luaL_error(L, "autoterm wait_quiescence timed out after %d ms", static_cast<int>(timeoutMs));
    }
    wrapper->getEngine()->clearBuffer();
    lua_pushlstring(L, res.beforeMatch.data(), res.beforeMatch.size());
    return 1;
}

int l_session_wait_quiescence(lua_State* L) {
    return executeWaitQuiescence(L, true);
}

int l_session_try_wait_quiescence(lua_State* L) {
    return executeWaitQuiescence(L, false);
}

int l_session_window_name(lua_State* L) {
    auto* wrapper = checkSession(L, 1);
    lua_pushlstring(L, wrapper->windowName.data(), wrapper->windowName.size());
    return 1;
}

int l_autoterm_new_window(lua_State* L) {
    std::string sessName;
    auto* host = requireHost(L, "autoterm.new_window", sessName);

    std::string winName;
    std::string command;
    std::string scriptPath;
    std::string promptDetection = "quiescence";
    bool detached = false;

    if (lua_gettop(L) >= 1 && !lua_isnil(L, 1)) {
        if (lua_isstring(L, 1)) {
            winName = lua_tostring(L, 1);
        } else if (lua_istable(L, 1)) {
            auto readStr = [&](const char* key, std::string& dst) {
                lua_getfield(L, 1, key);
                if (lua_isstring(L, -1)) dst = lua_tostring(L, -1);
                lua_pop(L, 1);
            };
            readStr("name", winName);
            readStr("command", command);
            readStr("script", scriptPath);
            readStr("prompt_detection", promptDetection);
            lua_getfield(L, 1, "detached");
            if (lua_isboolean(L, -1)) detached = lua_toboolean(L, -1);
            lua_pop(L, 1);
        } else {
            return luaL_error(L, "autoterm.new_window expects string name, options table, or nil");
        }
    }

    LuaWindowRef ref;
    std::string err;
    if (!host->luaNewWindow(sessName, winName, command, scriptPath, promptDetection, detached, ref, err)) {
        return luaL_error(L, "autoterm.new_window failed: %s", err.c_str());
    }

    pushWindowUserdata(L, ref);
    return 1;
}

int l_autoterm_window(lua_State* L) {
    std::string sessName;
    auto* host = requireHost(L, "autoterm.window", sessName);
    std::string winName = luaL_optstring(L, 1, "");

    LuaWindowRef ref;
    std::string err;
    if (!host->luaGetWindow(sessName, winName, ref, err)) {
        return luaL_error(L, "autoterm.window failed: %s", err.c_str());
    }
    pushWindowUserdata(L, ref);
    return 1;
}

int l_autoterm_select_window(lua_State* L) {
    std::string sessName;
    auto* host = requireHost(L, "autoterm.select_window", sessName);
    const char* winName = luaL_checkstring(L, 1);

    LuaWindowRef ref;
    std::string err;
    if (!host->luaSelectWindow(sessName, winName, ref, err)) {
        return luaL_error(L, "autoterm.select_window failed: %s", err.c_str());
    }
    setActiveGlobalSessionFromRef(L, ref);
    pushWindowUserdata(L, ref);
    return 1;
}

int l_autoterm_kill_window(lua_State* L) {
    std::string sessName;
    auto* host = requireHost(L, "autoterm.kill_window", sessName);
    std::string winName = luaL_optstring(L, 1, "");

    std::string err;
    if (!host->luaKillWindow(sessName, winName, err)) {
        return luaL_error(L, "autoterm.kill_window failed: %s", err.c_str());
    }
    lua_pushboolean(L, true);
    return 1;
}

int l_autoterm_rename_window(lua_State* L) {
    std::string sessName;
    auto* host = requireHost(L, "autoterm.rename_window", sessName);
    std::string targetWin;
    std::string newName;
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) {
        targetWin = luaL_checkstring(L, 1);
        newName = luaL_checkstring(L, 2);
    } else {
        newName = luaL_checkstring(L, 1);
    }

    std::string err;
    if (!host->luaRenameWindow(sessName, targetWin, newName, err)) {
        return luaL_error(L, "autoterm.rename_window failed: %s", err.c_str());
    }
    lua_pushboolean(L, true);
    return 1;
}

int l_autoterm_list_windows(lua_State* L) {
    std::string sessName;
    auto* host = requireHost(L, "autoterm.list_windows", sessName);

    std::string err;
    std::vector<WindowInfo> windows = host->luaListWindows(sessName, err);
    if (!err.empty()) {
        return luaL_error(L, "autoterm.list_windows failed: %s", err.c_str());
    }

    lua_newtable(L);
    for (size_t i = 0; i < windows.size(); ++i) {
        const auto& w = windows[i];
        lua_newtable(L);

        lua_pushlstring(L, w.name.data(), w.name.size());
        lua_setfield(L, -2, "name");

        lua_pushinteger(L, w.pid);
        lua_setfield(L, -2, "pid");

        lua_pushlstring(L, w.status.data(), w.status.size());
        lua_setfield(L, -2, "status");

        lua_pushboolean(L, w.status == "running");
        lua_setfield(L, -2, "running");

        lua_pushboolean(L, w.active);
        lua_setfield(L, -2, "active");

        lua_pushinteger(L, static_cast<lua_Integer>(w.uptimeSec));
        lua_setfield(L, -2, "uptime_sec");

        lua_pushlstring(L, w.promptDetection.data(), w.promptDetection.size());
        lua_setfield(L, -2, "prompt_detection");

        lua_pushlstring(L, w.logFile.data(), w.logFile.size());
        lua_setfield(L, -2, "log_file");

        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

const luaL_Reg session_methods[] = {
    {"expect", l_session_expect},
    {"try_expect", l_session_try_expect},
    {"wait_quiescence", l_session_wait_quiescence},
    {"try_wait_quiescence", l_session_try_wait_quiescence},
    {"send", l_session_send},
    {"sendline", l_session_sendline},
    {"send_line", l_session_sendline},
    {"sendcontrol", l_session_sendcontrol},
    {"send_control", l_session_sendcontrol},
    {"sleep", l_session_sleep},
    {"readall", l_session_readall},
    {"read_all", l_session_readall},
    {"is_running", l_session_is_running},
    {"exit_code", l_session_exit_code},
    {"close", l_session_close},
    {"interact", l_session_interact},
    {"resize", l_session_resize},
    {"window_name", l_session_window_name},
    {nullptr, nullptr}
};

const luaL_Reg autoterm_funcs[] = {
    {"spawn", l_autoterm_spawn},
    {"sleep", l_autoterm_sleep},
    {"log", l_autoterm_log},
    {"new_window", l_autoterm_new_window},
    {"window", l_autoterm_window},
    {"select_window", l_autoterm_select_window},
    {"kill_window", l_autoterm_kill_window},
    {"rename_window", l_autoterm_rename_window},
    {"list_windows", l_autoterm_list_windows},
    {nullptr, nullptr}
};

int luaopen_autoterm(lua_State* L) {
    luaL_newmetatable(L, AUTOTERM_SESSION_METATABLE);
    lua_pushstring(L, "__index");
    lua_pushvalue(L, -2);
    lua_settable(L, -3);

    lua_pushstring(L, "__gc");
    lua_pushcfunction(L, l_session_gc);
    lua_settable(L, -3);

    lua_pushstring(L, "__tostring");
    lua_pushcfunction(L, l_session_tostring);
    lua_settable(L, -3);

    luaL_setfuncs(L, session_methods, 0);
    lua_pop(L, 1);

    luaL_newlib(L, autoterm_funcs);
    lua_pushstring(L, AUTOTERM_VERSION);
    lua_setfield(L, -2, "version");

    return 1;
}

} // namespace

LuaScriptRunner::LuaScriptRunner() {
    initLuaState();
}

LuaScriptRunner::~LuaScriptRunner() {
    closeLuaState();
}

LuaScriptRunner::LuaScriptRunner(LuaScriptRunner&& other) noexcept
    : L_(other.L_),
      scriptPath_(std::move(other.scriptPath_)),
      scriptContent_(std::move(other.scriptContent_)),
      isString_(other.isString_),
      lastError_(std::move(other.lastError_)),
      logCallback_(std::move(other.logCallback_)),
      outputCallback_(std::move(other.outputCallback_)) {
    other.L_ = nullptr;
}

LuaScriptRunner& LuaScriptRunner::operator=(LuaScriptRunner&& other) noexcept {
    if (this != &other) {
        closeLuaState();
        L_ = other.L_;
        scriptPath_ = std::move(other.scriptPath_);
        scriptContent_ = std::move(other.scriptContent_);
        isString_ = other.isString_;
        lastError_ = std::move(other.lastError_);
        logCallback_ = std::move(other.logCallback_);
        outputCallback_ = std::move(other.outputCallback_);
        other.L_ = nullptr;
    }
    return *this;
}

void LuaScriptRunner::initLuaState() {
    if (L_) {
        closeLuaState();
    }
    L_ = luaL_newstate();
    if (!L_) {
        throw std::runtime_error("Failed to allocate Lua state");
    }
    luaL_openlibs(L_);

    // Associate this runner with the Lua state registry
    lua_pushlightuserdata(L_, this);
    lua_setfield(L_, LUA_REGISTRYINDEX, "autoterm_runner");

    // Open autoterm module
    luaopen_autoterm(L_);

    // Register as global variable 'autoterm' and alias 'winexpect'
    lua_pushvalue(L_, -1);
    lua_setglobal(L_, "autoterm");
    lua_pushvalue(L_, -1);
    lua_setglobal(L_, "winexpect");

    // Also register in package.loaded["autoterm"] & package.loaded["winexpect"]
    lua_getglobal(L_, "package");
    lua_getfield(L_, -1, "loaded");
    lua_pushvalue(L_, -3);
    lua_setfield(L_, -2, "autoterm");
    lua_pushvalue(L_, -3);
    lua_setfield(L_, -2, "winexpect");
    lua_pop(L_, 2); // pop loaded and package tables

    // Create autoterm.vars table and populate with existing vars
    lua_newtable(L_);
    for (const auto& [k, v] : vars_) {
        lua_pushlstring(L_, v.data(), v.size());
        lua_setfield(L_, -2, k.c_str());
    }
    lua_setfield(L_, -2, "vars");

    if (windowHost_ && initialWindow_.session) {
        setActiveGlobalSessionFromRef(L_, initialWindow_);
    } else if (externalSession_) {
        LuaWindowRef ref;
        ref.session.reset();
        void* ud = lua_newuserdatauv(L_, sizeof(LuaSessionWrapper), 0);
        auto* wrapper = new (ud) LuaSessionWrapper();
        wrapper->nonOwningSession = externalSession_;
        wrapper->isDaemonWindow = true;
        if (sharedEngine_) {
            wrapper->sharedEngine = sharedEngine_;
        } else {
            wrapper->nonOwningEngine = std::make_unique<ExpectEngine>(*externalSession_);
        }
        luaL_getmetatable(L_, AUTOTERM_SESSION_METATABLE);
        lua_setmetatable(L_, -2);

        // Expose as global 'session' and 'autoterm.session'
        lua_pushvalue(L_, -1);
        lua_setglobal(L_, "session");
        lua_setfield(L_, -2, "session");
    }

    lua_pop(L_, 1); // pop module table
}

void LuaScriptRunner::bindSession(TerminalSession* session, std::shared_ptr<ExpectEngine> sharedEngine) {
    externalSession_ = session;
    sharedEngine_ = std::move(sharedEngine);
    windowHost_ = nullptr;
    hostedSessionName_.clear();
    initialWindow_ = {};
    if (L_ && externalSession_) {
        void* ud = lua_newuserdatauv(L_, sizeof(LuaSessionWrapper), 0);
        auto* wrapper = new (ud) LuaSessionWrapper();
        wrapper->nonOwningSession = externalSession_;
        wrapper->isDaemonWindow = true;
        if (sharedEngine_) {
            wrapper->sharedEngine = sharedEngine_;
        } else {
            wrapper->nonOwningEngine = std::make_unique<ExpectEngine>(*externalSession_);
        }
        luaL_getmetatable(L_, AUTOTERM_SESSION_METATABLE);
        lua_setmetatable(L_, -2);

        // Expose as global 'session'
        lua_pushvalue(L_, -1);
        lua_setglobal(L_, "session");

        // Expose as autoterm.session
        lua_getglobal(L_, "autoterm");
        if (lua_istable(L_, -1)) {
            lua_pushvalue(L_, -2);
            lua_setfield(L_, -2, "session");
        }
        lua_pop(L_, 1); // pop autoterm table

        lua_pop(L_, 1); // pop userdata
    }
}

void LuaScriptRunner::bindSessionHost(SessionWindowHost* host, const std::string& sessionName, const LuaWindowRef& initialWindow) {
    windowHost_ = host;
    hostedSessionName_ = sessionName;
    initialWindow_ = initialWindow;
    externalSession_ = initialWindow.session.get();
    sharedEngine_ = initialWindow.engine;
    if (L_ && initialWindow.session) {
        setActiveGlobalSessionFromRef(L_, initialWindow);
    }
}

void LuaScriptRunner::setVar(const std::string& key, const std::string& value) {
    vars_[key] = value;
    if (L_) {
        for (const char* modName : {"autoterm", "winexpect"}) {
            lua_getglobal(L_, modName);
            if (lua_istable(L_, -1)) {
                lua_getfield(L_, -1, "vars");
                if (!lua_istable(L_, -1)) {
                    lua_pop(L_, 1);
                    lua_newtable(L_);
                    lua_pushvalue(L_, -1);
                    lua_setfield(L_, -3, "vars");
                }
                lua_pushlstring(L_, value.data(), value.size());
                lua_setfield(L_, -2, key.c_str());
                lua_pop(L_, 1); // pop vars table
            }
            lua_pop(L_, 1); // pop module table
        }
    }
}

std::string LuaScriptRunner::getVar(const std::string& key) const {
    auto it = vars_.find(key);
    if (it != vars_.end()) {
        return it->second;
    }
    return "";
}

void LuaScriptRunner::closeLuaState() {
    if (L_) {
        lua_close(L_);
        L_ = nullptr;
    }
}

bool LuaScriptRunner::loadFile(const std::string& filePath, std::string* errorMsg) {
    std::ifstream file(filePath);
    if (!file.is_open()) {
        lastError_ = "Cannot open Lua script file: " + filePath;
        if (errorMsg) *errorMsg = lastError_;
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    scriptContent_ = buffer.str();
    scriptPath_ = filePath;
    isString_ = false;

    // Check syntax without executing
    int status = luaL_loadbuffer(L_, scriptContent_.c_str(), scriptContent_.size(), scriptPath_.c_str());
    if (status != LUA_OK) {
        lastError_ = lua_tostring(L_, -1);
        lua_pop(L_, 1);
        if (errorMsg) *errorMsg = lastError_;
        return false;
    }
    lua_pop(L_, 1); // pop compiled chunk
    return true;
}

bool LuaScriptRunner::loadString(const std::string& scriptContent, std::string* errorMsg) {
    scriptContent_ = scriptContent;
    scriptPath_ = "=(string)";
    isString_ = true;

    int status = luaL_loadbuffer(L_, scriptContent_.c_str(), scriptContent_.size(), scriptPath_.c_str());
    if (status != LUA_OK) {
        lastError_ = lua_tostring(L_, -1);
        lua_pop(L_, 1);
        if (errorMsg) *errorMsg = lastError_;
        return false;
    }
    lua_pop(L_, 1); // pop compiled chunk
    return true;
}

ExpectResult LuaScriptRunner::run(std::ostream* logStream, bool debug) {
    ExpectResult result;
    if (scriptContent_.empty()) {
        result.error = AutoTermError::ScriptParseError;
        result.message = "No script content loaded";
        return result;
    }

    // Associate this runner with the Lua state registry
    lua_pushlightuserdata(L_, this);
    lua_setfield(L_, LUA_REGISTRYINDEX, "autoterm_runner");

    lua_pushcfunction(L_, tracebackErrorHandler);
    int errHandlerIdx = lua_gettop(L_);

    int loadStatus = luaL_loadbuffer(L_, scriptContent_.c_str(), scriptContent_.size(), scriptPath_.c_str());
    if (loadStatus != LUA_OK) {
        result.error = AutoTermError::ScriptParseError;
        result.message = lua_tostring(L_, -1);
        lua_pop(L_, 2);
        if (logStream) *logStream << result.message << std::endl;
        return result;
    }

    if (debug && logStream) {
        *logStream << "[DEBUG] Executing Lua script: " << scriptPath_ << std::endl;
    }

    int pcallStatus = lua_pcall(L_, 0, LUA_MULTRET, errHandlerIdx);
    if (pcallStatus != LUA_OK) {
        result.error = AutoTermError::Unknown;
        result.message = lua_tostring(L_, -1);
        result.exitCode = 1;
        lua_pop(L_, 2);
        if (logStream) *logStream << result.message << std::endl;
        return result;
    }

    lua_pop(L_, 1); // pop error handler
    result.error = AutoTermError::Success;
    result.exitCode = 0;
    result.message = "Lua script executed successfully";
    return result;
}

} // namespace autoterm
