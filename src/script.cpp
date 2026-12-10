#include "autoterm/script.h"
#include <yaml-cpp/yaml.h>
#include <fstream>
#include <sstream>
#include <regex>
#include <chrono>
#include <iomanip>

namespace autoterm {

static uint32_t parseDuration(const std::string& str) {
    if (str.empty()) return 0;
    std::string s = str;
    // Trim
    s.erase(0, s.find_first_not_of(" \t\r\n"));
    s.erase(s.find_last_not_of(" \t\r\n") + 1);

    if (s.size() > 2 && s.substr(s.size() - 2) == "ms") {
        return static_cast<uint32_t>(std::stoul(s.substr(0, s.size() - 2)));
    }
    if (s.size() > 1 && s.back() == 's') {
        return static_cast<uint32_t>(std::stoul(s.substr(0, s.size() - 1)) * 1000);
    }
    if (s.size() > 1 && s.back() == 'm') {
        return static_cast<uint32_t>(std::stoul(s.substr(0, s.size() - 1)) * 60000);
    }
    // Default to seconds if small number, or ms if > 1000
    uint32_t val = static_cast<uint32_t>(std::stoul(s));
    return val <= 1000 ? val * 1000 : val;
}

static std::string getTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);
    std::stringstream ss;
    struct tm tmBuf;
#ifdef _WIN32
    localtime_s(&tmBuf, &in_time_t);
#else
    localtime_r(&in_time_t, &tmBuf);
#endif
    ss << std::put_time(&tmBuf, "%H:%M:%S");
    return ss.str();
}

static ScriptStep parseStepNode(const YAML::Node& node);

static std::vector<ScriptStep> parseStepsNode(const YAML::Node& stepsNode) {
    std::vector<ScriptStep> steps;
    if (stepsNode.IsSequence()) {
        for (const auto& stepNode : stepsNode) {
            steps.push_back(parseStepNode(stepNode));
        }
    }
    return steps;
}

static ScriptStep parseStepNode(const YAML::Node& node) {
    ScriptStep step;
    if (!node.IsMap()) return step;

    if (node["spawn"]) {
        step.type = StepType::Spawn;
        if (node["spawn"].IsScalar()) {
            std::string full = node["spawn"].as<std::string>();
            size_t spacePos = full.find(' ');
            if (spacePos != std::string::npos) {
                step.command = full.substr(0, spacePos);
                step.args = full.substr(spacePos + 1);
            } else {
                step.command = full;
            }
        } else if (node["spawn"].IsMap()) {
            if (node["spawn"]["command"]) step.command = node["spawn"]["command"].as<std::string>();
            if (node["spawn"]["args"]) step.args = node["spawn"]["args"].as<std::string>();
            if (node["spawn"]["working_dir"]) step.workingDirectory = node["spawn"]["working_dir"].as<std::string>();
        }
    } else if (node["expect"]) {
        step.type = StepType::Expect;
        if (node["expect"].IsScalar()) {
            step.pattern = node["expect"].as<std::string>();
        } else if (node["expect"].IsSequence()) {
            for (const auto& p : node["expect"]) {
                step.patterns.push_back(p.as<std::string>());
            }
        }
        if (node["regex"]) step.isRegex = node["regex"].as<bool>();
        if (node["timeout"]) step.timeoutMs = parseDuration(node["timeout"].as<std::string>());
        if (node["capture"]) {
            if (node["capture"].IsScalar()) {
                step.captureVar = node["capture"].as<std::string>();
                step.captureGroup = 1;
            } else if (node["capture"].IsMap()) {
                if (node["capture"]["var"]) step.captureVar = node["capture"]["var"].as<std::string>();
                if (node["capture"]["group"]) step.captureGroup = node["capture"]["group"].as<int>();
            }
        }
        if (node["on_error"]) {
            step.onErrorSteps = parseStepsNode(node["on_error"]);
        }
    } else if (node["sendline"]) {
        step.type = StepType::SendLine;
        step.text = node["sendline"].as<std::string>();
    } else if (node["send"]) {
        step.type = StepType::Send;
        step.text = node["send"].as<std::string>();
    } else if (node["sendcontrol"]) {
        step.type = StepType::SendControl;
        std::string s = node["sendcontrol"].as<std::string>();
        if (!s.empty()) step.controlChar = s[0];
    } else if (node["sleep"]) {
        step.type = StepType::Sleep;
        step.durationMs = parseDuration(node["sleep"].as<std::string>());
    } else if (node["log"]) {
        step.type = StepType::Log;
        step.message = node["log"].as<std::string>();
    } else if (node["exit"]) {
        step.type = StepType::Exit;
        step.exitCode = node["exit"].as<int>(0);
    } else if (node["if"]) {
        step.type = StepType::If;
        step.condition = node["if"].as<std::string>();
        if (node["then"]) step.thenSteps = parseStepsNode(node["then"]);
        if (node["else"]) step.elseSteps = parseStepsNode(node["else"]);
    } else if (node["repeat"]) {
        step.type = StepType::Repeat;
        if (node["repeat"].IsScalar()) {
            step.repeatCount = node["repeat"].as<uint32_t>(1);
        } else if (node["repeat"].IsMap()) {
            if (node["repeat"]["count"]) step.repeatCount = node["repeat"]["count"].as<uint32_t>();
            if (node["repeat"]["until"]) step.untilPattern = node["repeat"]["until"].as<std::string>();
        }
        if (node["until"]) step.untilPattern = node["until"].as<std::string>();
        if (node["steps"]) step.repeatSteps = parseStepsNode(node["steps"]);
    } else if (node["interact"]) {
        step.type = StepType::Interact;
        const auto& intNode = node["interact"];
        if (intNode.IsMap()) {
            if (intNode["escape"]) {
                std::string s = intNode["escape"].as<std::string>();
                std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
                if (s == "ctrl+]" || s == "^]" || s == "0x1d" || s == "\\x1d") step.interactOptions.escapeChar = 0x1D;
                else if (s == "ctrl+e" || s == "^e" || s == "0x05" || s == "\\x05") step.interactOptions.escapeChar = 0x05;
                else if (s == "ctrl+c" || s == "^c" || s == "0x03" || s == "\\x03") step.interactOptions.escapeChar = 0x03;
                else if (s == "ctrl+d" || s == "^d" || s == "0x04" || s == "\\x04") step.interactOptions.escapeChar = 0x04;
                else if (s == "ctrl+z" || s == "^z" || s == "0x1a" || s == "\\x1a") step.interactOptions.escapeChar = 0x1A;
                else if (s == "ctrl+\\" || s == "^\\" || s == "0x1c" || s == "\\x1c") step.interactOptions.escapeChar = 0x1C;
                else if (s == "ctrl+~" || s == "^~" || s == "0x1e" || s == "\\x1e") step.interactOptions.escapeChar = 0x1E;
                else if (s.length() == 1) step.interactOptions.escapeChar = s[0];
            }
            if (intNode["notice"]) {
                step.interactOptions.noticeMessage = intNode["notice"].as<std::string>();
            }
            if (intNode["detach"]) {
                step.interactOptions.detachMessage = intNode["detach"].as<std::string>();
            }
        }
    } else if (node["resize"]) {
        step.type = StepType::Resize;
        if (node["resize"].IsMap()) {
            if (node["resize"]["cols"]) step.cols = node["resize"]["cols"].as<uint16_t>();
            if (node["resize"]["rows"]) step.rows = node["resize"]["rows"].as<uint16_t>();
        }
    }
    return step;
}

bool ScriptRunner::loadFile(const std::string& filePath, std::string* errorMsg) {
    std::ifstream file(filePath);
    if (!file.is_open()) {
        lastError_ = AutoTermError::ScriptFileNotFound;
        if (errorMsg) *errorMsg = "Script file not found: " + filePath;
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return loadString(buffer.str(), errorMsg);
}

bool ScriptRunner::loadString(const std::string& yamlContent, std::string* errorMsg) {
    try {
        YAML::Node root = YAML::Load(yamlContent);
        if (!root.IsMap()) {
            lastError_ = AutoTermError::ScriptParseError;
            if (errorMsg) *errorMsg = "YAML root must be a mapping";
            return false;
        }

        if (root["name"]) def_.name = root["name"].as<std::string>();
        if (root["timeout"]) def_.defaultTimeoutMs = parseDuration(root["timeout"].as<std::string>());

        if (root["vars"] && root["vars"].IsMap()) {
            for (const auto& kv : root["vars"]) {
                def_.vars[kv.first.as<std::string>()] = kv.second.as<std::string>();
            }
        }

        if (!root["steps"]) {
            lastError_ = AutoTermError::ScriptParseError;
            if (errorMsg) *errorMsg = "Script is missing required field: 'steps'";
            return false;
        }

        if (!root["steps"].IsSequence()) {
            lastError_ = AutoTermError::ScriptParseError;
            if (errorMsg) *errorMsg = "Field 'steps' must be a list of steps";
            return false;
        }

        def_.steps = parseStepsNode(root["steps"]);
        return true;
    } catch (const YAML::ParserException& e) {
        lastError_ = AutoTermError::ScriptParseError;
        if (errorMsg) {
            std::stringstream ss;
            ss << "YAML parse error at line " << (e.mark.line + 1)
               << ", column " << (e.mark.column + 1) << ": " << e.msg;
            *errorMsg = ss.str();
        }
        return false;
    } catch (const YAML::Exception& e) {
        lastError_ = AutoTermError::ScriptParseError;
        if (errorMsg) *errorMsg = std::string("YAML error: ") + e.what();
        return false;
    }
}

void ScriptRunner::setVar(const std::string& key, const std::string& value) {
    cliVars_[key] = value;
}

std::string ScriptRunner::getVar(const std::string& key) const {
    auto it = cliVars_.find(key);
    if (it != cliVars_.end()) return it->second;

    auto it2 = runtimeVars_.find(key);
    if (it2 != runtimeVars_.end()) return it2->second;

    auto it3 = def_.vars.find(key);
    if (it3 != def_.vars.end()) return it3->second;

    if (key.rfind("env.", 0) == 0) {
        std::string envName = key.substr(4);
        const char* val = std::getenv(envName.c_str());
        if (val) {
            return std::string(val);
        }
    }
    return "";
}

bool ScriptRunner::substituteVars(std::string& text, std::string* errorMsg) const {
    static const std::regex varRegex(R"(\$\{([a-zA-Z0-9_.]+)\})");
    std::string result;
    auto words_begin = std::sregex_iterator(text.begin(), text.end(), varRegex);
    auto words_end = std::sregex_iterator();

    size_t lastPos = 0;
    for (std::sregex_iterator i = words_begin; i != words_end; ++i) {
        std::smatch match = *i;
        result.append(text, lastPos, match.position() - lastPos);

        std::string varName = match.str(1);
        std::string value;
        bool found = false;

        if (cliVars_.count(varName)) {
            value = cliVars_.at(varName);
            found = true;
        } else if (runtimeVars_.count(varName)) {
            value = runtimeVars_.at(varName);
            found = true;
        } else if (def_.vars.count(varName)) {
            value = def_.vars.at(varName);
            found = true;
        } else if (varName.rfind("env.", 0) == 0) {
            std::string envName = varName.substr(4);
            const char* envVal = std::getenv(envName.c_str());
            if (envVal) {
                value = envVal;
                found = true;
            }
        }

        if (!found) {
            if (errorMsg) *errorMsg = "Undefined variable: ${" + varName + "}";
            return false;
        }

        result.append(value);
        lastPos = match.position() + match.length();
    }
    result.append(text, lastPos, text.length() - lastPos);
    text = result;
    return true;
}

bool ScriptRunner::evaluateCondition(const std::string& condition, int lastMatchIndex) const {
    std::string cond = condition;
    substituteVars(cond);

    // match == N
    static const std::regex matchRegex(R"(match\s*==\s*(\d+))");
    std::smatch sm;
    if (std::regex_search(cond, sm, matchRegex)) {
        int target = std::stoi(sm.str(1));
        return lastMatchIndex == target;
    }

    // A == B or A != B
    size_t eqPos = cond.find("==");
    if (eqPos != std::string::npos) {
        std::string left = cond.substr(0, eqPos);
        std::string right = cond.substr(eqPos + 2);
        auto trim = [](std::string& s) {
            s.erase(0, s.find_first_not_of(" \t\"'"));
            s.erase(s.find_last_not_of(" \t\"'") + 1);
        };
        trim(left);
        trim(right);
        return left == right;
    }

    size_t neqPos = cond.find("!=");
    if (neqPos != std::string::npos) {
        std::string left = cond.substr(0, neqPos);
        std::string right = cond.substr(neqPos + 2);
        auto trim = [](std::string& s) {
            s.erase(0, s.find_first_not_of(" \t\"'"));
            s.erase(s.find_last_not_of(" \t\"'") + 1);
        };
        trim(left);
        trim(right);
        return left != right;
    }

    // Truthy string check
    cond.erase(0, cond.find_first_not_of(" \t"));
    cond.erase(cond.find_last_not_of(" \t") + 1);
    return !cond.empty() && cond != "0" && cond != "false";
}

void ScriptRunner::bindSession(ConPtySession* session, std::shared_ptr<ExpectEngine> sharedEngine) {
    externalSession_ = session;
    sharedEngine_ = std::move(sharedEngine);
    if (sharedEngine_) {
        sharedEngine_->setDefaultTimeout(def_.defaultTimeoutMs);
    } else if (externalSession_) {
        engine_ = std::make_unique<ExpectEngine>(*externalSession_);
        engine_->setDefaultTimeout(def_.defaultTimeoutMs);
    }
}

ExpectResult ScriptRunner::run(std::ostream* logStream, bool debug) {
    runtimeVars_.clear();
    lastMatchIndex_ = -1;
    hasExited_ = false;
    if (externalSession_ && !activeEngine()) {
        engine_ = std::make_unique<ExpectEngine>(*externalSession_);
        engine_->setDefaultTimeout(def_.defaultTimeoutMs);
    }
    return executeSteps(def_.steps, logStream, debug);
}

ExpectResult ScriptRunner::executeSteps(const std::vector<ScriptStep>& steps, std::ostream* logStream, bool debug) {
    for (size_t i = 0; i < steps.size(); ++i) {
        if (hasExited_) break;
        const auto& step = steps[i];

        auto logDebug = [&](const std::string& msg) {
            std::string line = "[DEBUG " + getTimestamp() + "] " + msg;
            if (debug) {
                std::cerr << line << std::endl;
                if (logStream) *logStream << line << std::endl;
            }
        };

        switch (step.type) {
            case StepType::Spawn: {
                if (externalSession_) {
                    logDebug("Session already bound, skipping spawn step");
                    break;
                }
                std::string cmd = step.command;
                std::string args = step.args;
                std::string err;
                if (!substituteVars(cmd, &err) || !substituteVars(args, &err)) {
                    lastError_ = AutoTermError::UndefinedVariable;
                    return {lastError_, err, 1, ""};
                }
                logDebug("Spawning process: " + cmd + (args.empty() ? "" : " " + args));
                session_ = std::make_unique<ConPtySession>(cmd, args, step.workingDirectory);
                if (outputCallback_) {
                    session_->setOutputCallback(outputCallback_);
                }
                if (!session_->isValid()) {
                    lastError_ = session_->getLastError();
                    return {lastError_, "Failed to spawn: " + cmd, 1, ""};
                }
                engine_ = std::make_unique<ExpectEngine>(*session_);
                engine_->setDefaultTimeout(def_.defaultTimeoutMs);
                break;
            }

            case StepType::Expect: {
                ExpectEngine* eng = activeEngine();
                if (!eng) {
                    return {AutoTermError::Unknown, "No active session to expect on", 1, ""};
                }

                uint32_t timeout = step.timeoutMs > 0 ? step.timeoutMs : def_.defaultTimeoutMs;
                MatchResult m;

                if (!step.patterns.empty()) {
                    std::vector<std::string> substitutedPatterns = step.patterns;
                    for (auto& p : substitutedPatterns) {
                        substituteVars(p);
                    }
                    logDebug("Expecting multi-pattern with timeout " + std::to_string(timeout) + "ms");
                    m = eng->expect(substitutedPatterns, timeout);
                } else if (step.isRegex) {
                    std::string pat = step.pattern;
                    substituteVars(pat);
                    logDebug("Expecting regex pattern: " + pat);
                    m = eng->expect(std::regex(pat), timeout);
                } else {
                    std::string pat = step.pattern;
                    substituteVars(pat);
                    logDebug("Expecting pattern: " + pat);
                    m = eng->expect(pat, timeout);
                }

                lastMatchIndex_ = m.matchIndex;

                if (logStream && !m.beforeMatch.empty()) {
                    *logStream << m.beforeMatch;
                }

                if (!m.matched) {
                    logDebug("Expect failed: " + (step.pattern.empty() ? "multi-pattern" : step.pattern));
                    if (!step.onErrorSteps.empty()) {
                        logDebug("Executing on_error block...");
                        return executeSteps(step.onErrorSteps, logStream, debug);
                    }
                    return {m.error, "Step " + std::to_string(i) + " failed: pattern not matched", 1, m.beforeMatch};
                }

                // Handle captures
                if (!step.captureVar.empty()) {
                    std::string capturedVal;
                    if (step.captureGroup == 0) {
                        capturedVal = m.matchedText;
                    } else if (step.captureGroup > 0 && static_cast<size_t>(step.captureGroup) <= m.captures.size()) {
                        capturedVal = m.captures[step.captureGroup - 1];
                    }
                    runtimeVars_[step.captureVar] = capturedVal;
                    logDebug("Captured " + step.captureVar + " = '" + capturedVal + "'");
                }
                break;
            }

            case StepType::Send: {
                ExpectEngine* eng = activeEngine();
                if (!eng) return {AutoTermError::Unknown, "No active session", 1, ""};
                std::string txt = step.text;
                std::string err;
                if (!substituteVars(txt, &err)) {
                    return {AutoTermError::UndefinedVariable, err, 1, ""};
                }
                logDebug("Sending: " + txt);
                eng->send(txt);
                break;
            }

            case StepType::SendLine: {
                ExpectEngine* eng = activeEngine();
                if (!eng) return {AutoTermError::Unknown, "No active session", 1, ""};
                std::string txt = step.text;
                std::string err;
                if (!substituteVars(txt, &err)) {
                    return {AutoTermError::UndefinedVariable, err, 1, ""};
                }
                logDebug("Sending line: " + txt);
                eng->sendLine(txt);
                break;
            }

            case StepType::SendControl: {
                ExpectEngine* eng = activeEngine();
                if (!eng) return {AutoTermError::Unknown, "No active session", 1, ""};
                logDebug(std::string("Sending control: Ctrl+") + step.controlChar);
                eng->sendControl(step.controlChar);
                break;
            }

            case StepType::Sleep: {
                logDebug("Sleeping " + std::to_string(step.durationMs) + "ms");
                std::this_thread::sleep_for(std::chrono::milliseconds(step.durationMs));
                break;
            }

            case StepType::Log: {
                std::string msg = step.message;
                substituteVars(msg);
                logDebug(msg);
                if (logStream) *logStream << msg << std::endl;
                if (logCallback_) logCallback_(msg);
                break;
            }

            case StepType::Exit: {
                hasExited_ = true;
                logDebug("Script exit with code: " + std::to_string(step.exitCode));
                return {AutoTermError::Success, "Script exited normally", step.exitCode, ""};
            }

            case StepType::If: {
                bool cond = evaluateCondition(step.condition, lastMatchIndex_);
                logDebug("Evaluating condition '" + step.condition + "' -> " + (cond ? "true" : "false"));
                if (cond) {
                    ExpectResult res = executeSteps(step.thenSteps, logStream, debug);
                    if (hasExited_ || res.error != AutoTermError::Success) return res;
                } else if (!step.elseSteps.empty()) {
                    ExpectResult res = executeSteps(step.elseSteps, logStream, debug);
                    if (hasExited_ || res.error != AutoTermError::Success) return res;
                }
                break;
            }

            case StepType::Repeat: {
                logDebug("Executing repeat loop");
                uint32_t maxIterations = step.untilPattern.empty() ? step.repeatCount : 1000;
                for (uint32_t iter = 0; iter < maxIterations; ++iter) {
                    if (!step.untilPattern.empty() && activeEngine()) {
                        std::string target = activeEngine()->getBuffer();
                        if (target.find(step.untilPattern) != std::string::npos) {
                            logDebug("Repeat until pattern matched");
                            break;
                        }
                    }
                    ExpectResult res = executeSteps(step.repeatSteps, logStream, debug);
                    if (hasExited_ || res.error != AutoTermError::Success) return res;
                }
                break;
            }

            case StepType::Interact: {
                ExpectEngine* eng = activeEngine();
                if (!eng) return {AutoTermError::Unknown, "No active session for interaction", 1, ""};
                logDebug("Entering interactive mode");
                ExpectResult res = eng->interact(step.interactOptions);
                logDebug("Exited interactive mode with code " + std::to_string(res.exitCode));
                ConPtySession* sess = activeSession();
                if (sess && !sess->isRunning()) {
                    hasExited_ = true;
                    return res;
                }
                break;
            }

            case StepType::Resize: {
                ConPtySession* sess = activeSession();
                if (!sess) return {AutoTermError::Unknown, "No active session", 1, ""};
                logDebug("Resizing terminal to " + std::to_string(step.cols) + "x" + std::to_string(step.rows));
                sess->resize(step.cols, step.rows);
                break;
            }
        }
    }

    return {AutoTermError::Success, "Script completed successfully", 0, ""};
}

} // namespace autoterm
