#include "autoterm/ansi.h"
#include <algorithm>
#include <cstdlib>
#include <regex>

namespace autoterm {

namespace {

std::string normalizeCursorCsi(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '\x1b' && i + 1 < input.size() && input[i + 1] == '[') {
            size_t j = i + 2;
            while (j < input.size() && ((input[j] >= '0' && input[j] <= '9') || input[j] == ';')) {
                ++j;
            }
            if (j < input.size() && (input[j] == 'C' || input[j] == 'H' || input[j] == 'f')) {
                if (input[j] == 'C') {
                    int n = 1;
                    if (j > i + 2) {
                        int parsed = std::atoi(input.substr(i + 2, j - (i + 2)).c_str());
                        if (parsed > 0) n = parsed;
                    }
                    n = std::min(n, 256);
                    out.append(static_cast<size_t>(n), ' ');
                } else {
                    out.push_back('\n');
                }
                i = j + 1;
                continue;
            }
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

} // namespace

std::string stripAnsi(const std::string& input) {
    if (input.empty()) return "";
    // Strip OSC sequences: ESC ] ... (BEL or ESC \)
    static const std::regex oscPattern(R"(\x1b\][^\x07\x1b]*(\x07|\x1b\\))");
    // Strip CSI sequences: ESC [ ... [@-~]
    static const std::regex csiPattern(R"(\x1b\[[0-9:;<=>?]*[ -/]*[@-~])");
    // Strip 2-character escape sequences like ESC(B, ESC=, ESC>
    static const std::regex esc2Pattern(R"(\x1b[()#%=>][AB012]?)");

    std::string intermediate = std::regex_replace(input, oscPattern, "");
    intermediate = normalizeCursorCsi(intermediate);
    intermediate = std::regex_replace(intermediate, csiPattern, "");
    intermediate = std::regex_replace(intermediate, esc2Pattern, "");
    static const std::regex strayEsc(R"(\x1b)");
    return std::regex_replace(intermediate, strayEsc, "");
}

} // namespace autoterm
