#pragma once

#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <cstdint>
#include <atomic>
#include <thread>
#include <mutex>

namespace autoterm {

struct WindowInfo {
    std::string name;
    int pid = 0;
    std::string status;
    bool active = false;
    uint64_t uptimeSec = 0;
    std::string promptDetection = "quiescence";
    std::string logFile;
};

struct SessionInfo {
    std::string name;
    int pid = 0;
    std::string status;
    uint64_t uptimeSec = 0;
    std::string logFile;
    std::string activeWindow;
    std::vector<WindowInfo> windows;
};

struct IpcRequest {
    std::string action;       // start, exec, run, send, expect, list, stop, new_window, kill_window, list_windows, select_window, rename_window, rename_session, has_session, daemon_status, daemon_stop
    std::string sessionName;
    std::string windowName;
    std::string newName;
    std::string command;
    std::string scriptPath;
    std::string keys;
    std::string sentinel = "osc133"; // osc133, token, none
    std::string shell = "auto";      // auto, bash, posix, powershell, pwsh, cmd
    std::string mode = "default";    // default, quiescence, sentinel
    std::string promptDetection = "quiescence"; // quiescence, sentinel
    bool detached = false;
    bool isRegex = false;
    uint32_t quietMs = 200;
    uint32_t timeoutMs = 30000;

    std::string serialize() const;
    static IpcRequest deserialize(const std::string& data);
};

struct IpcResponse {
    bool success = true;
    std::string errorMessage;
    int exitCode = 0;
    std::string output;
    std::vector<SessionInfo> sessions;
    std::vector<WindowInfo> windows;

    std::string serialize() const;
    static IpcResponse deserialize(const std::string& data);
};

std::string getDefaultIpcEndpoint();

class IpcChannel {
public:
    virtual ~IpcChannel() = default;
    virtual bool writeMessage(const std::string& message) = 0;
    virtual bool readMessage(std::string& message, uint32_t timeoutMs = 0) = 0;
    virtual int pollReadable(uint32_t timeoutMs) { (void)timeoutMs; return 1; }
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
};

class IpcClient {
public:
    IpcClient();
    ~IpcClient();

    bool connect(const std::string& endpoint = "", uint32_t timeoutMs = 5000);
    bool sendRequest(const IpcRequest& request, IpcResponse& response, uint32_t timeoutMs = 30000);
    void disconnect();
    bool isConnected() const;

private:
    std::unique_ptr<IpcChannel> channel_;
};

class IpcServer {
public:
    using HandlerFunc = std::function<IpcResponse(const IpcRequest&)>;

    IpcServer();
    ~IpcServer();

    bool start(const std::string& endpoint = "");
    void stop();
    bool isRunning() const { return running_; }

    void setHandler(HandlerFunc handler) { handler_ = std::move(handler); }

private:
    void serverLoop();
    void handleClient(std::unique_ptr<IpcChannel> clientChannel);

    std::string endpoint_;
    std::atomic<bool> running_{false};
    HandlerFunc handler_;
    std::thread serverThread_;
    std::vector<std::thread> clientThreads_;
    std::mutex threadsMutex_;

#ifdef _WIN32
    void* stopEvent_ = nullptr;
#else
    int listenFd_ = -1;
    int stopPipe_[2] = {-1, -1};
#endif
};

} // namespace autoterm
