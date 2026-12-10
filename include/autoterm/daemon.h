#pragma once

#include "autoterm/session_manager.h"
#include "autoterm/ipc.h"
#include <string>
#include <atomic>

namespace autoterm {

class DaemonServer {
public:
    explicit DaemonServer(const std::string& endpoint = "", const std::string& logsDir = ".");
    ~DaemonServer();

    int run();
    void requestStop();

    SessionManager& getSessionManager() { return sessionManager_; }
    IpcServer& getIpcServer() { return ipcServer_; }

    static bool ensureDaemonRunning(const std::string& endpoint = "", uint32_t timeoutMs = 5000);
    static bool spawnDaemonProcess(const std::string& endpoint = "");
    static bool isDaemonRunning(const std::string& endpoint = "");

private:
    IpcResponse handleRequest(const IpcRequest& req);

    std::string endpoint_;
    std::string logsDir_;
    SessionManager sessionManager_;
    IpcServer ipcServer_;
    std::atomic<bool> stopRequested_{false};
};

} // namespace autoterm
