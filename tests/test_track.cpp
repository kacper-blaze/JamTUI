#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "jamtui/core/time_format.hpp"
#include "jamtui/core/track.hpp"
#include "jamtui/core/track_filter.hpp"

using namespace jamtui;
using namespace std::chrono_literals;

namespace {
std::vector<Track> library() {
    return {
        Track{"1", "Blue Hour", "Zeta", 200s, "u"},
        Track{"2", "Sunrise", "Alpha", 120s, "u"},
        Track{"3", "Blue Monday", "Alpha", 310s, "u"},
        Track{"4", "Night Drive", "Mira", 95s, "u"},
    };
}
}  // namespace

TEST_CASE("Track ordering: artist, then title, then duration", "[track]") {
    const Track a{"1", "Song", "A", 100s, ""};
    const Track b{"2", "Song", "B", 100s, ""};
    const Track a2{"3", "Tune", "A", 100s, ""};
    const Track a3{"4", "Song", "A", 200s, ""};
    REQUIRE((a <=> b) < 0);
    REQUIRE((a <=> a2) < 0);
    REQUIRE((a <=> a3) < 0);
    REQUIRE(a < b);
}

TEST_CASE("Track equality ignores id and url", "[track]") {
    const Track a{"1", "Song", "A", 100s, "http://x"};
    const Track b{"99", "Song", "A", 100s, "http://y"};
    REQUIRE(a == b);
}

TEST_CASE("empty filter keeps everything", "[filter]") {
    const auto lib = library();
    REQUIRE(filterAndSort(lib, "").size() == lib.size());
}

TEST_CASE("filter matches title or artist, case-insensitively", "[filter]") {
    const auto lib = library();
    const auto blue = filterAndSort(lib, "BLUE");
    REQUIRE(blue.size() == 2);
    const auto alpha = filterAndSort(lib, "alpha");
    REQUIRE(alpha.size() == 2);
    REQUIRE(filterAndSort(lib, "nothing-like-this").empty());
}

TEST_CASE("sort by duration, ascending and descending", "[filter]") {
    const auto lib = library();
    const auto asc = filterAndSort(lib, "", SortKey::Duration);
    REQUIRE(asc.front().duration == 95s);
    REQUIRE(asc.back().duration == 310s);
    const auto desc = filterAndSort(lib, "", SortKey::Duration, true);
    REQUIRE(desc.front().duration == 310s);
}

TEST_CASE("sort by artist uses the full ordering (artist, then title)", "[filter]") {
    const auto sorted = filterAndSort(library(), "", SortKey::Artist);
    REQUIRE(sorted[0].title == "Blue Monday");
    REQUIRE(sorted[1].title == "Sunrise");
    REQUIRE(sorted[2].artist == "Mira");
    REQUIRE(sorted[3].artist == "Zeta");
}

TEST_CASE("filtering does not modify the source", "[filter]") {
    const auto lib = library();
    (void)filterAndSort(lib, "blue", SortKey::Title);
    REQUIRE(lib.size() == 4);
    REQUIRE(lib[0].title == "Blue Hour");
}

TEST_CASE("formatMmSs", "[time]") {
    REQUIRE(formatMmSs(0s) == "00:00");
    REQUIRE(formatMmSs(65s) == "01:05");
    REQUIRE(formatMmSs(3599s) == "59:59");
    REQUIRE(formatMmSs(-5s) == "00:00");
    REQUIRE(formatMmSs(std::chrono::milliseconds{90'500}) == "01:30");
}

TEST_CASE("progressFraction is clamped", "[time]") {
    REQUIRE(progressFraction(0ms, 0ms) == 0.0);
    REQUIRE(progressFraction(500ms, 1000ms) == 0.5);
    REQUIRE(progressFraction(2000ms, 1000ms) == 1.0);
}
