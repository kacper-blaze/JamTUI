#include "jamtui/net/lyrics.hpp"

#include <string>
#include <utility>

#include "jamtui/net/http.hpp"

namespace jamtui::net {

namespace {
constexpr std::string_view kGetUrl = "https://lrclib.net/api/get";
constexpr std::string_view kSearchUrl = "https://lrclib.net/api/search";
}  // namespace

Result<Lyrics> lookupLyrics(std::string_view artist, std::string_view title, std::chrono::seconds duration) {
    if (title.empty()) return fail(ErrorCode::InvalidArgument, "no title");

    if (!artist.empty()) {
        Query exact{{"artist_name", std::string{artist}}, {"track_name", std::string{title}}};
        if (duration.count() > 0) exact.emplace_back("duration", std::to_string(duration.count()));
        if (auto body = httpGet(kGetUrl, exact); body) {
            if (auto lyrics = parseLrclibResponse(*body)) return lyrics;
        }
        // Not found exactly (other spelling, other length): search instead.
        auto body = httpGet(kSearchUrl, {{"artist_name", std::string{artist}}, {"track_name", std::string{title}}});
        if (!body) return std::unexpected{std::move(body.error())};
        return parseLrclibResponse(*body);
    }

    auto body = httpGet(kSearchUrl, {{"q", std::string{title}}});
    if (!body) return std::unexpected{std::move(body.error())};
    return parseLrclibResponse(*body);
}

}  // namespace jamtui::net
