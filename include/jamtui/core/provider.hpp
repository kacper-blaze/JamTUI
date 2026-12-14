#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <variant>
#include <vector>

#include "jamtui/core/error.hpp"
#include "jamtui/core/image.hpp"
#include "jamtui/core/track.hpp"

namespace jamtui {

// Raw MP3 bytes, shared between the downloader, the prefetch cache and the decoder
// (the decoder reads straight from this buffer, so it must outlive it).
using AudioBytes = std::shared_ptr<const std::vector<std::uint8_t>>;

// A music source: Jamendo, Deezer, ... Anything with this interface can be plugged in.
template <class P>
concept MusicProvider = requires(P& provider, std::string_view text, std::size_t limit, const Track& track) {
    { provider.id() } -> std::convertible_to<std::string_view>;    // short, stable: "jamendo", "radio"
    { provider.name() } -> std::convertible_to<std::string_view>;  // shown in the header
    { provider.search(text, limit) } -> std::same_as<Result<std::vector<Track>>>;
    { provider.browse(text, limit) } -> std::same_as<Result<std::vector<Track>>>;  // genre / tag preset
    { provider.fetchAudio(track) } -> std::same_as<Result<AudioBytes>>;
    { provider.fetchCover(track) } -> std::same_as<Result<CoverImage>>;  // album cover of the track
};

// The provider is chosen at run time (--provider), so we keep them in a variant and
// dispatch with std::visit. The constraint is checked for the whole pack with a fold expression.
template <class... Providers>
    requires(MusicProvider<Providers> && ...)
using ProviderVariant = std::variant<Providers...>;

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] std::string_view providerId(const std::variant<Ps...>& provider) {
    return std::visit([](const auto& p) -> std::string_view { return p.id(); }, provider);
}

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] std::string_view providerName(const std::variant<Ps...>& provider) {
    return std::visit([](const auto& p) -> std::string_view { return p.name(); }, provider);
}

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] Result<std::vector<Track>> searchTracks(std::variant<Ps...>& provider, std::string_view query,
                                                      std::size_t limit) {
    return std::visit([&](auto& p) { return p.search(query, limit); }, provider);
}

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] Result<std::vector<Track>> browseTracks(std::variant<Ps...>& provider, std::string_view tag,
                                                      std::size_t limit) {
    return std::visit([&](auto& p) { return p.browse(tag, limit); }, provider);
}

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] Result<AudioBytes> fetchTrackAudio(std::variant<Ps...>& provider, const Track& track) {
    return std::visit([&](auto& p) { return p.fetchAudio(track); }, provider);
}

template <class... Ps>
    requires(MusicProvider<Ps> && ...)
[[nodiscard]] Result<CoverImage> fetchTrackCover(std::variant<Ps...>& provider, const Track& track) {
    return std::visit([&](auto& p) { return p.fetchCover(track); }, provider);
}

}  // namespace jamtui
