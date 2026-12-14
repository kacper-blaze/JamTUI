#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace jamtui {

// Internet radio (SHOUTcast/Icecast) interleaves the MP3 bytes with small metadata blocks
// when the client sends "Icy-MetaData: 1": every `icy-metaint` audio bytes comes one length
// byte (n), then n*16 bytes of text such as "StreamTitle='Artist - Song';".
// The demuxer separates the two. Chunks may split a block anywhere; the state carries over.
class IcyDemuxer {
public:
    explicit IcyDemuxer(std::size_t metaInterval) : interval_(metaInterval), untilMeta_(metaInterval) {}

    // Appends the audio part of `chunk` to `audio`. Returns the newest StreamTitle completed
    // inside this chunk, if any.
    std::optional<std::string> feed(std::span<const std::uint8_t> chunk, std::vector<std::uint8_t>& audio);

private:
    enum class State { Audio, Length, Meta };
    std::size_t interval_;  // 0 = the server sends no metadata: everything is audio
    std::size_t untilMeta_;
    std::size_t metaLeft_ = 0;
    State state_ = State::Audio;
    std::string meta_;
};

// "StreamTitle='Cry Me a River - Justin Timberlake';StreamUrl='';" -> "Cry Me a River - Justin Timberlake".
// nullopt if there is no (non-empty) StreamTitle.
[[nodiscard]] std::optional<std::string> parseStreamTitle(std::string_view metadata);

}  // namespace jamtui
