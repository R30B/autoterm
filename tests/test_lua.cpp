#include <gtest/gtest.h>
#include "autoterm/lua_engine.h"
#include <string>
#include <sstream>

using namespace autoterm;

static std::string adaptLuaScript(std::string script) {
#ifndef _WIN32
    size_t pos = 0;
    while ((pos = script.find("\"cmd.exe\"", pos)) != std::string::npos) {
        script.replace(pos, 9, "\"sh -i\"");
        pos += 7;
    }
    pos = 0;
    while ((pos = script.find("\">\"", pos)) != std::string::npos) {
        script.replace(pos, 3, "\"$\"");
        pos += 3;
    }
#endif
    return script;
}

// ─── Task 2.1: LuaScriptRunner Lifecycle & Basic Execution ───────────────────

TEST(LuaTest, BasicArithmeticAndString) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local a = 10
        local b = 25
        assert(a + b == 35, "arithmetic check failed")
        local msg = "hello " .. "world"
        assert(msg == "hello world", "string concat failed")
    )lua";

    std::string err;
    EXPECT_TRUE(runner.loadString(script, &err)) << err;
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success);
    EXPECT_EQ(result.exitCode, 0);
}

TEST(LuaTest, StandardLibrariesLoaded) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        assert(type(math.sqrt) == "function")
        assert(math.sqrt(16) == 4)
        assert(type(string.upper) == "function")
        assert(string.upper("lua") == "LUA")
        assert(type(table.concat) == "function")
        assert(table.concat({"a", "b", "c"}, "-") == "a-b-c")
        assert(type(os.time) == "function")
    )lua";

    EXPECT_TRUE(runner.loadString(script));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success);
}

TEST(LuaTest, SyntaxErrorDetection) {
    LuaScriptRunner runner;
    std::string badScript = "function broken( { not valid syntax";
    std::string err;
    EXPECT_FALSE(runner.loadString(badScript, &err));
    EXPECT_FALSE(err.empty());
}

TEST(LuaTest, RuntimeErrorTraceback) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local function bar()
            error("something went wrong inside bar")
        end
        local function foo()
            bar()
        end
        foo()
    )lua";

    EXPECT_TRUE(runner.loadString(script));
    std::stringstream logStream;
    ExpectResult result = runner.run(&logStream);
    EXPECT_NE(result.error, AutoTermError::Success);
    EXPECT_NE(result.exitCode, 0);
    EXPECT_NE(result.message.find("something went wrong inside bar"), std::string::npos);
    EXPECT_NE(result.message.find("stack traceback:"), std::string::npos);
    EXPECT_NE(result.message.find("bar"), std::string::npos);
    EXPECT_NE(result.message.find("foo"), std::string::npos);
}

// ─── Task 2.2: autoterm Lua Module & Session Bindings ───────────────────────

TEST(LuaTest, ModuleAvailability) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        -- Both global autoterm and require("autoterm") should work
        assert(type(autoterm) == "table", "global autoterm not found")
        assert(autoterm.version == "0.1.0", "autoterm.version mismatch")
        local req = require("autoterm")
        assert(req == autoterm, "require('autoterm') did not return module")
        assert(type(autoterm.spawn) == "function", "spawn function missing")
        assert(type(autoterm.sleep) == "function", "sleep function missing")

        -- Backward-compatibility check
        assert(type(winexpect) == "table", "global winexpect alias not found")
        assert(require("winexpect") == autoterm, "require('winexpect') did not return autoterm")
    )lua";

    EXPECT_TRUE(runner.loadString(script));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success);
}

TEST(LuaTest, SpawnAndExpectBasic) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        assert(session:is_running() == true, "session should be running")

        local matched, idx = session:expect(">", 5000)
        assert(matched ~= nil, "should match prompt")
        assert(idx == 1, "match index should be 1")

        session:sendline("echo HELLO_WIXPECT_LUA")
        local echoMatch = session:expect("HELLO_WIXPECT_LUA", 5000)
        assert(echoMatch == "HELLO_WIXPECT_LUA", "matched text mismatch")

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

TEST(LuaTest, MultiPatternMatching) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        session:sendline("echo BRANCH_TARGET_TWO")
        local match, idx = session:expect({"BRANCH_TARGET_ONE", "BRANCH_TARGET_TWO"}, 5000)
        assert(idx == 2, "pattern index should be 2 for second pattern")
        assert(match == "BRANCH_TARGET_TWO", "matched text should be BRANCH_TARGET_TWO")

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

TEST(LuaTest, MultiPatternWithRegex) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        session:sendline("echo bodhi@192.168.1.5's password:")
        local match, idx = session:expect({"Are you sure", "[pP]assword:", ":~$"}, 5000)
        assert(idx == 2, "pattern index should be 2 for [pP]assword:")
        assert(match == "password:", "matched text should be password:, got: " .. tostring(match))

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

TEST(LuaTest, OutputCallbackReceivesChunks) {
    LuaScriptRunner runner;
    std::string captured;
    runner.setOutputCallback([&](const std::string& chunk) {
        captured += chunk;
    });

    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)
        session:sendline("echo TEST_VERBOSE_OUTPUT_STREAM")
        session:expect("TEST_VERBOSE_OUTPUT_STREAM", 5000)
        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
    EXPECT_NE(captured.find("TEST_VERBOSE_OUTPUT_STREAM"), std::string::npos);
}

TEST(LuaTest, RegexMatchingAndCaptures) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        session:sendline("echo STATUS_CODE=200_OK")
        local match, idx, captures = session:expect("STATUS_CODE=([0-9]+)_([A-Z]+)", 5000)
        assert(match ~= nil, "should match regex")
        assert(#captures == 2, "expected 2 capture groups")
        assert(captures[1] == "200", "capture 1 should be 200, got: " .. tostring(captures[1]))
        assert(captures[2] == "OK", "capture 2 should be OK, got: " .. tostring(captures[2]))

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

TEST(LuaTest, FunctionsAndLoops) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        local function run_cmd(s, cmd, expected)
            s:sendline(cmd)
            local match = s:expect(expected, 5000)
            assert(match == expected, "command failed: " .. cmd)
        end

        local items = {"alpha", "beta", "gamma"}
        for i, item in ipairs(items) do
            run_cmd(session, "echo item_" .. item, "item_" .. item)
        end

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

TEST(LuaTest, TimeoutRaisesLuaError) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        -- This should timeout and raise an error
        session:expect("THIS_STRING_WILL_NEVER_APPEAR_XYZ", 200)
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_NE(result.error, AutoTermError::Success);
    EXPECT_NE(result.message.find("autoterm timeout"), std::string::npos);
}

TEST(LuaTest, TryExpectReturnsNilOnTimeout) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        local match, err = session:try_expect("NONEXISTENT_XYZ", 150)
        assert(match == nil, "match should be nil on timeout")
        assert(err == "timeout", "err should be 'timeout', got: " .. tostring(err))

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

// ─── Task 2.3: session:interact Binding ──────────────────────────────────────

TEST(LuaTest, InteractOptionParsing) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        -- session:interact with custom escape options table
        -- In headless test environment, interact terminates when stdin is closed or process exits
        -- We send exit before interact so it returns cleanly
        session:sendline("exit")
        session:sleep(100)
        local ok = session:interact({ escape = "^]", notice = "", detach = "" })
        assert(type(ok) == "boolean", "interact should return boolean")
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

TEST(LuaTest, ResizeSessionBinding) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        session:expect(">", 5000)

        local ok = session:resize(120, 40)
        assert(ok == true, "session:resize failed")

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

// ─── Task 3.2: Verify Example Script Parsing ─────────────────────────────────

TEST(LuaTest, ExampleScriptLoadsCleanly) {
    LuaScriptRunner runner;
    std::string err;
    EXPECT_TRUE(runner.loadFile("examples/multihop_ssh.lua", &err)) << err;
}

TEST(LuaTest, WaitQuiescenceMethod) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local session = autoterm.spawn("cmd.exe")
        local banner = session:wait_quiescence(150, 5000)
        assert(type(banner) == "string" and #banner > 0, "expected initial prompt")

        session:sendline("echo LUA_QUIESCE_OK")
        local out = session:wait_quiescence(150, 5000)
        assert(string.find(out, "LUA_QUIESCE_OK", 1, true) ~= nil, "missing LUA_QUIESCE_OK in: " .. out)

        session:sendline("exit")
        session:sleep(100)
        session:close()
    )lua";

    EXPECT_TRUE(runner.loadString(adaptLuaScript(script)));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}

TEST(LuaTest, CrossWindowRequiresHostedSession) {
    LuaScriptRunner runner;
    std::string script = R"lua(
        local ok, err = pcall(function()
            autoterm.new_window("srv")
        end)
        assert(not ok, "expected error when calling new_window outside hosted session")
        assert(string.find(err, "hosted session", 1, true) ~= nil, "unexpected error: " .. tostring(err))
    )lua";

    EXPECT_TRUE(runner.loadString(script));
    ExpectResult result = runner.run();
    EXPECT_EQ(result.error, AutoTermError::Success) << result.message;
}
