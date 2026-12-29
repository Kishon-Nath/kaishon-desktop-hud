#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

#include "top_process_calc.h"

#include <array>
#include <cstdint>
#include <vector>

namespace kaishon {

constexpr size_t kHistoryPoints = 60;

struct SystemSnapshot {
    double cpu_pct = 0.0;
    double mem_pct = 0.0;
    double mem_used_gb = 0.0;
    double mem_total_gb = 0.0;
    double disk_pct = 0.0;

    TopProcessResult top_procs;

    std::array<float, kHistoryPoints> cpu_history{};
    std::array<float, kHistoryPoints> mem_history{};
    std::array<float, kHistoryPoints> disk_history{};
};

class SystemMonitor {
public:
    SystemMonitor();
    ~SystemMonitor();

    bool Initialize();
    void Shutdown();

    // Performs one telemetry sample (GetSystemTimes, GlobalMemoryStatusEx, PDH % Idle Time, NtQuerySystemInformation).
    // Only called when SysMon is enabled and desktop is not sleeping.
    void Sample();

    const SystemSnapshot& Snapshot() const { return snapshot_; }

    // Clears delta baseline so the first sample after pause/resume doesn't spike.
    void ResetBaseline();

private:
    using NtQuerySystemInformationFn = LONG(WINAPI*)(ULONG SystemInformationClass,
                                                     PVOID SystemInformation,
                                                     ULONG SystemInformationLength,
                                                     PULONG ReturnLength);

    double SampleCpuPercent();
    void SampleMemory();
    double SampleDiskPercent();
    TopProcessResult SampleTopProcesses(uint64_t delta_wall_100ns);
    void PushHistory(std::array<float, kHistoryPoints>& hist, float value);

    bool initialized_ = false;
    uint32_t logical_cores_ = 1;

    // GetSystemTimes baseline
    bool has_sys_times_ = false;
    uint64_t prev_idle_ = 0;
    uint64_t prev_kernel_ = 0;
    uint64_t prev_user_ = 0;

    // Wall clock baseline for process CPU delta
    uint64_t prev_wall_time_ = 0;

    // PDH Disk % Idle Time counter (matches Windows Task Manager Active Time = 100 - idle)
    PDH_HQUERY pdh_query_ = nullptr;
    PDH_HCOUNTER disk_idle_counter_ = nullptr;
    bool pdh_primed_ = false;

    // Dynamically loaded ntdll function + reusable buffer
    NtQuerySystemInformationFn nt_query_sys_info_ = nullptr;
    std::vector<uint8_t> proc_buffer_;
    TopProcessCalculator top_calc_;

    SystemSnapshot snapshot_;
};

} // namespace kaishon
