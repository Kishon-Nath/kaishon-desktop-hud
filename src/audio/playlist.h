#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace kaishon {

enum class PlaybackMode {
    Sequence,
    LoopAll,
    LoopOne,
    Shuffle,
    Random
};

PlaybackMode CyclePlaybackMode(PlaybackMode mode);
std::string PlaybackModeToString(PlaybackMode mode);
PlaybackMode PlaybackModeFromString(const std::string& value);
const char* PlaybackModeLabel(PlaybackMode mode);

class PlaylistController {
public:
    explicit PlaylistController(uint32_t seed = 0x51A7BEEFu);

    void SetTrackCount(size_t count, int initial_index = 0);
    size_t TrackCount() const { return count_; }
    int CurrentIndex() const { return current_index_; }

    void SetMode(PlaybackMode mode);
    PlaybackMode Mode() const { return mode_; }
    void CycleMode();

    bool SelectIndex(int index);

    // Returns the new track index, or -1 if playlist is empty or Sequence ended on auto-advance.
    int Next(bool auto_advance);
    int Prev();

private:
    void RebuildShuffleOrder(int anchor_index);

    size_t count_ = 0;
    int current_index_ = -1;
    PlaybackMode mode_ = PlaybackMode::LoopAll;

    std::vector<int> shuffle_order_;
    size_t shuffle_pos_ = 0;
    std::mt19937 rng_;
};

} // namespace kaishon
