#include "autoterm/expect.h"
#include "autoterm/ansi.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <memory>
#include <thread>

#ifndef _WIN32
#include <termios.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#endif

namespace autoterm {

ExpectEngine::ExpectEngine(ConPtySession& session)
    : session_(&session) {}

ExpectEngine::ExpectEngine(std::shared_ptr<ConPtySession> session)
    : session_(session.get()), ownedSession_(session) {}

MatchResult ExpectEngine::expect(const std::string& pattern, uint32_t timeoutMs) {
    MatchResult result;
    if (!session_ || !session_->isValid()) {
        result.error = AutoTermError::Unknown;
        return result;
    }

    std::unique_ptr<std::regex> compiledRegex;
    if (pattern.find_first_of(".*?+[](){}^$|\\") != std::string::npos) {
        try {
            compiledRegex = std::make_unique<std::regex>(pattern);
        } catch (const std::regex_error&) {
            compiledRegex = nullptr;
        }
    }

    auto start = std::chrono::steady_clock::now();

    while (true) {
        // Drain any newly available data from session
        buffer_ += session_->readAvailable();

        std::string searchTarget = stripAnsi_ ? stripAnsi(buffer_) : buffer_;

        // 1. Literal match first
        size_t pos = searchTarget.find(pattern);
        if (pos != std::string::npos) {
            result.matched = true;
            result.error = AutoTermError::Success;
            result.matchedText = pattern;
            result.beforeMatch = searchTarget.substr(0, pos);
            result.afterMatch = searchTarget.substr(pos + pattern.length());

            if (stripAnsi_) {
                size_t rawPos = buffer_.find(pattern);
                if (rawPos != std::string::npos) {
                    buffer_ = buffer_.substr(rawPos + pattern.length());
                } else {
                    buffer_ = result.afterMatch;
                }
            } else {
                buffer_ = result.afterMatch;
            }
            return result;
        }

        // 2. Regex fallback if pattern contains regex characters and literal didn't match
        if (compiledRegex) {
            std::smatch match;
            if (std::regex_search(searchTarget, match, *compiledRegex)) {
                result.matched = true;
                result.error = AutoTermError::Success;
                result.matchedText = match.str(0);
                result.beforeMatch = match.prefix().str();
                result.afterMatch = match.suffix().str();

                for (size_t i = 1; i < match.size(); ++i) {
                    result.captures.push_back(match.str(i));
                }

                if (stripAnsi_) {
                    size_t rawPos = buffer_.find(result.matchedText);
                    if (rawPos != std::string::npos) {
                        buffer_ = buffer_.substr(rawPos + result.matchedText.length());
                    } else {
                        buffer_ = result.afterMatch;
                    }
                } else {
                    buffer_ = result.afterMatch;
                }
                return result;
            }
        }

        // Check EOF: pipe closed OR (process has exited and pipe is drained)
        if (session_->isEof() || (!session_->isRunning() && !session_->waitForData(50))) {
            std::string extra = session_->readAvailable();
            if (!extra.empty()) {
                buffer_ += extra;
                continue;
            }
            std::string lowerPat = pattern;
            std::transform(lowerPat.begin(), lowerPat.end(), lowerPat.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lowerPat == "eof") {
                result.matched = true;
                result.error = AutoTermError::Success;
                result.matchedText = pattern;
                result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
                buffer_.clear();
                return result;
            }
            result.matched = false;
            result.error = AutoTermError::Eof;
            result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
            buffer_.clear();
            return result;
        }

        // Check Timeout
        if (timeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsed >= timeoutMs) {
                result.matched = false;
                result.error = AutoTermError::Timeout;
                result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
                return result;
            }
        }

        uint32_t waitChunk = 50;
        if (timeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsed + waitChunk > timeoutMs) {
                waitChunk = static_cast<uint32_t>(timeoutMs - elapsed);
            }
        }

        if (session_->waitForData(waitChunk)) {
            buffer_ += session_->readAvailable();
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
}

MatchResult ExpectEngine::expect(const std::regex& regexPattern, uint32_t timeoutMs) {
    MatchResult result;
    if (!session_ || !session_->isValid()) {
        result.error = AutoTermError::Unknown;
        return result;
    }

    auto start = std::chrono::steady_clock::now();

    while (true) {
        buffer_ += session_->readAvailable();

        std::string searchTarget = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
        std::smatch match;

        if (std::regex_search(searchTarget, match, regexPattern)) {
            result.matched = true;
            result.error = AutoTermError::Success;
            result.matchedText = match.str(0);
            result.beforeMatch = match.prefix().str();
            result.afterMatch = match.suffix().str();

            for (size_t i = 1; i < match.size(); ++i) {
                result.captures.push_back(match.str(i));
            }

            if (stripAnsi_) {
                size_t rawPos = buffer_.find(result.matchedText);
                if (rawPos != std::string::npos) {
                    buffer_ = buffer_.substr(rawPos + result.matchedText.length());
                } else {
                    buffer_ = result.afterMatch;
                }
            } else {
                buffer_ = result.afterMatch;
            }
            return result;
        }

        if (session_->isEof() || (!session_->isRunning() && !session_->waitForData(50))) {
            std::string extra = session_->readAvailable();
            if (!extra.empty()) {
                buffer_ += extra;
                continue;
            }
            result.matched = false;
            result.error = AutoTermError::Eof;
            result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
            buffer_.clear();
            return result;
        }

        if (timeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsed >= timeoutMs) {
                result.matched = false;
                result.error = AutoTermError::Timeout;
                result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
                return result;
            }
        }

        uint32_t waitChunk = 50;
        if (timeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsed + waitChunk > timeoutMs) {
                waitChunk = static_cast<uint32_t>(timeoutMs - elapsed);
            }
        }

        if (session_->waitForData(waitChunk)) {
            buffer_ += session_->readAvailable();
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
}

MatchResult ExpectEngine::expect(const std::vector<std::string>& patterns, uint32_t timeoutMs) {
    MatchResult result;
    if (!session_ || !session_->isValid() || patterns.empty()) {
        result.error = AutoTermError::Unknown;
        return result;
    }

    struct CompiledPattern {
        std::string raw;
        bool isRegex = false;
        std::regex reg;
    };

    std::vector<CompiledPattern> compiled;
    compiled.reserve(patterns.size());
    for (const auto& p : patterns) {
        CompiledPattern cp;
        cp.raw = p;
        if (p.find_first_of(".*?+[](){}^$|\\") != std::string::npos) {
            try {
                cp.reg = std::regex(p);
                cp.isRegex = true;
            } catch (const std::regex_error&) {
                cp.isRegex = false;
            }
        }
        compiled.push_back(std::move(cp));
    }

    auto start = std::chrono::steady_clock::now();

    while (true) {
        buffer_ += session_->readAvailable();
        std::string searchTarget = stripAnsi_ ? stripAnsi(buffer_) : buffer_;

        size_t earliestPos = std::string::npos;
        size_t matchLen = 0;
        int earliestIndex = -1;
        std::string matchedText;
        std::vector<std::string> captures;

        for (int i = 0; i < static_cast<int>(compiled.size()); ++i) {
            const auto& cp = compiled[i];
            // 1. Try literal find first
            size_t pos = searchTarget.find(cp.raw);
            if (pos != std::string::npos) {
                if (earliestIndex == -1 || pos < earliestPos) {
                    earliestPos = pos;
                    earliestIndex = i;
                    matchLen = cp.raw.length();
                    matchedText = cp.raw;
                    captures.clear();
                }
            } else if (cp.isRegex) {
                // 2. If literal not found and isRegex, try regex search
                std::smatch m;
                if (std::regex_search(searchTarget, m, cp.reg)) {
                    size_t rpos = static_cast<size_t>(m.position());
                    if (earliestIndex == -1 || rpos < earliestPos) {
                        earliestPos = rpos;
                        earliestIndex = i;
                        matchLen = static_cast<size_t>(m.length());
                        matchedText = m.str(0);
                        captures.clear();
                        for (size_t c = 1; c < m.size(); ++c) {
                            captures.push_back(m.str(c));
                        }
                    }
                }
            }
        }

        if (earliestIndex != -1) {
            result.matched = true;
            result.error = AutoTermError::Success;
            result.matchIndex = earliestIndex;
            result.matchedText = matchedText;
            result.captures = std::move(captures);
            result.beforeMatch = searchTarget.substr(0, earliestPos);
            result.afterMatch = searchTarget.substr(earliestPos + matchLen);

            if (stripAnsi_) {
                size_t rawPos = buffer_.find(matchedText);
                if (rawPos != std::string::npos) {
                    buffer_ = buffer_.substr(rawPos + matchedText.length());
                } else {
                    buffer_ = result.afterMatch;
                }
            } else {
                buffer_ = result.afterMatch;
            }
            return result;
        }

        if (session_->isEof() || (!session_->isRunning() && !session_->waitForData(50))) {
            std::string extra = session_->readAvailable();
            if (!extra.empty()) {
                buffer_ += extra;
                continue;
            }
            for (size_t i = 0; i < compiled.size(); ++i) {
                std::string lowerP = compiled[i].raw;
                std::transform(lowerP.begin(), lowerP.end(), lowerP.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (lowerP == "eof") {
                    result.matched = true;
                    result.error = AutoTermError::Success;
                    result.matchIndex = static_cast<int>(i);
                    result.matchedText = compiled[i].raw;
                    result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
                    buffer_.clear();
                    return result;
                }
            }
            result.matched = false;
            result.error = AutoTermError::Eof;
            result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
            buffer_.clear();
            return result;
        }

        if (timeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsed >= timeoutMs) {
                result.matched = false;
                result.error = AutoTermError::Timeout;
                result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
                return result;
            }
        }

        uint32_t waitChunk = 50;
        if (timeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsed + waitChunk > timeoutMs) {
                waitChunk = static_cast<uint32_t>(timeoutMs - elapsed);
            }
        }

        if (session_->waitForData(waitChunk)) {
            buffer_ += session_->readAvailable();
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
}

bool ExpectEngine::send(const std::string& text) {
    if (!session_) return false;
    if (sendDelayMs_ == 0) {
        return session_->sendInput(text);
    }
    for (size_t i = 0; i < text.size(); ++i) {
        if (!session_->sendInput(std::string(1, text[i]))) {
            return false;
        }
        if (i + 1 < text.size()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(sendDelayMs_));
        }
    }
    return true;
}

bool ExpectEngine::sendLine(const std::string& text) {
    return send(text + "\r");
}

bool ExpectEngine::sendControl(char c) {
    if (!session_) return false;
    char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (upper >= 'A' && upper <= 'Z') {
        char ctrl = static_cast<char>(upper - 'A' + 1);
        return session_->sendInput(std::string(1, ctrl));
    }
    return false;
}

bool ExpectEngine::sendSpecialKey(SpecialKey key) {
    if (!session_) return false;
    switch (key) {
        case SpecialKey::Up:        return session_->sendInput("\x1b[A");
        case SpecialKey::Down:      return session_->sendInput("\x1b[B");
        case SpecialKey::Right:     return session_->sendInput("\x1b[C");
        case SpecialKey::Left:      return session_->sendInput("\x1b[D");
        case SpecialKey::Tab:       return session_->sendInput("\t");
        case SpecialKey::Escape:    return session_->sendInput("\x1b");
        case SpecialKey::Enter:     return session_->sendInput("\r\n");
        case SpecialKey::Backspace: return session_->sendInput("\x08");
        case SpecialKey::Delete:    return session_->sendInput("\x1b[3~");
        case SpecialKey::Home:      return session_->sendInput("\x1b[H");
        case SpecialKey::End:       return session_->sendInput("\x1b[F");
        case SpecialKey::PageUp:    return session_->sendInput("\x1b[5~");
        case SpecialKey::PageDown:  return session_->sendInput("\x1b[6~");
    }
    return false;
}

std::string ExpectEngine::readAll() {
    if (!session_) return "";
    session_->waitForData(200);
    buffer_ += session_->readAvailable();
    std::string result = std::move(buffer_);
    buffer_.clear();
    return result;
}

MatchResult ExpectEngine::waitForQuiescence(uint32_t quietMs, uint32_t timeoutMs) {
    MatchResult result;
    if (!session_ || !session_->isValid()) {
        result.error = AutoTermError::Unknown;
        return result;
    }

    if (quietMs == 0) quietMs = 200;
    auto start = std::chrono::steady_clock::now();
    auto lastDataTime = start;
    uint32_t minInitialDelayMs = 50;

    while (true) {
        // Drain any newly available data from session
        std::string chunk = session_->readAvailable();
        if (!chunk.empty()) {
            buffer_ += chunk;
            lastDataTime = std::chrono::steady_clock::now();
        }

        auto now = std::chrono::steady_clock::now();
        auto totalElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();

        // Check if output has settled (quiet for quietMs after receiving data)
        auto quietElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastDataTime).count();
        if (!buffer_.empty() && totalElapsed >= minInitialDelayMs && quietElapsed >= quietMs) {
            result.matched = true;
            result.error = AutoTermError::Success;
            result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
            return result;
        }

        // Check EOF: pipe closed or process exited
        if (session_->isEof() || (!session_->isRunning() && !session_->waitForData(20))) {
            std::string extra = session_->readAvailable();
            if (!extra.empty()) {
                buffer_ += extra;
            }
            result.matched = true;
            result.error = AutoTermError::Success;
            result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
            return result;
        }

        // Check overall timeout
        if (timeoutMs > 0 && totalElapsed >= timeoutMs) {
            result.matched = false;
            result.error = AutoTermError::Timeout;
            result.beforeMatch = stripAnsi_ ? stripAnsi(buffer_) : buffer_;
            return result;
        }

        // Wait a short slice for more data
        session_->waitForData(20);
    }
}

ExpectResult ExpectEngine::interact(const std::vector<InteractStep>& steps) {
    for (size_t i = 0; i < steps.size(); ++i) {
        const auto& step = steps[i];
        MatchResult m;
        if (step.isRegex) {
            m = expect(std::regex(step.pattern), step.timeoutMs);
        } else {
            m = expect(step.pattern, step.timeoutMs);
        }

        if (!m.matched) {
            return {m.error, "Step " + std::to_string(i) + " failed: pattern '" + step.pattern + "' not matched", 1, m.beforeMatch};
        }

        if (!step.sendText.empty()) {
            if (!sendLine(step.sendText)) {
                return {AutoTermError::SendFailed, "Step " + std::to_string(i) + " failed to send text", 1, ""};
            }
        }
    }
    return {AutoTermError::Success, "All steps completed successfully", 0, ""};
}

namespace {

#ifdef _WIN32
struct ConsoleStateGuard {
    HANDLE hIn_ = INVALID_HANDLE_VALUE;
    HANDLE hOut_ = INVALID_HANDLE_VALUE;
    DWORD origInMode_ = 0;
    DWORD origOutMode_ = 0;
    bool inRestored_ = false;
    bool outRestored_ = false;

    ConsoleStateGuard() {
        hIn_ = GetStdHandle(STD_INPUT_HANDLE);
        hOut_ = GetStdHandle(STD_OUTPUT_HANDLE);
        if (hIn_ != INVALID_HANDLE_VALUE && GetFileType(hIn_) == FILE_TYPE_CHAR) {
            if (GetConsoleMode(hIn_, &origInMode_)) {
                DWORD rawInMode = (origInMode_ & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT | ENABLE_WINDOW_INPUT | ENABLE_MOUSE_INPUT | ENABLE_QUICK_EDIT_MODE)) | ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_EXTENDED_FLAGS;
                SetConsoleMode(hIn_, rawInMode);
            }
        }
        if (hOut_ != INVALID_HANDLE_VALUE && GetFileType(hOut_) == FILE_TYPE_CHAR) {
            if (GetConsoleMode(hOut_, &origOutMode_)) {
                DWORD rawOutMode = origOutMode_ | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
                SetConsoleMode(hOut_, rawOutMode);
            }
        }
    }

    ~ConsoleStateGuard() {
        restore();
    }

    void restore() {
        if (!inRestored_ && hIn_ != INVALID_HANDLE_VALUE && origInMode_ != 0) {
            SetConsoleMode(hIn_, origInMode_ | ENABLE_EXTENDED_FLAGS);
            inRestored_ = true;
        }
        if (!outRestored_ && hOut_ != INVALID_HANDLE_VALUE && origOutMode_ != 0) {
            SetConsoleMode(hOut_, origOutMode_);
            outRestored_ = true;
        }
    }
};
#else
class PosixTerminalGuard {
public:
    PosixTerminalGuard() {
        if (isatty(STDIN_FILENO)) {
            if (tcgetattr(STDIN_FILENO, &origTermios_) == 0) {
                active_ = true;
                struct termios raw = origTermios_;
                cfmakeraw(&raw);
                tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
            }
        }
    }

    ~PosixTerminalGuard() {
        restore();
    }

    void restore() {
        if (active_) {
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &origTermios_);
            active_ = false;
        }
    }

private:
    struct termios origTermios_{};
    bool active_ = false;
};

static std::atomic<bool> g_winchReceived{false};
static void handleSigwinch(int) {
    g_winchReceived.store(true);
}

class PosixSignalGuard {
public:
    PosixSignalGuard() {
        struct sigaction sa{};
        sa.sa_handler = handleSigwinch;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        if (sigaction(SIGWINCH, &sa, &oldSa_) == 0) {
            active_ = true;
        }
    }
    ~PosixSignalGuard() {
        if (active_) {
            sigaction(SIGWINCH, &oldSa_, nullptr);
        }
    }
private:
    struct sigaction oldSa_{};
    bool active_ = false;
};
#endif

} // anonymous namespace

bool ExpectEngine::isDetachSequence(const std::string& input, char escapeChar) {
    if (input.empty()) return false;

    // 1. Raw ASCII control characters
    for (char ch : input) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c == static_cast<unsigned char>(escapeChar) ||
            c == 0x1D || // Ctrl+]
            c == 0x1C || // Ctrl+\ (universal quit)
            c == 0x05 || // Ctrl+E
            c == 0x11)   // Ctrl+Q
        {
            return true;
        }
    }

    // 2. win32-input-mode sequences: \x1b[<Vk>;<Sc>;<Uc>;<KeyDown>;<ControlKeyState>;<RepeatCount>_
    // Used by Windows Terminal, psmux, and modern ConPTY
    size_t w32Pos = 0;
    while ((w32Pos = input.find("\x1b[", w32Pos)) != std::string::npos) {
        int vk = 0, sc = 0, uc = 0, kd = 0, cs = 0, rc = 0;
        char endChar = 0;
        if (sscanf(input.c_str() + w32Pos, "\x1b[%d;%d;%d;%d;%d;%d%c", &vk, &sc, &uc, &kd, &cs, &rc, &endChar) >= 6 && endChar == '_') {
            if (kd == 1) { // Key down
                bool ctrlHeld = (cs & 0x0C) != 0; // LEFT_CTRL_PRESSED (8) | RIGHT_CTRL_PRESSED (4)
                if (uc == 0x1D || uc == 0x05 || uc == 0x1C || uc == 0x11) return true;
                if (escapeChar != 0 && uc == static_cast<unsigned char>(escapeChar)) return true;
                if (ctrlHeld) {
                    if (vk == 'E' || vk == 'Q' || vk == 221 || vk == 220) return true;
                }
            }
        }
        w32Pos += 2;
    }

    // 3. CSI u sequences: \x1b[<codepoint>;<modifier>u
    // Under terminals supporting Kitty keyboard protocol or formatOtherKeys
    // Ctrl+] : \x1b[93;...u  (']' = 93)
    // Ctrl+E : \x1b[101;...u ('e' = 101) or \x1b[69;...u ('E' = 69)
    // Ctrl+\ : \x1b[92;...u  ('\' = 92)
    // Ctrl+Q : \x1b[113;...u ('q' = 113) or \x1b[81;...u ('Q' = 81)
    if (input.find("\x1b[93;") != std::string::npos && input.find('u') != std::string::npos) return true;
    if (input.find("\x1b[101;") != std::string::npos && input.find('u') != std::string::npos) return true;
    if (input.find("\x1b[69;") != std::string::npos && input.find('u') != std::string::npos) return true;
    if (input.find("\x1b[92;") != std::string::npos && input.find('u') != std::string::npos) return true;
    if (input.find("\x1b[113;") != std::string::npos && input.find('u') != std::string::npos) return true;
    if (input.find("\x1b[81;") != std::string::npos && input.find('u') != std::string::npos) return true;

    // Check if configured escapeChar matches in CSI u form
    auto checkCsiU = [&](int code) {
        std::string prefix = "\x1b[" + std::to_string(code) + ";";
        return (input.find(prefix) != std::string::npos && input.find('u') != std::string::npos);
    };

    unsigned char esc = static_cast<unsigned char>(escapeChar);
    if (esc >= 1 && esc <= 26) {
        if (checkCsiU('a' + esc - 1) || checkCsiU('A' + esc - 1)) return true;
    } else if (esc != 0) {
        if (checkCsiU(esc)) return true;
    }

    return false;
}

ExpectResult ExpectEngine::interact(const InteractOptions& options) {
    if (!session_ || !session_->isValid()) {
        return {AutoTermError::Unknown, "No active session for interaction", 1, ""};
    }

#ifdef _WIN32
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD fileType = (hIn != INVALID_HANDLE_VALUE && hIn != NULL) ? GetFileType(hIn) : FILE_TYPE_UNKNOWN;

    std::unique_ptr<ConsoleStateGuard> guard;
    if (fileType == FILE_TYPE_CHAR) {
        guard = std::make_unique<ConsoleStateGuard>();
        // Synchronize to current host window size at start of interaction if different
        auto [initCols, initRows] = getHostTerminalSize();
        if (initCols != session_->getCols() || initRows != session_->getRows()) {
            session_->resize(initCols, initRows);
        }
    }

    if (!options.noticeMessage.empty()) {
        std::cout << options.noticeMessage << std::endl;
    }

    auto prevCallback = session_->getOutputCallback();
    session_->setOutputCallback([prevCallback](const std::string& chunk) {
        std::cout << chunk << std::flush;
        if (prevCallback) {
            prevCallback(chunk);
        }
    });

    std::string pending = readAll();
    if (!pending.empty()) {
        std::cout << pending << std::flush;
        if (prevCallback) {
            prevCallback(pending);
        }
    }

    char inputBuf[1024];
    bool detached = false;
    uint16_t lastCols = session_->getCols();
    uint16_t lastRows = session_->getRows();

    if (fileType == FILE_TYPE_CHAR) {
        HANDLE waitHandles[2] = { hIn, session_->getProcessHandle() };
        DWORD numHandles = session_->getProcessHandle() ? 2 : 1;

        while (session_->isRunning()) {
            // Track live console window resizing
            auto [curWinCols, curWinRows] = getHostTerminalSize();
            if (curWinCols != lastCols || curWinRows != lastRows) {
                session_->resize(curWinCols, curWinRows);
                lastCols = curWinCols;
                lastRows = curWinRows;
            }

            DWORD waitRes = WaitForMultipleObjects(numHandles, waitHandles, FALSE, 50);

            if (waitRes == WAIT_OBJECT_0) {
                // Check low-level console events first (intercepts Ctrl+E, Ctrl+], Ctrl+\ immediately without waiting for line buffer)
                DWORD numEvents = 0;
                if (GetNumberOfConsoleInputEvents(hIn, &numEvents) && numEvents > 0) {
                    std::vector<INPUT_RECORD> records(numEvents);
                    DWORD readEvents = 0;
                    if (PeekConsoleInputW(hIn, records.data(), numEvents, &readEvents)) {
                        for (DWORD k = 0; k < readEvents; ++k) {
                            if (records[k].EventType == KEY_EVENT && records[k].Event.KeyEvent.bKeyDown) {
                                const auto& ke = records[k].Event.KeyEvent;
                                bool isCtrl = (ke.dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0;
                                if (isCtrl) {
                                    if (ke.wVirtualKeyCode == 'E' ||
                                        ke.wVirtualKeyCode == 'Q' ||
                                        ke.wVirtualKeyCode == VK_OEM_6 ||
                                        ke.wVirtualKeyCode == VK_OEM_5 ||
                                        ke.uChar.UnicodeChar == 0x05 ||
                                        ke.uChar.UnicodeChar == 0x11 ||
                                        ke.uChar.UnicodeChar == 0x1D ||
                                        ke.uChar.UnicodeChar == 0x1C ||
                                        (options.escapeChar != 0 && (ke.uChar.UnicodeChar == static_cast<WCHAR>(static_cast<unsigned char>(options.escapeChar)) ||
                                                                    ke.uChar.AsciiChar == options.escapeChar)))
                                    {
                                        detached = true;
                                        INPUT_RECORD discard[32];
                                        DWORD discarded = 0;
                                        ReadConsoleInputW(hIn, discard, std::min<DWORD>(readEvents, 32), &discarded);
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }

                if (detached) {
                    break;
                }

                DWORD bytesRead = 0;
                if (ReadFile(hIn, inputBuf, sizeof(inputBuf), &bytesRead, nullptr) && bytesRead > 0) {
                    std::string inStr(inputBuf, bytesRead);
                    if (isDetachSequence(inStr, options.escapeChar)) {
                        detached = true;
                        break;
                    }

                    session_->sendInput(inStr);
                }
            } else if (waitRes == WAIT_OBJECT_0 + 1) {
                // Child process exited
                break;
            }
        }
    } else if (fileType == FILE_TYPE_PIPE) {
        while (session_->isRunning()) {
            DWORD avail = 0;
            if (PeekNamedPipe(hIn, nullptr, 0, nullptr, &avail, nullptr)) {
                if (avail > 0) {
                    DWORD bytesRead = 0;
                    if (ReadFile(hIn, inputBuf, std::min<DWORD>(sizeof(inputBuf), avail), &bytesRead, nullptr) && bytesRead > 0) {
                        std::string inStr(inputBuf, bytesRead);
                        if (isDetachSequence(inStr, options.escapeChar)) {
                            detached = true;
                            break;
                        }
                        session_->sendInput(inStr);
                    }
                } else {
                    if (session_->getProcessHandle()) {
                        DWORD wr = WaitForSingleObject(session_->getProcessHandle(), 20);
                        if (wr == WAIT_OBJECT_0) break;
                    } else {
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    }
                }
            } else {
                // Pipe broken or closed by sender -> EOF
                break;
            }
        }
    } else if (fileType == FILE_TYPE_DISK) {
        while (session_->isRunning()) {
            DWORD bytesRead = 0;
            if (ReadFile(hIn, inputBuf, sizeof(inputBuf), &bytesRead, nullptr) && bytesRead > 0) {
                std::string inStr(inputBuf, bytesRead);
                if (isDetachSequence(inStr, options.escapeChar)) {
                    detached = true;
                    break;
                }
                session_->sendInput(inStr);
            } else {
                // EOF on file
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    } else {
        // Headless / detached daemon environment: yield briefly to let trailing prompt output flush
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    session_->setOutputCallback(prevCallback);
    clearBuffer();

    if (guard) {
        guard->restore();
    }

    if (detached && !options.detachMessage.empty()) {
        std::cout << options.detachMessage << std::endl;
    }

    int exitCode = session_->exitCode();
    return {AutoTermError::Success, "Interactive session ended", exitCode, ""};
#else
    bool isTty = (isatty(STDIN_FILENO) != 0);
    std::unique_ptr<PosixTerminalGuard> guard;
    std::unique_ptr<PosixSignalGuard> sigGuard;
    if (isTty) {
        guard = std::make_unique<PosixTerminalGuard>();
        sigGuard = std::make_unique<PosixSignalGuard>();
        // Synchronize to current host window size at start of interaction if different
        auto [initCols, initRows] = getHostTerminalSize();
        if (initCols != session_->getCols() || initRows != session_->getRows()) {
            session_->resize(initCols, initRows);
        }
    }

    if (!options.noticeMessage.empty()) {
        std::cout << options.noticeMessage << std::endl;
    }

    auto prevCallback = session_->getOutputCallback();
    session_->setOutputCallback([prevCallback](const std::string& chunk) {
        std::cout << chunk << std::flush;
        if (prevCallback) {
            prevCallback(chunk);
        }
    });

    std::string pending = readAll();
    if (!pending.empty()) {
        std::cout << pending << std::flush;
        if (prevCallback) {
            prevCallback(pending);
        }
    }

    char inputBuf[256];
    bool detached = false;

    while (session_->isRunning()) {
        if (isTty && g_winchReceived.exchange(false)) {
            auto [newCols, newRows] = getHostTerminalSize();
            session_->resize(newCols, newRows);
        }

        struct pollfd pfd{};
        pfd.fd = STDIN_FILENO;
        pfd.events = POLLIN;

        int ret = poll(&pfd, 1, 50);
        if (ret > 0) {
            if (pfd.revents & POLLIN) {
                ssize_t bytesRead = read(STDIN_FILENO, inputBuf, sizeof(inputBuf));
                if (bytesRead > 0) {
                    std::string inStr(inputBuf, static_cast<size_t>(bytesRead));
                    if (isDetachSequence(inStr, options.escapeChar)) {
                        detached = true;
                        break;
                    }
                    session_->sendInput(inStr);
                } else if (bytesRead == 0) {
                    // EOF on stdin (pipe closed, file end, or /dev/null in daemon)
                    break;
                } else if (bytesRead < 0 && errno != EAGAIN && errno != EINTR) {
                    break;
                }
            } else if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) {
                // Pipe or terminal disconnected
                break;
            }
        } else if (ret < 0 && errno != EINTR) {
            break;
        }
    }

    session_->setOutputCallback(prevCallback);
    clearBuffer();

    if (guard) {
        guard->restore();
    }

    if (detached && !options.detachMessage.empty()) {
        std::cout << options.detachMessage << std::endl;
    }

    int exitCode = session_->exitCode();
    return {AutoTermError::Success, "Interactive session ended", exitCode, ""};
#endif
}

} // namespace autoterm
