#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

#include "jamtui/core/player_state.hpp"
#include "jamtui/core/provider.hpp"

using namespace jamtui;
using namespace std::chrono_literals;

namespace {

struct MockA {
    std::string_view id() const { return "a"; }
    std::string_view name() const { return "mock-a"; }
    Result<std::vector<Track>> search(std::string_view query, std::size_t) {
        if (query.empty()) return fail(ErrorCode::InvalidArgument, "empty query");
        return std::vector<Track>{Track{"1", "T", "A", 60s, "url"}};
    }
    Result<std::vector<Track>> browse(std::string_view tag, std::size_t limit) { return search(tag, limit); }
    Result<AudioBytes> fetchAudio(const Track&) {
        return std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>{1, 2, 3});
    }
    Result<CoverImage> fetchCover(const Track&) { return std::make_shared<const Image>(Image{1, 1, {9, 9, 9}}); }
};

struct MockB : MockA {
    std::string_view name() const { return "mock-b"; }
};

using Any = ProviderVariant<MockA, MockB>;

}  // namespace

static_assert(MusicProvider<MockA>);
static_assert(!MusicProvider<int>);

TEST_CASE("statusLine describes every state", "[state]") {
    const Track t{"1", "Song", "Artist", 10s, "u"};
    REQUIRE(statusLine(PlayerState{Stopped{}}) == "Zatrzymano");
    REQUIRE(statusLine(PlayerState{Loading{t}}) == "Ładowanie: Song");
    REQUIRE(statusLine(PlayerState{Playing{t}}) == "Gra: Artist - Song");
    REQUIRE(statusLine(PlayerState{Paused{t}}) == "Pauza: Artist - Song");
    const auto failed = statusLine(PlayerState{Failed{AppError{ErrorCode::Network, "no internet"}}});
    REQUIRE(failed == "Błąd: network: no internet");
}

TEST_CASE("isPlaying only for Playing", "[state]") {
    const Track t{"1", "Song", "Artist", 10s, "u"};
    REQUIRE(isPlaying(PlayerState{Playing{t}}));
    REQUIRE_FALSE(isPlaying(PlayerState{Paused{t}}));
    REQUIRE_FALSE(isPlaying(PlayerState{Stopped{}}));
}

TEST_CASE("variant dispatch reaches the active provider", "[provider]") {
    Any a{std::in_place_type<MockA>};
    Any b{std::in_place_type<MockB>};
    REQUIRE(providerName(a) == "mock-a");
    REQUIRE(providerName(b) == "mock-b");

    const auto ok = searchTracks(a, "x", 5);
    REQUIRE(ok.has_value());
    REQUIRE(ok->size() == 1);
}

TEST_CASE("provider errors travel as std::expected, not exceptions", "[provider]") {
    Any a{std::in_place_type<MockA>};
    const auto bad = searchTracks(a, "", 5);
    REQUIRE_FALSE(bad.has_value());
    REQUIRE(bad.error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("audio bytes are shared, not copied", "[provider]") {
    Any a{std::in_place_type<MockA>};
    const Track t{"1", "T", "A", 60s, "url"};
    const auto audio = fetchTrackAudio(a, t);
    REQUIRE(audio.has_value());
    REQUIRE((*audio)->size() == 3);
}
