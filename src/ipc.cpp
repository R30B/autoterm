#include "autoterm/ipc.h"
#include <yaml-cpp/yaml.h>
#include <iostream>
#include <cstring>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
#include <lmcons.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <poll.h>
#include <pwd.h>
#include <fcntl.h>
#endif

namespace autoterm {

// ─── Serialization ──────────────────────────────────────────────────────────

static YAML::Node serializeWindowInfo(const WindowInfo& w) {
    YAML::Node wNode;
    wNode["name"] = w.name;
    wNode["pid"] = w.pid;
    wNode["status"] = w.status;
    wNode["active"] = w.active;
    wNode["uptimeSec"] = w.uptimeSec;
    wNode["promptDetection"] = w.promptDetection;
    wNode["logFile"] = w.logFile;
    return wNode;
}

static WindowInfo deserializeWindowInfo(const YAML::Node& wNode) {
    WindowInfo w;
    if (wNode["name"]) w.name = wNode["name"].as<std::string>();
    if (wNode["pid"]) w.pid = wNode["pid"].as<int>();
    if (wNode["status"]) w.status = wNode["status"].as<std::string>();
    if (wNode["active"]) w.active = wNode["active"].as<bool>();
    if (wNode["uptimeSec"]) w.uptimeSec = wNode["uptimeSec"].as<uint64_t>();
    if (wNode["promptDetection"]) w.promptDetection = wNode["promptDetection"].as<std::string>();
    if (wNode["logFile"]) w.logFile = wNode["logFile"].as<std::string>();
    return w;
}

std::string IpcRequest::serialize() const {
    YAML::Node node;
    node["action"] = action;
    node["sessionName"] = sessionName;
    node["windowName"] = windowName;
    node["newName"] = newName;
    node["command"] = command;
    node["scriptPath"] = scriptPath;
    node["keys"] = keys;
    node["sentinel"] = sentinel;
    node["shell"] = shell;
    node["mode"] = mode;
    node["promptDetection"] = promptDetection;
    node["detached"] = detached;
    node["isRegex"] = isRegex;
    node["quietMs"] = quietMs;
    node["timeoutMs"] = timeoutMs;

    YAML::Emitter emitter;
    emitter << node;
    return emitter.c_str();
}

IpcRequest IpcRequest::deserialize(const std::string& data) {
    IpcRequest req;
    try {
        YAML::Node node = YAML::Load(data);
        if (node["action"]) req.action = node["action"].as<std::string>();
        if (node["sessionName"]) req.sessionName = node["sessionName"].as<std::string>();
        if (node["windowName"]) req.windowName = node["windowName"].as<std::string>();
        if (node["newName"]) req.newName = node["newName"].as<std::string>();
        if (node["command"]) req.command = node["command"].as<std::string>();
        if (node["scriptPath"]) req.scriptPath = node["scriptPath"].as<std::string>();
        if (node["keys"]) req.keys = node["keys"].as<std::string>();
        if (node["sentinel"]) req.sentinel = node["sentinel"].as<std::string>();
        if (node["shell"]) req.shell = node["shell"].as<std::string>();
        if (node["mode"]) req.mode = node["mode"].as<std::string>();
        if (node["promptDetection"]) req.promptDetection = node["promptDetection"].as<std::string>();
        if (node["detached"]) req.detached = node["detached"].as<bool>();
        if (node["isRegex"]) req.isRegex = node["isRegex"].as<bool>();
        if (node["quietMs"]) req.quietMs = node["quietMs"].as<uint32_t>();
        if (node["timeoutMs"]) req.timeoutMs = node["timeoutMs"].as<uint32_t>();
    } catch (...) {
        // Fallback on corrupt input
    }
    return req;
}

std::string IpcResponse::serialize() const {
    YAML::Node node;
    node["success"] = success;
    node["errorMessage"] = errorMessage;
    node["exitCode"] = exitCode;
    node["output"] = output;

    if (!sessions.empty()) {
        YAML::Node sList;
        for (const auto& s : sessions) {
            YAML::Node item;
            item["name"] = s.name;
            item["pid"] = s.pid;
            item["status"] = s.status;
            item["uptimeSec"] = s.uptimeSec;
            item["logFile"] = s.logFile;
            item["activeWindow"] = s.activeWindow;
            if (!s.windows.empty()) {
                YAML::Node wList;
                for (const auto& w : s.windows) {
                    wList.push_back(serializeWindowInfo(w));
                }
                item["windows"] = wList;
            }
            sList.push_back(item);
        }
        node["sessions"] = sList;
    }

    if (!windows.empty()) {
        YAML::Node wList;
        for (const auto& w : windows) {
            wList.push_back(serializeWindowInfo(w));
        }
        node["windows"] = wList;
    }

    YAML::Emitter emitter;
    emitter << node;
    return emitter.c_str();
}

IpcResponse IpcResponse::deserialize(const std::string& data) {
    IpcResponse resp;
    try {
        YAML::Node node = YAML::Load(data);
        if (node["success"]) resp.success = node["success"].as<bool>();
        if (node["errorMessage"]) resp.errorMessage = node["errorMessage"].as<std::string>();
        if (node["exitCode"]) resp.exitCode = node["exitCode"].as<int>();
        if (node["output"]) resp.output = node["output"].as<std::string>();
        if (node["sessions"] && node["sessions"].IsSequence()) {
            for (const auto& item : node["sessions"]) {
                SessionInfo s;
                if (item["name"]) s.name = item["name"].as<std::string>();
                if (item["pid"]) s.pid = item["pid"].as<int>();
                if (item["status"]) s.status = item["status"].as<std::string>();
                if (item["uptimeSec"]) s.uptimeSec = item["uptimeSec"].as<uint64_t>();
                if (item["logFile"]) s.logFile = item["logFile"].as<std::string>();
                if (item["activeWindow"]) s.activeWindow = item["activeWindow"].as<std::string>();
                if (item["windows"] && item["windows"].IsSequence()) {
                    for (const auto& wItem : item["windows"]) {
                        s.windows.push_back(deserializeWindowInfo(wItem));
                    }
                }
                resp.sessions.push_back(s);
            }
        }
        if (node["windows"] && node["windows"].IsSequence()) {
            for (const auto& wItem : node["windows"]) {
                resp.windows.push_back(deserializeWindowInfo(wItem));
            }
        }
    } catch (...) {
        resp.success = false;
        resp.errorMessage = "Failed to deserialize IPC response";
    }
    return resp;
}

// ─── Default Endpoint ───────────────────────────────────────────────────────

std::string getDefaultIpcEndpoint() {
#ifdef _WIN32
    char username[UNLEN + 1];
    DWORD username_len = UNLEN + 1;
    if (GetUserNameA(username, &username_len)) {
        return std::string("\\\\.\\pipe\\autoterm_") + username;
    }
    return "\\\\.\\pipe\\autoterm_default";
#else
    const char* user = getenv("USER");
    if (!user) {
        struct passwd* pw = getpwuid(getuid());
        if (pw) user = pw->pw_name;
    }
    if (user) {
        return std::string("/tmp/autoterm_") + user + ".sock";
    }
    return "/tmp/autoterm_default.sock";
#endif
}

// ─── Platform Channel Implementations ──────────────────────────────────────

#ifdef _WIN32

class IpcChannelWin : public IpcChannel {
public:
    explicit IpcChannelWin(HANDLE hPipe) : hPipe_(hPipe) {}
    ~IpcChannelWin() override { close(); }

    bool writeMessage(const std::string& message) override {
        if (hPipe_ == INVALID_HANDLE_VALUE) return false;

        uint32_t len = static_cast<uint32_t>(message.size());
        DWORD written = 0;
        if (!WriteFile(hPipe_, &len, sizeof(len), &written, NULL) || written != sizeof(len)) {
            return false;
        }

        if (len > 0) {
            DWORD totalWritten = 0;
            while (totalWritten < len) {
                DWORD toWrite = len - totalWritten;
                if (!WriteFile(hPipe_, message.data() + totalWritten, toWrite, &written, NULL) || written == 0) {
                    return false;
                }
                totalWritten += written;
            }
        }
        FlushFileBuffers(hPipe_);
        return true;
    }

    bool readMessage(std::string& message, uint32_t timeoutMs = 0) override {
        if (hPipe_ == INVALID_HANDLE_VALUE) return false;

        uint32_t len = 0;
        DWORD read = 0;
        if (!ReadFile(hPipe_, &len, sizeof(len), &read, NULL) || read != sizeof(len)) {
            return false;
        }

        if (len == 0) {
            message.clear();
            return true;
        }

        message.resize(len);
        DWORD totalRead = 0;
        while (totalRead < len) {
            DWORD toRead = len - totalRead;
            if (!ReadFile(hPipe_, &message[totalRead], toRead, &read, NULL) || read == 0) {
                return false;
            }
            totalRead += read;
        }
        return true;
    }

    void close() override {
        if (hPipe_ != INVALID_HANDLE_VALUE) {
            CloseHandle(hPipe_);
            hPipe_ = INVALID_HANDLE_VALUE;
        }
    }

    bool isOpen() const override {
        return hPipe_ != INVALID_HANDLE_VALUE;
    }

private:
    HANDLE hPipe_ = INVALID_HANDLE_VALUE;
};

#else

class IpcChannelPosix : public IpcChannel {
public:
    explicit IpcChannelPosix(int fd) : fd_(fd) {}
    ~IpcChannelPosix() override { close(); }

    bool writeMessage(const std::string& message) override {
        if (fd_ < 0) return false;

        uint32_t len = static_cast<uint32_t>(message.size());
        size_t written = 0;
        const char* lenPtr = reinterpret_cast<const char*>(&len);
        while (written < sizeof(len)) {
            ssize_t res = write(fd_, lenPtr + written, sizeof(len) - written);
            if (res <= 0) return false;
            written += static_cast<size_t>(res);
        }

        size_t totalWritten = 0;
        while (totalWritten < len) {
            ssize_t res = write(fd_, message.data() + totalWritten, len - totalWritten);
            if (res <= 0) return false;
            totalWritten += static_cast<size_t>(res);
        }
        return true;
    }

    bool readMessage(std::string& message, uint32_t timeoutMs = 0) override {
        if (fd_ < 0) return false;

        if (timeoutMs > 0) {
            struct pollfd pfd;
            pfd.fd = fd_;
            pfd.events = POLLIN;
            int ret = poll(&pfd, 1, static_cast<int>(timeoutMs));
            if (ret <= 0) return false;
        }

        uint32_t len = 0;
        size_t totalRead = 0;
        char* lenPtr = reinterpret_cast<char*>(&len);
        while (totalRead < sizeof(len)) {
            ssize_t res = read(fd_, lenPtr + totalRead, sizeof(len) - totalRead);
            if (res <= 0) return false;
            totalRead += static_cast<size_t>(res);
        }

        if (len == 0) {
            message.clear();
            return true;
        }

        message.resize(len);
        totalRead = 0;
        while (totalRead < len) {
            ssize_t res = read(fd_, &message[totalRead], len - totalRead);
            if (res <= 0) return false;
            totalRead += static_cast<size_t>(res);
        }
        return true;
    }

    int pollReadable(uint32_t timeoutMs) override {
        if (fd_ < 0) return -1;
        struct pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        int ret = poll(&pfd, 1, static_cast<int>(timeoutMs));
        if (ret < 0) {
            return (errno == EINTR) ? 0 : -1;
        }
        if (ret == 0) return 0;
        if (pfd.revents & (POLLERR | POLLNVAL)) return -1;
        return 1;
    }

    void close() override {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    bool isOpen() const override {
        return fd_ >= 0;
    }

private:
    int fd_ = -1;
};

#endif

// ─── IpcClient ─────────────────────────────────────────────────────────────

IpcClient::IpcClient() = default;
IpcClient::~IpcClient() { disconnect(); }

bool IpcClient::connect(const std::string& endpoint, uint32_t timeoutMs) {
    disconnect();
    std::string ep = endpoint.empty() ? getDefaultIpcEndpoint() : endpoint;

#ifdef _WIN32
    auto start = std::chrono::steady_clock::now();
    while (true) {
        HANDLE hPipe = CreateFileA(
            ep.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            NULL,
            OPEN_EXISTING,
            0,
            NULL
        );

        if (hPipe != INVALID_HANDLE_VALUE) {
            channel_ = std::make_unique<IpcChannelWin>(hPipe);
            return true;
        }

        DWORD err = GetLastError();
        if (err != ERROR_PIPE_BUSY && err != ERROR_FILE_NOT_FOUND) {
            return false;
        }

        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= timeoutMs) {
            return false;
        }

        WaitNamedPipeA(ep.c_str(), 100);
    }
#else
    int sockFd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sockFd < 0) return false;
    fcntl(sockFd, F_SETFD, FD_CLOEXEC);

    struct sockaddr_un addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, ep.c_str(), sizeof(addr.sun_path) - 1);

    auto start = std::chrono::steady_clock::now();
    while (true) {
        if (::connect(sockFd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0) {
            channel_ = std::make_unique<IpcChannelPosix>(sockFd);
            return true;
        }

        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= timeoutMs) {
            ::close(sockFd);
            return false;
        }
        usleep(50000); // 50ms
    }
#endif
}

bool IpcClient::sendRequest(const IpcRequest& request, IpcResponse& response, uint32_t timeoutMs) {
    if (!channel_ || !channel_->isOpen()) return false;

    std::string reqStr = request.serialize();
    if (!channel_->writeMessage(reqStr)) {
        return false;
    }

    std::string respStr;
    if (!channel_->readMessage(respStr, timeoutMs)) {
        return false;
    }

    response = IpcResponse::deserialize(respStr);
    return true;
}

void IpcClient::disconnect() {
    if (channel_) {
        channel_->close();
        channel_.reset();
    }
}

bool IpcClient::isConnected() const {
    return channel_ && channel_->isOpen();
}

// ─── IpcServer ─────────────────────────────────────────────────────────────

IpcServer::IpcServer() {
#ifdef _WIN32
    stopEvent_ = CreateEventA(NULL, TRUE, FALSE, NULL);
#else
    if (pipe(stopPipe_) != 0) {
        stopPipe_[0] = stopPipe_[1] = -1;
    } else {
        fcntl(stopPipe_[0], F_SETFD, FD_CLOEXEC);
        fcntl(stopPipe_[1], F_SETFD, FD_CLOEXEC);
    }
#endif
}

IpcServer::~IpcServer() {
    stop();
#ifdef _WIN32
    if (stopEvent_) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
#else
    if (stopPipe_[0] >= 0) ::close(stopPipe_[0]);
    if (stopPipe_[1] >= 0) ::close(stopPipe_[1]);
#endif
}

bool IpcServer::start(const std::string& endpoint) {
    if (running_) return true;

    endpoint_ = endpoint.empty() ? getDefaultIpcEndpoint() : endpoint;
    running_ = true;

#ifdef _WIN32
    ResetEvent(static_cast<HANDLE>(stopEvent_));
#endif

    serverThread_ = std::thread(&IpcServer::serverLoop, this);
    return true;
}

void IpcServer::stop() {
    if (!running_) return;
    running_ = false;

#ifdef _WIN32
    if (stopEvent_) {
        SetEvent(static_cast<HANDLE>(stopEvent_));
    }
#else
    if (stopPipe_[1] >= 0) {
        char b = 1;
        write(stopPipe_[1], &b, 1);
    }
    if (listenFd_ >= 0) {
        ::close(listenFd_);
        listenFd_ = -1;
    }
    unlink(endpoint_.c_str());
#endif

    if (serverThread_.joinable()) {
        serverThread_.join();
    }

    std::lock_guard<std::mutex> lock(threadsMutex_);
    for (auto& t : clientThreads_) {
        if (t.joinable()) {
            t.join();
        }
    }
    clientThreads_.clear();
}

void IpcServer::handleClient(std::unique_ptr<IpcChannel> clientChannel) {
    while (running_ && clientChannel->isOpen()) {
#ifndef _WIN32
        int pr = clientChannel->pollReadable(100);
        if (pr == 0) continue;
        if (pr < 0) break;
#endif
        std::string reqStr;
        if (!clientChannel->readMessage(reqStr)) {
            break;
        }

        IpcRequest req = IpcRequest::deserialize(reqStr);
        IpcResponse resp;
        if (handler_) {
            resp = handler_(req);
        } else {
            resp.success = false;
            resp.errorMessage = "No handler configured";
        }

        std::string respStr = resp.serialize();
        if (!clientChannel->writeMessage(respStr)) {
            break;
        }
    }
    clientChannel->close();
}

void IpcServer::serverLoop() {
#ifdef _WIN32
    HANDLE hStop = static_cast<HANDLE>(stopEvent_);

    while (running_) {
        HANDLE hPipe = CreateNamedPipeA(
            endpoint_.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            65536,
            65536,
            0,
            NULL
        );

        if (hPipe == INVALID_HANDLE_VALUE) {
            break;
        }

        OVERLAPPED ov = {0};
        HANDLE hConnectEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
        ov.hEvent = hConnectEvent;

        BOOL connected = ConnectNamedPipe(hPipe, &ov);
        DWORD err = GetLastError();

        if (!connected && err == ERROR_IO_PENDING) {
            HANDLE handles[2] = {hStop, hConnectEvent};
            DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (waitRes == WAIT_OBJECT_0) {
                // stopEvent_ fired
                CancelIo(hPipe);
                CloseHandle(hPipe);
                CloseHandle(hConnectEvent);
                break;
            } else if (waitRes == WAIT_OBJECT_0 + 1) {
                connected = TRUE;
            }
        } else if (!connected && err == ERROR_PIPE_CONNECTED) {
            connected = TRUE;
        }

        CloseHandle(hConnectEvent);

        if (!running_) {
            CloseHandle(hPipe);
            break;
        }

        if (connected) {
            std::lock_guard<std::mutex> lock(threadsMutex_);
            clientThreads_.emplace_back([this, hPipe]() {
                auto channel = std::make_unique<IpcChannelWin>(hPipe);
                handleClient(std::move(channel));
            });
        } else {
            CloseHandle(hPipe);
        }
    }
#else
    unlink(endpoint_.c_str());

    listenFd_ = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listenFd_ < 0) {
        running_ = false;
        return;
    }
    fcntl(listenFd_, F_SETFD, FD_CLOEXEC);

    struct sockaddr_un addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, endpoint_.c_str(), sizeof(addr.sun_path) - 1);

    if (bind(listenFd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(listenFd_, SOMAXCONN) != 0) {
        ::close(listenFd_);
        listenFd_ = -1;
        running_ = false;
        return;
    }

    while (running_) {
        struct pollfd pfds[2];
        pfds[0].fd = listenFd_;
        pfds[0].events = POLLIN;
        pfds[1].fd = stopPipe_[0];
        pfds[1].events = POLLIN;

        int ret = poll(pfds, 2, -1);
        if (ret <= 0) break;

        if (pfds[1].revents & POLLIN) {
            break;
        }

        if (pfds[0].revents & POLLIN) {
            int clientFd = accept(listenFd_, NULL, NULL);
            if (clientFd >= 0) {
                fcntl(clientFd, F_SETFD, FD_CLOEXEC);
                std::lock_guard<std::mutex> lock(threadsMutex_);
                clientThreads_.emplace_back([this, clientFd]() {
                    auto channel = std::make_unique<IpcChannelPosix>(clientFd);
                    handleClient(std::move(channel));
                });
            }
        }
    }

    if (listenFd_ >= 0) {
        ::close(listenFd_);
        listenFd_ = -1;
    }
    unlink(endpoint_.c_str());
#endif
}

} // namespace autoterm
