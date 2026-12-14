#include "jamtui/app/AppController.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "jamtui/core/spectrum.hpp"

namespace jamtui {

namespace {

const Track* trackOf(const PlayerState& state) {
    return std::visit(Overloaded{
                          [](const Stopped&) -> const Track* { return nullptr; },
                          [](const Failed&) -> const Track* { return nullptr; },
                          [](const auto& withTrack) -> const Track* { return &withTrack.track; },
                      },
                      state);
}

std::string listMessage(const char* what, std::size_t count) {
    return std::string{what} + ": " + std::to_string(count) + (count == 1 ? " utwór" : " utworów");
}

}  // namespace

AppController::AppController(PassKey, MusicSource source, AudioOutput& player, TaskRunner& runner)
    : sources_{std::make_shared<const MusicSource>(std::move(source))}, player_(player), runner_(runner) {
    player_.setVolume(static_cast<float>(volume_) / 100.0f);
}

std::shared_ptr<AppController> AppController::create(MusicSource source, AudioOutput& player, TaskRunner& runner) {
    return std::make_shared<AppController>(PassKey{}, std::move(source), player, runner);
}

void AppController::setOnChange(std::function<void()> callback) { onChange_ = std::move(callback); }

void AppController::setOnLibraryChange(std::function<void(std::shared_ptr<const Library>)> callback) {
    onLibraryChange_ = std::move(callback);
}

void AppController::setLyricsLookup(LyricsLookup lookup) { lyricsLookup_ = std::move(lookup); }

void AppController::setLibrary(Library library) {
    std::scoped_lock lock{mutex_};
    library_ = std::make_shared<const Library>(std::move(library));
}

void AppController::notify() {
    if (onChange_) onChange_();
}

void AppController::post(Job job) {
    if (job) runner_.post(std::move(job));
}

template <class Edit>
bool AppController::editLibraryLocked(Edit&& edit) {
    auto copy = std::make_shared<Library>(*library_);
    if (!std::forward<Edit>(edit)(*copy)) return false;
    library_ = std::move(copy);
    refreshShownListLocked();
    return true;
}

void AppController::saveLibrary() {
    std::shared_ptr<const Library> library;
    {
        std::scoped_lock lock{mutex_};
        library = library_;
    }
    if (onLibraryChange_) onLibraryChange_(std::move(library));
}

AppController::SourcePtr AppController::sourceForLocked(const Track& track) const {
    if (!track.source.empty()) {
        for (const auto& source : sources_) {
            if (source->id == track.source) return source;
        }
    }
    return queueSource_ ? queueSource_ : sources_[sourceIndex_];
}

// ---------------------------------------------------------------------------
// Search and the result list
// ---------------------------------------------------------------------------

void AppController::addSource(MusicSource source) {
    std::scoped_lock lock{mutex_};
    sources_.push_back(std::make_shared<const MusicSource>(std::move(source)));
}

void AppController::cycleSource() {
    std::string query;
    bool byTag = false;
    {
        std::scoped_lock lock{mutex_};
        if (sources_.size() < 2) return;
        sourceIndex_ = (sourceIndex_ + 1) % sources_.size();
        ++searchTicket_;  // an answer from the old source must not fill the new list
        busy_ = false;
        results_.clear();
        visible_.clear();
        list_ = ListKind::Search;
        message_ = "Źródło: " + sources_[sourceIndex_]->name;
        query = lastQuery_;
        byTag = lastByTag_;
    }
    notify();
    if (!query.empty()) runSearch(std::move(query), byTag);
}

bool AppController::useSource(std::string_view id) {
    {
        std::scoped_lock lock{mutex_};
        const auto it = std::ranges::find_if(sources_, [&](const SourcePtr& s) { return s->id == id; });
        if (it == sources_.end()) return false;
        const auto index = static_cast<std::size_t>(it - sources_.begin());
        if (index == sourceIndex_) return true;
        sourceIndex_ = index;
        ++searchTicket_;
        busy_ = false;
        message_ = "Źródło: " + (*it)->name;
    }
    notify();
    return true;
}

void AppController::search(std::string query) {
    bool remembered = false;
    {
        std::scoped_lock lock{mutex_};
        remembered = editLibraryLocked([&](Library& library) {
            if (query.empty() || (!library.searches.empty() && library.searches.front() == query)) return false;
            library.addSearch(query);
            return true;
        });
    }
    if (remembered) saveLibrary();
    runSearch(std::move(query), false);
}

void AppController::browse(std::string tag) { runSearch(std::move(tag), true); }

void AppController::runSearch(std::string text, bool byTag) {
    std::uint64_t ticket = 0;
    SourcePtr source;
    {
        std::scoped_lock lock{mutex_};
        ticket = ++searchTicket_;
        source = sources_[sourceIndex_];
        lastQuery_ = text;
        lastByTag_ = byTag;
        busy_ = true;
        message_ = "Szukam: " + text;
    }
    notify();

    post([weak = weak_from_this(), source = std::move(source), text = std::move(text), byTag, ticket] {
        const auto self = weak.lock();
        if (!self) return;
        auto result = byTag ? source->browse(text, kSearchLimit) : source->search(text, kSearchLimit);
        self->finishSearch(ticket, source, std::move(result));
    });
}

void AppController::finishSearch(std::uint64_t ticket, SourcePtr source, Result<std::vector<Track>> result) {
    {
        std::scoped_lock lock{mutex_};
        if (ticket != searchTicket_) return;  // a newer search superseded this one
        busy_ = false;
        if (result) {
            list_ = ListKind::Search;
            listName_.clear();
            results_ = std::move(*result);
            resultsSource_ = std::move(source);
            visible_ = filterAndSort(results_, filter_, sort_, descending_);
            message_ = results_.empty() ? "Brak wyników" : "Znaleziono " + std::to_string(results_.size()) + " utworów";
        } else {
            message_ = "Błąd wyszukiwania: " + describe(result.error());
        }
    }
    notify();
}

void AppController::setFilter(std::string text) {
    {
        std::scoped_lock lock{mutex_};
        filter_ = std::move(text);
        visible_ = filterAndSort(results_, filter_, sort_, descending_);
    }
    notify();
}

void AppController::setSort(SortKey key, bool descending) {
    {
        std::scoped_lock lock{mutex_};
        sort_ = key;
        descending_ = descending;
        visible_ = filterAndSort(results_, filter_, sort_, descending_);
    }
    notify();
}

// ---------------------------------------------------------------------------
// The user's own lists
// ---------------------------------------------------------------------------

void AppController::showListLocked(ListKind kind, std::string name, std::vector<Track> tracks) {
    ++searchTicket_;  // a search still in flight must not replace this list
    busy_ = false;
    list_ = kind;
    listName_ = std::move(name);
    results_ = std::move(tracks);
    resultsSource_.reset();  // mixed sources: each track names its own
    visible_ = filterAndSort(results_, filter_, sort_, descending_);
}

void AppController::refreshShownListLocked() {
    switch (list_) {
        case ListKind::Favorites: results_ = library_->favorites; break;
        case ListKind::History: results_ = library_->history; break;
        case ListKind::Playlist: {
            const auto it = library_->playlists.find(listName_);
            results_ = it != library_->playlists.end() ? it->second : std::vector<Track>{};
            break;
        }
        case ListKind::Search:
        case ListKind::Custom: return;
    }
    visible_ = filterAndSort(results_, filter_, sort_, descending_);
}

void AppController::showFavorites() {
    {
        std::scoped_lock lock{mutex_};
        showListLocked(ListKind::Favorites, {}, library_->favorites);
        message_ = listMessage("Ulubione", results_.size());
    }
    notify();
}

void AppController::showHistory() {
    {
        std::scoped_lock lock{mutex_};
        showListLocked(ListKind::History, {}, library_->history);
        message_ = listMessage("Historia", results_.size());
    }
    notify();
}

void AppController::showPlaylist(std::string name) {
    {
        std::scoped_lock lock{mutex_};
        const auto it = library_->playlists.find(name);
        if (it == library_->playlists.end()) return;
        auto tracks = it->second;
        message_ = listMessage(("Playlista " + name).c_str(), tracks.size());
        showListLocked(ListKind::Playlist, std::move(name), std::move(tracks));
    }
    notify();
}

void AppController::showTracks(std::string title, std::vector<Track> tracks) {
    {
        std::scoped_lock lock{mutex_};
        message_ = title;
        showListLocked(ListKind::Custom, std::move(title), std::move(tracks));
    }
    notify();
}

bool AppController::toggleFavorite(const Track& track) {
    bool favourite = false;
    {
        std::scoped_lock lock{mutex_};
        editLibraryLocked([&](Library& library) {
            favourite = library.toggleFavorite(track);
            return true;
        });
        message_ = (favourite ? "Dodano do ulubionych: " : "Usunięto z ulubionych: ") + track.title;
    }
    notify();
    saveLibrary();
    return favourite;
}

bool AppController::createPlaylist(std::string name) {
    bool created = false;
    {
        std::scoped_lock lock{mutex_};
        created = editLibraryLocked([&](Library& library) { return library.createPlaylist(name); });
        message_ = created ? "Utworzono playlistę " + name : "Playlista " + name + " już istnieje";
    }
    notify();
    if (created) saveLibrary();
    return created;
}

void AppController::deletePlaylist(const std::string& name) {
    bool removed = false;
    {
        std::scoped_lock lock{mutex_};
        removed = editLibraryLocked([&](Library& library) { return library.removePlaylist(name); });
        if (removed) message_ = "Usunięto playlistę " + name;
    }
    if (!removed) return;
    notify();
    saveLibrary();
}

bool AppController::addToPlaylist(const std::string& name, const Track& track) {
    bool added = false;
    {
        std::scoped_lock lock{mutex_};
        added = editLibraryLocked([&](Library& library) { return library.addToPlaylist(name, track); });
        message_ = added ? "Dodano do " + name + ": " + track.title : track.title + " już jest w " + name;
    }
    notify();
    if (added) saveLibrary();
    return added;
}

void AppController::removeFromShownList(const Track& track) {
    bool removed = false;
    {
        std::scoped_lock lock{mutex_};
        const ListKind kind = list_;
        const std::string name = listName_;
        removed = editLibraryLocked([&](Library& library) {
            switch (kind) {
                case ListKind::Favorites:
                    if (!library.isFavorite(track)) return false;
                    library.toggleFavorite(track);
                    return true;
                case ListKind::History: {
                    const auto before = library.history.size();
                    std::erase_if(library.history, [&](const Track& t) { return sameTrack(t, track); });
                    return library.history.size() != before;
                }
                case ListKind::Playlist: return library.removeFromPlaylist(name, track);
                case ListKind::Search:
                case ListKind::Custom: return false;
            }
            return false;
        });
        if (removed) message_ = "Usunięto z listy: " + track.title;
    }
    if (!removed) return;
    notify();
    saveLibrary();
}

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------

void AppController::stopPlayerLocked() {
    player_.stop();  // also closes a live stream
    live_.reset();
    liveTitle_.clear();
}

AppController::Job AppController::prepareStartLocked() {
    const Track* current = queue_.current();
    if (current == nullptr) return {};

    Track track = *current;
    stopPlayerLocked();  // silence immediately instead of playing the old track while the new one downloads
    state_ = Loading{track};
    const std::uint64_t ticket = ++playTicket_;

    return [weak = weak_from_this(), track = std::move(track), ticket] {
        if (const auto self = weak.lock()) self->loadAndPlay(track, ticket);
    };
}

// Runs on a worker thread. The mutex is NOT held during the download.
void AppController::loadAndPlay(const Track& track, std::uint64_t ticket) {
    AudioBytes audio;
    SourcePtr source;
    Job cover;
    {
        std::scoped_lock lock{mutex_};
        if (ticket != playTicket_) return;  // the user already chose something else
        source = sourceForLocked(track);
        cover = prepareCoverLocked(source, track);
        if (!track.live) {
            if (!cachedId_.empty() && cachedId_ == track.audio_url) {
                audio = cachedAudio_;
            } else if (!prefetchId_.empty() && prefetchId_ == track.audio_url) {
                audio = std::move(prefetchAudio_);  // downloaded in advance: no gap between tracks
                prefetchId_.clear();
            }
        }
    }
    post(std::move(cover));  // the cover downloads in parallel with the audio

    if (track.live) {
        startLive(track, ticket, source);
        return;
    }

    std::optional<AppError> error;
    if (!audio) {
        auto fetched = source->fetchAudio(track);
        if (fetched) {
            audio = std::move(*fetched);
        } else {
            error = std::move(fetched.error());
        }
    }

    Job prefetch;
    Job lyrics;
    bool historyChanged = false;
    {
        std::scoped_lock lock{mutex_};
        if (ticket != playTicket_) return;

        if (!error) {
            if (auto loaded = player_.load(audio); !loaded) {
                error = std::move(loaded.error());
            } else {
                cachedId_ = track.audio_url;
                cachedAudio_ = audio;
                if (auto started = player_.play(); !started) {
                    player_.stop();
                    error = std::move(started.error());
                }
            }
        }

        if (error) {
            state_ = Failed{std::move(*error)};
        } else {
            state_ = Playing{track};
            prefetch = preparePrefetchLocked();
            lyrics = prepareLyricsLocked();
            historyChanged = editLibraryLocked([&](Library& library) {
                library.addToHistory(track);
                return true;
            });
        }
    }
    notify();
    post(std::move(prefetch));
    post(std::move(lyrics));
    if (historyChanged) saveLibrary();
}

// Runs on a worker thread: connects to the station (blocks until the server answers).
void AppController::startLive(const Track& track, std::uint64_t ticket, const SourcePtr& source) {
    auto opened = source->openStream ? source->openStream(track)
                                     : Result<LiveStreamPtr>{fail(ErrorCode::InvalidArgument, "źródło nie obsługuje radia")};

    bool historyChanged = false;
    {
        std::scoped_lock lock{mutex_};
        if (ticket != playTicket_) {
            if (opened && *opened) (*opened)->close();  // the user moved on while we were connecting
            return;
        }
        std::optional<AppError> error;
        if (!opened) {
            error = std::move(opened.error());
        } else if (auto loaded = player_.loadStream(*opened); !loaded) {
            (*opened)->close();
            error = std::move(loaded.error());
        } else if (auto started = player_.play(); !started) {
            player_.stop();
            error = std::move(started.error());
        }

        if (error) {
            state_ = Failed{std::move(*error)};
        } else {
            live_ = *opened;
            liveTitle_.clear();
            state_ = Playing{track};
            historyChanged = editLibraryLocked([&](Library& library) {
                library.addToHistory(track);
                return true;
            });
        }
    }
    notify();
    if (historyChanged) saveLibrary();
}

AppController::Job AppController::preparePrefetchLocked() {
    const Track* upcoming = queue_.peekAfterFinish();
    if (upcoming == nullptr || upcoming->live) return {};  // a stream cannot be downloaded in advance
    const std::string& key = upcoming->audio_url;
    if (key == cachedId_ || key == prefetchId_ || key == prefetchingId_) return {};  // already have it

    prefetchingId_ = key;
    return [weak = weak_from_this(), source = sourceForLocked(*upcoming), track = *upcoming] {
        if (const auto self = weak.lock()) self->runPrefetch(*source, track);
    };
}

// Runs on a worker thread. A failed prefetch is silent: the normal download retries when the track starts.
void AppController::runPrefetch(const MusicSource& source, const Track& track) {
    auto fetched = source.fetchAudio(track);

    std::scoped_lock lock{mutex_};
    if (prefetchingId_ == track.audio_url) prefetchingId_.clear();
    if (fetched) {
        prefetchId_ = track.audio_url;
        prefetchAudio_ = std::move(*fetched);
    }
}

AppController::Job AppController::prepareCoverLocked(const SourcePtr& source, const Track& track) {
    const std::string& url = track.cover_url;
    if (url.empty() || !source || !source->fetchCover) return {};
    if (url == coverUrl_ || url == coverLoadingUrl_) return {};  // same album: already have it

    coverLoadingUrl_ = url;
    return [weak = weak_from_this(), source, track] {
        if (const auto self = weak.lock()) self->runCoverFetch(*source, track);
    };
}

// Runs on a worker thread. A missing cover is not an error worth showing: the UI draws a placeholder.
void AppController::runCoverFetch(const MusicSource& source, const Track& track) {
    auto fetched = source.fetchCover(track);
    {
        std::scoped_lock lock{mutex_};
        if (coverLoadingUrl_ == track.cover_url) coverLoadingUrl_.clear();
        if (!fetched || !*fetched) return;
        coverUrl_ = track.cover_url;
        cover_ = std::move(*fetched);
    }
    notify();
}

// ---------------------------------------------------------------------------
// Lyrics
// ---------------------------------------------------------------------------

// Identifies "the song now": the track, or for radio the station plus its current title.
std::string AppController::lyricsKeyLocked() const {
    const Track* track = trackOf(state_);
    if (track == nullptr) return {};
    if (track->live) return liveTitle_.empty() ? std::string{} : "live|" + track->id + "|" + liveTitle_;
    return track->source + "|" + track->id + "|" + track->audio_url;
}

AppController::Job AppController::prepareLyricsLocked() {
    if (!lyricsWanted_ || !lyricsLookup_ || !std::holds_alternative<Playing>(state_)) return {};
    std::string key = lyricsKeyLocked();
    if (key.empty() || key == lyricsKey_ || key == lyricsLoadingKey_) return {};

    lyricsLoadingKey_ = key;
    lyricsStatus_ = "Szukam tekstu...";
    return [weak = weak_from_this(), key = std::move(key), track = *trackOf(state_), title = liveTitle_] {
        if (const auto self = weak.lock()) self->runLyricsLookup(key, track, title);
    };
}

// Runs on a worker thread.
void AppController::runLyricsLookup(std::string key, Track track, std::string liveTitle) {
    // A 30 s Deezer preview is cut from the middle of the song and a radio song started before we
    // tuned in, so their timestamps cannot be matched: such lyrics are shown without highlighting.
    const bool canSync = !track.live && track.source != "deezer";
    auto found = track.live ? lyricsLookup_("", liveTitle, std::chrono::seconds{0})
                            : lyricsLookup_(track.artist, track.title, canSync ? track.duration : std::chrono::seconds{0});
    {
        std::scoped_lock lock{mutex_};
        if (lyricsLoadingKey_ != key) return;  // the song changed meanwhile
        lyricsLoadingKey_.clear();
        lyricsKey_ = key;
        if (found) {
            if (!canSync) found->synced = false;
            lyrics_ = std::make_shared<const Lyrics>(std::move(*found));
            lyricsStatus_.clear();
        } else {
            lyrics_.reset();
            lyricsStatus_ = "Brak tekstu dla tego utworu (lrclib.net)";
        }
    }
    notify();
}

void AppController::wantLyrics(bool wanted) {
    Job job;
    {
        std::scoped_lock lock{mutex_};
        if (lyricsWanted_ == wanted) return;
        lyricsWanted_ = wanted;
        job = prepareLyricsLocked();
    }
    notify();
    post(std::move(job));
}

// ---------------------------------------------------------------------------
// Transport controls
// ---------------------------------------------------------------------------

void AppController::playVisible(std::size_t index) {
    Job job;
    {
        std::scoped_lock lock{mutex_};
        if (index >= visible_.size()) return;
        queue_.setTracks(visible_);
        queueSource_ = resultsSource_;
        queue_.select(index);
        job = prepareStartLocked();
    }
    notify();
    post(std::move(job));
}

void AppController::togglePause() {
    Job job;
    {
        std::scoped_lock lock{mutex_};
        if (const auto* playing = std::get_if<Playing>(&state_)) {
            Track track = playing->track;
            if (track.live) {
                // A live stream cannot wait for us: "pause" on the radio means stop listening.
                ++playTicket_;
                stopPlayerLocked();
            } else {
                (void)player_.pause();
            }
            state_ = Paused{std::move(track)};
        } else if (const auto* paused = std::get_if<Paused>(&state_)) {
            if (paused->track.live) {
                job = prepareStartLocked();  // resuming the radio = tuning in again, back to "now"
            } else {
                Track track = paused->track;
                if (auto started = player_.play(); started) {
                    state_ = Playing{std::move(track)};
                } else {
                    state_ = Failed{std::move(started.error())};
                }
            }
        } else {
            return;  // nothing to pause or resume
        }
    }
    notify();
    post(std::move(job));
}

void AppController::next() {
    Job job;
    {
        std::scoped_lock lock{mutex_};
        if (queue_.next() == nullptr) return;  // already on the last track: keep playing
        job = prepareStartLocked();
    }
    notify();
    post(std::move(job));
}

void AppController::previous() {
    constexpr auto kRestartThreshold = std::chrono::seconds{3};
    Job job;
    {
        std::scoped_lock lock{mutex_};
        if (queue_.current() == nullptr) return;
        const bool live = queue_.current()->live;
        if (live || player_.position() <= kRestartThreshold) queue_.previous();  // otherwise: restart this track
        job = prepareStartLocked();
    }
    notify();
    post(std::move(job));
}

void AppController::stop() {
    {
        std::scoped_lock lock{mutex_};
        ++playTicket_;  // cancels a download that is still running
        stopPlayerLocked();
        state_ = Stopped{};
    }
    notify();
}

void AppController::setVolume(int percent) {
    {
        std::scoped_lock lock{mutex_};
        volume_ = std::clamp(percent, 0, 100);
        player_.setVolume(static_cast<float>(volume_) / 100.0f);
    }
    notify();
}

void AppController::seekBy(std::chrono::milliseconds delta) {
    {
        std::scoped_lock lock{mutex_};
        if (!std::holds_alternative<Playing>(state_) && !std::holds_alternative<Paused>(state_)) return;
        seekToLocked(player_.position() + delta);
    }
    notify();
}

void AppController::seekTo(std::chrono::milliseconds target) {
    {
        std::scoped_lock lock{mutex_};
        if (!std::holds_alternative<Playing>(state_) && !std::holds_alternative<Paused>(state_)) return;
        seekToLocked(target);
    }
    notify();
}

void AppController::seekToLocked(std::chrono::milliseconds target) {
    if (const Track* track = trackOf(state_); track != nullptr && track->live) {
        message_ = "Radia na żywo nie da się przewijać";
        return;
    }
    target = std::max(target, std::chrono::milliseconds{0});
    if (const auto length = player_.length(); length > std::chrono::milliseconds{0}) {
        target = std::min(target, length);
    }
    if (auto moved = player_.seek(target); !moved) {
        message_ = "Nie można przewinąć: " + describe(moved.error());
    }
}

void AppController::cycleRepeat() {
    Job prefetch;
    {
        std::scoped_lock lock{mutex_};
        switch (queue_.repeat()) {
            case RepeatMode::Off: queue_.setRepeat(RepeatMode::All); break;
            case RepeatMode::All: queue_.setRepeat(RepeatMode::One); break;
            case RepeatMode::One: queue_.setRepeat(RepeatMode::Off); break;
        }
        if (std::holds_alternative<Playing>(state_)) prefetch = preparePrefetchLocked();
    }
    notify();
    post(std::move(prefetch));
}

void AppController::toggleShuffle() {
    Job prefetch;
    {
        std::scoped_lock lock{mutex_};
        queue_.setShuffle(!queue_.shuffle());
        message_ = queue_.shuffle() ? "Losowa kolejność: włączona" : "Losowa kolejność: wyłączona";
        // The upcoming track is different now: download that one in advance instead.
        if (std::holds_alternative<Playing>(state_)) prefetch = preparePrefetchLocked();
    }
    notify();
    post(std::move(prefetch));
}

void AppController::tick() {
    Job job;
    Job lyrics;
    bool progressing = false;
    {
        std::scoped_lock lock{mutex_};
        if (const auto* playing = std::get_if<Playing>(&state_)) {
            progressing = true;
            if (playing->track.live) {
                if (player_.finished()) {  // the station hung up or the network dropped
                    ++playTicket_;
                    stopPlayerLocked();
                    state_ = Failed{AppError{ErrorCode::Network, "połączenie z radiem zostało przerwane"}};
                } else if (live_) {
                    if (auto title = live_->title(); title != liveTitle_) {
                        liveTitle_ = std::move(title);  // a new song on air
                        lyrics = prepareLyricsLocked();
                    }
                }
            } else if (player_.finished()) {
                if (queue_.onTrackFinished() != nullptr) {
                    job = prepareStartLocked();
                } else {
                    ++playTicket_;
                    stopPlayerLocked();
                    state_ = Stopped{};
                }
            }
        }
    }
    if (progressing) notify();
    post(std::move(job));
    post(std::move(lyrics));
}

// ---------------------------------------------------------------------------
// Snapshot for the UI
// ---------------------------------------------------------------------------

Snapshot AppController::snapshot() const {
    std::scoped_lock lock{mutex_};
    Snapshot s;
    s.state = state_;
    s.message = message_;
    s.source = sources_[sourceIndex_]->name;
    s.sourceId = sources_[sourceIndex_]->id;
    s.sourceCount = sources_.size();
    s.busy = busy_;
    s.visible = visible_;
    s.list = list_;
    s.listName = listName_;
    s.filter = filter_;
    s.sort = sort_;
    s.descending = descending_;
    if (const Track* track = trackOf(state_)) s.nowPlaying = *track;
    s.position = player_.position();
    s.length = s.nowPlaying && s.nowPlaying->live ? std::chrono::milliseconds{0} : player_.length();
    s.volume = volume_;
    s.repeat = queue_.repeat();
    s.shuffle = queue_.shuffle();
    if (s.nowPlaying && !s.nowPlaying->cover_url.empty() && s.nowPlaying->cover_url == coverUrl_) s.cover = cover_;
    s.liveTitle = liveTitle_;
    if (const auto key = lyricsKeyLocked(); !key.empty()) {
        if (key == lyricsKey_) {
            s.lyrics = lyrics_;
            s.lyricsStatus = lyricsStatus_;
        } else if (key == lyricsLoadingKey_) {
            s.lyricsStatus = lyricsStatus_;
        }
    } else if (s.nowPlaying && s.nowPlaying->live) {
        s.lyricsStatus = "Stacja nie podaje tytułu utworu";
    }
    s.library = library_;
    return s;
}

std::vector<float> AppController::spectrum(std::size_t bands) const {
    {
        std::scoped_lock lock{mutex_};
        if (!std::holds_alternative<Playing>(state_)) return std::vector<float>(bands, 0.0f);
    }
    // Outside the lock: recentSamples() is lock-free and the FFT needs no shared state.
    std::array<float, kSpectrumWindow> samples{};
    player_.recentSamples(samples);
    return computeSpectrum(samples, bands, kOutputSampleRate);
}

}  // namespace jamtui
