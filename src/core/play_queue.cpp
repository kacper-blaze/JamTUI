#include "jamtui/core/play_queue.hpp"

#include <algorithm>
#include <numeric>
#include <utility>

namespace jamtui {

void PlayQueue::rebuildOrder(std::optional<std::size_t> first) {
    order_.resize(tracks_.size());
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    if (tracks_.empty()) {
        pos_.reset();
        return;
    }
    if (!shuffle_) {
        pos_ = first.value_or(0);
        return;
    }
    // Shuffle: `first` goes to the front, everything else is shuffled behind it.
    if (first) std::swap(order_[0], order_[*first]);
    const auto rest = first ? order_.begin() + 1 : order_.begin();
    std::ranges::shuffle(rest, order_.end(), rng_);
    pos_ = 0;
}

void PlayQueue::setTracks(std::vector<Track> tracks) {
    tracks_ = std::move(tracks);
    rebuildOrder(std::nullopt);  // the caller usually select()s the starting track next
}

std::optional<std::size_t> PlayQueue::currentIndex() const noexcept {
    if (!pos_) return std::nullopt;
    return order_[*pos_];
}

const Track* PlayQueue::current() const noexcept {
    const auto index = currentIndex();
    return index ? &tracks_[*index] : nullptr;
}

bool PlayQueue::select(std::size_t index) {
    if (index >= tracks_.size()) return false;
    if (shuffle_) {
        rebuildOrder(index);
    } else {
        pos_ = index;
    }
    return true;
}

void PlayQueue::setShuffle(bool on) {
    if (shuffle_ == on) return;
    shuffle_ = on;
    rebuildOrder(currentIndex());
}

const Track* PlayQueue::next() {
    if (!pos_) return nullptr;
    if (*pos_ + 1 < order_.size()) {
        ++*pos_;
    } else if (repeat_ == RepeatMode::All) {
        pos_ = 0;
    } else {
        return nullptr;
    }
    return current();
}

const Track* PlayQueue::previous() {
    if (!pos_) return nullptr;
    if (*pos_ > 0) {
        --*pos_;
    } else if (repeat_ == RepeatMode::All) {
        pos_ = order_.size() - 1;
    }
    return current();
}

const Track* PlayQueue::onTrackFinished() {
    if (!pos_) return nullptr;
    if (repeat_ == RepeatMode::One) return current();
    return next();
}

const Track* PlayQueue::peekAfterFinish() const noexcept {
    if (!pos_) return nullptr;
    if (repeat_ == RepeatMode::One) return current();
    if (*pos_ + 1 < order_.size()) return &tracks_[order_[*pos_ + 1]];
    if (repeat_ == RepeatMode::All) return &tracks_[order_.front()];
    return nullptr;
}

}  // namespace jamtui
