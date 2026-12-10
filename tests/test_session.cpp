#include <gtest/gtest.h>
#include "autoterm/session.h"
#include <thread>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace autoterm;

TEST(SessionTest, Task2_1_SpawnProcessValidHandle) {
#ifdef _WIN32
    ConPtySession session("cmd.exe", "/c echo hello");
    EXPECT_TRUE(session.isValid());
    EXPECT_NE(session.getProcessHandle(), nullptr);
    EXPECT_NE(session.getProcessHandle(), INVALID_HANDLE_VALUE);
    EXPECT_GT(session.getProcessId(), 0u);
#else
    ConPtySession session("/bin/sh", "-c \"echo hello\"");
    EXPECT_TRUE(session.isValid());
    EXPECT_GT(session.getProcessId(), 0);
#endif
}

TEST(SessionTest, Task2_2_ReaderThreadAndWaitForData) {
#ifdef _WIN32
    ConPtySession session("cmd.exe", "/c echo hello");
#else
    ConPtySession session("/bin/sh", "-c \"echo hello\"");
#endif
    ASSERT_TRUE(session.isValid());
    
    bool hasData = session.waitForData(5000);
    EXPECT_TRUE(hasData);
    
    // Accumulate output until hello appears or process exits
    std::string accumulated;
    auto start = std::chrono::steady_clock::now();
    while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() < 5000) {
        accumulated += session.readAvailable();
        if (accumulated.find("hello") != std::string::npos) {
            break;
        }
        if (session.isEof()) {
            accumulated += session.readAvailable();
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    EXPECT_NE(accumulated.find("hello"), std::string::npos);
}

TEST(SessionTest, Task2_3_ProcessExitDetectionAndCode) {
#ifdef _WIN32
    ConPtySession session("cmd.exe", "/c exit 42");
#else
    ConPtySession session("/bin/sh", "-c \"exit 42\"");
#endif
    ASSERT_TRUE(session.isValid());

    bool exited = session.waitForExit(5000);
    EXPECT_TRUE(exited);
    EXPECT_EQ(session.exitCode(), 42);
    EXPECT_FALSE(session.isRunning());
}

TEST(SessionTest, Task2_4_SendInput) {
#ifdef _WIN32
    ConPtySession session("cmd.exe");
    ASSERT_TRUE(session.isValid());

    // Wait for initial prompt
    ASSERT_TRUE(session.waitForData(5000));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    session.readAvailable(); // drain initial prompt

    bool sent = session.sendInput("echo test_marker\r\n");
    EXPECT_TRUE(sent);

    // Read until test_marker appears or timeout
    auto start = std::chrono::steady_clock::now();
    std::string accumulated;
    while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() < 5000) {
        if (session.waitForData(500)) {
            accumulated += session.readAvailable();
            if (accumulated.find("test_marker") != std::string::npos) {
                break;
            }
        }
    }
    EXPECT_NE(accumulated.find("test_marker"), std::string::npos);

    session.sendInput("exit\r\n");
    session.waitForExit(2000);
#else
    ConPtySession session("/bin/sh");
    ASSERT_TRUE(session.isValid());

    bool sent = session.sendInput("echo test_marker\n");
    EXPECT_TRUE(sent);

    // Read until test_marker appears or timeout
    auto start = std::chrono::steady_clock::now();
    std::string accumulated;
    while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() < 5000) {
        if (session.waitForData(500)) {
            accumulated += session.readAvailable();
            if (accumulated.find("test_marker") != std::string::npos) {
                break;
            }
        }
    }
    EXPECT_NE(accumulated.find("test_marker"), std::string::npos);

    session.sendInput("exit\n");
    session.waitForExit(2000);
#endif
}

TEST(SessionTest, Task2_5_TerminateAndRAII) {
#ifdef _WIN32
    DWORD pid = 0;
    HANDLE hProcessDup = nullptr;
    {
        ConPtySession session("cmd.exe");
        ASSERT_TRUE(session.isValid());
        pid = session.getProcessId();
        EXPECT_TRUE(session.isRunning());

        // Duplicate process handle so we can inspect it after session destructor runs
        DuplicateHandle(
            GetCurrentProcess(),
            session.getProcessHandle(),
            GetCurrentProcess(),
            &hProcessDup,
            PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
            FALSE,
            0
        );
        ASSERT_NE(hProcessDup, nullptr);

        // Explicitly test terminate
        session.terminate();
        EXPECT_FALSE(session.isRunning());
    }

    // Session destroyed. Check that the child process actually terminated.
    ASSERT_NE(hProcessDup, nullptr);
    DWORD waitRes = WaitForSingleObject(hProcessDup, 3000);
    EXPECT_EQ(waitRes, WAIT_OBJECT_0);

    DWORD exitCode = 0;
    GetExitCodeProcess(hProcessDup, &exitCode);
    EXPECT_NE(exitCode, STILL_ACTIVE);
    CloseHandle(hProcessDup);
#else
    pid_t pid = 0;
    {
        ConPtySession session("/bin/sh");
        ASSERT_TRUE(session.isValid());
        pid = session.getProcessId();
        EXPECT_TRUE(session.isRunning());

        // Explicitly test terminate
        session.terminate();
        EXPECT_FALSE(session.isRunning());
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    int res = kill(pid, 0);
    EXPECT_TRUE(res != 0 || errno == ESRCH);
#endif
}

TEST(SessionTest, Task2_6_SpawnFailures) {
    // Non-existent executable
    ConPtySession sessionNonExistent("non_existent_executable_12345.exe");
    EXPECT_FALSE(sessionNonExistent.isValid());
    EXPECT_EQ(sessionNonExistent.getLastError(), AutoTermError::ProcessNotFound);

    // Invalid working directory
    SessionConfig config;
#ifdef _WIN32
    config.command = "cmd.exe";
    config.workingDirectory = "Z:\\non\\existent\\directory\\path_99999";
#else
    config.command = "/bin/sh";
    config.workingDirectory = "/non/existent/directory/path_99999";
#endif
    ConPtySession sessionBadDir(config);
    EXPECT_FALSE(sessionBadDir.isValid());
    EXPECT_EQ(sessionBadDir.getLastError(), AutoTermError::InvalidDirectory);
}

TEST(SessionTest, AutoDetectDimensionsAndResize) {
#ifdef _WIN32
    ConPtySession session("cmd.exe");
#else
    ConPtySession session("/bin/sh");
#endif
    ASSERT_TRUE(session.isValid());

    auto [initCols, initRows] = session.getDimensions();
    EXPECT_GT(initCols, 0);
    EXPECT_GT(initRows, 0);

    // Dynamic resize to 120x40
    EXPECT_TRUE(session.resize(120, 40));
    EXPECT_EQ(session.getDimensions().first, 120);
    EXPECT_EQ(session.getDimensions().second, 40);

    // Invalid dimensions should fail
    EXPECT_FALSE(session.resize(0, 40));
    EXPECT_FALSE(session.resize(120, 0));

    session.terminate();
}
