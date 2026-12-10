#pragma once

#include "autoterm/types.h"
#include "autoterm/session.h"
#include <string>
#include <vector>
#include <regex>
#include <memory>
#include <chrono>

namespace autoterm {

class ExpectEngine {
public:
    explicit ExpectEngine(ConPtySession& session);
    explicit ExpectEngine(std::shared_ptr<ConPtySession> session);
    ~ExpectEngine() = default;

    // Pattern Matching (Group 3)
    MatchResult expect(const std::string& pattern, uint32_t timeoutMs = 30000);
    MatchResult expect(const std::regex& regexPattern, uint32_t timeoutMs = 30000);
    MatchResult expect(const std::vector<std::string>& patterns, uint32_t timeoutMs = 30000);

    // Quiescence / settling detection (wait until output stops for quietMs)
    MatchResult waitForQuiescence(uint32_t quietMs = 200, uint32_t timeoutMs = 30000);

    // Configuration
    void setAnsiStripping(bool enable) { stripAnsi_ = enable; }
    bool isAnsiStripping() const { return stripAnsi_; }
    void setDefaultTimeout(uint32_t ms) { defaultTimeoutMs_ = ms; }
    uint32_t getDefaultTimeout() const { return defaultTimeoutMs_; }
    void setSendDelay(uint32_t ms) { sendDelayMs_ = ms; }
    uint32_t getSendDelay() const { return sendDelayMs_; }

    // Session Interaction (Group 4)
    bool send(const std::string& text);
    bool sendLine(const std::string& text);
    bool sendControl(char c);
    bool sendSpecialKey(SpecialKey key);
    std::string readAll();

    // Chaining
    ExpectResult interact(const std::vector<InteractStep>& steps);

    // Live human interactive passthrough (Linux-style interact)
    ExpectResult interact(const InteractOptions& options = {});

    // Inspect whether an input chunk contains a detach key sequence (raw or CSI u)
    static bool isDetachSequence(const std::string& input, char escapeChar);

    // Buffer inspection
    const std::string& getBuffer() const { return buffer_; }
    void clearBuffer() { buffer_.clear(); }

    ConPtySession& getSession() { return *session_; }

private:
    bool pullSessionData(uint32_t timeoutMs);

    ConPtySession* session_ = nullptr;
    std::shared_ptr<ConPtySession> ownedSession_;

    std::string buffer_;
    bool stripAnsi_ = true;
    uint32_t defaultTimeoutMs_ = 30000;
    uint32_t sendDelayMs_ = 0;
};

} // namespace autoterm
