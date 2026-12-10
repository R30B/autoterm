#pragma once

#include "autoterm/types.h"
#include "autoterm/session.h"
#include "autoterm/expect.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <functional>
#include <iostream>

namespace autoterm {

enum class StepType {
    Spawn,
    Expect,
    Send,
    SendLine,
    SendControl,
    Sleep,
    Log,
    Exit,
    If,
    Repeat,
    Interact,
    Resize
};

struct ScriptStep {
    StepType type;
    std::string command;
    std::string args;
    std::string workingDirectory;
    std::string pattern;
    std::vector<std::string> patterns;
    std::string text;
    char controlChar = 0;
    uint32_t durationMs = 0;
    std::string message;
    int exitCode = 0;
    bool isRegex = false;
    uint32_t timeoutMs = 0; // 0 = use global
    std::string captureVar;
    int captureGroup = 1;
    uint16_t cols = 0;
    uint16_t rows = 0;

    // Conditionals / Loops / Error handling
    std::string condition;
    std::vector<ScriptStep> thenSteps;
    std::vector<ScriptStep> elseSteps;
    uint32_t repeatCount = 0;
    std::string untilPattern;
    std::vector<ScriptStep> repeatSteps;
    std::vector<ScriptStep> onErrorSteps;

    // Interactive passthrough options
    InteractOptions interactOptions;
};

struct ScriptDefinition {
    std::string name;
    uint32_t defaultTimeoutMs = 30000;
    std::unordered_map<std::string, std::string> vars;
    std::vector<ScriptStep> steps;
};

class ScriptRunner {
public:
    ScriptRunner() = default;
    ~ScriptRunner() = default;

    // Loading & Parsing
    bool loadFile(const std::string& filePath, std::string* errorMsg = nullptr);
    bool loadString(const std::string& yamlContent, std::string* errorMsg = nullptr);

    // Variable management
    void setVar(const std::string& key, const std::string& value);
    std::string getVar(const std::string& key) const;
    bool substituteVars(std::string& text, std::string* errorMsg = nullptr) const;

    // Execution
    void bindSession(ConPtySession* session, std::shared_ptr<ExpectEngine> sharedEngine = nullptr);
    ExpectResult run(std::ostream* logStream = nullptr, bool debug = false);

    // Callbacks & Logging
    void setLogCallback(std::function<void(const std::string&)> cb) { logCallback_ = cb; }
    void setOutputCallback(std::function<void(const std::string&)> cb) { outputCallback_ = cb; }

    const ScriptDefinition& getDefinition() const { return def_; }
    AutoTermError getLastError() const { return lastError_; }

private:
    ExpectResult executeSteps(const std::vector<ScriptStep>& steps, std::ostream* logStream, bool debug);
    bool evaluateCondition(const std::string& condition, int lastMatchIndex) const;

    ConPtySession* activeSession() const { return externalSession_ ? externalSession_ : session_.get(); }
    ExpectEngine* activeEngine() const { return sharedEngine_ ? sharedEngine_.get() : engine_.get(); }

    ScriptDefinition def_;
    std::unordered_map<std::string, std::string> cliVars_;
    std::unordered_map<std::string, std::string> runtimeVars_;
    ConPtySession* externalSession_ = nullptr;
    std::shared_ptr<ExpectEngine> sharedEngine_;
    std::unique_ptr<ConPtySession> session_;
    std::unique_ptr<ExpectEngine> engine_;
    std::function<void(const std::string&)> logCallback_;
    std::function<void(const std::string&)> outputCallback_;
    int lastMatchIndex_ = -1;
    AutoTermError lastError_ = AutoTermError::Success;
    bool hasExited_ = false;
};

} // namespace autoterm
