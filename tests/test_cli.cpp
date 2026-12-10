#include <gtest/gtest.h>
#include <fstream>
#include <string>
#include <sstream>
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static std::string getCliPath() {
#ifdef _WIN32
    if (std::ifstream(".\\build\\bin\\autoterm.exe").good()) return ".\\build\\bin\\autoterm.exe";
    if (std::ifstream("bin\\autoterm.exe").good()) return "bin\\autoterm.exe";
    if (std::ifstream(".\\bin\\autoterm.exe").good()) return ".\\bin\\autoterm.exe";
    if (std::ifstream("autoterm.exe").good()) return "autoterm.exe";
    if (std::ifstream(".\\build\\cli\\autoterm.exe").good()) return ".\\build\\cli\\autoterm.exe";
    return "autoterm.exe";
#else
    if (std::ifstream("./build-linux/bin/autoterm").good()) return "./build-linux/bin/autoterm";
    if (std::ifstream("./build/bin/autoterm").good()) return "./build/bin/autoterm";
    if (std::ifstream("bin/autoterm").good()) return "bin/autoterm";
    if (std::ifstream("./bin/autoterm").good()) return "./bin/autoterm";
    if (std::ifstream("autoterm").good()) return "./autoterm";
    return "autoterm";
#endif
}

#ifdef _WIN32
static int runProcess(const std::string& cmdLine, std::string* stdoutStr = nullptr, std::string* stderrStr = nullptr) {
    HANDLE hOutRead = INVALID_HANDLE_VALUE, hOutWrite = INVALID_HANDLE_VALUE;
    HANDLE hErrRead = INVALID_HANDLE_VALUE, hErrWrite = INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};

    CreatePipe(&hOutRead, &hOutWrite, &sa, 0);
    CreatePipe(&hErrRead, &hErrWrite, &sa, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hOutWrite;
    si.hStdError = hErrWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::string fullCmd = cmdLine;
    BOOL ok = CreateProcessA(nullptr, fullCmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
    CloseHandle(hOutWrite);
    CloseHandle(hErrWrite);

    if (!ok) {
        CloseHandle(hOutRead);
        CloseHandle(hErrRead);
        return -1;
    }

    auto readStream = [](HANDLE h, std::string* out) {
        if (!out) return;
        char buf[512];
        DWORD bytesRead = 0;
        while (ReadFile(h, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
            out->append(buf, bytesRead);
        }
    };

    if (stdoutStr) readStream(hOutRead, stdoutStr);
    if (stderrStr) readStream(hErrRead, stderrStr);
    CloseHandle(hOutRead);
    CloseHandle(hErrRead);

    WaitForSingleObject(pi.hProcess, 10000);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(exitCode);
}
#else
static int runProcess(const std::string& cmdLine, std::string* stdoutStr = nullptr, std::string* stderrStr = nullptr) {
    int outPipe[2];
    int errPipe[2];
    if (pipe(outPipe) < 0 || pipe(errPipe) < 0) return -1;

    pid_t pid = fork();
    if (pid < 0) {
        close(outPipe[0]); close(outPipe[1]);
        close(errPipe[0]); close(errPipe[1]);
        return -1;
    }

    if (pid == 0) {
        close(outPipe[0]);
        close(errPipe[0]);
        dup2(outPipe[1], STDOUT_FILENO);
        dup2(errPipe[1], STDERR_FILENO);
        close(outPipe[1]);
        close(errPipe[1]);

        execl("/bin/sh", "sh", "-c", cmdLine.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }

    close(outPipe[1]);
    close(errPipe[1]);

    auto readAllFd = [](int fd, std::string* out) {
        char buf[512];
        ssize_t n = 0;
        while ((n = read(fd, buf, sizeof(buf))) > 0) {
            if (out) {
                out->append(buf, n);
            }
        }
    };

    readAllFd(outPipe[0], stdoutStr);
    readAllFd(errPipe[0], stderrStr);
    close(outPipe[0]);
    close(errPipe[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}
#endif

TEST(CliTest, Task6_1_RunCommandWithYaml) {
    const std::string scriptPath = "test_run_script.yaml";
    {
        std::ofstream f(scriptPath);
#ifdef _WIN32
        f << "name: Run Command Test\n"
          << "timeout: 5s\n"
          << "steps:\n"
          << "  - spawn: cmd.exe /c echo hello_cli\n"
          << "  - expect: hello_cli\n";
#else
        f << "name: Run Command Test\n"
          << "timeout: 5s\n"
          << "steps:\n"
          << "  - spawn: /bin/sh -c \"echo hello_cli\"\n"
          << "  - expect: hello_cli\n";
#endif
    }

    std::string out, err;
    int code = runProcess(getCliPath() + " run " + scriptPath, &out, &err);
    std::remove(scriptPath.c_str());

    EXPECT_EQ(code, 0) << "err: " << err << " out: " << out;
}

TEST(CliTest, Task6_2_ExecCommandInline) {
    std::string out, err;
#ifdef _WIN32
    int code = runProcess(getCliPath() + " exec \"cmd.exe\" --expect \">\" --send \"echo test_inline\" --expect \"test_inline\"", &out, &err);
#else
    int code = runProcess(getCliPath() + " exec \"sh -i\" --expect \"$\" --send \"echo test_inline\n\" --expect \"test_inline\"", &out, &err);
#endif
    EXPECT_EQ(code, 0) << "err: " << err << " out: " << out;
}

TEST(CliTest, Task6_3_TranscriptLogging) {
    const std::string transcriptPath = "test_transcript.txt";
    std::remove(transcriptPath.c_str());

    std::string out, err;
#ifdef _WIN32
    int code = runProcess(getCliPath() + " --log " + transcriptPath + " exec \"cmd.exe\" --expect \">\" --send \"echo log_me\" --expect \"log_me\"", &out, &err);
#else
    int code = runProcess(getCliPath() + " --log " + transcriptPath + " exec \"sh -i\" --expect \"$\" --send \"echo log_me\n\" --expect \"log_me\"", &out, &err);
#endif
    EXPECT_EQ(code, 0) << "err: " << err << " out: " << out;

    // Verify transcript file exists and contains content
    std::ifstream f(transcriptPath);
    ASSERT_TRUE(f.is_open());
    std::stringstream buffer;
    buffer << f.rdbuf();
    f.close();
    std::remove(transcriptPath.c_str());

    EXPECT_FALSE(buffer.str().empty());
}

TEST(CliTest, Task6_4_DebugLogging) {
    std::string out, err;
#ifdef _WIN32
    int code = runProcess(getCliPath() + " --debug exec \"cmd.exe\" --expect \">\" --send \"exit\"", &out, &err);
#else
    int code = runProcess(getCliPath() + " --debug exec \"sh -i\" --expect \"$\" --send \"exit\n\"", &out, &err);
#endif
    EXPECT_EQ(code, 0) << "err: " << err << " out: " << out;
    EXPECT_NE(err.find("[DEBUG"), std::string::npos);
}

TEST(CliTest, Task6_5_ExitCodes) {
    // 0 on success
#ifdef _WIN32
    int code0 = runProcess(getCliPath() + " exec \"cmd.exe\" --expect \">\" --send \"exit\"");
    EXPECT_EQ(code0, 0);

    // 1 on expect timeout failure
    int code1 = runProcess(getCliPath() + " exec \"cmd.exe\" --timeout 1 --expect \"impossible_match_xyz_999\"");
    EXPECT_EQ(code1, 1);
#else
    int code0 = runProcess(getCliPath() + " exec \"sh -i\" --expect \"$\" --send \"exit\n\"");
    EXPECT_EQ(code0, 0);

    // 1 on expect timeout failure
    int code1 = runProcess(getCliPath() + " exec \"sh -i\" --timeout 1 --expect \"impossible_match_xyz_999\"");
    EXPECT_EQ(code1, 1);
#endif

    // 2 on argument/usage error (non-existent file)
    int code2 = runProcess(getCliPath() + " run non_existent_file_abc.yaml");
    EXPECT_EQ(code2, 2);
}

TEST(CliTest, RunCommandWithLua) {
    const std::string luaFile = "test_cli_runner.lua";
    std::ofstream out(luaFile);
#ifdef _WIN32
    out << "local session = autoterm.spawn('cmd.exe')\n"
        << "session:expect('>', 5000)\n"
        << "session:sendline('echo CLI_LUA_SUCCESS')\n"
        << "session:expect('CLI_LUA_SUCCESS', 5000)\n"
        << "session:sendline('exit')\n"
        << "session:sleep(100)\n"
        << "session:close()\n";
#else
    out << "local session = autoterm.spawn('sh -i')\n"
        << "session:expect('$', 5000)\n"
        << "session:sendline('echo CLI_LUA_SUCCESS')\n"
        << "session:expect('CLI_LUA_SUCCESS', 5000)\n"
        << "session:sendline('exit')\n"
        << "session:sleep(100)\n"
        << "session:close()\n";
#endif
    out.close();

    std::string stdoutStr, stderrStr;
    int code = runProcess(getCliPath() + " run " + luaFile, &stdoutStr, &stderrStr);
    std::remove(luaFile.c_str());

    EXPECT_EQ(code, 0) << stderrStr;
}
