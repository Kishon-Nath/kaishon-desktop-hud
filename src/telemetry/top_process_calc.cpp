#include "top_process_calc.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace kaishon {

double ComputeDiskActivePercentFromIdle(double idle_pct) {
    if (!std::isfinite(idle_pct)) {
        return 0.0;
    }
    return std::clamp(100.0 - idle_pct, 0.0, 100.0);
}

TopProcessCalculator::TopProcessCalculator(uint32_t logical_core_count)
    : logical_cores_(std::max(1u, logical_core_count)) {}

void TopProcessCalculator::SetLogicalCoreCount(uint32_t logical_core_count) {
    logical_cores_ = std::max(1u, logical_core_count);
}

void TopProcessCalculator::Reset() {
    prev_cpu_times_.clear();
}

std::string TopProcessCalculator::ToLowerAscii(const std::string& input) {
    std::string out = input;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

bool TopProcessCalculator::IsIdleProcess(uint32_t pid, const std::string& lower_name) {
    if (pid == 0) {
        return true;
    }
    return lower_name == "system idle process" || lower_name == "idle";
}

TopProcessResult TopProcessCalculator::Update(const std::vector<ProcessSample>& samples,
                                              uint64_t delta_wall_time_100ns) {
    struct GroupedAgg {
        std::string display_name;
        uint32_t lead_pid = 0;
        uint64_t cpu_delta_100ns = 0;
        uint64_t total_mem_bytes = 0;
        bool has_cpu_delta = false;
    };

    TopProcessResult result;
    std::unordered_map<uint32_t, uint64_t> next_times;
    std::unordered_map<std::string, GroupedAgg> grouped;
    next_times.reserve(samples.size());
    grouped.reserve(samples.size());

    const double denom =
        (delta_wall_time_100ns > 0)
            ? static_cast<double>(delta_wall_time_100ns) * static_cast<double>(logical_cores_)
            : 0.0;

    for (const auto& s : samples) {
        const std::string display = s.name.empty() ? "unknown" : s.name;
        const std::string key = ToLowerAscii(display);

        if (IsIdleProcess(s.pid, key)) {
            continue;
        }

        next_times[s.pid] = s.cpu_time_100ns;

        auto& agg = grouped[key];
        if (agg.display_name.empty()) {
            agg.display_name = display;
            agg.lead_pid = s.pid;
        }
        agg.total_mem_bytes += s.private_ws_bytes;

        if (denom > 0.0) {
            auto it = prev_cpu_times_.find(s.pid);
            if (it != prev_cpu_times_.end() && s.cpu_time_100ns >= it->second) {
                agg.cpu_delta_100ns += (s.cpu_time_100ns - it->second);
                agg.has_cpu_delta = true;
            }
        }
    }

    for (const auto& [key, agg] : grouped) {
        (void)key;
        if (agg.total_mem_bytes > result.top_mem_bytes) {
            result.top_mem_bytes = agg.total_mem_bytes;
            result.top_mem_name = agg.display_name;
            result.top_mem_pid = agg.lead_pid;
        }

        if (denom > 0.0 && agg.has_cpu_delta) {
            const double pct = std::clamp((100.0 * static_cast<double>(agg.cpu_delta_100ns)) / denom,
                                          0.0, 100.0);
            if (pct > result.top_cpu_pct ||
                (result.top_cpu_pid == 0 && pct >= 0.0)) {
                result.top_cpu_pct = pct;
                result.top_cpu_name = agg.display_name;
                result.top_cpu_pid = agg.lead_pid;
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
