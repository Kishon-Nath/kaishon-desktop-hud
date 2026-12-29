#include "playlist.h"

#include <algorithm>
#include <numeric>

namespace kaishon {

PlaybackMode CyclePlaybackMode(PlaybackMode mode) {
    switch (mode) {
        case PlaybackMode::Sequence: return PlaybackMode::LoopAll;
        case PlaybackMode::LoopAll:  return PlaybackMode::LoopOne;
        case PlaybackMode::LoopOne:  return PlaybackMode::Shuffle;
        case PlaybackMode::Shuffle:  return PlaybackMode::Random;
        case PlaybackMode::Random:   return PlaybackMode::Sequence;
    }
    return PlaybackMode::LoopAll;
}

std::string PlaybackModeToString(PlaybackMode mode) {
    switch (mode) {
        case PlaybackMode::Sequence: return "sequence";
        case PlaybackMode::LoopAll:  return "loop_all";
        case PlaybackMode::LoopOne:  return "loop_one";
        case PlaybackMode::Shuffle:  return "shuffle";
        case PlaybackMode::Random:   return "random";
    }
    return "loop_all";
}

PlaybackMode PlaybackModeFromString(const std::string& value) {
    if (value == "sequence") return PlaybackMode::Sequence;
    if (value == "loop_all") return PlaybackMode::LoopAll;
    if (value == "loop_one") return PlaybackMode::LoopOne;
    if (value == "shuffle")  return PlaybackMode::Shuffle;
    if (value == "random")   return PlaybackMode::Random;
    return PlaybackMode::LoopAll;
}

const char* PlaybackModeLabel(PlaybackMode mode) {
    switch (mode) {
        case PlaybackMode::Sequence: return "Sequence";
        case PlaybackMode::LoopAll:  return "Loop All";
        case PlaybackMode::LoopOne:  return "Loop One";
        case PlaybackMode::Shuffle:  return "Shuffle";
        case PlaybackMode::Random:   return "Random";
    }
    return "Loop All";
}

PlaylistController::PlaylistController(uint32_t seed)
    : rng_(seed) {}

void PlaylistController::SetTrackCount(size_t count, int initial_index) {
    count_ = count;
    if (count_ == 0) {
        current_index_ = -1;
        shuffle_order_.clear();
        shuffle_pos_ = 0;
        return;
    }
    current_index_ = std::clamp(initial_index, 0, static_cast<int>(count_) - 1);
    if (mode_ == PlaybackMode::Shuffle) {
        RebuildShuffleOrder(current_index_);
    } else {
        shuffle_order_.clear();
        shuffle_pos_ = 0;
    }
}

void PlaylistController::SetMode(PlaybackMode mode) {
    mode_ = mode;
    if (mode_ == PlaybackMode::Shuffle && count_ > 0) {
        RebuildShuffleOrder(current_index_);
    }
}

void PlaylistController::CycleMode() {
    SetMode(CyclePlaybackMode(mode_));
}

bool PlaylistController::SelectIndex(int index) {
    if (count_ == 0 || index < 0 || index >= static_cast<int>(count_)) {
        return false;
    }
    current_index_ = index;
    if (mode_ == PlaybackMode::Shuffle) {
        auto it = std::find(shuffle_order_.begin(), shuffle_order_.end(), index);
        if (it != shuffle_order_.end()) {
            shuffle_pos_ = static_cast<size_t>(std::distance(shuffle_order_.begin(), it));
        } else {
            RebuildShuffleOrder(index);
        }
    }
    return true;
}

void PlaylistController::RebuildShuffleOrder(int anchor_index) {
    shuffle_order_.resize(count_);
    std::iota(shuffle_order_.begin(), shuffle_order_.end(), 0);
    std::shuffle(shuffle_order_.begin(), shuffle_order_.end(), rng_);

    // Place anchor_index at position 0 so the current song isn't repeated inside this cycle.
    if (anchor_index >= 0 && anchor_index < static_cast<int>(count_)) {
        auto it = std::find(shuffle_order_.begin(), shuffle_order_.end(), anchor_index);
        if (it != shuffle_order_.end() && it != shuffle_order_.begin()) {
            std::iter_swap(shuffle_order_.begin(), it);
        }
    }
    shuffle_pos_ = 0;
}

int PlaylistController::Next(bool auto_advance) {
    if (count_ == 0) {
        current_index_ = -1;
        return -1;
    }
    const int n = static_cast<int>(count_);
    if (current_index_ < 0 || current_index_ >= n) {
        current_index_ = 0;
    }

    switch (mode_) {
        case PlaybackMode::Sequence:
            if (current_index_ + 1 < n) {
                ++current_index_;
                return current_index_;
            }
            if (auto_advance) {
                return -1;
            }
            current_index_ = 0;
            return current_index_;

        case PlaybackMode::LoopAll:
            current_index_ = (current_index_ + 1) % n;
            return current_index_;

        case PlaybackMode::LoopOne:
            if (auto_advance) {
                return current_index_;
            }
            current_index_ = (current_index_ + 1) % n;
            return current_index_;

        case PlaybackMode::Shuffle:
            if (shuffle_order_.size() != count_) {
                RebuildShuffleOrder(current_index_);
            }
            if (shuffle_pos_ + 1 < shuffle_order_.size()) {
                ++shuffle_pos_;
                current_index_ = shuffle_order_[shuffle_pos_];
                return current_index_;
            }
            // Start a fresh cycle, avoiding immediate repeat of the previous cycle's last track.
            {
                const int last_played = current_index_;
                RebuildShuffleOrder(-1);
                if (count_ > 1 && shuffle_order_[0] == last_played) {
                    std::swap(shuffle_order_[0], shuffle_order_[1]);
                }
                shuffle_pos_ = 0;
                current_index_ = shuffle_order_[0];
                return current_index_;
            }

        case PlaybackMode::Random:
            if (count_ == 1) {
                current_index_ = 0;
                return 0;
            }
            {
                std::uniform_int_distribution<int> dist(0, n - 2);
                int pick = dist(rng_);
                if (pick >= current_index_) {
                    ++pick;
                }
                current_index_ = pick;
                return current_index_;
            }
    }

    return current_index_;
}

int PlaylistController::Prev() {
    if (count_ == 0) {
        current_index_ = -1;
        return -1;
    }
    const int n = static_cast<int>(count_);
    if (current_index_ < 0 || current_index_ >= n) {
        current_index_ = 0;
    }

    switch (mode_) {
        case PlaybackMode::Shuffle:
            if (shuffle_order_.size() != count_) {
                RebuildShuffleOrder(current_index_);
            }
            if (shuffle_pos_ > 0) {
                --shuffle_pos_;
            } else {
                shuffle_pos_ = shuffle_order_.size() - 1;
            }
            current_index_ = shuffle_order_[shuffle_pos_];
            return current_index_;

        case PlaybackMode::Random:
            return Next(false);

        case PlaybackMode::Sequence:
        case PlaybackMode::LoopAll:
        case PlaybackMode::LoopOne:
            current_index_ = (current_index_ + n - 1) % n;
            return current_index_;
    }

    return current_index_;
}

} // namespace kaishon
