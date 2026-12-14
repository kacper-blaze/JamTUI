#include "jamtui/core/icy.hpp"

#include <algorithm>

namespace jamtui {

std::optional<std::string> IcyDemuxer::feed(std::span<const std::uint8_t> chunk, std::vector<std::uint8_t>& audio) {
    if (interval_ == 0) {
        audio.insert(audio.end(), chunk.begin(), chunk.end());
        return std::nullopt;
    }

    std::optional<std::string> title;
    while (!chunk.empty()) {
        switch (state_) {
            case State::Audio: {
                const auto n = std::min(untilMeta_, chunk.size());
                audio.insert(audio.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(n));
                chunk = chunk.subspan(n);
                untilMeta_ -= n;
                if (untilMeta_ == 0) state_ = State::Length;
                break;
            }
            case State::Length:
                metaLeft_ = static_cast<std::size_t>(chunk.front()) * 16;
                chunk = chunk.subspan(1);
                meta_.clear();
                untilMeta_ = interval_;
                state_ = metaLeft_ > 0 ? State::Meta : State::Audio;  // 0 = "no change this time"
                break;
            case State::Meta: {
                const auto n = std::min(metaLeft_, chunk.size());
                meta_.append(reinterpret_cast<const char*>(chunk.data()), n);
                chunk = chunk.subspan(n);
                metaLeft_ -= n;
                if (metaLeft_ == 0) {
                    if (auto parsed = parseStreamTitle(meta_)) title = std::move(parsed);
                    state_ = State::Audio;
                }
                break;
            }
        }
    }
    return title;
}

std::optional<std::string> parseStreamTitle(std::string_view metadata) {
    constexpr std::string_view kKey = "StreamTitle='";
    const auto start = metadata.find(kKey);
    if (start == std::string_view::npos) return std::nullopt;
    std::string_view value = metadata.substr(start + kKey.size());
    // The title itself may contain apostrophes, so look for the "';" that ends the field.
    if (const auto end = value.find("';"); end != std::string_view::npos) {
        value = value.substr(0, end);
    } else if (const auto quote = value.rfind('\''); quote != std::string_view::npos) {
        value = value.substr(0, quote);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\0')) value.remove_suffix(1);
    while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
    if (value.empty()) return std::nullopt;
    return std::string{value};
}

}  // namespace jamtui
