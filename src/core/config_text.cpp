#include "jamtui/core/config_text.hpp"

#include <cstddef>

namespace jamtui {

namespace {

std::string_view trim(std::string_view s) {
    constexpr std::string_view kSpace = " \t\r";
    const auto first = s.find_first_not_of(kSpace);
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(kSpace) - first + 1);
}

}  // namespace

std::string setConfigValue(std::string_view text, std::string_view key, std::string_view value) {
    const std::string newLine = std::string{key} + " = " + std::string{value};
    std::string out;
    out.reserve(text.size() + newLine.size() + 1);

    bool replaced = false;
    std::size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        const bool hasNewline = end != std::string_view::npos;
        if (!hasNewline) end = text.size();
        const std::string_view line = text.substr(start, end - start);

        const auto eq = line.find('=');
        const bool comment = trim(line).starts_with('#');
        if (!replaced && !comment && eq != std::string_view::npos && trim(line.substr(0, eq)) == key) {
            out += newLine;
            replaced = true;
        } else {
            out += line;
        }
        if (hasNewline) out += '\n';
        start = end + 1;
    }

    if (!replaced) {
        if (!out.empty() && out.back() != '\n') out += '\n';
        out += newLine;
        out += '\n';
    }
    return out;
}

}  // namespace jamtui
