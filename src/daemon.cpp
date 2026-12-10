#include "autoterm/daemon.h"
#include <iostream>
#include <thread>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#endif

namespace autoterm {

DaemonServer::DaemonServer(const std::string& endpoint, const std::string& logsDir)
    : endpoint_(endpoint.empty() ? getDefaultIpcEndpoint() : endpoint),
      logsDir_(logsDir),
      sessionManager_(logsDir) {
}

DaemonServer::~DaemonServer() {
    requestStop();
}

int DaemonServer::run() {
    ipcServer_.setHandler([this](const IpcRequest& req) -> IpcResponse {
        return handleRequest(req);
    });

    if (!ipcServer_.start(endpoint_)) {
        return 1;
    }

    while (!stopRequested_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    ipcServer_.stop();
    sessionManager_.stopAllSessions();
    return 0;
}

void DaemonServer::requestStop() {
    stopRequested_ = true;
}

IpcResponse DaemonServer::handleRequest(const IpcRequest& req) {
    IpcResponse resp;

    if (req.action == "start") {
        std::string err;
        bool ok = sessionManager_.createSession(req.sessionName, req.command, req.scriptPath, &err, req.promptDetection, req.windowName);
        resp.success = ok;
        resp.errorMessage = err;
        if (ok) {
            auto w = sessionManager_.resolveWindow(req.sessionName);
            if (w) {
                WindowInfo wi;
                wi.name = w->name;
                wi.pid = w->pid;
                wi.status = (w->session && w->session->isRunning()) ? "running" : "stopped";
                wi.active = true;
                wi.promptDetection = w->promptDetection;
                if (w->logger) {
                    wi.logFile = w->logger->getFilePath();
                    resp.output = wi.logFile;
                }
                resp.windows.push_back(std::move(wi));
            }
        }
    } else if (req.action == "new_window") {
        std::string err;
        std::string assignedName;
        bool ok = sessionManager_.newWindow(req.sessionName, req.windowName, req.command, req.scriptPath, &err, req.promptDetection, req.detached, &assignedName);
        resp.success = ok;
        resp.errorMessage = err;
        if (ok) {
            auto w = sessionManager_.resolveWindow(req.sessionName, nullptr, nullptr, assignedName);
            if (w) {
                WindowInfo wi;
                wi.name = assignedName;
                wi.pid = w->pid;
                wi.status = (w->session && w->session->isRunning()) ? "running" : "stopped";
                wi.active = !req.detached;
                wi.promptDetection = w->promptDetection;
                if (w->logger) {
                    wi.logFile = w->logger->getFilePath();
                    resp.output = wi.logFile;
                }
                resp.windows.push_back(std::move(wi));
            }
        }
    } else if (req.action == "kill_window") {
        std::string err;
        bool ok = sessionManager_.killWindow(req.sessionName, &err, req.windowName);
        resp.success = ok;
        resp.errorMessage = err;
    } else if (req.action == "list_windows") {
        std::string err;
        resp.windows = sessionManager_.listWindows(req.sessionName, &err);
        resp.success = err.empty();
        resp.errorMessage = err;
    } else if (req.action == "select_window") {
        std::string err;
        bool ok = sessionManager_.selectWindow(req.sessionName, &err, req.windowName);
        resp.success = ok;
        resp.errorMessage = err;
    } else if (req.action == "rename_window") {
        std::string err;
        bool ok = sessionManager_.renameWindow(req.sessionName, req.newName, &err, req.windowName);
        resp.success = ok;
        resp.errorMessage = err;
    } else if (req.action == "rename_session") {
        std::string err;
        bool ok = sessionManager_.renameSession(req.sessionName, req.newName, &err);
        resp.success = ok;
        resp.errorMessage = err;
    } else if (req.action == "has_session") {
        bool exists = sessionManager_.hasSession(req.sessionName);
        resp.success = exists;
        resp.exitCode = exists ? 0 : 1;
        if (!exists) {
            resp.errorMessage = "Session not found: " + req.sessionName;
        }
    } else if (req.action == "exec") {
        ExpectResult res = sessionManager_.execCommand(req.sessionName, req.command, req.sentinel, req.timeoutMs, req.shell, req.mode, req.quietMs, req.windowName);
        resp.success = (res.error == AutoTermError::Success);
        resp.exitCode = res.exitCode;
        resp.output = res.output;
        resp.errorMessage = res.message;
    } else if (req.action == "expect") {
        ExpectResult res = sessionManager_.expectPattern(req.sessionName, req.command, req.isRegex, req.timeoutMs, req.windowName);
        resp.success = (res.error == AutoTermError::Success);
        resp.exitCode = res.exitCode;
        resp.output = res.output;
        resp.errorMessage = res.message;
    } else if (req.action == "run") {
        ExpectResult res = sessionManager_.runScript(req.sessionName, req.scriptPath, req.timeoutMs, nullptr, req.windowName);
        resp.success = (res.error == AutoTermError::Success);
        resp.exitCode = res.exitCode;
        resp.output = res.output;
        resp.errorMessage = res.message;
    } else if (req.action == "send") {
        std::string err;
        bool ok = sessionManager_.sendKeys(req.sessionName, req.keys, &err, req.windowName);
        resp.success = ok;
        resp.errorMessage = err;
    } else if (req.action == "list") {
        resp.success = true;
        resp.sessions = sessionManager_.listSessions();
    } else if (req.action == "stop") {
        std::string err;
        bool ok = sessionManager_.stopSession(req.sessionName, &err);
        resp.success = ok;
        resp.errorMessage = err;
    } else if (req.action == "daemon_status") {
        resp.success = true;
        resp.sessions = sessionManager_.listSessions();
    } else if (req.action == "daemon_stop") {
        resp.success = true;
        resp.output = "Daemon shutting down";
        // Schedule stop asynchronously
        std::thread([this]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            requestStop();
        }).detach();
    } else {
        resp.success = false;
        resp.errorMessage = "Unknown action: " + req.action;
    }

    return resp;
}

bool DaemonServer::isDaemonRunning(const std::string& endpoint) {
    IpcClient client;
    if (!client.connect(endpoint, 1000)) {
        return false;
    }
    IpcRequest req;
    req.action = "daemon_status";
    IpcResponse resp;
    return client.sendRequest(req, resp, 1000) && resp.success;
}

bool DaemonServer::spawnDaemonProcess(const std::string& endpoint) {
#ifdef _WIN32
    char exePath[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return false;

    std::string cmdLine = std::string("\"") + exePath + "\" daemon run";
    if (!endpoint.empty()) {
        cmdLine += " --endpoint \"" + endpoint + "\"";
    }

    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi = { 0 };

    std::vector<char> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back('\0');

    BOOL ok = CreateProcessA(
        NULL,
        cmdBuf.data(),
        NULL,
        NULL,
        FALSE,
        CREATE_NO_WINDOW | DETACHED_PROCESS,
        NULL,
        NULL,
        &si,
        &pi
    );

    if (ok) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return true;
    }
    return false;
#else
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        // Child daemon process
        setsid();
        int devNull = open("/dev/null", O_RDWR);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            dup2(devNull, STDOUT_FILENO);
            dup2(devNull, STDERR_FILENO);
            if (devNull > STDERR_FILENO) {
                close(devNull);
            }
        }
        for (int fd = 3; fd < 256; ++fd) {
            close(fd);
        }

        char exePath[1024];
        ssize_t len = readlink("/proc/self/exe", exePath, sizeof(exePath) - 1);
        if (len > 0) {
            exePath[len] = '\0';
            std::string pathStr(exePath);
            size_t pos = pathStr.rfind("autoterm_tests");
            if (pos != std::string::npos) {
                pathStr.replace(pos, 14, "autoterm");
            }
            if (endpoint.empty()) {
                execl(pathStr.c_str(), pathStr.c_str(), "daemon", "run", (char*)nullptr);
            } else {
                execl(pathStr.c_str(), pathStr.c_str(), "daemon", "run", "--endpoint", endpoint.c_str(), (char*)nullptr);
            }
        }
        _exit(1);
    }
    return true;
#endif
}

bool DaemonServer::ensureDaemonRunning(const std::string& endpoint, uint32_t timeoutMs) {
    if (isDaemonRunning(endpoint)) {
        return true;
    }

    if (!spawnDaemonProcess(endpoint)) {
        return false;
    }

    auto start = std::chrono::steady_clock::now();
    while (true) {
        if (isDaemonRunning(endpoint)) {
            return true;
        }
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= timeoutMs) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

} // namespace autoterm
