#include "jamtui/net/http.hpp"

#include <cstdint>
#include <memory>
#include <vector>

#include <cpr/cpr.h>

namespace jamtui::net {

namespace {
constexpr std::int32_t kTimeoutMs = 15'000;
constexpr std::size_t kMaxAudioBytes = 64u * 1024u * 1024u;  // sanity limit for one track
}  // namespace

Result<std::string> httpGet(std::string_view url, const Query& query) {
    cpr::Parameters parameters;
    for (const auto& [key, value] : query) {
        parameters.Add(cpr::Parameter{key, value});
    }

    // cpr follows redirects by default (Jamendo's stream URL redirects to a CDN).
    cpr::Response response = cpr::Get(cpr::Url{std::string{url}}, parameters, cpr::Timeout{kTimeoutMs},
                                      cpr::UserAgent{"JamTUI/0.2 (university project)"});

    if (response.error) return fail(ErrorCode::Network, response.error.message);
    if (response.status_code != 200) return fail(ErrorCode::Http, "HTTP " + std::to_string(response.status_code));
    return std::move(response.text);
}

Result<AudioBytes> downloadAudio(const Track& track) {
    if (!track.playable()) return fail(ErrorCode::EmptyAudioUrl, "track has no audio URL");

    auto body = httpGet(track.audio_url);
    if (!body) return std::unexpected{std::move(body.error())};
    if (body->empty()) return fail(ErrorCode::Network, "empty audio response");
    if (body->size() > kMaxAudioBytes) return fail(ErrorCode::Network, "audio file too large");

    return std::make_shared<const std::vector<std::uint8_t>>(body->begin(), body->end());
}

}  // namespace jamtui::net
