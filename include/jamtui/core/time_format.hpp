#pragma once

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

namespace jamtui {

[[nodiscard]] inline std::string formatMmSs(std::chrono::seconds total) {
    using namespace std::chrono_literals;
    if (total < 0s) total = 0s;
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(total);
    const auto seconds = total - minutes;
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%02lld:%02lld", static_cast<long long>(minutes.count()),
                  static_cast<long long>(seconds.count()));
    return buffer;
}

[[nodiscard]] inline std::string formatMmSs(std::chrono::milliseconds ms) {
    return formatMmSs(std::chrono::duration_cast<std::chrono::seconds>(ms));
}

// 0.0 .. 1.0 for the FTXUI gauge.
[[nodiscard]] constexpr double progressFraction(std::chrono::milliseconds elapsed,
                                                std::chrono::milliseconds total) noexcept {
    if (total.count() <= 0) return 0.0;
    return std::clamp(static_cast<double>(elapsed.count()) / static_cast<double>(total.count()), 0.0, 1.0);
}

}  // namespace jamtui
