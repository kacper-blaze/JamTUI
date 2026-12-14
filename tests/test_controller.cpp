#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "jamtui/app/AppController.hpp"

using namespace jamtui;
using namespace std::chrono_literals;

namespace {

// --- fakes -----------------------------------------------------------------

struct FakeStream final : LiveStream {
    std::string nowOnAir;
    bool closed = false;
    std::size_t read(std::span<std::uint8_t>) override { return 0; }
    void close() override { closed = true; }
    std::string title() const override { return nowOnAir; }
};

struct FakePlayer final : AudioOutput {
    int loads = 0;
    int streamLoads = 0;
    LiveStreamPtr stream;
    int plays = 0;
    int pauses = 0;
    int stops = 0;
    int lastLoadedId = 0;  // first byte of the last buffer = id of the track
    float volume = -1.0f;
    bool failLoad = false;
    bool isFinished = false;
    std::chrono::milliseconds pos{0};
    std::chrono::milliseconds lastSeek{-1};

    Result<void> load(AudioBytes bytes) override {
        ++loads;
        isFinished = false;
        if (failLoad) return fail(ErrorCode::Decode, "bad mp3");
        lastLoadedId = (*bytes)[0];
        return {};
    }
    Result<void> play() override {
        ++plays;
        return {};
    }
    Result<void> pause() override {
        ++pauses;
        return {};
    }
    Result<void> loadStream(LiveStreamPtr s) override {
        ++streamLoads;
        isFinished = false;
        stream = std::move(s);
        return {};
    }
    void stop() override {
        ++stops;
        if (stream) stream->close();
        stream.reset();
    }
    void setVolume(float v) override { volume = v; }
    Result<void> seek(std::chrono::milliseconds target) override {
        lastSeek = target;
        pos = target;
        return {};
    }
    std::chrono::milliseconds position() const override { return pos; }
    std::chrono::milliseconds length() const override { return 30s; }
    bool finished() const override { return isFinished; }
    // A 1 kHz sine, so the visualiser has something to show.
    void recentSamples(std::span<float> out) const override {
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] = 0.5f * std::sin(2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float>(i) / kOutputSampleRate);
        }
    }
};

struct ImmediateRunner final : TaskRunner {
    void post(std::function<void()> job) override { job(); }
};

struct ManualRunner final : TaskRunner {
    std::vector<std::function<void()>> jobs;
    void post(std::function<void()> job) override { jobs.push_back(std::move(job)); }
    void runAll() {
        while (!jobs.empty()) {
            auto batch = std::move(jobs);
            jobs.clear();
            for (auto& job : batch) job();
        }
    }
};

struct FakeSource {
    int searches = 0;
    int fetches = 0;
    int coverFetches = 0;
    bool failSearch = false;
    bool failFetch = false;
    // Alpha and Beta come from the same album (same cover), Gamma has no cover.
    std::vector<Track> tracks{Track{"1", "Alpha", "A", 10s, "u1", "c1"}, Track{"2", "Beta", "B", 20s, "u2", "c1"},
                              Track{"3", "Gamma", "C", 30s, "u3"}};

    MusicSource build() {
        const auto find = [this](std::string_view, std::size_t) -> Result<std::vector<Track>> {
            ++searches;
            if (failSearch) return fail(ErrorCode::Network, "offline");
            return tracks;
        };
        return MusicSource{
            "fake",
            find,
            find,
            [this](const Track& t) -> Result<AudioBytes> {
                ++fetches;
                if (failFetch) return fail(ErrorCode::Http, "HTTP 404");
                return std::make_shared<const std::vector<std::uint8_t>>(
                    std::vector<std::uint8_t>{static_cast<std::uint8_t>(std::stoi(t.id))});
            },
            [this](const Track&) -> Result<CoverImage> {
                ++coverFetches;
                return std::make_shared<const Image>(Image{1, 1, {255, 0, 0}});
            },
        };
    }
};

template <class Runner = ImmediateRunner>
struct Rig {
    FakeSource source;
    FakePlayer player;
    Runner runner;
    std::shared_ptr<AppController> controller = AppController::create(source.build(), player, runner);
};

}  // namespace

TEST_CASE("search fills the visible list", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    const auto s = rig.controller->snapshot();
    REQUIRE(s.visible.size() == 3);
    REQUIRE_FALSE(s.busy);
    REQUIRE(s.message.find("3") != std::string::npos);
    REQUIRE(s.source == "fake");
    REQUIRE(rig.source.searches == 1);
}

TEST_CASE("search error goes to the message, list stays empty", "[controller]") {
    Rig<> rig;
    rig.source.failSearch = true;
    rig.controller->search("x");
    const auto s = rig.controller->snapshot();
    REQUIRE(s.visible.empty());
    REQUIRE_FALSE(s.busy);
    REQUIRE(s.message.find("offline") != std::string::npos);
}

TEST_CASE("filter and sort work locally, without a new request", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->setFilter("bet");
    REQUIRE(rig.controller->snapshot().visible.size() == 1);
    rig.controller->setFilter("");
    rig.controller->setSort(SortKey::Duration, true);
    REQUIRE(rig.controller->snapshot().visible.front().title == "Gamma");
    REQUIRE(rig.source.searches == 1);
}

TEST_CASE("onChange fires when state changes", "[controller]") {
    Rig<> rig;
    int calls = 0;
    rig.controller->setOnChange([&] { ++calls; });
    rig.controller->search("x");
    REQUIRE(calls >= 2);  // "busy" and "done"
}

TEST_CASE("playVisible downloads, loads and plays the chosen track", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(1);
    const auto s = rig.controller->snapshot();
    REQUIRE(std::holds_alternative<Playing>(s.state));
    REQUIRE(s.nowPlaying.has_value());
    REQUIRE(s.nowPlaying->title == "Beta");
    REQUIRE(rig.player.lastLoadedId == 2);
    REQUIRE(rig.player.loads == 1);
    REQUIRE(rig.player.plays == 1);
}

TEST_CASE("playVisible ignores an out-of-range index", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(99);
    REQUIRE(std::holds_alternative<Stopped>(rig.controller->snapshot().state));
    REQUIRE(rig.player.loads == 0);
}

TEST_CASE("togglePause pauses and resumes", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(0);
    rig.controller->togglePause();
    REQUIRE(std::holds_alternative<Paused>(rig.controller->snapshot().state));
    REQUIRE(rig.player.pauses == 1);
    rig.controller->togglePause();
    REQUIRE(std::holds_alternative<Playing>(rig.controller->snapshot().state));
    REQUIRE(rig.player.plays == 2);
}

TEST_CASE("togglePause while stopped does nothing", "[controller]") {
    Rig<> rig;
    rig.controller->togglePause();
    REQUIRE(std::holds_alternative<Stopped>(rig.controller->snapshot().state));
    REQUIRE(rig.player.plays == 0);
}

TEST_CASE("tick moves on to the next track when the current one finishes", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(0);
    rig.player.isFinished = true;
    rig.controller->tick();
    const auto s = rig.controller->snapshot();
    REQUIRE(s.nowPlaying->title == "Beta");
    REQUIRE(rig.player.lastLoadedId == 2);
    REQUIRE(std::holds_alternative<Playing>(s.state));
}

TEST_CASE("tick stops at the end of the list when repeat is off", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(2);
    rig.player.isFinished = true;
    rig.controller->tick();
    REQUIRE(std::holds_alternative<Stopped>(rig.controller->snapshot().state));
}

TEST_CASE("repeat All wraps around to the first track", "[controller]") {
    Rig<> rig;
    rig.controller->cycleRepeat();  // Off -> All
    rig.controller->search("x");
    rig.controller->playVisible(2);
    rig.player.isFinished = true;
    rig.controller->tick();
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Alpha");
}

TEST_CASE("repeat One replays the track without downloading it again", "[controller]") {
    Rig<> rig;
    rig.controller->cycleRepeat();  // All
    rig.controller->cycleRepeat();  // One
    rig.controller->search("x");
    rig.controller->playVisible(0);
    rig.player.isFinished = true;
    rig.controller->tick();
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Alpha");
    REQUIRE(rig.player.loads == 2);
    REQUIRE(rig.source.fetches == 1);  // second play came from the cache
}

TEST_CASE("download failure ends in Failed with the error", "[controller]") {
    Rig<> rig;
    rig.source.failFetch = true;
    rig.controller->search("x");
    rig.controller->playVisible(0);
    const auto s = rig.controller->snapshot();
    const auto* failed = std::get_if<Failed>(&s.state);
    REQUIRE(failed != nullptr);
    REQUIRE(failed->error.code == ErrorCode::Http);
    REQUIRE_FALSE(s.nowPlaying.has_value());
}

TEST_CASE("decode failure ends in Failed", "[controller]") {
    Rig<> rig;
    rig.player.failLoad = true;
    rig.controller->search("x");
    rig.controller->playVisible(0);
    const auto s = rig.controller->snapshot();
    const auto* failed = std::get_if<Failed>(&s.state);
    REQUIRE(failed != nullptr);
    REQUIRE(failed->error.code == ErrorCode::Decode);
}

TEST_CASE("a newer play request cancels the older, still-loading one", "[controller]") {
    Rig<ManualRunner> rig;
    rig.controller->search("x");
    rig.runner.runAll();

    rig.controller->playVisible(0);  // job queued, not run yet
    rig.controller->playVisible(1);  // supersedes it
    REQUIRE(std::holds_alternative<Loading>(rig.controller->snapshot().state));
    rig.runner.runAll();

    REQUIRE(rig.player.loads == 1);  // the first request never reached the player
    REQUIRE(rig.player.lastLoadedId == 2);
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Beta");
}

TEST_CASE("stop cancels a load that is still in flight", "[controller]") {
    Rig<ManualRunner> rig;
    rig.controller->search("x");
    rig.runner.runAll();
    rig.controller->playVisible(0);
    rig.controller->stop();
    rig.runner.runAll();
    REQUIRE(std::holds_alternative<Stopped>(rig.controller->snapshot().state));
    REQUIRE(rig.player.loads == 0);
}

TEST_CASE("pending jobs are harmless after the controller is gone", "[controller]") {
    Rig<ManualRunner> rig;
    rig.controller->search("x");
    rig.controller.reset();
    rig.runner.runAll();  // must not crash and must not touch the source
    REQUIRE(rig.source.searches == 0);
}

TEST_CASE("previous goes back early in a track, restarts later", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(1);

    rig.player.pos = 1s;
    rig.controller->previous();
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Alpha");

    rig.controller->playVisible(1);
    rig.player.pos = 10s;
    rig.controller->previous();
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Beta");  // restarted, not moved
}

TEST_CASE("next on the last track keeps playing", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(2);
    rig.controller->next();
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Gamma");
    REQUIRE(rig.player.loads == 1);
}

TEST_CASE("the queue is the visible list at the time of playing", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->setSort(SortKey::Duration, true);  // Gamma, Beta, Alpha
    rig.controller->playVisible(0);
    rig.controller->next();
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Beta");
}

TEST_CASE("volume is clamped to 0..100", "[controller]") {
    Rig<> rig;
    rig.controller->setVolume(150);
    REQUIRE(rig.controller->snapshot().volume == 100);
    REQUIRE(rig.player.volume == 1.0f);
    rig.controller->setVolume(-5);
    REQUIRE(rig.controller->snapshot().volume == 0);
    REQUIRE(rig.player.volume == 0.0f);
}

TEST_CASE("cycleRepeat goes Off, All, One, Off", "[controller]") {
    Rig<> rig;
    REQUIRE(rig.controller->snapshot().repeat == RepeatMode::Off);
    rig.controller->cycleRepeat();
    REQUIRE(rig.controller->snapshot().repeat == RepeatMode::All);
    rig.controller->cycleRepeat();
    REQUIRE(rig.controller->snapshot().repeat == RepeatMode::One);
    rig.controller->cycleRepeat();
    REQUIRE(rig.controller->snapshot().repeat == RepeatMode::Off);
}

TEST_CASE("seekBy moves within the track and is clamped to its length", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(0);
    rig.player.pos = 10s;
    rig.controller->seekBy(5s);
    REQUIRE(rig.player.lastSeek == 15s);
    rig.controller->seekBy(-60s);
    REQUIRE(rig.player.lastSeek == 0s);
    rig.controller->seekBy(60s);
    REQUIRE(rig.player.lastSeek == 30s);  // FakePlayer::length()
}

TEST_CASE("seekBy does nothing when stopped", "[controller]") {
    Rig<> rig;
    rig.controller->seekBy(5s);
    REQUIRE(rig.player.lastSeek == -1ms);
}

TEST_CASE("the next track is downloaded in advance and played without a new download", "[controller]") {
    Rig<ManualRunner> rig;
    rig.controller->search("x");
    rig.runner.runAll();
    rig.controller->playVisible(0);
    rig.runner.runAll();  // plays Alpha, then prefetches Beta
    REQUIRE(rig.source.fetches == 2);

    rig.player.isFinished = true;
    rig.controller->tick();
    rig.runner.runAll();  // Beta comes from the prefetch, then Gamma is prefetched
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Beta");
    REQUIRE(rig.player.lastLoadedId == 2);
    REQUIRE(rig.source.fetches == 3);
}

TEST_CASE("nothing is prefetched after the last track when repeat is off", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(2);
    REQUIRE(rig.source.fetches == 1);
}

TEST_CASE("cycleSource switches the source and repeats the last search there", "[controller]") {
    Rig<> rig;
    FakeSource other;
    other.tracks = {Track{"9", "Other", "Z", 30s, "z9"}};
    rig.controller->addSource(other.build());
    REQUIRE(rig.controller->snapshot().sourceCount == 2);

    rig.controller->search("x");
    rig.controller->cycleSource();
    auto s = rig.controller->snapshot();
    REQUIRE(other.searches == 1);
    REQUIRE(s.visible.size() == 1);
    REQUIRE(s.visible.front().title == "Other");

    rig.controller->cycleSource();  // back to the first source
    REQUIRE(rig.source.searches == 2);
    REQUIRE(rig.controller->snapshot().visible.size() == 3);
}

TEST_CASE("the playing queue keeps downloading from its own source after a switch", "[controller]") {
    Rig<> rig;
    FakeSource other;
    rig.controller->addSource(other.build());
    rig.controller->search("x");
    rig.controller->playVisible(0);  // Alpha from the first source (Beta prefetched there too)
    rig.controller->cycleSource();

    rig.controller->next();  // Beta: cached by prefetch
    rig.controller->next();  // Gamma: must be fetched from the first source, not the new one
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Gamma");
    REQUIRE(other.fetches == 0);
}

TEST_CASE("cycleSource with a single source does nothing", "[controller]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->cycleSource();
    REQUIRE(rig.controller->snapshot().visible.size() == 3);
    REQUIRE(rig.source.searches == 1);
}

TEST_CASE("seekTo jumps to an absolute position, clamped to the track", "[controller]") {
    Rig<> rig;
    rig.controller->seekTo(5s);  // nothing playing: ignored
    REQUIRE(rig.player.lastSeek == -1ms);

    rig.controller->search("x");
    rig.controller->playVisible(0);
    rig.controller->seekTo(12s);
    REQUIRE(rig.player.lastSeek == 12s);
    rig.controller->seekTo(99s);  // FakePlayer tracks are 30 s long
    REQUIRE(rig.player.lastSeek == 30s);
    rig.controller->seekTo(-3s);
    REQUIRE(rig.player.lastSeek == 0ms);
}

TEST_CASE("the album cover is downloaded once per album and shown only for its track", "[controller][cover]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(0);  // Alpha, cover c1
    auto s = rig.controller->snapshot();
    REQUIRE(s.cover != nullptr);
    REQUIRE(s.cover->pixel(0, 0)[0] == 255);
    REQUIRE(rig.source.coverFetches == 1);

    rig.controller->next();  // Beta: same album, no second download
    REQUIRE(rig.controller->snapshot().cover != nullptr);
    REQUIRE(rig.source.coverFetches == 1);

    rig.controller->next();  // Gamma: no cover URL, so no (stale) cover
    REQUIRE(rig.controller->snapshot().cover == nullptr);
    REQUIRE(rig.source.coverFetches == 1);

    rig.controller->stop();
    REQUIRE(rig.controller->snapshot().cover == nullptr);
}

TEST_CASE("a source without covers still plays", "[controller][cover]") {
    FakeSource fake;
    FakePlayer player;
    ImmediateRunner runner;
    auto source = fake.build();
    source.fetchCover = nullptr;
    auto controller = AppController::create(std::move(source), player, runner);
    controller->search("x");
    controller->playVisible(0);
    REQUIRE(std::holds_alternative<Playing>(controller->snapshot().state));
    REQUIRE(controller->snapshot().cover == nullptr);
}

TEST_CASE("spectrum is silent unless playing", "[controller][spectrum]") {
    Rig<> rig;
    const auto quiet = rig.controller->spectrum(16);
    REQUIRE(quiet.size() == 16);
    REQUIRE(std::ranges::all_of(quiet, [](float v) { return v == 0.0f; }));

    rig.controller->search("x");
    rig.controller->playVisible(0);
    const auto loud = rig.controller->spectrum(16);
    REQUIRE(std::ranges::any_of(loud, [](float v) { return v > 0.5f; }));

    rig.controller->togglePause();
    const auto paused = rig.controller->spectrum(16);
    REQUIRE(std::ranges::all_of(paused, [](float v) { return v == 0.0f; }));
}

// --- library, mixed sources, radio, lyrics, shuffle --------------------------

namespace {

MusicSource radioSource(std::shared_ptr<FakeStream> stream, int* opens) {
    MusicSource source;
    source.name = "radio";
    source.id = "radio";
    const auto none = [](std::string_view, std::size_t) -> Result<std::vector<Track>> { return std::vector<Track>{}; };
    source.search = none;
    source.browse = none;
    source.fetchAudio = [](const Track&) -> Result<AudioBytes> { return fail(ErrorCode::InvalidArgument, "live"); };
    source.openStream = [stream, opens](const Track&) -> Result<LiveStreamPtr> {
        ++*opens;
        return stream;
    };
    return source;
}

const Track kStation{"r1", "Radio 1.7", "Radio · PL", 0s, "https://emisja.radio17.pl/stream", "", "radio", true};

}  // namespace

TEST_CASE("favourites are shown as a list and saved on every change", "[controller][library]") {
    Rig<> rig;
    int saves = 0;
    std::shared_ptr<const Library> saved;
    rig.controller->setOnLibraryChange([&](std::shared_ptr<const Library> lib) {
        ++saves;
        saved = std::move(lib);
    });
    rig.controller->search("x");
    const auto alpha = rig.controller->snapshot().visible[0];
    REQUIRE(saves == 1);  // the search itself was remembered
    REQUIRE(saved->searches.front() == "x");

    REQUIRE(rig.controller->toggleFavorite(alpha));
    REQUIRE(saves == 2);
    REQUIRE(saved->isFavorite(alpha));

    rig.controller->showFavorites();
    auto s = rig.controller->snapshot();
    REQUIRE(s.list == ListKind::Favorites);
    REQUIRE(s.visible.size() == 1);

    rig.controller->removeFromShownList(alpha);  // the shown list follows the library
    REQUIRE(rig.controller->snapshot().visible.empty());
    REQUIRE(saved->favorites.empty());
}

TEST_CASE("played tracks go to the history", "[controller][library]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(1);
    rig.controller->next();
    rig.controller->showHistory();
    const auto s = rig.controller->snapshot();
    REQUIRE(s.visible.size() == 2);
    REQUIRE(s.visible[0].title == "Gamma");  // newest first
}

TEST_CASE("playlists can be created, filled and played", "[controller][library]") {
    Rig<> rig;
    rig.controller->search("x");
    const auto tracks = rig.controller->snapshot().visible;
    REQUIRE(rig.controller->createPlaylist("Mix"));
    REQUIRE_FALSE(rig.controller->createPlaylist("Mix"));
    REQUIRE(rig.controller->addToPlaylist("Mix", tracks[2]));
    REQUIRE_FALSE(rig.controller->addToPlaylist("Mix", tracks[2]));

    rig.controller->showPlaylist("Mix");
    auto s = rig.controller->snapshot();
    REQUIRE(s.list == ListKind::Playlist);
    REQUIRE(s.listName == "Mix");
    REQUIRE(s.visible.size() == 1);

    rig.controller->playVisible(0);
    REQUIRE(rig.controller->snapshot().nowPlaying->title == "Gamma");

    rig.controller->deletePlaylist("Mix");
    REQUIRE(rig.controller->snapshot().library->playlists.empty());
}

TEST_CASE("a list with tracks from several sources downloads each from its own source", "[controller][library]") {
    Rig<> rig;
    FakeSource other;
    auto otherSource = other.build();
    otherSource.id = "other";
    rig.controller->addSource(std::move(otherSource));

    Track fromOther{"2", "Elsewhere", "Z", 10s, "o2", "", "other"};
    rig.controller->showTracks("Mieszana", {fromOther});
    rig.controller->playVisible(0);
    REQUIRE(other.fetches == 1);
    REQUIRE(rig.source.fetches == 0);
}

TEST_CASE("a radio station plays as a live stream and follows the song on air", "[controller][radio]") {
    Rig<> rig;
    auto stream = std::make_shared<FakeStream>();
    int opens = 0;
    rig.controller->addSource(radioSource(stream, &opens));
    rig.controller->showTracks("Radio", {kStation});
    rig.controller->playVisible(0);

    REQUIRE(opens == 1);
    REQUIRE(rig.player.streamLoads == 1);
    REQUIRE(rig.player.plays == 1);
    auto s = rig.controller->snapshot();
    REQUIRE(std::holds_alternative<Playing>(s.state));
    REQUIRE(s.length == 0ms);  // live: no length

    stream->nowOnAir = "Cry Me a River - Justin Timberlake";
    rig.controller->tick();
    REQUIRE(rig.controller->snapshot().liveTitle == "Cry Me a River - Justin Timberlake");

    rig.controller->seekBy(5s);  // impossible on a live stream
    REQUIRE(rig.player.lastSeek == -1ms);

    rig.controller->stop();
    REQUIRE(stream->closed);
}

TEST_CASE("pausing the radio disconnects, resuming tunes in again", "[controller][radio]") {
    Rig<> rig;
    auto stream = std::make_shared<FakeStream>();
    int opens = 0;
    rig.controller->addSource(radioSource(stream, &opens));
    rig.controller->showTracks("Radio", {kStation});
    rig.controller->playVisible(0);

    rig.controller->togglePause();
    REQUIRE(std::holds_alternative<Paused>(rig.controller->snapshot().state));
    REQUIRE(stream->closed);
    rig.controller->togglePause();
    REQUIRE(opens == 2);
    REQUIRE(std::holds_alternative<Playing>(rig.controller->snapshot().state));
}

TEST_CASE("a dropped radio stream becomes an error instead of skipping to another station", "[controller][radio]") {
    Rig<> rig;
    auto stream = std::make_shared<FakeStream>();
    int opens = 0;
    rig.controller->addSource(radioSource(stream, &opens));
    rig.controller->showTracks("Radio", {kStation, kStation});
    rig.controller->playVisible(0);
    rig.player.isFinished = true;
    rig.controller->tick();
    REQUIRE(std::holds_alternative<Failed>(rig.controller->snapshot().state));
    REQUIRE(opens == 1);
}

TEST_CASE("lyrics are looked up only when wanted, once per song", "[controller][lyrics]") {
    Rig<> rig;
    int lookups = 0;
    rig.controller->setLyricsLookup([&](std::string_view, std::string_view title, std::chrono::seconds) -> Result<Lyrics> {
        ++lookups;
        if (title == "Beta") return fail(ErrorCode::Http, "not found");
        return parseLrc("[00:01.00]la la");
    });
    rig.controller->search("x");
    rig.controller->playVisible(0);
    REQUIRE(lookups == 0);  // lyrics view closed

    rig.controller->wantLyrics(true);
    REQUIRE(lookups == 1);
    auto s = rig.controller->snapshot();
    REQUIRE(s.lyrics != nullptr);
    REQUIRE(s.lyrics->synced);
    REQUIRE(s.lyrics->lines[0].text == "la la");

    rig.controller->tick();
    REQUIRE(lookups == 1);  // same song: no new request

    rig.controller->next();  // Beta: not found
    REQUIRE(lookups == 2);
    s = rig.controller->snapshot();
    REQUIRE(s.lyrics == nullptr);
    REQUIRE_FALSE(s.lyricsStatus.empty());
}

TEST_CASE("radio lyrics follow the title on air and are never synced", "[controller][lyrics][radio]") {
    Rig<> rig;
    auto stream = std::make_shared<FakeStream>();
    int opens = 0;
    std::string asked;
    rig.controller->addSource(radioSource(stream, &opens));
    rig.controller->setLyricsLookup([&](std::string_view artist, std::string_view title, std::chrono::seconds) -> Result<Lyrics> {
        asked = std::string{artist} + "|" + std::string{title};
        return parseLrc("[00:01.00]line");
    });
    rig.controller->wantLyrics(true);
    rig.controller->showTracks("Radio", {kStation});
    rig.controller->playVisible(0);
    REQUIRE(asked.empty());  // no title yet

    stream->nowOnAir = "Song - Band";
    rig.controller->tick();
    REQUIRE(asked == "|Song - Band");
    REQUIRE_FALSE(rig.controller->snapshot().lyrics->synced);
}

TEST_CASE("shuffle is reflected in the snapshot and keeps the current track", "[controller][shuffle]") {
    Rig<> rig;
    rig.controller->search("x");
    rig.controller->playVisible(1);
    rig.controller->toggleShuffle();
    auto s = rig.controller->snapshot();
    REQUIRE(s.shuffle);
    REQUIRE(s.nowPlaying->title == "Beta");
    rig.controller->toggleShuffle();
    REQUIRE_FALSE(rig.controller->snapshot().shuffle);
}

TEST_CASE("useSource picks a source by id", "[controller]") {
    Rig<> rig;
    auto stream = std::make_shared<FakeStream>();
    int opens = 0;
    rig.controller->addSource(radioSource(stream, &opens));
    REQUIRE(rig.controller->useSource("radio"));
    REQUIRE(rig.controller->snapshot().sourceId == "radio");
    REQUIRE_FALSE(rig.controller->useSource("nope"));
    REQUIRE(rig.controller->snapshot().sourceId == "radio");
}
