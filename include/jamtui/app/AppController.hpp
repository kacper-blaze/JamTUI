#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "jamtui/core/image.hpp"
#include "jamtui/core/library.hpp"
#include "jamtui/core/lyrics.hpp"
#include "jamtui/core/music_source.hpp"
#include "jamtui/core/play_queue.hpp"
#include "jamtui/core/player_state.hpp"
#include "jamtui/core/ports.hpp"
#include "jamtui/core/track_filter.hpp"

namespace jamtui {

// What the track list shows: results from a source, or one of the user's own lists.
enum class ListKind { Search, Favorites, History, Playlist, Custom };

// Immutable copy of everything the UI needs to draw one frame.
struct Snapshot {
    PlayerState state;                     // Stopped / Loading / Playing / Paused / Failed
    std::string message;                   // last search outcome or search error (status bar)
    std::string source;                    // provider name
    std::string sourceId;                  // provider id ("radio", ...)
    std::size_t sourceCount = 1;           // > 1: cycleSource() switches between them
    bool busy = false;                     // a search is in flight
    std::vector<Track> visible;            // the list after local filter + sort
    ListKind list = ListKind::Search;
    std::string listName;                  // playlist name (ListKind::Playlist) or custom list title
    std::string filter;
    SortKey sort = SortKey::None;
    bool descending = false;
    std::optional<Track> nowPlaying;       // set in Loading / Playing / Paused
    std::chrono::milliseconds position{};
    std::chrono::milliseconds length{};    // 0 for live radio
    int volume = 70;                       // 0..100
    RepeatMode repeat = RepeatMode::Off;
    bool shuffle = false;
    CoverImage cover;                      // album cover / station logo of nowPlaying, null until downloaded
    std::string liveTitle;                 // radio: the song on air now (ICY metadata)
    std::shared_ptr<const Lyrics> lyrics;  // lyrics of what is playing, once found
    std::string lyricsStatus;              // "Szukam tekstu...", "Brak tekstu..." or empty
    std::shared_ptr<const Library> library;  // favourites, playlists, history, recent searches
};

// The application's brain: owns the state, the play queue and the rules, and talks to the
// outside world only through MusicSource, AudioOutput and TaskRunner.
//
// Threading:
//  * Every public method may be called from any thread (UI, timer, workers). One mutex guards the state.
//  * Methods return immediately. Slow work (search, download, decode) runs through TaskRunner::post.
//  * The change callback is invoked OUTSIDE the lock, from whichever thread made the change.
//    In the TUI it only does screen.PostEvent(...), which is thread-safe; then the UI calls snapshot().
//  * Stale results are dropped with tickets: a newer search or a newer "play" cancels the older one.
//  * Posted jobs hold only a weak_ptr, so they are harmless if the controller is already gone.
//
// Lifetime: construct the AudioOutput first, then the TaskRunner, then the controller (create()).
// Destroying them in reverse order is then always safe.
class AppController : public std::enable_shared_from_this<AppController> {
    struct PassKey {};  // forces create(): shared_from_this needs a shared_ptr owner

public:
    AppController(PassKey, MusicSource source, AudioOutput& player, TaskRunner& runner);
    AppController(const AppController&) = delete;
    AppController& operator=(const AppController&) = delete;

    [[nodiscard]] static std::shared_ptr<AppController> create(MusicSource source, AudioOutput& player,
                                                               TaskRunner& runner);

    // --- setup: call these once, before the controller is used from other threads ---
    void setOnChange(std::function<void()> callback);
    // Sources. The one given to create() is active; addSource() adds more.
    void addSource(MusicSource source);
    // The saved library (favourites, playlists, history) and where to report its changes
    // (the app writes library.json). The callback runs outside the lock with an immutable copy.
    void setLibrary(Library library);
    void setOnLibraryChange(std::function<void(std::shared_ptr<const Library>)> callback);
    void setLyricsLookup(LyricsLookup lookup);

    // Switches to the next source and repeats the last search there. The current track keeps playing.
    void cycleSource();
    // Makes the source with this id ("radio", ...) the active one, without repeating the last search.
    // Returns false if there is no such source.
    bool useSource(std::string_view id);

    // Results
    void search(std::string query);  // also remembered in Library::searches
    void browse(std::string tag);    // genre preset
    void setFilter(std::string text);
    void setSort(SortKey key, bool descending);

    // The user's own lists, shown like search results (no network). They can mix sources:
    // every track is downloaded from the source named in Track::source.
    void showFavorites();
    void showHistory();
    void showPlaylist(std::string name);
    void showTracks(std::string title, std::vector<Track> tracks);  // e.g. radio station presets

    // Library edits (saved through the change callback)
    bool toggleFavorite(const Track& track);  // returns true if it is a favourite now
    bool createPlaylist(std::string name);
    void deletePlaylist(const std::string& name);
    bool addToPlaylist(const std::string& name, const Track& track);
    // Removes the track from the list being shown (favourites, playlist or history).
    void removeFromShownList(const Track& track);

    // Playback. `index` refers to Snapshot::visible; the whole visible list becomes the queue.
    void playVisible(std::size_t index);
    void togglePause();
    void next();
    void previous();  // after 3 s of playback it restarts the current track instead
    void stop();
    void setVolume(int percent);
    void cycleRepeat();
    void toggleShuffle();
    // Jumps `delta` forward (or back if negative) in the current track, while playing or paused.
    void seekBy(std::chrono::milliseconds delta);
    // Jumps to `target` in the current track (clamped), while playing or paused. Used by mouse clicks.
    void seekTo(std::chrono::milliseconds target);

    // Lyrics are looked up only while the UI shows them (one lrclib request per song).
    void wantLyrics(bool wanted);

    // Call every ~250 ms (Scheduler::every): refreshes the progress bar, starts the next track
    // and follows the song title of a radio station.
    void tick();

    [[nodiscard]] Snapshot snapshot() const;

    // Bar heights 0..1 of what is being heard now, for the spectrum visualiser.
    // All zero unless a track is playing. Cheap (one 2048-point FFT); safe from any thread.
    [[nodiscard]] std::vector<float> spectrum(std::size_t bands) const;

private:
    using Job = std::function<void()>;
    using SourcePtr = std::shared_ptr<const MusicSource>;
    static constexpr std::size_t kSearchLimit = 30;

    void notify();
    void post(Job job);
    void runSearch(std::string text, bool byTag);
    void finishSearch(std::uint64_t ticket, SourcePtr source, Result<std::vector<Track>> result);
    void showListLocked(ListKind kind, std::string name, std::vector<Track> tracks);
    void refreshShownListLocked();  // the shown library list changed: reload it
    [[nodiscard]] SourcePtr sourceForLocked(const Track& track) const;

    [[nodiscard]] Job prepareStartLocked();  // requires mutex_ held; returns the job to post AFTER unlocking
    void loadAndPlay(const Track& track, std::uint64_t ticket);
    void startLive(const Track& track, std::uint64_t ticket, const SourcePtr& source);
    [[nodiscard]] Job preparePrefetchLocked();  // requires mutex_ held; downloads the upcoming track
    void runPrefetch(const MusicSource& source, const Track& track);
    [[nodiscard]] Job prepareCoverLocked(const SourcePtr& source, const Track& track);
    void runCoverFetch(const MusicSource& source, const Track& track);
    [[nodiscard]] Job prepareLyricsLocked();
    void runLyricsLookup(std::string key, Track track, std::string liveTitle);
    [[nodiscard]] std::string lyricsKeyLocked() const;
    void seekToLocked(std::chrono::milliseconds target);  // requires mutex_ held
    void stopPlayerLocked();                              // silence + forget the live stream
    // Applies `edit` to a copy of the library; if it reports a change, publishes the copy.
    template <class Edit>
    bool editLibraryLocked(Edit&& edit);
    void saveLibrary();  // calls the library callback (outside the lock)

    // Sources are shared_ptr so a worker can keep using one while the user switches to another.
    std::vector<SourcePtr> sources_;
    std::size_t sourceIndex_ = 0;
    SourcePtr resultsSource_;  // where results_ came from (null for the user's own lists)
    SourcePtr queueSource_;    // fallback for queue tracks without a Track::source
    std::string lastQuery_;
    bool lastByTag_ = false;
    AudioOutput& player_;
    TaskRunner& runner_;
    std::function<void()> onChange_;
    std::function<void(std::shared_ptr<const Library>)> onLibraryChange_;
    LyricsLookup lyricsLookup_;

    mutable std::mutex mutex_;
    std::vector<Track> results_;
    std::vector<Track> visible_;
    ListKind list_ = ListKind::Search;
    std::string listName_;
    std::string filter_;
    SortKey sort_ = SortKey::None;
    bool descending_ = false;
    PlayQueue queue_;
    PlayerState state_{Stopped{}};
    std::string message_;
    bool busy_ = false;
    int volume_ = 70;
    std::uint64_t searchTicket_ = 0;
    std::uint64_t playTicket_ = 0;
    // Audio caches are keyed by the audio URL: track ids of different sources may collide.
    std::string cachedId_;      // last downloaded track, so "repeat one" does not download again
    AudioBytes cachedAudio_;
    std::string prefetchId_;    // upcoming track, downloaded in the background while this one plays
    AudioBytes prefetchAudio_;
    std::string prefetchingId_;  // download in flight, so it is not started twice
    // Album cover, keyed by its URL: the next track from the same album reuses it.
    std::string coverUrl_;
    CoverImage cover_;
    std::string coverLoadingUrl_;  // download in flight
    // Radio
    LiveStreamPtr live_;
    std::string liveTitle_;
    // Lyrics, keyed by the song (lyricsKeyLocked)
    bool lyricsWanted_ = false;
    std::string lyricsKey_;
    std::string lyricsLoadingKey_;
    std::shared_ptr<const Lyrics> lyrics_;
    std::string lyricsStatus_;
    // Library: replaced (copy-on-write) on every change, so snapshots can share it.
    std::shared_ptr<const Library> library_ = std::make_shared<const Library>();
};

}  // namespace jamtui
