#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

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
};

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] MusicSource makeMusicSource(std::variant<Ps...> provider) {
    auto shared = std::make_shared<std::variant<Ps...>>(std::move(provider));
    return MusicSource{
        std::string{providerName(*shared)},
        [shared](std::string_view query, std::size_t limit) { return searchTracks(*shared, query, limit); },
        [shared](std::string_view tag, std::size_t limit) { return browseTracks(*shared, tag, limit); },
        [shared](const Track& track) { return fetchTrackAudio(*shared, track); },
        [shared](const Track& track) { return fetchTrackCover(*shared, track); },
    };
}

}  // namespace jamtui
