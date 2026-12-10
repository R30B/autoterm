#pragma once

#include <string>
#include <vector>
#include <optional>
#include <cstdint>

namespace autoterm {

// ─── Error Codes ────────────────────────────────────────────────────────────

enum class AutoTermError {
    Success = 0,
    Timeout,
    Eof,
    ProcessNotFound,
    InvalidDirectory,
    ProcessSpawnFailed,
    PipeCreationFailed,
    ConPtyCreationFailed,
    PtyCreationFailed = ConPtyCreationFailed,
    SendFailed,
    ScriptParseError,
    ScriptFileNotFound,
    UndefinedVariable,
    InvalidArgument,
    Unknown
};

using WinExpectError = AutoTermError; // Backward-compatibility alias

// ─── Result Types ───────────────────────────────────────────────────────────

struct MatchResult {
    bool matched = false;
    AutoTermError error = AutoTermError::Success;
    std::string matchedText;        // The text that matched the pattern
    std::string beforeMatch;        // Output received before the match
    std::string afterMatch;         // Output remaining after the match
    int matchIndex = -1;            // Index of the matched pattern (for multi-pattern)
    std::vector<std::string> captures; // Regex capture groups
};

struct ExpectResult {
    AutoTermError error = AutoTermError::Success;
    std::string message;            // Human-readable error/status message
    int exitCode = 0;               // Process exit code (when applicable)
    std::string output;             // Captured output
};

// ─── Configuration ──────────────────────────────────────────────────────────

struct SessionConfig {
    std::string command;
    std::string args;
    std::string workingDirectory;
    std::vector<std::pair<std::string, std::string>> environment;
    uint16_t cols = 0; // 0 = auto-detect from host terminal (or 80 if headless)
    uint16_t rows = 0; // 0 = auto-detect from host terminal (or 24 if headless)
};

// ─── Special Keys ───────────────────────────────────────────────────────────

enum class SpecialKey {
    Up,
    Down,
    Left,
    Right,
    Tab,
    Escape,
    Enter,
    Backspace,
    Delete,
    Home,
    End,
    PageUp,
    PageDown
};

// ─── Interaction Step ───────────────────────────────────────────────────────

struct InteractStep {
    std::string pattern;
    std::string sendText;
    bool isRegex = false;
    uint32_t timeoutMs = 30000;
};

// ─── Interactive Passthrough Options ────────────────────────────────────────

struct InteractOptions {
    char escapeChar = 0x1D; // Default: Ctrl+] (0x1D / 29)
    std::string noticeMessage = "";
    std::string detachMessage = "";
};

// ─── Version ────────────────────────────────────────────────────────────────

constexpr const char* AUTOTERM_VERSION = "0.1.0";
constexpr const char* WINEXPECT_VERSION = AUTOTERM_VERSION;

} // namespace autoterm
