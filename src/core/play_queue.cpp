#include "jamtui/core/play_queue.hpp"

#include <utility>

namespace jamtui {

void PlayQueue::setTracks(std::vector<Track> tracks) {
    tracks_ = std::move(tracks);
    index_ = tracks_.empty() ? std::nullopt : std::optional<std::size_t>{0};
}

const Track* PlayQueue::current() const noexcept {
    return index_ ? &tracks_[*index_] : nullptr;
}

bool PlayQueue::select(std::size_t index) {
    if (index >= tracks_.size()) return false;
    index_ = index;
    return true;
}

const Track* PlayQueue::next() {
    if (!index_) return nullptr;
    if (*index_ + 1 < tracks_.size()) {
        ++*index_;
    } else if (repeat_ == RepeatMode::All) {
        index_ = 0;
    } else {
        return nullptr;
    }
    return current();
}

const Track* PlayQueue::previous() {
    if (!index_) return nullptr;
    if (*index_ > 0) {
        --*index_;
    } else if (repeat_ == RepeatMode::All) {
        index_ = tracks_.size() - 1;
    }
    return current();
}

const Track* PlayQueue::onTrackFinished() {
    if (!index_) return nullptr;
    if (repeat_ == RepeatMode::One) return current();
    return next();
}

const Track* PlayQueue::peekAfterFinish() const noexcept {
    if (!index_) return nullptr;
    if (repeat_ == RepeatMode::One) return current();
    if (*index_ + 1 < tracks_.size()) return &tracks_[*index_ + 1];
    if (repeat_ == RepeatMode::All) return &tracks_.front();
    return nullptr;
}

}  // namespace jamtui
