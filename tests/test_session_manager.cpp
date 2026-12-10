#include <gtest/gtest.h>
#include "autoterm/session_manager.h"
#include "autoterm/daemon.h"
#include "autoterm/transcript.h"
#include "autoterm/script.h"
#include "autoterm/lua_engine.h"
#include <filesystem>
#include <fstream>

using namespace autoterm;

TEST(SessionManagerTest, TranscriptLoggerFormattingAndWriting) {
    // Fixed timestamp: 24 Nov 2026 15:30:45 UTC
    std::tm fixedTime = {};
    fixedTime.tm_year = 2026 - 1900;
    fixedTime.tm_mon = 10; // November
    fixedTime.tm_mday = 24;
    fixedTime.tm_hour = 15;
    fixedTime.tm_min = 30;
    fixedTime.tm_sec = 45;
#ifdef _WIN32
    std::time_t t = _mkgmtime(&fixedTime);
#else
    std::time_t t = timegm(&fixedTime);
#endif

    std::string name = "test_jumpbox";
    std::string filename = TranscriptLogger::generateLogFileName(name, t);
    // Filename should match test_jumpbox_ddmmyyyy_hhmmss.log
    EXPECT_NE(filename.find("test_jumpbox_"), std::string::npos);
    EXPECT_NE(filename.find(".log"), std::string::npos);

    // Test actual logging to temp directory
    std::string testLogsDir = "build/test_logs";
    {
        TranscriptLogger logger("log_test", testLogsDir);
        logger.log("Hello Transcript!\n");
        // Test ANSI stripping in transcript log
        logger.log("\x1b[31;1mColorAndSentinel\x1b[0m\x1b]133;D;0\x07\n");
        logger.flush();
        EXPECT_TRUE(std::filesystem::exists(logger.getFilePath()));

        std::ifstream in(logger.getFilePath());
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_EQ(content, "Hello Transcript!\nColorAndSentinel\n");
    }
}

TEST(SessionManagerTest, TranscriptLoggerConPtyCursorAndSpacing) {
    std::string testLogsDir = "build/test_logs";
    std::string logPath;
    {
        TranscriptLogger logger("conpty_test", testLogsDir, 100, 24);
        logPath = logger.getFilePath();

        // Simulate ConPTY CSI 1C spacing and CSI r;cH row jumps without explicit \n
        logger.log("PS D:\\>\x1b[1Cssh bodhi@host\r\n");
        logger.log("\x1b[10;1HOr Follow Bodhi on Patreon for free.\x1b[11;1Hhttps://www.patreon.com/bodhilinux\x1b[14;1HLast login: Wed Dec 9\x1b[18;1Hbodhi@vm:~$ ");

        // Rows above cursor row 17 should already be flushed live without calling flush()
        std::ifstream liveIn(logPath);
        std::string liveContent((std::istreambuf_iterator<char>(liveIn)), std::istreambuf_iterator<char>());
        EXPECT_NE(liveContent.find("PS D:\\> ssh bodhi@host\n"), std::string::npos);
        EXPECT_NE(liveContent.find("Or Follow Bodhi on Patreon for free.\nhttps://www.patreon.com/bodhilinux\n"), std::string::npos);
        EXPECT_NE(liveContent.find("\nhttps://www.patreon.com/bodhilinux\n"), std::string::npos);
        EXPECT_NE(liveContent.find("Last login: Wed Dec 9\n"), std::string::npos);
        // Must NOT merge URL and Last login on the same line
        EXPECT_EQ(liveContent.find("bodhilinuxLast login"), std::string::npos);
        // Active trailing prompt must also be visible live before flush()
        EXPECT_NE(liveContent.find("bodhi@vm:~$"), std::string::npos);

        logger.flush();
        std::ifstream finalIn(logPath);
        std::string finalContent((std::istreambuf_iterator<char>(finalIn)), std::istreambuf_iterator<char>());
        EXPECT_NE(finalContent.find("bodhi@vm:~$"), std::string::npos);
    }
    std::error_code ec;
    std::filesystem::remove(logPath, ec);
}

TEST(SessionManagerTest, TranscriptLoggerRealTimeAndScrollingWithoutDuplicates) {
    std::string testLogsDir = "build/test_logs";
    std::string logPath;
    {
        TranscriptLogger logger("scroll_test", testLogsDir, 80, 10);
        logPath = logger.getFilePath();

        // First line must flush immediately before the 10-row screen fills
        logger.log("line-00\r\n");
        {
            std::ifstream earlyIn(logPath);
            std::string earlyContent((std::istreambuf_iterator<char>(earlyIn)), std::istreambuf_iterator<char>());
            EXPECT_EQ(earlyContent, "line-00\n");
        }

        std::string expected = "line-00\n";
        for (int i = 1; i < 35; ++i) {
            std::string row = (i < 10 ? "line-0" : "line-") + std::to_string(i);
            logger.log(row + "\r\n");
            expected += row + "\n";
        }
        logger.flush();

        std::ifstream in(logPath);
        std::string actual((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_EQ(actual, expected);
    }
    std::error_code ec;
    std::filesystem::remove(logPath, ec);
}

TEST(SessionManagerTest, TranscriptLoggerOverwriteClearAltscreenAndResize) {
    std::string testLogsDir = "build/test_logs";
    std::string logPath;
    {
        TranscriptLogger logger("edge_test", testLogsDir, 80, 10);
        logPath = logger.getFilePath();

        // Overwrite with \r + CSI K
        logger.log("Downloading 10%...\rDownloading 100%\x1b[K\r\n");
        // Prompt advances via \r\n before CSI 2J + CSI H clear screen
        logger.log("bodhi@host's password: \r\n\x1b[2J\x1b[HWelcome to host\r\n");
        // Alternate screen content must be suppressed, primary resumes cleanly
        logger.log("\x1b[?1049hFULLSCREEN TUI HEADER\r\nIGNORED FRAME\x1b[?1049l");
        logger.log("after_tui\r\n");
        // Resize narrower and ensure prior committed lines are not duplicated
        logger.resize(40, 5);
        logger.log("after_resize\r\n");
        logger.flush();

        std::ifstream in(logPath);
        std::string actual((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_NE(actual.find("Downloading 100%\n"), std::string::npos);
        EXPECT_EQ(actual.find("Downloading 10%"), std::string::npos);
        EXPECT_NE(actual.find("bodhi@host's password:\nWelcome to host\n"), std::string::npos);
        EXPECT_EQ(actual.find("FULLSCREEN TUI HEADER"), std::string::npos);
        EXPECT_EQ(actual.find("IGNORED FRAME"), std::string::npos);
        EXPECT_NE(actual.find("after_tui\nafter_resize\n"), std::string::npos);
    }
    std::error_code ec;
    std::filesystem::remove(logPath, ec);
}

TEST(SessionManagerTest, TranscriptLoggerLiveActivePromptAndBackspaces) {
    std::string testLogsDir = "build/test_logs";
    std::string logPath;
    auto readAll = [&]() {
        std::ifstream in(logPath, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };

    {
        TranscriptLogger logger("live_prompt_test", testLogsDir, 80, 24);
        logPath = logger.getFilePath();

        // 1. Prompt appears immediately without newline
        logger.log("[some prompt]#");
        EXPECT_EQ(readAll(), "[some prompt]#");

        // 2. Typing keystrokes updates active line in place
        logger.log("commands");
        EXPECT_EQ(readAll(), "[some prompt]#commands");

        // 3. 3 backspaces (BS + space + BS) shrink the active line cleanly in place
        logger.log("\b \b\b \b\b \b");
        EXPECT_EQ(readAll(), "[some prompt]#comma");

        // 4. CSI K truncation after BS (e.g. bash/readline style) shrinks too
        logger.log("\b\b\x1b[K");
        EXPECT_EQ(readAll(), "[some prompt]#com");

        // 5. Enter commits line permanently, output commits, next prompt stays visible live
        logger.log("mit\r\nok\r\n[some prompt]# ");
        EXPECT_EQ(readAll(), "[some prompt]#commit\nok\n[some prompt]#");

        // 6. Full active line erase followed by shorter command after longer preview truncates EOF cleanly
        logger.log("very_long_temporary_typing_preview");
        EXPECT_EQ(readAll(), "[some prompt]#commit\nok\n[some prompt]# very_long_temporary_typing_preview");
        logger.log("\x1b[2K\r[some prompt]#hi\r\n");
        EXPECT_EQ(readAll(), "[some prompt]#commit\nok\n[some prompt]#hi\n");
    }
    std::error_code ec;
    std::filesystem::remove(logPath, ec);
}

TEST(SessionManagerTest, TranscriptLoggerLiveSoftWrapBackspaces) {
    std::string testLogsDir = "build/test_logs";
    std::string logPath;
    auto readAll = [&]() {
        std::ifstream in(logPath, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };

    {
        TranscriptLogger logger("wrap_prompt_test", testLogsDir, 15, 8);
        logPath = logger.getFilePath();

        // 18 chars > 15 cols wraps naturally across rows 0 and 1
        logger.log("[p]#1234567890abcd");
        EXPECT_EQ(readAll(), "[p]#1234567890abcd");

        // Backspace back across the 15-col wrap boundary (delete bcd, move up to col 15, erase 9,0,a)
        logger.log("\b \b\b \b\b \b\x1b[A\x1b[15G\b\b\x1b[K");
        EXPECT_EQ(readAll(), "[p]#12345678");

        // Enter commits clean logical line and starts new prompt
        logger.log("\r\n[p]# ");
        EXPECT_EQ(readAll(), "[p]#12345678\n[p]#");
    }
    std::error_code ec;
    std::filesystem::remove(logPath, ec);
}

TEST(SessionManagerTest, SentinelParsingOsc133And633AndToken) {
    // OSC 133 with exit code 0
    std::string osc133Output = "Command output line 1\nLine 2\n\x1b]133;D;0\x07\x1b]133;A\x07\x1b]133;B\x07";
    SentinelResult r1 = parseSentinelOutput(osc133Output, "osc133");
    EXPECT_TRUE(r1.found);
    EXPECT_EQ(r1.exitCode, 0);
    EXPECT_EQ(r1.cleanOutput, "Command output line 1\nLine 2\n");

    // OSC 633 with non-zero exit code 127
    std::string osc633Output = "sh: command not found\n\x1b]633;D;127\x07";
    SentinelResult r2 = parseSentinelOutput(osc633Output, "osc133");
    EXPECT_TRUE(r2.found);
    EXPECT_EQ(r2.exitCode, 127);
    EXPECT_EQ(r2.cleanOutput, "sh: command not found\n");

    // Token sentinel with exit code 5
    std::string token = "__AUTOTERM_END_9999_";
    std::string tokenOutput = "Some test stdout\n__AUTOTERM_END_9999_5__";
    SentinelResult r3 = parseSentinelOutput(tokenOutput, "token", token);
    EXPECT_TRUE(r3.found);
    EXPECT_EQ(r3.exitCode, 5);
    EXPECT_EQ(r3.cleanOutput, "Some test stdout\n");
}

TEST(SessionManagerTest, ShellDialectDetectionAndSentinelFormatting) {
    // 1. POSIX root shell prompt (like the multi-hop SSH VM root)
    EXPECT_EQ(detectShellDialect("root@bodhi-virtual:~# \n", "powershell.exe"), ShellDialect::Posix);
    EXPECT_EQ(detectShellDialect("[sudo] password for bodhi: \nroot@bodhi-virtual:~# ", "powershell.exe"), ShellDialect::Posix);
    
    // 2. POSIX user shell prompt
    EXPECT_EQ(detectShellDialect("bodhi@bodhi-virtual:~$ ", "powershell.exe"), ShellDialect::Posix);
    EXPECT_EQ(detectShellDialect("[user@host ~]$ ", "/bin/bash"), ShellDialect::Posix);

    // 3. PowerShell prompts
    EXPECT_EQ(detectShellDialect("PS D:\\Projects\\expect-in-windows> ", "powershell.exe"), ShellDialect::PowerShell);
    EXPECT_EQ(detectShellDialect("PS C:\\Users\\user>", "powershell.exe"), ShellDialect::PowerShell);

    // 4. CMD prompt
    EXPECT_EQ(detectShellDialect("C:\\Windows\\System32>", "cmd.exe"), ShellDialect::Cmd);

    // 5. Fallback when buffer is empty or inconclusive
    EXPECT_EQ(detectShellDialect("", "powershell.exe"), ShellDialect::PowerShell);
    EXPECT_EQ(detectShellDialect("", "/bin/bash"), ShellDialect::Posix);

    // 6. formatCommandWithSentinel: SSH root session (started as powershell.exe, but currently at root prompt)
    std::string posixFormatted = formatCommandWithSentinel("ls", "osc133", nullptr, "powershell.exe", "root@bodhi-virtual:~# ");
    EXPECT_NE(posixFormatted.find("printf"), std::string::npos);
    EXPECT_EQ(posixFormatted.find("__at_end"), std::string::npos);

    // 7. formatCommandWithSentinel: Native PowerShell session
    std::string psFormatted = formatCommandWithSentinel("ls", "osc133", nullptr, "powershell.exe", "PS C:\\> ");
    EXPECT_NE(psFormatted.find("__at_end"), std::string::npos);

    // 8. Explicit override via --shell
    std::string overrideFormatted = formatCommandWithSentinel("ls", "osc133", nullptr, "powershell.exe", "PS C:\\> ", "posix");
    EXPECT_NE(overrideFormatted.find("printf"), std::string::npos);
}

TEST(SessionManagerTest, SessionNameValidation) {
    EXPECT_TRUE(SessionManager::isValidSessionName("session-1"));
    EXPECT_TRUE(SessionManager::isValidSessionName("jumpbox_node_2"));
    EXPECT_TRUE(SessionManager::isValidSessionName("dest42"));

    EXPECT_FALSE(SessionManager::isValidSessionName(""));
    EXPECT_FALSE(SessionManager::isValidSessionName("session with spaces"));
    EXPECT_FALSE(SessionManager::isValidSessionName("sess/bad/char"));
    EXPECT_FALSE(SessionManager::isValidSessionName("sess;rm -rf"));
}

TEST(SessionManagerTest, SessionManagerLifecycleAndDuplicates) {
    SessionManager sm("build/test_logs");
    std::string err;

    EXPECT_TRUE(sm.createSession("sess1", "", "", &err));
    EXPECT_TRUE(sm.hasSession("sess1"));

    // Reject duplicate name
    EXPECT_FALSE(sm.createSession("sess1", "", "", &err));
    EXPECT_NE(err.find("already exists"), std::string::npos);

    auto list = sm.listSessions();
    EXPECT_EQ(list.size(), 1);
    EXPECT_EQ(list[0].name, "sess1");
    EXPECT_EQ(list[0].status, "running");
    EXPECT_FALSE(list[0].logFile.empty());

    EXPECT_TRUE(sm.stopSession("sess1"));
    EXPECT_FALSE(sm.hasSession("sess1"));
}

TEST(SessionManagerTest, ScriptRunnerSessionBindingKeepsSessionAlive) {
    SessionManager sm("build/test_logs");
    ASSERT_TRUE(sm.createSession("bind-yaml"));

    HostedSession* hs = sm.getSession("bind-yaml");
    ASSERT_NE(hs, nullptr);
    auto w = hs->getActiveWindow();
    ASSERT_NE(w, nullptr);
    EXPECT_TRUE(w->session->isRunning());

    // Execute YAML script on bound session
    std::string yamlScript = R"(
name: bind_test
steps:
  - sendline: "echo YAML_BIND_OK"
  - expect: "YAML_BIND_OK"
)";
    ScriptRunner runner;
    ASSERT_TRUE(runner.loadString(yamlScript));
    runner.bindSession(w->session.get(), w->engine);
    ExpectResult res = runner.run();
    EXPECT_EQ(res.error, AutoTermError::Success);

    // Crucial: Session must still be running after script finishes!
    EXPECT_TRUE(w->session->isRunning());

    sm.stopSession("bind-yaml");
}

TEST(SessionManagerTest, LuaScriptRunnerSessionBindingKeepsSessionAlive) {
    SessionManager sm("build/test_logs");
    ASSERT_TRUE(sm.createSession("bind-lua"));

    HostedSession* hs = sm.getSession("bind-lua");
    ASSERT_NE(hs, nullptr);
    auto w = hs->getActiveWindow();
    ASSERT_NE(w, nullptr);
    EXPECT_TRUE(w->session->isRunning());

    // Execute Lua script on bound session using global 'session'
    std::string luaScript = R"(
session:sendline("echo LUA_BIND_OK")
session:expect("LUA_BIND_OK")
)";
    LuaScriptRunner runner;
    ASSERT_TRUE(runner.loadString(luaScript));
    runner.bindSession(w->session.get(), w->engine);
    ExpectResult res = runner.run();
    EXPECT_EQ(res.error, AutoTermError::Success);

    // Crucial: Session must still be running after script finishes!
    EXPECT_TRUE(w->session->isRunning());

    sm.stopSession("bind-lua");
}

TEST(SessionManagerTest, DaemonServerLifecycleOverIpc) {
#ifdef _WIN32
    std::string testEndpoint = "\\\\.\\pipe\\autoterm_test_daemon_ipc";
#else
    std::string testEndpoint = "/tmp/autoterm_test_daemon_ipc.sock";
#endif

    DaemonServer daemon(testEndpoint, "build/test_logs");
    std::thread daemonThread([&daemon]() {
        daemon.run();
    });

    // Wait for daemon to become ready
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    IpcClient client;
    ASSERT_TRUE(client.connect(testEndpoint, 3000));

    // 1. Status check
    IpcRequest reqStatus;
    reqStatus.action = "daemon_status";
    IpcResponse respStatus;
    ASSERT_TRUE(client.sendRequest(reqStatus, respStatus, 3000));
    EXPECT_TRUE(respStatus.success);
    EXPECT_TRUE(respStatus.sessions.empty());

    // 2. Start session
    IpcRequest reqStart;
    reqStart.action = "start";
    reqStart.sessionName = "daemon-sess-1";
    IpcResponse respStart;
    ASSERT_TRUE(client.sendRequest(reqStart, respStart, 3000));
    EXPECT_TRUE(respStart.success);

    // 3. List sessions
    IpcRequest reqList;
    reqList.action = "list";
    IpcResponse respList;
    ASSERT_TRUE(client.sendRequest(reqList, respList, 3000));
    EXPECT_TRUE(respList.success);
    ASSERT_EQ(respList.sessions.size(), 1);
    EXPECT_EQ(respList.sessions[0].name, "daemon-sess-1");

    // 4. Exec command with token sentinel on cmd.exe
    IpcRequest reqExec;
    reqExec.action = "exec";
    reqExec.sessionName = "daemon-sess-1";
    reqExec.command = "echo DAEMON_EXEC_TEST";
    reqExec.sentinel = "token";
    reqExec.mode = "sentinel";
    IpcResponse respExec;
    ASSERT_TRUE(client.sendRequest(reqExec, respExec, 5000));
    EXPECT_TRUE(respExec.success);
    EXPECT_EQ(respExec.exitCode, 0);
    EXPECT_NE(respExec.output.find("DAEMON_EXEC_TEST"), std::string::npos);

    // 5. Stop session
    IpcRequest reqStop;
    reqStop.action = "stop";
    reqStop.sessionName = "daemon-sess-1";
    IpcResponse respStop;
    ASSERT_TRUE(client.sendRequest(reqStop, respStop, 3000));
    EXPECT_TRUE(respStop.success);

    // 6. Stop daemon
    IpcRequest reqDaemonStop;
    reqDaemonStop.action = "daemon_stop";
    IpcResponse respDaemonStop;
    ASSERT_TRUE(client.sendRequest(reqDaemonStop, respDaemonStop, 3000));
    EXPECT_TRUE(respDaemonStop.success);

    client.disconnect();

    if (daemonThread.joinable()) {
        daemonThread.join();
    }
}

TEST(SessionManagerTest, QuiescencePromptDetectionMode) {
    SessionManager sm("build/test_logs");
    std::string err;

    // 1. Create session with default prompt detection (quiescence)
    ASSERT_TRUE(sm.createSession("quiet-sess", "", "", &err));
    HostedSession* hs = sm.getSession("quiet-sess");
    ASSERT_NE(hs, nullptr);
    auto w1 = hs->getActiveWindow();
    ASSERT_NE(w1, nullptr);
    EXPECT_EQ(w1->promptDetection, "quiescence");

    // Let spawned shell complete startup and settle at initial prompt
    w1->engine->waitForQuiescence(200, 5000);

    // 2. Execute command with mode = "default" (should use session quiescence mode)
    ExpectResult r1 = sm.execCommand("quiet-sess", "echo HELLO_QUIESCENCE", "osc133", 5000, "", "default", 150);
    EXPECT_EQ(r1.error, AutoTermError::Success);
    EXPECT_NE(r1.output.find("HELLO_QUIESCENCE"), std::string::npos);
    EXPECT_EQ(r1.output.find("133;D"), std::string::npos);
    EXPECT_EQ(r1.output.find("__at_end"), std::string::npos);

    // 3. Override with mode = "sentinel"
    ExpectResult r2 = sm.execCommand("quiet-sess", "echo HELLO_SENTINEL", "token", 5000, "", "sentinel", 150);
    EXPECT_EQ(r2.error, AutoTermError::Success);
    EXPECT_NE(r2.output.find("HELLO_SENTINEL"), std::string::npos);

    EXPECT_TRUE(sm.stopSession("quiet-sess"));

    // 4. Create session with explicit promptDetection = "sentinel"
    ASSERT_TRUE(sm.createSession("sentinel-sess", "", "", &err, "sentinel"));
    HostedSession* hs2 = sm.getSession("sentinel-sess");
    ASSERT_NE(hs2, nullptr);
    auto w2 = hs2->getActiveWindow();
    ASSERT_NE(w2, nullptr);
    EXPECT_EQ(w2->promptDetection, "sentinel");

    EXPECT_TRUE(sm.stopSession("sentinel-sess"));
}

TEST(SessionManagerTest, MultiWindowLifecycleAndTargetResolution) {
    // 1. Target syntax validation
    std::string s, w;
    EXPECT_TRUE(SessionManager::parseTarget("lab1", s, w));
    EXPECT_EQ(s, "lab1");
    EXPECT_TRUE(w.empty());

    EXPECT_TRUE(SessionManager::parseTarget("lab1:server", s, w));
    EXPECT_EQ(s, "lab1");
    EXPECT_EQ(w, "server");

    EXPECT_FALSE(SessionManager::parseTarget("", s, w));
    EXPECT_FALSE(SessionManager::parseTarget(":server", s, w));
    EXPECT_FALSE(SessionManager::parseTarget("lab1:", s, w));
    EXPECT_FALSE(SessionManager::parseTarget("a:b:c", s, w));

    SessionManager sm("build/test_logs");
    std::string err;

    // 2. Default initial window is "0" with <sess>_<win>_*.log transcript
    ASSERT_TRUE(sm.createSession("scenA", "", "", &err));
    EXPECT_TRUE(sm.hasSession("scenA"));
    EXPECT_TRUE(sm.hasWindow("scenA:0"));

    auto winsA = sm.listWindows("scenA");
    ASSERT_EQ(winsA.size(), 1u);
    EXPECT_EQ(winsA[0].name, "0");
    EXPECT_TRUE(winsA[0].active);
    EXPECT_NE(winsA[0].logFile.find("scenA_0_"), std::string::npos);

    // 3. Unnamed newWindow assigns "1" and becomes active
    std::string assigned;
    ASSERT_TRUE(sm.newWindow("scenA", "", "", "", &err, "quiescence", false, &assigned));
    EXPECT_EQ(assigned, "1");
    EXPECT_EQ(sm.getSession("scenA")->activeWindow, "1");

    // 4. Detached newWindow keeps "1" active and rejects duplicate names
    ASSERT_TRUE(sm.newWindow("scenA", "monitor", "", "", &err, "quiescence", true));
    EXPECT_EQ(sm.getSession("scenA")->activeWindow, "1");
    EXPECT_FALSE(sm.newWindow("scenA", "monitor", "", "", &err));
    EXPECT_NE(err.find("already exists"), std::string::npos);

    // 5. Same window name allowed in a separate session
    ASSERT_TRUE(sm.createSession("scenB", "", "", &err, "quiescence", "monitor"));
    EXPECT_TRUE(sm.hasWindow("scenB:monitor"));

    // 6. selectWindow + renameWindow + renameSession
    ASSERT_TRUE(sm.selectWindow("scenA:0", &err));
    EXPECT_EQ(sm.getSession("scenA")->activeWindow, "0");
    ASSERT_TRUE(sm.renameWindow("scenA:0", "main", &err));
    EXPECT_TRUE(sm.hasWindow("scenA:main"));
    EXPECT_EQ(sm.getSession("scenA")->activeWindow, "main");
    ASSERT_TRUE(sm.renameSession("scenA", "scenA_renamed", &err));
    EXPECT_FALSE(sm.hasSession("scenA"));
    EXPECT_TRUE(sm.hasWindow("scenA_renamed:main"));

    // 7. Targeted execCommand on specific window vs active window
    sm.resolveWindow("scenA_renamed:main")->engine->waitForQuiescence(150, 3000);
    sm.resolveWindow("scenA_renamed:monitor")->engine->waitForQuiescence(150, 3000);

    ExpectResult rMain = sm.execCommand("scenA_renamed", "echo TARGET_ACTIVE", "token", 5000, "", "quiescence", 150);
    EXPECT_EQ(rMain.error, AutoTermError::Success);
    EXPECT_NE(rMain.output.find("TARGET_ACTIVE"), std::string::npos);

    ExpectResult rMon = sm.execCommand("scenA_renamed:monitor", "echo TARGET_MONITOR", "token", 5000, "", "quiescence", 150);
    EXPECT_EQ(rMon.error, AutoTermError::Success);
    EXPECT_NE(rMon.output.find("TARGET_MONITOR"), std::string::npos);

    // 8. killWindow leaves sibling windows alive; killing last window removes session
    ASSERT_TRUE(sm.killWindow("scenA_renamed:main", &err));
    EXPECT_FALSE(sm.hasWindow("scenA_renamed:main"));
    EXPECT_TRUE(sm.hasSession("scenA_renamed"));
    EXPECT_EQ(sm.listWindows("scenA_renamed").size(), 2u);

    // Atomic teardown via stopSession clears all remaining windows
    EXPECT_TRUE(sm.stopSession("scenA_renamed", &err));
    EXPECT_FALSE(sm.hasSession("scenA_renamed"));

    // Killing last window in scenB automatically removes scenB
    ASSERT_TRUE(sm.killWindow("scenB:monitor", &err));
    EXPECT_FALSE(sm.hasSession("scenB"));
}

TEST(SessionManagerTest, ExpectPatternAndConcurrentSiblingWindows) {
    SessionManager sm("build/test_logs");
    std::string err;

    ASSERT_TRUE(sm.createSession("conc", "", "", &err, "quiescence", "slow"));
    ASSERT_TRUE(sm.newWindow("conc", "fast", "", "", &err, "quiescence", true));

    auto slowWin = sm.resolveWindow("conc:slow");
    auto fastWin = sm.resolveWindow("conc:fast");
    ASSERT_NE(slowWin, nullptr);
    ASSERT_NE(fastWin, nullptr);

    slowWin->engine->waitForQuiescence(150, 3000);
    fastWin->engine->waitForQuiescence(150, 3000);

    // Persistent ExpectEngine buffer continuity with expectPattern
    ASSERT_TRUE(sm.sendKeys("conc:fast", "echo BUFFER_READY\n", &err));
    ExpectResult er = sm.expectPattern("conc:fast", "BUFFER_READY", false, 5000);
    EXPECT_EQ(er.error, AutoTermError::Success);
    EXPECT_NE(er.output.find("BUFFER_READY"), std::string::npos);

    // Concurrent: slow window blocks waiting on UNBLOCK_MARKER while fast window runs & sendKeys unblocks slow
    ExpectResult slowRes;
    std::thread waiter([&]() {
        slowRes = sm.expectPattern("conc:slow", "UNBLOCK_MARKER", false, 5000);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // Sibling window executes quickly without being blocked by slowWin
    auto startFast = std::chrono::steady_clock::now();
    ExpectResult fastRes = sm.execCommand("conc:fast", "echo SIBLING_OK", "token", 3000, "", "quiescence", 150);
    auto fastMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - startFast).count();
    EXPECT_EQ(fastRes.error, AutoTermError::Success);
    EXPECT_NE(fastRes.output.find("SIBLING_OK"), std::string::npos);
    EXPECT_LT(fastMs, 2500);

    // Unblock slow window via lock-free sendKeys while expectPattern is still waiting
    ASSERT_TRUE(sm.sendKeys("conc:slow", "echo UNBLOCK_MARKER\n", &err));
    waiter.join();
    EXPECT_EQ(slowRes.error, AutoTermError::Success);
    EXPECT_NE(slowRes.output.find("UNBLOCK_MARKER"), std::string::npos);

    EXPECT_TRUE(sm.stopSession("conc"));
}

TEST(SessionManagerTest, DaemonServerMultiWindowActionsOverIpc) {
#ifdef _WIN32
    std::string testEndpoint = "\\\\.\\pipe\\autoterm_test_daemon_win_ipc";
#else
    std::string testEndpoint = "/tmp/autoterm_test_daemon_win_ipc.sock";
#endif

    DaemonServer daemon(testEndpoint, "build/test_logs");
    std::thread daemonThread([&daemon]() {
        daemon.run();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    IpcClient client;
    ASSERT_TRUE(client.connect(testEndpoint, 3000));

    // 1. start session with explicit window "srv"
    IpcRequest reqStart;
    reqStart.action = "start";
    reqStart.sessionName = "win-lab";
    reqStart.windowName = "srv";
    IpcResponse respStart;
    ASSERT_TRUE(client.sendRequest(reqStart, respStart, 5000));
    EXPECT_TRUE(respStart.success);
    ASSERT_EQ(respStart.windows.size(), 1u);
    EXPECT_EQ(respStart.windows[0].name, "srv");

    // 2. has_session positive & negative
    IpcRequest reqHas;
    reqHas.action = "has_session";
    reqHas.sessionName = "win-lab";
    IpcResponse respHas;
    ASSERT_TRUE(client.sendRequest(reqHas, respHas, 3000));
    EXPECT_TRUE(respHas.success);

    reqHas.sessionName = "no-such-lab";
    ASSERT_TRUE(client.sendRequest(reqHas, respHas, 3000));
    EXPECT_FALSE(respHas.success);

    // 3. new_window "cli"
    IpcRequest reqNewWin;
    reqNewWin.action = "new_window";
    reqNewWin.sessionName = "win-lab";
    reqNewWin.windowName = "cli";
    IpcResponse respNewWin;
    ASSERT_TRUE(client.sendRequest(reqNewWin, respNewWin, 5000));
    EXPECT_TRUE(respNewWin.success);
    ASSERT_EQ(respNewWin.windows.size(), 1u);
    EXPECT_EQ(respNewWin.windows[0].name, "cli");

    // 4. list_windows
    IpcRequest reqListWin;
    reqListWin.action = "list_windows";
    reqListWin.sessionName = "win-lab";
    IpcResponse respListWin;
    ASSERT_TRUE(client.sendRequest(reqListWin, respListWin, 3000));
    EXPECT_TRUE(respListWin.success);
    ASSERT_EQ(respListWin.windows.size(), 2u);
    EXPECT_EQ(respListWin.windows[0].name, "srv");
    EXPECT_FALSE(respListWin.windows[0].active);
    EXPECT_EQ(respListWin.windows[1].name, "cli");
    EXPECT_TRUE(respListWin.windows[1].active);

    // 5. select_window -> srv, then rename_window cli -> worker, rename_session win-lab -> prod-lab
    IpcRequest reqSel;
    reqSel.action = "select_window";
    reqSel.sessionName = "win-lab:srv";
    IpcResponse respSel;
    ASSERT_TRUE(client.sendRequest(reqSel, respSel, 3000));
    EXPECT_TRUE(respSel.success);

    IpcRequest reqRenWin;
    reqRenWin.action = "rename_window";
    reqRenWin.sessionName = "win-lab:cli";
    reqRenWin.newName = "worker";
    IpcResponse respRenWin;
    ASSERT_TRUE(client.sendRequest(reqRenWin, respRenWin, 3000));
    EXPECT_TRUE(respRenWin.success);

    IpcRequest reqRenSess;
    reqRenSess.action = "rename_session";
    reqRenSess.sessionName = "win-lab";
    reqRenSess.newName = "prod-lab";
    IpcResponse respRenSess;
    ASSERT_TRUE(client.sendRequest(reqRenSess, respRenSess, 3000));
    EXPECT_TRUE(respRenSess.success);

    // 6. send + expect on targeted window prod-lab:worker
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    IpcRequest reqSend;
    reqSend.action = "send";
    reqSend.sessionName = "prod-lab:worker";
    reqSend.keys = "echo IPC_EXPECT_123\n";
    IpcResponse respSend;
    ASSERT_TRUE(client.sendRequest(reqSend, respSend, 3000));
    EXPECT_TRUE(respSend.success);

    IpcRequest reqExpect;
    reqExpect.action = "expect";
    reqExpect.sessionName = "prod-lab:worker";
    reqExpect.command = "IPC_EXPECT_[0-9]+";
    reqExpect.isRegex = true;
    reqExpect.timeoutMs = 5000;
    IpcResponse respExpect;
    ASSERT_TRUE(client.sendRequest(reqExpect, respExpect, 6000));
    EXPECT_TRUE(respExpect.success);
    EXPECT_NE(respExpect.output.find("IPC_EXPECT_123"), std::string::npos);

    // 7. kill_window on prod-lab:worker, verify srv stays, then stop prod-lab
    IpcRequest reqKillWin;
    reqKillWin.action = "kill_window";
    reqKillWin.sessionName = "prod-lab:worker";
    IpcResponse respKillWin;
    ASSERT_TRUE(client.sendRequest(reqKillWin, respKillWin, 3000));
    EXPECT_TRUE(respKillWin.success);

    IpcRequest reqListAfter;
    reqListAfter.action = "list_windows";
    reqListAfter.sessionName = "prod-lab";
    IpcResponse respListAfter;
    ASSERT_TRUE(client.sendRequest(reqListAfter, respListAfter, 3000));
    EXPECT_TRUE(respListAfter.success);
    ASSERT_EQ(respListAfter.windows.size(), 1u);
    EXPECT_EQ(respListAfter.windows[0].name, "srv");

    IpcRequest reqDaemonStop;
    reqDaemonStop.action = "daemon_stop";
    IpcResponse respDaemonStop;
    ASSERT_TRUE(client.sendRequest(reqDaemonStop, respDaemonStop, 3000));
    EXPECT_TRUE(respDaemonStop.success);

    client.disconnect();
    if (daemonThread.joinable()) {
        daemonThread.join();
    }
}

TEST(SessionManagerTest, CrossWindowLuaScriptOrchestration) {
    SessionManager sm("build/test_logs");
    std::string err;

    ASSERT_TRUE(sm.createSession("lua-scen", "", "", &err, "quiescence", "srv"));

    std::string scriptPath = "build/test_cross_window.lua";
    {
        std::ofstream f(scriptPath);
        f << R"lua(
local autoterm = require("autoterm")
assert(session:window_name() == "srv", "expected initial window 'srv'")
session:wait_quiescence(150, 4000)

local cli = autoterm.new_window({ name = "cli", detached = true })
assert(cli:window_name() == "cli")
cli:wait_quiescence(150, 4000)

-- Coordinate independently across both windows
session:sendline("echo SRV_MSG_11")
session:expect("SRV_MSG_11", 5000)

cli:sendline("echo CLI_MSG_22")
cli:expect("CLI_MSG_22", 5000)

-- List windows
local wins = autoterm.list_windows()
assert(#wins == 2, "expected 2 windows, got " .. tostring(#wins))

-- Rename and select window -> updates global session
assert(autoterm.rename_window("cli", "worker") == true)
local selected = autoterm.select_window("worker")
assert(selected:window_name() == "worker")
assert(session:window_name() == "worker")

-- Lookup sibling window again and trigger GC to ensure handles never kill daemon windows
local srvLookup = autoterm.window("srv")
assert(srvLookup:window_name() == "srv")
collectgarbage("collect")
assert(srvLookup:is_running() == true)

-- Explicit kill_window closes worker while leaving srv running
assert(autoterm.kill_window("worker") == true)
local winsAfter = autoterm.list_windows()
assert(#winsAfter == 1 and winsAfter[1].name == "srv")
)lua";
    }

    ExpectResult res = sm.runScript("lua-scen:srv", scriptPath, 15000);
    std::remove(scriptPath.c_str());

    EXPECT_EQ(res.error, AutoTermError::Success) << res.message;
    EXPECT_TRUE(sm.hasWindow("lua-scen:srv"));
    EXPECT_FALSE(sm.hasWindow("lua-scen:worker"));

    // Verify persistent session works after cross-window Lua script finishes
    ExpectResult execRes = sm.execCommand("lua-scen:srv", "echo STILL_ALIVE", "token", 5000, "", "quiescence", 150);
    EXPECT_EQ(execRes.error, AutoTermError::Success);
    EXPECT_NE(execRes.output.find("STILL_ALIVE"), std::string::npos);

    EXPECT_TRUE(sm.stopSession("lua-scen"));
}
