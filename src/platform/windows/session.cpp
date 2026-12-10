#include "autoterm/session.h"
#include <iostream>
#include <sstream>
#include <vector>

namespace autoterm {

static std::wstring utf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), nullptr, 0);
    std::wstring wstr(sizeNeeded, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), &wstr[0], sizeNeeded);
    return wstr;
}

std::pair<uint16_t, uint16_t> getHostTerminalSize() {
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(hOut, &csbi)) {
        uint16_t cols = static_cast<uint16_t>(csbi.srWindow.Right - csbi.srWindow.Left + 1);
        uint16_t rows = static_cast<uint16_t>(csbi.srWindow.Bottom - csbi.srWindow.Top + 1);
        if (cols > 0 && rows > 0) {
            return {cols, rows};
        }
    }
    // Fallback: try querying CONOUT$ directly (useful if stdout was redirected)
    HANDLE hConOut = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hConOut != INVALID_HANDLE_VALUE) {
        if (GetConsoleScreenBufferInfo(hConOut, &csbi)) {
            uint16_t cols = static_cast<uint16_t>(csbi.srWindow.Right - csbi.srWindow.Left + 1);
            uint16_t rows = static_cast<uint16_t>(csbi.srWindow.Bottom - csbi.srWindow.Top + 1);
            CloseHandle(hConOut);
            if (cols > 0 && rows > 0) {
                return {cols, rows};
            }
        } else {
            CloseHandle(hConOut);
        }
    }
    return {120, 30};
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
        hPC_ = other.hPC_;
        hPipeIn_ = other.hPipeIn_;
        hPipeOut_ = other.hPipeOut_;
        pi_ = other.pi_;
        attrList_ = other.attrList_;
        stopThreads_.store(other.stopThreads_.load());
        eof_.store(other.eof_.load());
        exited_.store(other.exited_.load());
        exitCode_.store(other.exitCode_.load());

        {
            std::lock_guard<std::mutex> lock(other.bufferMutex_);
            buffer_ = std::move(other.buffer_);
        }

        readerThread_ = std::move(other.readerThread_);
        waitThread_ = std::move(other.waitThread_);

        other.valid_ = false;
        other.hPC_ = nullptr;
        other.hPipeIn_ = INVALID_HANDLE_VALUE;
        other.hPipeOut_ = INVALID_HANDLE_VALUE;
        other.pi_ = {};
        other.attrList_ = nullptr;
    }
    return *this;
}

void TerminalSession::init(const SessionConfig& config) {
    config_ = config;
    valid_ = false;
    lastError_ = AutoTermError::Success;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hPipePTYIn = INVALID_HANDLE_VALUE;
    HANDLE hPipePTYOut = INVALID_HANDLE_VALUE;

    // Create pipes with inheritable handles for PTY
    if (!CreatePipe(&hPipePTYIn, &hPipeIn_, &sa, 0)) {
        lastError_ = AutoTermError::PipeCreationFailed;
        return;
    }

    if (!CreatePipe(&hPipeOut_, &hPipePTYOut, &sa, 0)) {
        CloseHandle(hPipePTYIn);
        CloseHandle(hPipeIn_);
        hPipeIn_ = INVALID_HANDLE_VALUE;
        lastError_ = AutoTermError::PipeCreationFailed;
        return;
    }

    // Don't let our parent-side handles be inherited by the child
    SetHandleInformation(hPipeIn_, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hPipeOut_, HANDLE_FLAG_INHERIT, 0);

    // Resolve effective terminal dimensions (auto-detect if 0)
    auto [hostCols, hostRows] = getHostTerminalSize();
    uint16_t effectiveCols = config_.cols > 0 ? config_.cols : hostCols;
    uint16_t effectiveRows = config_.rows > 0 ? config_.rows : hostRows;
    cols_ = effectiveCols;
    rows_ = effectiveRows;

    // Create pseudo console
    COORD size;
    size.X = static_cast<SHORT>(effectiveCols);
    size.Y = static_cast<SHORT>(effectiveRows);

    HRESULT hr = CreatePseudoConsole(size, hPipePTYIn, hPipePTYOut, 0, &hPC_);
    if (FAILED(hr)) {
        CloseHandle(hPipePTYIn);
        CloseHandle(hPipePTYOut);
        CloseHandle(hPipeIn_);
        CloseHandle(hPipeOut_);
        hPipeIn_ = INVALID_HANDLE_VALUE;
        hPipeOut_ = INVALID_HANDLE_VALUE;
        lastError_ = AutoTermError::ConPtyCreationFailed;
        return;
    }

    // Prepare startup info with attribute list
    SIZE_T attrListSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrListSize);

    attrList_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(malloc(attrListSize));
    if (!attrList_ || !InitializeProcThreadAttributeList(attrList_, 1, 0, &attrListSize)) {
        CloseHandle(hPipePTYIn);
        CloseHandle(hPipePTYOut);
        cleanup();
        lastError_ = AutoTermError::ProcessSpawnFailed;
        return;
    }

    if (!UpdateProcThreadAttribute(attrList_, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                   hPC_, sizeof(HPCON), nullptr, nullptr)) {
        CloseHandle(hPipePTYIn);
        CloseHandle(hPipePTYOut);
        cleanup();
        lastError_ = AutoTermError::ProcessSpawnFailed;
        return;
    }

    STARTUPINFOEXW siEx{};
    siEx.StartupInfo.cb = sizeof(STARTUPINFOEXW);
    siEx.lpAttributeList = attrList_;
    siEx.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    siEx.StartupInfo.hStdInput = nullptr;  // Binds to CONIN$ via ConPTY
    siEx.StartupInfo.hStdOutput = nullptr; // Binds to CONOUT$ via ConPTY
    siEx.StartupInfo.hStdError = nullptr;  // Binds to CONOUT$ via ConPTY

    // Build command line
    std::wstring fullCommand = utf8ToWide(config_.command);
    if (!config_.args.empty()) {
        fullCommand += L" " + utf8ToWide(config_.args);
    }
    std::vector<wchar_t> cmdLineBuf(fullCommand.begin(), fullCommand.end());
    cmdLineBuf.push_back(0);

    // Working directory
    std::wstring workDir;
    LPCWSTR lpWorkDir = nullptr;
    if (!config_.workingDirectory.empty()) {
        workDir = utf8ToWide(config_.workingDirectory);
        lpWorkDir = workDir.c_str();
    }

    // Environment block
    std::vector<wchar_t> envBlock;
    LPVOID lpEnvironment = nullptr;
    DWORD dwCreationFlags = EXTENDED_STARTUPINFO_PRESENT;

    if (!config_.environment.empty()) {
        for (const auto& kv : config_.environment) {
            std::wstring pair = utf8ToWide(kv.first + "=" + kv.second);
            envBlock.insert(envBlock.end(), pair.begin(), pair.end());
            envBlock.push_back(L'\0');
        }
        envBlock.push_back(L'\0');
        lpEnvironment = envBlock.data();
        dwCreationFlags |= CREATE_UNICODE_ENVIRONMENT;
    }

    BOOL success = CreateProcessW(
        nullptr,
        cmdLineBuf.data(),
        nullptr,
        nullptr,
        FALSE, // ConPTY connects child console via PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE; no handles inherited
        dwCreationFlags,
        lpEnvironment,
        lpWorkDir,
        &siEx.StartupInfo,
        &pi_
    );

    // Close the PTY pipe ends now that pseudo console is initialized
    CloseHandle(hPipePTYIn);
    CloseHandle(hPipePTYOut);

    if (!success) {
        DWORD err = GetLastError();
        cleanup();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            lastError_ = AutoTermError::ProcessNotFound;
        } else if (err == ERROR_DIRECTORY) {
            lastError_ = AutoTermError::InvalidDirectory;
        } else {
            lastError_ = AutoTermError::ProcessSpawnFailed;
        }
        return;
    }

    valid_ = true;
    startReaderThread();
    startWaitThread();
}

void TerminalSession::startReaderThread() {
    readerThread_ = std::thread([this]() {
        char chunk[1024];
        DWORD bytesRead = 0;
        while (!stopThreads_) {
            BOOL res = ReadFile(hPipeOut_, chunk, sizeof(chunk), &bytesRead, nullptr);
            if (!res || bytesRead == 0) {
                break;
            }
            std::function<void(const std::string&)> cb;
            {
                std::lock_guard<std::mutex> lock(bufferMutex_);
                buffer_.append(chunk, bytesRead);
                cb = outputCallback_;
            }
            bufferCv_.notify_all();
            if (cb) {
                cb(std::string(chunk, bytesRead));
            }
        }
        eof_ = true;
        bufferCv_.notify_all();
    });
}

void TerminalSession::startWaitThread() {
    waitThread_ = std::thread([this]() {
        if (pi_.hProcess && pi_.hProcess != INVALID_HANDLE_VALUE) {
            WaitForSingleObject(pi_.hProcess, INFINITE);
            DWORD code = 0;
            if (GetExitCodeProcess(pi_.hProcess, &code)) {
                exitCode_ = static_cast<int>(code);
            }
        }
        exited_ = true;
        exitCv_.notify_all();
    });
}

bool TerminalSession::isRunning() {
    if (!valid_ || pi_.hProcess == INVALID_HANDLE_VALUE || pi_.hProcess == nullptr) {
        return false;
    }
    DWORD code = 0;
    if (GetExitCodeProcess(pi_.hProcess, &code)) {
        if (code == STILL_ACTIVE) {
            return true;
        }
        exitCode_ = static_cast<int>(code);
        exited_ = true;
        return false;
    }
    return false;
}

bool TerminalSession::waitForExit(DWORD timeoutMs) {
    if (!valid_ || pi_.hProcess == INVALID_HANDLE_VALUE) {
        return true;
    }
    if (exited_) {
        return true;
    }
    std::unique_lock<std::mutex> lock(exitMutex_);
    if (timeoutMs == INFINITE) {
        exitCv_.wait(lock, [this]() { return exited_.load(); });
        return true;
    }
    return exitCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this]() { return exited_.load(); });
}

bool TerminalSession::sendInput(const std::string& input) {
    if (!valid_ || hPipeIn_ == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD bytesWritten = 0;
    BOOL res = WriteFile(hPipeIn_, input.data(), static_cast<DWORD>(input.size()), &bytesWritten, nullptr);
    return res && bytesWritten == input.size();
}

std::string TerminalSession::readAvailable() {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    std::string result = std::move(buffer_);
    buffer_.clear();
    return result;
}

bool TerminalSession::waitForData(uint32_t timeoutMs) {
    std::unique_lock<std::mutex> lock(bufferMutex_);
    if (!buffer_.empty()) {
        return true;
    }
    if (eof_) {
        return false;
    }
    return bufferCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this]() {
        return !buffer_.empty() || eof_.load();
    }) && !buffer_.empty();
}

std::string TerminalSession::getBufferedOutput() {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    return buffer_;
}

void TerminalSession::clearBuffer() {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    buffer_.clear();
}

void TerminalSession::terminate() {
    if (pi_.hProcess && pi_.hProcess != INVALID_HANDLE_VALUE) {
        DWORD code = 0;
        if (GetExitCodeProcess(pi_.hProcess, &code) && code == STILL_ACTIVE) {
            TerminateProcess(pi_.hProcess, 1);
        }
    }
    cleanup();
}

void TerminalSession::cleanup() {
    stopThreads_ = true;

    // Closing PseudoConsole unblocks ReadFile on hPipeOut_
    if (hPC_) {
        ClosePseudoConsole(hPC_);
        hPC_ = nullptr;
    }

    if (hPipeIn_ != INVALID_HANDLE_VALUE) {
        CloseHandle(hPipeIn_);
        hPipeIn_ = INVALID_HANDLE_VALUE;
    }

    if (hPipeOut_ != INVALID_HANDLE_VALUE) {
        CloseHandle(hPipeOut_);
        hPipeOut_ = INVALID_HANDLE_VALUE;
    }

    bufferCv_.notify_all();
    if (readerThread_.joinable()) {
        readerThread_.join();
    }

    if (waitThread_.joinable()) {
        exitCv_.notify_all();
        waitThread_.join();
    }

    if (pi_.hThread && pi_.hThread != INVALID_HANDLE_VALUE) {
        CloseHandle(pi_.hThread);
        pi_.hThread = nullptr;
    }

    if (pi_.hProcess && pi_.hProcess != INVALID_HANDLE_VALUE) {
        CloseHandle(pi_.hProcess);
        pi_.hProcess = nullptr;
    }

    if (attrList_) {
        DeleteProcThreadAttributeList(attrList_);
        free(attrList_);
        attrList_ = nullptr;
    }

    valid_ = false;
}

bool TerminalSession::resize(uint16_t cols, uint16_t rows) {
    if (!valid_ || !hPC_ || cols == 0 || rows == 0) return false;
    if (cols == cols_ && rows == rows_) return true;
    COORD coord{static_cast<SHORT>(cols), static_cast<SHORT>(rows)};
    HRESULT hr = ResizePseudoConsole(hPC_, coord);
    if (SUCCEEDED(hr)) {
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
