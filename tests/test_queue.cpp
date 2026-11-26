#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "jamtui/core/play_queue.hpp"

using namespace jamtui;
using namespace std::chrono_literals;

namespace {
std::vector<Track> threeTracks() {
    return {Track{"1", "Alpha", "A", 100s, "u1"}, Track{"2", "Beta", "B", 200s, "u2"},
            Track{"3", "Gamma", "C", 300s, "u3"}};
}
}  // namespace

TEST_CASE("empty queue has no current track", "[queue]") {
    PlayQueue q;
    REQUIRE(q.empty());
    REQUIRE(q.current() == nullptr);
    REQUIRE(q.next() == nullptr);
    REQUIRE(q.previous() == nullptr);
    REQUIRE(q.onTrackFinished() == nullptr);
}

TEST_CASE("setTracks points at the first track", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    REQUIRE(q.currentIndex().value() == 0);
    REQUIRE(q.current()->title == "Alpha");
}

TEST_CASE("next walks forward and stops at the end when repeat is off", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    REQUIRE(q.next()->title == "Beta");
    REQUIRE(q.next()->title == "Gamma");
    REQUIRE(q.next() == nullptr);
    REQUIRE(q.current()->title == "Gamma");  // unchanged
}

TEST_CASE("repeat All wraps in both directions", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    q.setRepeat(RepeatMode::All);
    q.select(2);
    REQUIRE(q.next()->title == "Alpha");
    REQUIRE(q.previous()->title == "Gamma");
}

TEST_CASE("previous at the first track stays put when repeat is off", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    REQUIRE(q.previous()->title == "Alpha");
    REQUIRE(q.currentIndex().value() == 0);
}

TEST_CASE("repeat One replays on finish but user next still advances", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    q.setRepeat(RepeatMode::One);
    REQUIRE(q.onTrackFinished()->title == "Alpha");
    REQUIRE(q.onTrackFinished()->title == "Alpha");
    REQUIRE(q.next()->title == "Beta");
}

TEST_CASE("finishing the last track with repeat off ends playback", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    q.select(2);
    REQUIRE(q.onTrackFinished() == nullptr);
}

TEST_CASE("select rejects out-of-range index", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    REQUIRE_FALSE(q.select(3));
    REQUIRE(q.select(1));
    REQUIRE(q.current()->title == "Beta");
}

TEST_CASE("peekAfterFinish shows the next track without moving", "[queue]") {
    PlayQueue q;
    q.setTracks(threeTracks());
    REQUIRE(q.peekAfterFinish()->title == "Beta");
    REQUIRE(q.current()->title == "Alpha");

    q.select(2);
    REQUIRE(q.peekAfterFinish() == nullptr);
    q.setRepeat(RepeatMode::All);
    REQUIRE(q.peekAfterFinish()->title == "Alpha");
    q.setRepeat(RepeatMode::One);
    REQUIRE(q.peekAfterFinish()->title == "Gamma");
}
