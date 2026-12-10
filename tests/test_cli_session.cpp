#include <gtest/gtest.h>
#include <fstream>
#include <string>
#include <sstream>
#include <cstdio>
#include <chrono>
#include <thread>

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

    WaitForSingleObject(pi.hProcess, 15000);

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
    if (pipe(outPipe) != 0 || pipe(errPipe) != 0) return -1;

    pid_t pid = fork();
    if (pid == 0) {
        close(outPipe[0]);
        close(errPipe[0]);
        dup2(outPipe[1], STDOUT_FILENO);
        dup2(errPipe[1], STDERR_FILENO);
        close(outPipe[1]);
        close(errPipe[1]);
        execl("/bin/sh", "sh", "-c", cmdLine.c_str(), (char*)nullptr);
        _exit(127);
    }

    close(outPipe[1]);
    close(errPipe[1]);

    char buf[512];
    ssize_t n;
    while ((n = read(outPipe[0], buf, sizeof(buf))) > 0) {
        if (stdoutStr) stdoutStr->append(buf, n);
    }
    while ((n = read(errPipe[0], buf, sizeof(buf))) > 0) {
        if (stderrStr) stderrStr->append(buf, n);
    }
    close(outPipe[0]);
    close(errPipe[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}
#endif

TEST(CliSessionIntegrationTest, SessionLifecycleCommands) {
    std::string cli = getCliPath();
    std::string out, err;

    // 1. Session start
    int code = runProcess(cli + " session start --name cli-test-node", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("Started session 'cli-test-node'"), std::string::npos);

    // 2. Session list
    out.clear(); err.clear();
    code = runProcess(cli + " session list", &out, &err);
    EXPECT_EQ(code, 0);
    EXPECT_NE(out.find("cli-test-node"), std::string::npos);

    // 3. Session exec with default quiescence mode
    out.clear(); err.clear();
    code = runProcess(cli + " session exec --name cli-test-node \"echo CLI_EXEC_DEFAULT_QUIESCENCE\"", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("CLI_EXEC_DEFAULT_QUIESCENCE"), std::string::npos);

    // 3b. Session exec with token sentinel
    out.clear(); err.clear();
    code = runProcess(cli + " session exec --name cli-test-node --mode sentinel --sentinel token \"echo CLI_EXEC_SUCCESS\"", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("CLI_EXEC_SUCCESS"), std::string::npos);

    // 4. Session send raw key
    out.clear(); err.clear();
    code = runProcess(cli + " session send --name cli-test-node \"^C\"", &out, &err);
    EXPECT_EQ(code, 0);

    // 5. Session stop
    out.clear(); err.clear();
    code = runProcess(cli + " session stop --name cli-test-node", &out, &err);
    EXPECT_EQ(code, 0);
    EXPECT_NE(out.find("Stopped session 'cli-test-node'"), std::string::npos);

    // 6. Stop daemon
    out.clear(); err.clear();
    code = runProcess(cli + " daemon stop", &out, &err);
    EXPECT_EQ(code, 0);
}

TEST(CliSessionIntegrationTest, SessionRunYamlScript) {
    std::string cli = getCliPath();

    std::string out, err;
    // Ensure any leftover daemon is stopped
    runProcess(cli + " daemon stop", &out, &err);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Create YAML script
    std::string scriptPath = "test_session_run.yaml";
    {
        std::ofstream f(scriptPath);
        f << "name: run_on_session\n"
          << "steps:\n"
          << "  - sendline: \"echo SCRIPT_SESSION_OK\"\n"
          << "  - expect: \"SCRIPT_SESSION_OK\"\n";
    }

    out.clear(); err.clear();
    int code = runProcess(cli + " session start --name script-node", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;

    out.clear(); err.clear();
    code = runProcess(cli + " session run --name script-node " + scriptPath, &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;

    out.clear(); err.clear();
    runProcess(cli + " session stop --name script-node", &out, &err);
    runProcess(cli + " daemon stop", &out, &err);
    std::remove(scriptPath.c_str());
}

TEST(CliSessionIntegrationTest, TmuxStyleSessionAndWindowCommands) {
    std::string cli = getCliPath();
    std::string out, err;

    runProcess(cli + " daemon stop", &out, &err);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // 1. new-session with explicit window "srv"
    out.clear(); err.clear();
    int code = runProcess(cli + " new-session -s tmux-lab -n srv", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("tmux-lab"), std::string::npos);
    EXPECT_NE(out.find("srv"), std::string::npos);

    // 2. has-session positive & negative
    EXPECT_EQ(runProcess(cli + " has-session -t tmux-lab", &out, &err), 0);
    EXPECT_NE(runProcess(cli + " has-session -t missing-lab", &out, &err), 0);

    // 3. new-window unnamed (becomes "1") and named "cli" detached
    out.clear(); err.clear();
    code = runProcess(cli + " new-window -t tmux-lab", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("tmux-lab:1"), std::string::npos);

    out.clear(); err.clear();
    code = runProcess(cli + " new-window -t tmux-lab -n cli -d", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("tmux-lab:cli"), std::string::npos);

    // 4. list-sessions (ls) and list-windows (lsw)
    out.clear(); err.clear();
    code = runProcess(cli + " ls", &out, &err);
    EXPECT_EQ(code, 0);
    EXPECT_NE(out.find("tmux-lab"), std::string::npos);

    out.clear(); err.clear();
    code = runProcess(cli + " lsw -t tmux-lab", &out, &err);
    EXPECT_EQ(code, 0);
    EXPECT_NE(out.find("srv"), std::string::npos);
    EXPECT_NE(out.find("1*"), std::string::npos);
    EXPECT_NE(out.find("cli"), std::string::npos);

    // 5. select-window, rename-window, rename-session
    EXPECT_EQ(runProcess(cli + " select-window -t tmux-lab:srv", &out, &err), 0);
    EXPECT_EQ(runProcess(cli + " rename-window -t tmux-lab:1 worker", &out, &err), 0);
    EXPECT_EQ(runProcess(cli + " rename-session -t tmux-lab prod-lab", &out, &err), 0);

    // 6. session exec with -t <session>:<window> and send-keys + session expect
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    out.clear(); err.clear();
    code = runProcess(cli + " session exec -t prod-lab:srv \"echo CLI_WIN_SRV_OK\"", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("CLI_WIN_SRV_OK"), std::string::npos);

    out.clear(); err.clear();
    code = runProcess(cli + " send-keys -t prod-lab:cli \"echo CLI_EXPECT_WIN_77\" Enter", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;

    out.clear(); err.clear();
    code = runProcess(cli + " session expect -t prod-lab:cli \"CLI_EXPECT_WIN_[0-9]+\" --regex --timeout 5", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("CLI_EXPECT_WIN_77"), std::string::npos);

    // 7. kill-window and atomic kill-session
    EXPECT_EQ(runProcess(cli + " kill-window -t prod-lab:worker", &out, &err), 0);
    EXPECT_EQ(runProcess(cli + " has-session -t prod-lab", &out, &err), 0);
    EXPECT_EQ(runProcess(cli + " kill-session -t prod-lab", &out, &err), 0);
    EXPECT_NE(runProcess(cli + " has-session -t prod-lab", &out, &err), 0);

    runProcess(cli + " daemon stop", &out, &err);
}

TEST(CliSessionIntegrationTest, SessionRunCrossWindowLua) {
    std::string cli = getCliPath();
    std::string out, err;

    runProcess(cli + " daemon stop", &out, &err);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    auto resolveExample = [](const std::string& rel) -> std::string {
        if (std::ifstream(rel).good()) return rel;
        if (std::ifstream("../" + rel).good()) return "../" + rel;
        if (std::ifstream("../../" + rel).good()) return "../../" + rel;
        return rel;
    };

    std::string luaPath = resolveExample("examples/session_multiwindow.lua");
    ASSERT_TRUE(std::ifstream(luaPath).good()) << "Missing example: " << luaPath;

    // 1. Start scenario session with window "server"
    out.clear(); err.clear();
    int code = runProcess(cli + " new-session -s e2e-lab -n server", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;

    // 2. Run cross-window Lua orchestration script (creates 'client' window cleanly)
    out.clear(); err.clear();
    code = runProcess(cli + " session run -t e2e-lab " + luaPath, &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;

    // 3. Verify both 'server' and 'client' windows persist cleanly after Lua script finishes
    out.clear(); err.clear();
    code = runProcess(cli + " lsw -t e2e-lab", &out, &err);
    EXPECT_EQ(code, 0);
    EXPECT_NE(out.find("server*"), std::string::npos);
    EXPECT_NE(out.find("client"), std::string::npos);

    // 4. Execute command in Lua-created 'client' window via CLI
    out.clear(); err.clear();
    code = runProcess(cli + " session exec -t e2e-lab:client \"echo POST_LUA_CLIENT_OK\"", &out, &err);
    EXPECT_EQ(code, 0) << "stderr: " << err;
    EXPECT_NE(out.find("POST_LUA_CLIENT_OK"), std::string::npos);

    // 5. Atomic scenario cleanup
    EXPECT_EQ(runProcess(cli + " kill-session -t e2e-lab", &out, &err), 0);
    EXPECT_NE(runProcess(cli + " has-session -t e2e-lab", &out, &err), 0);

    runProcess(cli + " daemon stop", &out, &err);
}
