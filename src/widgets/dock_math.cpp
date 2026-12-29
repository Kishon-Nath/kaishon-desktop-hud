#include "dock_math.h"

#include <algorithm>
#include <cmath>

namespace kaishon {

namespace dock_math {

namespace {
constexpr float kPi = 3.14159265358979323846f;
} // namespace

float ComputeTargetScale(float cursor_pos,
                         float icon_center,
                         float radius,
                         float max_scale) {
    if (!std::isfinite(cursor_pos) || !std::isfinite(icon_center) ||
        !std::isfinite(radius) || !std::isfinite(max_scale) ||
        radius <= 0.0f || max_scale <= 1.0f) {
        return 1.0f;
    }

    const float d = std::fabs(cursor_pos - icon_center);
    if (!std::isfinite(d) || d >= radius) {
        return 1.0f;
    }

    const float c = std::cos((kPi * d) / (2.0f * radius));
    const float scale = 1.0f + (max_scale - 1.0f) * c * c;
    return std::isfinite(scale) ? std::clamp(scale, 1.0f, max_scale) : 1.0f;
}

bool StepScales(std::vector<float>& current_scales,
                const std::vector<float>& target_scales,
                float dt_seconds,
                float smooth_rate,
                float epsilon) {
    const size_t n = std::min(current_scales.size(), target_scales.size());
    if (n == 0) {
        return false;
    }

    const float safe_dt = std::isfinite(dt_seconds) ? std::clamp(dt_seconds, 0.0f, 0.1f) : 0.0f;
    const float alpha = 1.0f - std::exp(-std::max(0.1f, smooth_rate) * safe_dt);

    bool any_moving = false;
    for (size_t i = 0; i < n; ++i) {
        const float target = std::isfinite(target_scales[i]) ? target_scales[i] : 1.0f;
        float curr = std::isfinite(current_scales[i]) ? current_scales[i] : 1.0f;
        curr += (target - curr) * alpha;
        if (std::fabs(target - curr) <= epsilon) {
            curr = target;
        } else {
            any_moving = true;
        }
        current_scales[i] = curr;
    }
    return any_moving;
}

DockLayout ComputeCenteredLayout(const std::vector<float>& scales,
                                 float center_coord,
                                 float base_size,
                                 float gap,
                                 int separator_after_index,
                                 float separator_width) {
    DockLayout layout;
    if (scales.empty()) {
        layout.container_start = center_coord;
        layout.container_end = center_coord;
        layout.total_span = 0.0f;
        return layout;
    }

    const float safe_base = std::max(1.0f, std::isfinite(base_size) ? base_size : kBaseIconSize);
    const float safe_gap = std::max(0.0f, std::isfinite(gap) ? gap : kIconGap);
    const float safe_center = std::isfinite(center_coord) ? center_coord : 0.0f;
    const bool has_sep = (separator_after_index >= 0 &&
                          static_cast<size_t>(separator_after_index + 1) < scales.size());

    float total = 0.0f;
    for (size_t i = 0; i < scales.size(); ++i) {
        const float s = (std::isfinite(scales[i]) && scales[i] >= 0.5f) ? scales[i] : 1.0f;
        total += safe_base * s;
        if (i + 1 < scales.size()) {
            total += safe_gap;
        }
        if (has_sep && static_cast<int>(i) == separator_after_index) {
            total += std::max(0.0f, separator_width);
        }
    }

    layout.total_span = total;
    layout.container_start = safe_center - total * 0.5f;
    layout.container_end = layout.container_start + total;
    layout.items.reserve(scales.size());

    float cursor = layout.container_start;
    for (size_t i = 0; i < scales.size(); ++i) {
        const float s = (std::isfinite(scales[i]) && scales[i] >= 0.5f) ? scales[i] : 1.0f;
        const float sz = safe_base * s;
        layout.items.push_back({cursor, sz, cursor + sz * 0.5f});
        cursor += sz;
        if (i + 1 < scales.size()) {
            cursor += safe_gap;
        }
        if (has_sep && static_cast<int>(i) == separator_after_index) {
            cursor += std::max(0.0f, separator_width);
        }
    }

    return layout;
}

int HitTestLayoutAxis(float coord, const DockLayout& layout, float half_gap_tolerance) {
    if (!std::isfinite(coord) || layout.items.empty()) {
        return -1;
    }
    const float tol = std::max(0.0f, std::isfinite(half_gap_tolerance) ? half_gap_tolerance : 0.0f);
    for (size_t i = 0; i < layout.items.size(); ++i) {
        const auto& item = layout.items[i];
        if (coord >= (item.start - tol) && coord <= (item.start + item.size + tol)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace dock_math

} // namespace kaishon
