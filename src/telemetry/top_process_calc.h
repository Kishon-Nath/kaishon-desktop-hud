#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace kaishon {

struct ProcessSample {
    uint32_t pid = 0;
    std::string name;
    uint64_t cpu_time_100ns = 0;     // KernelTime + UserTime
    uint64_t working_set_bytes = 0;
};

struct TopProcessResult {
    std::string top_cpu_name = "-";
    double top_cpu_pct = 0.0;
    uint32_t top_cpu_pid = 0;

    std::string top_mem_name = "-";
    uint64_t top_mem_bytes = 0;
    uint32_t top_mem_pid = 0;
};

class TopProcessCalculator {
public:
    explicit TopProcessCalculator(uint32_t logical_core_count = 1);

    void SetLogicalCoreCount(uint32_t logical_core_count);
    uint32_t LogicalCoreCount() const { return logical_cores_; }

    // Computes top CPU % delta (excluding PID 0) and top Working Set RAM process.
    // Prunes dead PIDs every call so tracked state never grows unbounded.
    TopProcessResult Update(const std::vector<ProcessSample>& samples, uint64_t delta_wall_time_100ns);

    size_t TrackedPidCount() const { return prev_cpu_times_.size(); }
    void Reset();

    static std::string FormatBytes(uint64_t bytes);

private:
    uint32_t logical_cores_ = 1;
    std::unordered_map<uint32_t, uint64_t> prev_cpu_times_;
};

} // namespace kaishon
