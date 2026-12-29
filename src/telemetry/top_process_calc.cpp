#include "top_process_calc.h"

#include <algorithm>
#include <cstdio>

namespace kaishon {

TopProcessCalculator::TopProcessCalculator(uint32_t logical_core_count)
    : logical_cores_(std::max(1u, logical_core_count)) {}

void TopProcessCalculator::SetLogicalCoreCount(uint32_t logical_core_count) {
    logical_cores_ = std::max(1u, logical_core_count);
}

void TopProcessCalculator::Reset() {
    prev_cpu_times_.clear();
}

TopProcessResult TopProcessCalculator::Update(const std::vector<ProcessSample>& samples,
                                              uint64_t delta_wall_time_100ns) {
    TopProcessResult result;
    std::unordered_map<uint32_t, uint64_t> next_times;
    next_times.reserve(samples.size());

    const double denom =
        (delta_wall_time_100ns > 0)
            ? static_cast<double>(delta_wall_time_100ns) * static_cast<double>(logical_cores_)
            : 0.0;

    for (const auto& s : samples) {
        if (s.pid == 0) {
            // Always exclude System Idle Process (PID 0).
            continue;
        }

        next_times[s.pid] = s.cpu_time_100ns;

        // Top memory consumer.
        if (s.working_set_bytes > result.top_mem_bytes) {
            result.top_mem_bytes = s.working_set_bytes;
            result.top_mem_pid = s.pid;
            result.top_mem_name = s.name.empty() ? "unknown" : s.name;
        }

        // Top CPU consumer (requires a prior sample for accurate delta).
        if (denom > 0.0) {
            auto it = prev_cpu_times_.find(s.pid);
            if (it != prev_cpu_times_.end() && s.cpu_time_100ns >= it->second) {
                const uint64_t delta_proc = s.cpu_time_100ns - it->second;
                const double pct = std::clamp((100.0 * static_cast<double>(delta_proc)) / denom,
                                              0.0, 100.0);
                if (pct > result.top_cpu_pct ||
                    (result.top_cpu_pid == 0 && pct >= 0.0)) {
                    result.top_cpu_pct = pct;
                    result.top_cpu_pid = s.pid;
                    result.top_cpu_name = s.name.empty() ? "unknown" : s.name;
                }
            }
        }
    }

    // Swap drops all dead PIDs in O(1) without growing memory over time.
    prev_cpu_times_.swap(next_times);
    return result;
}

std::string TopProcessCalculator::FormatBytes(uint64_t bytes) {
    constexpr double kMB = 1024.0 * 1024.0;
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;
    char buf[32] = {};
    if (static_cast<double>(bytes) >= kGB) {
        std::snprintf(buf, sizeof(buf), "%.2f GB", static_cast<double>(bytes) / kGB);
    } else {
        const double mb = static_cast<double>(bytes) / kMB;
        std::snprintf(buf, sizeof(buf), "%.0f MB", mb);
    }
    return buf;
}

} // namespace kaishon
