#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "jamtui/core/ports.hpp"
#include "jamtui/core/provider.hpp"

namespace jamtui {

// A type-erased music source: what the controller sees. Built from any provider variant,
// or from three lambdas in a unit test. The functions may be called from several worker
// threads at once, so they must not keep mutable shared state (our providers only hold a key).
struct MusicSource {
    std::string name;
    std::function<Result<std::vector<Track>>(std::string_view, std::size_t)> search;
    std::function<Result<std::vector<Track>>(std::string_view, std::size_t)> browse;
    std::function<Result<AudioBytes>(const Track&)> fetchAudio;
    std::function<Result<CoverImage>(const Track&)> fetchCover;  // may be empty: no covers
    // Live tracks (radio): opens the stream. Empty if the source has no live tracks.
    std::function<Result<LiveStreamPtr>(const Track&)> openStream;
    std::string id;  // Track::source of the tracks it returns ("jamendo", ...); may be empty in tests
};

// Optional capability: a provider that has live tracks also has openStream(track).
template <class P>
concept LiveProvider = MusicProvider<P> && requires(P& provider, const Track& track) {
    { provider.openStream(track) } -> std::same_as<Result<LiveStreamPtr>>;
};

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] MusicSource makeMusicSource(std::variant<Ps...> provider) {
    auto shared = std::make_shared<std::variant<Ps...>>(std::move(provider));
    // Only providers that satisfy LiveProvider can open streams; for the others the visitor
    // reports an error. `if constexpr` + a concept picks the branch at compile time per type.
    auto openStream = [shared](const Track& track) -> Result<LiveStreamPtr> {
        return std::visit(
            [&](auto& p) -> Result<LiveStreamPtr> {
                if constexpr (LiveProvider<std::remove_cvref_t<decltype(p)>>) {
                    return p.openStream(track);
                } else {
                    return fail(ErrorCode::InvalidArgument, std::string{p.name()} + " has no live streams");
                }
            },
            *shared);
    };
    return MusicSource{
        std::string{providerName(*shared)},
        [shared](std::string_view query, std::size_t limit) { return searchTracks(*shared, query, limit); },
        [shared](std::string_view tag, std::size_t limit) { return browseTracks(*shared, tag, limit); },
        [shared](const Track& track) { return fetchTrackAudio(*shared, track); },
        [shared](const Track& track) { return fetchTrackCover(*shared, track); },
        std::move(openStream),
        std::string{providerId(*shared)},
    };
}

}  // namespace jamtui
