#pragma once

#include <string>
#include <variant>

#include "jamtui/core/error.hpp"
#include "jamtui/core/track.hpp"

namespace jamtui {

struct Stopped {};
struct Loading { Track track; };
struct Playing { Track track; };
struct Paused { Track track; };
struct Failed { AppError error; };

// Every state carries exactly the data that is valid in it
// (e.g. there is no "current track" in Stopped, and an error only in Failed).
using PlayerState = std::variant<Stopped, Loading, Playing, Paused, Failed>;

// Variadic template + using-pack expansion: lets std::visit take several lambdas.
template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

[[nodiscard]] inline std::string statusLine(const PlayerState& state) {
    return std::visit(
        Overloaded{
            [](const Stopped&) { return std::string{"Zatrzymano"}; },
            [](const Loading& s) { return "Ładowanie: " + s.track.title; },
            [](const Playing& s) { return "Gra: " + s.track.artist + " - " + s.track.title; },
            [](const Paused& s) { return "Pauza: " + s.track.artist + " - " + s.track.title; },
            [](const Failed& s) { return "Błąd: " + describe(s.error); },
        },
        state);
}

[[nodiscard]] inline bool isPlaying(const PlayerState& state) noexcept {
    return std::holds_alternative<Playing>(state);
}

}  // namespace jamtui
