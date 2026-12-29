#pragma once

#include <vector>

namespace kaishon {

namespace dock_math {

constexpr float kBaseIconSize = 42.0f;
constexpr float kMaxScale = 1.62f;
constexpr float kMaxIconSize = kBaseIconSize * kMaxScale; // ~68.04 px
constexpr float kIconGap = 10.0f;
constexpr float kInfluenceRadius = 125.0f;
constexpr float kSmoothRate = 18.0f;
constexpr float kSettleEpsilon = 0.002f;

struct IconPlacement {
    float start = 0.0f;
    float size = 0.0f;
    float center = 0.0f;
};

struct DockLayout {
    std::vector<IconPlacement> items;
    float container_start = 0.0f;
    float container_end = 0.0f;
    float total_span = 0.0f;
};

// Exact macOS cos^2 magnification formula:
// s_i = 1.0 + (max_scale - 1.0) * cos^2(pi * d / (2 * R)) for d < R, else 1.0
float ComputeTargetScale(float cursor_pos,
                         float icon_center,
                         float radius = kInfluenceRadius,
                         float max_scale = kMaxScale);

// Frame-rate-independent exponential smoothing. Returns true if any icon is still moving.
bool StepScales(std::vector<float>& current_scales,
                const std::vector<float>& target_scales,
                float dt_seconds,
                float smooth_rate = kSmoothRate,
                float epsilon = kSettleEpsilon);

// Computes centered reflow layout along a single axis (vertical for Right Dock, horizontal for Bottom Dock).
// If separator_after_index >= 0 and < count - 1, inserts an extra separator gap + width after that item.
DockLayout ComputeCenteredLayout(const std::vector<float>& scales,
                                 float center_coord,
                                 float base_size = kBaseIconSize,
                                 float gap = kIconGap,
                                 int separator_after_index = -1,
                                 float separator_width = 14.0f);

// Hit-tests a coordinate along the dock's primary axis against the live reflowed/magnified rectangles.
int HitTestLayoutAxis(float coord, const DockLayout& layout, float half_gap_tolerance = 4.0f);

} // namespace dock_math

} // namespace kaishon
