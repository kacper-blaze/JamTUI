#pragma once

#include <string>
#include <string_view>

namespace jamtui {

// Edits the text of a "key = value" config file (the jamtui.conf format read by
// Boost.Program_options): replaces the value of the first line with that key, or appends
// "key = value" at the end. Every other line (comments, the Jamendo key...) is kept as it was.
[[nodiscard]] std::string setConfigValue(std::string_view text, std::string_view key, std::string_view value);

}  // namespace jamtui
