#pragma once

#include "autoterm/types.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/types.h>
#include <unistd.h>
#endif

#include <string>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <vector>
#include <chrono>
#include <functional>

namespace autoterm {

// Query current host terminal dimensions (stdout/stdin), or return fallback {80, 24}
std::pair<uint16_t, uint16_t> getHostTerminalSize();

class TerminalSession {
public:
    explicit TerminalSession(const SessionConfig& config);
    explicit TerminalSession(const std::string& command,
                            const std::string& args = "",
                            const std::string& workingDirectory = "",
                            const std::vector<std::pair<std::string, std::string>>& environment = {},
                            uint16_t cols = 0,
                            uint16_t rows = 0);
    ~TerminalSession();

    // Non-copyable, movable
    TerminalSession(const TerminalSession&) = delete;
    TerminalSession& operator=(const TerminalSession&) = delete;
    TerminalSession(TerminalSession&&) noexcept;
    TerminalSession& operator=(TerminalSession&&) noexcept;

    // Process & Session Status
    bool isValid() const { return valid_; }
    AutoTermError getLastError() const { return lastError_; }

#ifdef _WIN32
    HANDLE getProcessHandle() const { return pi_.hProcess; }
    DWORD getProcessId() const { return pi_.dwProcessId; }
    bool waitForExit(DWORD timeoutMs = INFINITE);
#else
    pid_t getProcessId() const { return childPid_; }
    bool waitForExit(uint32_t timeoutMs = 0xFFFFFFFF);
#endif

    bool isRunning();
    int exitCode() const { return exitCode_; }
    void terminate();

    // Terminal geometry & resizing
    bool resize(uint16_t cols, uint16_t rows);
    std::pair<uint16_t, uint16_t> getDimensions() const { return {cols_, rows_}; }
    uint16_t getCols() const { return cols_; }
    uint16_t getRows() const { return rows_; }

    // I/O Operations
    bool sendInput(const std::string& input);
    std::string readAvailable();
    bool waitForData(uint32_t timeoutMs);

    // Buffer access
    std::string getBufferedOutput();
    void clearBuffer();
    bool isEof() const { return eof_; }

    void setOutputCallback(std::function<void(const std::string&)> cb) {
        std::lock_guard<std::mutex> lock(bufferMutex_);
        outputCallback_ = std::move(cb);
    }

    std::function<void(const std::string&)> getOutputCallback() const {
        std::lock_guard<std::mutex> lock(bufferMutex_);
        return outputCallback_;
    }

    void setResizeCallback(std::function<void(uint16_t, uint16_t)> cb) {
        std::lock_guard<std::mutex> lock(bufferMutex_);
        resizeCallback_ = std::move(cb);
    }

private:
    void init(const SessionConfig& config);
    void startReaderThread();
    void startWaitThread();
    void cleanup();

    SessionConfig config_;
    bool valid_ = false;
    AutoTermError lastError_ = AutoTermError::Success;
    uint16_t cols_ = 80;
    uint16_t rows_ = 24;

#ifdef _WIN32
    HPCON hPC_ = nullptr;
    HANDLE hPipeIn_ = INVALID_HANDLE_VALUE;   // Write to child
    HANDLE hPipeOut_ = INVALID_HANDLE_VALUE;  // Read from child
    PROCESS_INFORMATION pi_{};
    LPPROC_THREAD_ATTRIBUTE_LIST attrList_ = nullptr;
#else
    int masterFd_ = -1;
    pid_t childPid_ = -1;
#endif

    // Reader thread & buffer state
    std::thread readerThread_;
    std::thread waitThread_;
    std::atomic<bool> stopThreads_{false};

    mutable std::mutex bufferMutex_;
    std::condition_variable bufferCv_;
    std::string buffer_;
    std::atomic<bool> eof_{false};
    std::function<void(const std::string&)> outputCallback_;
    std::function<void(uint16_t, uint16_t)> resizeCallback_;

    // Exit tracking
    std::atomic<bool> exited_{false};
    std::atomic<int> exitCode_{-1};
    mutable std::mutex exitMutex_;
    std::condition_variable exitCv_;
};

// Backward-compatibility alias
using ConPtySession = TerminalSession;

} // namespace autoterm
