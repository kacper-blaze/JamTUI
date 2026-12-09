#include "jamtui/app/AppController.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "jamtui/core/spectrum.hpp"

namespace jamtui {

AppController::AppController(PassKey, MusicSource source, AudioOutput& player, TaskRunner& runner)
    : sources_{std::make_shared<const MusicSource>(std::move(source))}, player_(player), runner_(runner) {
    player_.setVolume(static_cast<float>(volume_) / 100.0f);
}

std::shared_ptr<AppController> AppController::create(MusicSource source, AudioOutput& player, TaskRunner& runner) {
    return std::make_shared<AppController>(PassKey{}, std::move(source), player, runner);
}

void AppController::setOnChange(std::function<void()> callback) { onChange_ = std::move(callback); }

void AppController::notify() {
    if (onChange_) onChange_();
}

void AppController::post(Job job) {
    if (job) runner_.post(std::move(job));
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
        message_ = "Źródło: " + sources_[sourceIndex_]->name;
        query = lastQuery_;
        byTag = lastByTag_;
    }
    notify();
    if (!query.empty()) runSearch(std::move(query), byTag);
}

void AppController::search(std::string query) { runSearch(std::move(query), false); }
void AppController::browse(std::string tag) { runSearch(std::move(tag), true); }

void AppController::runSearch(std::string text, bool byTag) {
    std::uint64_t ticket = 0;
    std::shared_ptr<const MusicSource> source;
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

void AppController::finishSearch(std::uint64_t ticket, std::shared_ptr<const MusicSource> source,
                                 Result<std::vector<Track>> result) {
    {
        std::scoped_lock lock{mutex_};
        if (ticket != searchTicket_) return;  // a newer search superseded this one
        busy_ = false;
        if (result) {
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
// Playback
// ---------------------------------------------------------------------------

AppController::Job AppController::prepareStartLocked() {
    const Track* current = queue_.current();
    if (current == nullptr) return {};

    Track track = *current;
    player_.stop();  // silence immediately instead of playing the old track while the new one downloads
    state_ = Loading{track};
    const std::uint64_t ticket = ++playTicket_;

    return [weak = weak_from_this(), track = std::move(track), ticket] {
        if (const auto self = weak.lock()) self->loadAndPlay(track, ticket);
    };
}

// Runs on a worker thread. The mutex is NOT held during the download.
void AppController::loadAndPlay(const Track& track, std::uint64_t ticket) {
    AudioBytes audio;
    std::shared_ptr<const MusicSource> source;
    Job cover;
    {
        std::scoped_lock lock{mutex_};
        if (ticket != playTicket_) return;  // the user already chose something else
        source = queueSource_;
        cover = prepareCoverLocked(source, track);
        if (!cachedId_.empty() && cachedId_ == track.audio_url) {
            audio = cachedAudio_;
        } else if (!prefetchId_.empty() && prefetchId_ == track.audio_url) {
            audio = std::move(prefetchAudio_);  // downloaded in advance: no gap between tracks
            prefetchId_.clear();
        }
    }

    post(std::move(cover));  // the cover downloads in parallel with the audio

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
        }
    }
    notify();
    post(std::move(prefetch));
}

AppController::Job AppController::preparePrefetchLocked() {
    const Track* upcoming = queue_.peekAfterFinish();
    if (upcoming == nullptr) return {};
    const std::string& key = upcoming->audio_url;
    if (key == cachedId_ || key == prefetchId_ || key == prefetchingId_) return {};  // already have it

    prefetchingId_ = key;
    return [weak = weak_from_this(), source = queueSource_, track = *upcoming] {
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

AppController::Job AppController::prepareCoverLocked(const std::shared_ptr<const MusicSource>& source,
                                                     const Track& track) {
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
    {
        std::scoped_lock lock{mutex_};
        if (const auto* playing = std::get_if<Playing>(&state_)) {
            Track track = playing->track;
            (void)player_.pause();
            state_ = Paused{std::move(track)};
        } else if (const auto* paused = std::get_if<Paused>(&state_)) {
            Track track = paused->track;
            if (auto started = player_.play(); started) {
                state_ = Playing{std::move(track)};
            } else {
                state_ = Failed{std::move(started.error())};
            }
        } else {
            return;  // nothing to pause or resume
        }
    }
    notify();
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
        if (player_.position() <= kRestartThreshold) queue_.previous();  // otherwise: restart this track
        job = prepareStartLocked();
    }
    notify();
    post(std::move(job));
}

void AppController::stop() {
    {
        std::scoped_lock lock{mutex_};
        ++playTicket_;  // cancels a download that is still running
        player_.stop();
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
    target = std::max(target, std::chrono::milliseconds{0});
    if (const auto length = player_.length(); length > std::chrono::milliseconds{0}) {
        target = std::min(target, length);
    }
    if (auto moved = player_.seek(target); !moved) {
        message_ = "Nie można przewinąć: " + describe(moved.error());
    }
}

void AppController::cycleRepeat() {
    {
        std::scoped_lock lock{mutex_};
        switch (queue_.repeat()) {
            case RepeatMode::Off: queue_.setRepeat(RepeatMode::All); break;
            case RepeatMode::All: queue_.setRepeat(RepeatMode::One); break;
            case RepeatMode::One: queue_.setRepeat(RepeatMode::Off); break;
        }
    }
    notify();
}

void AppController::tick() {
    Job job;
    bool progressing = false;
    {
        std::scoped_lock lock{mutex_};
        if (std::holds_alternative<Playing>(state_)) {
            progressing = true;
            if (player_.finished()) {
                if (queue_.onTrackFinished() != nullptr) {
                    job = prepareStartLocked();
                } else {
                    ++playTicket_;
                    player_.stop();
                    state_ = Stopped{};
                }
            }
        }
    }
    if (progressing) notify();
    post(std::move(job));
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
    s.sourceCount = sources_.size();
    s.busy = busy_;
    s.visible = visible_;
    s.filter = filter_;
    s.sort = sort_;
    s.descending = descending_;
    s.nowPlaying = std::visit(
        Overloaded{
            [](const Stopped&) -> std::optional<Track> { return std::nullopt; },
            [](const Failed&) -> std::optional<Track> { return std::nullopt; },
            [](const auto& withTrack) -> std::optional<Track> { return withTrack.track; },
        },
        state_);
    s.position = player_.position();
    s.length = player_.length();
    s.volume = volume_;
    s.repeat = queue_.repeat();
    if (s.nowPlaying && !s.nowPlaying->cover_url.empty() && s.nowPlaying->cover_url == coverUrl_) s.cover = cover_;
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
