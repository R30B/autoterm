#include "autoterm/session.h"

#ifndef _WIN32

#include <sys/types.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <poll.h>
#include <termios.h>

#if defined(__has_include)
  #if __has_include(<pty.h>)
    #include <pty.h>
  #elif __has_include(<util.h>)
    #include <util.h>
  #elif __has_include(<libutil.h>)
    #include <libutil.h>
  #endif
#else
  #include <pty.h>
#endif

#include <iostream>
#include <sstream>
#include <vector>
#include <cstring>
#include <cerrno>

namespace autoterm {

namespace {

std::vector<std::string> tokenizeArgs(const std::string& cmd, const std::string& args) {
    std::string full = cmd;
    if (!args.empty()) {
        full += " " + args;
    }
    std::vector<std::string> tokens;
    std::string current;
    bool inQuotes = false;
    char quoteChar = '\0';

    for (size_t i = 0; i < full.size(); ++i) {
        char c = full[i];
        if (inQuotes) {
            if (c == quoteChar) {
                inQuotes = false;
            } else if (c == '\\' && i + 1 < full.size()) {
                current += full[++i];
            } else {
                current += c;
            }
        } else {
            if (c == '\'' || c == '"') {
                inQuotes = true;
                quoteChar = c;
            } else if (std::isspace(static_cast<unsigned char>(c))) {
                if (!current.empty()) {
                    tokens.push_back(current);
                    current.clear();
                }
            } else {
                current += c;
            }
        }
    }
    if (!current.empty()) {
        tokens.push_back(current);
    }
    return tokens;
}

} // namespace

std::pair<uint16_t, uint16_t> getHostTerminalSize() {
    struct winsize ws{};
    if (ioctl(STDIN_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        return {ws.ws_col, ws.ws_row};
    }
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        return {ws.ws_col, ws.ws_row};
    }
    int ttyFd = open("/dev/tty", O_RDWR | O_NOCTTY);
    if (ttyFd >= 0) {
        int res = ioctl(ttyFd, TIOCGWINSZ, &ws);
        close(ttyFd);
        if (res == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
            return {ws.ws_col, ws.ws_row};
        }
    }
    return {80, 24};
}

TerminalSession::TerminalSession(const SessionConfig& config) {
    init(config);
}

TerminalSession::TerminalSession(const std::string& command,
                               const std::string& args,
                               const std::string& workingDirectory,
                               const std::vector<std::pair<std::string, std::string>>& environment,
                               uint16_t cols,
                               uint16_t rows) {
    SessionConfig config;
    config.command = command;
    config.args = args;
    config.workingDirectory = workingDirectory;
    config.environment = environment;
    config.cols = cols;
    config.rows = rows;
    init(config);
}

TerminalSession::~TerminalSession() {
    cleanup();
}

TerminalSession::TerminalSession(TerminalSession&& other) noexcept {
    *this = std::move(other);
}

TerminalSession& TerminalSession::operator=(TerminalSession&& other) noexcept {
    if (this != &other) {
        cleanup();

        config_ = std::move(other.config_);
        valid_ = other.valid_;
        lastError_ = other.lastError_;
        cols_ = other.cols_;
        rows_ = other.rows_;
        masterFd_ = other.masterFd_;
        childPid_ = other.childPid_;
        stopThreads_.store(other.stopThreads_.load());
        eof_.store(other.eof_.load());
        exited_.store(other.exited_.load());
        exitCode_.store(other.exitCode_.load());

        if (other.readerThread_.joinable()) {
            readerThread_ = std::move(other.readerThread_);
        }
        if (other.waitThread_.joinable()) {
            waitThread_ = std::move(other.waitThread_);
        }

        {
            std::lock_guard<std::mutex> lock(other.bufferMutex_);
            buffer_ = std::move(other.buffer_);
            outputCallback_ = std::move(other.outputCallback_);
        }

        other.valid_ = false;
        other.masterFd_ = -1;
        other.childPid_ = -1;
    }
    return *this;
}

void TerminalSession::init(const SessionConfig& config) {
    config_ = config;
    valid_ = false;
    lastError_ = AutoTermError::Success;

    if (config_.command.empty()) {
        lastError_ = AutoTermError::InvalidArgument;
        return;
    }

    if (!config_.workingDirectory.empty()) {
        struct stat st{};
        if (stat(config_.workingDirectory.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
            lastError_ = AutoTermError::InvalidDirectory;
            return;
        }
    }

    std::vector<std::string> tokenized = tokenizeArgs(config_.command, config_.args);
    if (tokenized.empty()) {
        lastError_ = AutoTermError::InvalidArgument;
        return;
    }

    auto [hostCols, hostRows] = getHostTerminalSize();
    uint16_t effectiveCols = config_.cols > 0 ? config_.cols : hostCols;
    uint16_t effectiveRows = config_.rows > 0 ? config_.rows : hostRows;
    cols_ = effectiveCols;
    rows_ = effectiveRows;

    struct winsize ws{};
    ws.ws_col = effectiveCols;
    ws.ws_row = effectiveRows;

    int masterFd = -1;
    int slaveFd = -1;

    if (openpty(&masterFd, &slaveFd, nullptr, nullptr, &ws) < 0) {
        lastError_ = AutoTermError::PtyCreationFailed;
        return;
    }

    int errPipe[2];
    if (pipe(errPipe) < 0) {
        close(masterFd);
        close(slaveFd);
        lastError_ = AutoTermError::ProcessSpawnFailed;
        return;
    }
    fcntl(errPipe[0], F_SETFD, FD_CLOEXEC);
    fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);

    pid_t pid = fork();
    if (pid < 0) {
        close(errPipe[0]);
        close(errPipe[1]);
        close(masterFd);
        close(slaveFd);
        lastError_ = AutoTermError::ProcessSpawnFailed;
        return;
    }

    if (pid == 0) {
        // ─── Child Process ──────────────────────────────────────────
        close(masterFd);
        close(errPipe[0]);

        setsid();
#if defined(TIOCSCTTY)
        ioctl(slaveFd, TIOCSCTTY, 0);
#endif

        dup2(slaveFd, STDIN_FILENO);
        dup2(slaveFd, STDOUT_FILENO);
        dup2(slaveFd, STDERR_FILENO);

        if (slaveFd > STDERR_FILENO) {
            close(slaveFd);
        }

        if (!config_.workingDirectory.empty()) {
            if (chdir(config_.workingDirectory.c_str()) != 0) {
                int err = errno;
                (void)write(errPipe[1], &err, sizeof(err));
                _exit(127);
            }
        }

        for (const auto& [k, v] : config_.environment) {
            setenv(k.c_str(), v.c_str(), 1);
        }

        // Prevent child shell from inheriting parent's PTYs, IPC sockets, or log FDs
        long maxFd = sysconf(_SC_OPEN_MAX);
        if (maxFd < 0 || maxFd > 65536) maxFd = 4096;
        for (int fd = 3; fd < static_cast<int>(maxFd); ++fd) {
            if (fd != errPipe[1]) {
                ::close(fd);
            }
        }

        std::vector<char*> argv;
        argv.reserve(tokenized.size() + 1);
        for (auto& s : tokenized) {
            argv.push_back(s.data());
        }
        argv.push_back(nullptr);

        execvp(argv[0], argv.data());
        int err = errno;
        (void)write(errPipe[1], &err, sizeof(err));
        close(errPipe[1]);
        _exit(127);
    }

    // ─── Parent Process ─────────────────────────────────────────────
    close(slaveFd);
    close(errPipe[1]);

    int childErr = 0;
    ssize_t n = read(errPipe[0], &childErr, sizeof(childErr));
    close(errPipe[0]);

    if (n > 0) {
        // Child failed execvp
        close(masterFd);
        int status = 0;
        waitpid(pid, &status, 0);
        valid_ = false;
        masterFd_ = -1;
        childPid_ = -1;
        if (childErr == ENOENT) {
            lastError_ = AutoTermError::ProcessNotFound;
        } else {
            lastError_ = AutoTermError::ProcessSpawnFailed;
        }
        return;
    }

    masterFd_ = masterFd;
    childPid_ = pid;
    valid_ = true;

    // Close masterFd on exec and set non-blocking for smooth polling
    fcntl(masterFd_, F_SETFD, FD_CLOEXEC);
    int flags = fcntl(masterFd_, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(masterFd_, F_SETFL, flags | O_NONBLOCK);
    }

    startReaderThread();
    startWaitThread();
}

void TerminalSession::startReaderThread() {
    readerThread_ = std::thread([this]() {
        char readBuf[4096];

        while (!stopThreads_.load()) {
            struct pollfd pfd{};
            pfd.fd = masterFd_;
            pfd.events = POLLIN;

            int ret = poll(&pfd, 1, 100); // 100ms poll timeout
            if (ret < 0) {
                if (errno == EINTR) continue;
                break;
            }

            if (ret > 0 && (pfd.revents & POLLIN)) {
                ssize_t bytesRead = read(masterFd_, readBuf, sizeof(readBuf));
                if (bytesRead > 0) {
                    std::string chunk(readBuf, bytesRead);
                    std::function<void(const std::string&)> cb;
                    {
                        std::lock_guard<std::mutex> lock(bufferMutex_);
                        buffer_ += chunk;
                        cb = outputCallback_;
                    }
                    if (cb) {
                        cb(chunk);
                    }
                    bufferCv_.notify_all();
                } else if (bytesRead == 0 || (bytesRead < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                    break;
                }
            }

            if (ret > 0 && (pfd.revents & (POLLHUP | POLLERR | POLLNVAL))) {
                // Drain any remaining bytes
                ssize_t bytesRead = read(masterFd_, readBuf, sizeof(readBuf));
                if (bytesRead > 0) {
                    std::string chunk(readBuf, bytesRead);
                    std::function<void(const std::string&)> cb;
                    {
                        std::lock_guard<std::mutex> lock(bufferMutex_);
                        buffer_ += chunk;
                        cb = outputCallback_;
                    }
                    if (cb) {
                        cb(chunk);
                    }
                    bufferCv_.notify_all();
                }
                break;
            }
        }

        eof_.store(true);
        bufferCv_.notify_all();
    });
}

void TerminalSession::startWaitThread() {
    waitThread_ = std::thread([this]() {
        if (childPid_ <= 0) return;

        int status = 0;
        waitpid(childPid_, &status, 0);

        if (WIFEXITED(status)) {
            exitCode_.store(WEXITSTATUS(status));
        } else if (WIFSIGNALED(status)) {
            exitCode_.store(128 + WTERMSIG(status));
        } else {
            exitCode_.store(0);
        }

        exited_.store(true);
        exitCv_.notify_all();
    });
}

bool TerminalSession::isRunning() {
    if (!valid_ || childPid_ <= 0) return false;
    return !exited_.load();
}

bool TerminalSession::waitForExit(uint32_t timeoutMs) {
    if (!valid_ || childPid_ <= 0) return true;
    if (exited_.load()) return true;

    std::unique_lock<std::mutex> lock(exitMutex_);
    if (timeoutMs == 0xFFFFFFFF) {
        exitCv_.wait(lock, [this]() { return exited_.load(); });
        return true;
    }
    return exitCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this]() { return exited_.load(); });
}

void TerminalSession::terminate() {
    if (!valid_ || childPid_ <= 0) return;

    if (!exited_.load()) {
        kill(childPid_, SIGHUP);
        kill(childPid_, SIGTERM);

        // Wait up to 300ms before SIGKILL
        auto start = std::chrono::steady_clock::now();
        while (!exited_.load()) {
            if (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() > 300) {
                kill(childPid_, SIGKILL);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // Wait up to 300ms for process reaping after SIGKILL
        start = std::chrono::steady_clock::now();
        while (!exited_.load() && std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() < 300) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
}

bool TerminalSession::sendInput(const std::string& input) {
    if (!valid_ || masterFd_ < 0) return false;

    const char* ptr = input.data();
    size_t remaining = input.size();

    while (remaining > 0) {
        ssize_t written = write(masterFd_, ptr, remaining);
        if (written < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        ptr += written;
        remaining -= written;
    }
    return true;
}

std::string TerminalSession::readAvailable() {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    std::string result = std::move(buffer_);
    buffer_.clear();
    return result;
}

bool TerminalSession::waitForData(uint32_t timeoutMs) {
    std::unique_lock<std::mutex> lock(bufferMutex_);
    if (!buffer_.empty()) return true;
    if (eof_.load()) return false;

    return bufferCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this]() {
        return !buffer_.empty() || eof_.load();
    });
}

std::string TerminalSession::getBufferedOutput() {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    return buffer_;
}

void TerminalSession::clearBuffer() {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    buffer_.clear();
}

void TerminalSession::cleanup() {
    stopThreads_.store(true);

    if (masterFd_ >= 0) {
        // Closing masterFd wakes up poll/read
        close(masterFd_);
        masterFd_ = -1;
    }

    if (readerThread_.joinable()) {
        readerThread_.join();
    }
    if (waitThread_.joinable()) {
        waitThread_.join();
    }

    valid_ = false;
    childPid_ = -1;
}

bool TerminalSession::resize(uint16_t cols, uint16_t rows) {
    if (!valid_ || masterFd_ < 0 || cols == 0 || rows == 0) return false;
    if (cols == cols_ && rows == rows_) return true;
    struct winsize ws{};
    ws.ws_col = cols;
    ws.ws_row = rows;
    if (ioctl(masterFd_, TIOCSWINSZ, &ws) == 0) {
        cols_ = cols;
        rows_ = rows;
        std::function<void(uint16_t, uint16_t)> cb;
        {
            std::lock_guard<std::mutex> lock(bufferMutex_);
            cb = resizeCallback_;
        }
        if (cb) {
            cb(cols, rows);
        }
        return true;
    }
    return false;
}

} // namespace autoterm

#endif // !_WIN32
