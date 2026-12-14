#include "jamtui/net/http.hpp"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <cpr/cpr.h>

namespace jamtui::net {

namespace {
constexpr std::int32_t kApiTimeoutMs = 15'000;         // whole request, for small JSON answers
constexpr std::int32_t kConnectTimeoutMs = 10'000;
constexpr std::int32_t kAudioTimeoutMs = 180'000;       // whole MP3: a full Jamendo track can take 10+ s
constexpr std::int32_t kStallBytesPerSecond = 1024;     // ...but give up if the transfer stalls
constexpr std::int32_t kStallSeconds = 15;
constexpr std::size_t kMaxAudioBytes = 64u * 1024u * 1024u;  // sanity limit for one track

std::mutex g_sessionCreation;

Result<std::string> get(std::string_view url, const Query& query, bool largeFile) {
    cpr::Parameters parameters;
    for (const auto& [key, value] : query) {
        parameters.Add(cpr::Parameter{key, value});
    }

    // cpr follows redirects by default (Jamendo's stream URL may redirect to a CDN).
    std::optional<cpr::Session> created;
    {
        std::scoped_lock lock{sessionCreationMutex()};
        created.emplace();
    }
    cpr::Session& session = *created;
    session.SetUrl(cpr::Url{std::string{url}});
    session.SetParameters(std::move(parameters));
    session.SetUserAgent(cpr::UserAgent{"JamTUI/0.2 (university project)"});
    session.SetConnectTimeout(cpr::ConnectTimeout{kConnectTimeoutMs});
    if (largeFile) {
        session.SetTimeout(cpr::Timeout{kAudioTimeoutMs});
        session.SetLowSpeed(cpr::LowSpeed{kStallBytesPerSecond, kStallSeconds});
    } else {
        session.SetTimeout(cpr::Timeout{kApiTimeoutMs});
    }

    cpr::Response response = session.Get();
    if (response.error) return fail(ErrorCode::Network, response.error.message);
    if (response.status_code != 200) return fail(ErrorCode::Http, "HTTP " + std::to_string(response.status_code));
    return std::move(response.text);
}
}  // namespace

std::mutex& sessionCreationMutex() { return g_sessionCreation; }

Result<std::string> httpGet(std::string_view url, const Query& query) { return get(url, query, false); }
Result<std::string> httpGetBinary(std::string_view url) { return get(url, {}, false); }

Result<AudioBytes> downloadAudio(const Track& track) {
    if (!track.playable()) return fail(ErrorCode::EmptyAudioUrl, "track has no audio URL");

    auto body = get(track.audio_url, {}, true);
    if (!body) return std::unexpected{std::move(body.error())};
    if (body->empty()) return fail(ErrorCode::Network, "empty audio response");
    if (body->size() > kMaxAudioBytes) return fail(ErrorCode::Network, "audio file too large");

    return std::make_shared<const std::vector<std::uint8_t>>(body->begin(), body->end());
}

}  // namespace jamtui::net
