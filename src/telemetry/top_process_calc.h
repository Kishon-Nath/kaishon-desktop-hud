#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#endif

namespace kaishon {

#ifdef _WIN32
// Exact documented Windows Vista+/Windows 11 ABI layout for SYSTEM_PROCESS_INFORMATION
// (winternl.h hides WorkingSetPrivateSize/UserTime/KernelTime inside Reserved arrays).
struct KaishonSystemProcessInfo {
    ULONG NextEntryOffset;
    ULONG NumberOfThreads;
    LARGE_INTEGER WorkingSetPrivateSize;
    ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime;
    UNICODE_STRING ImageName;
    LONG BasePriority;
    ULONG ReservedPad0;
    HANDLE UniqueProcessId;
    HANDLE InheritedFromUniqueProcessId;
    ULONG HandleCount;
    ULONG SessionId;
    ULONG_PTR UniqueProcessKey;
    SIZE_T PeakVirtualSize;
    SIZE_T VirtualSize;
    ULONG PageFaultCount;
    ULONG ReservedPad1;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage;
    SIZE_T QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage;
    SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage;
    SIZE_T PeakPagefileUsage;
    SIZE_T PrivatePageCount;
};

#if defined(_M_X64) || defined(__x86_64__)
static_assert(offsetof(KaishonSystemProcessInfo, WorkingSetPrivateSize) == 8,
              "WorkingSetPrivateSize must be at offset 0x08");
static_assert(offsetof(KaishonSystemProcessInfo, UserTime) == 0x28,
              "UserTime offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, KernelTime) == 0x30,
              "KernelTime offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, ImageName) == 0x38,
              "ImageName offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, UniqueProcessId) == 0x50,
              "UniqueProcessId offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, WorkingSetSize) == 0x90,
              "WorkingSetSize offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, PrivatePageCount) == 0xC8,
              "PrivatePageCount offset mismatch");
#endif
#endif // _WIN32

struct ProcessSample {
    uint32_t pid = 0;
    std::string name;
    uint64_t cpu_time_100ns = 0;     // KernelTime + UserTime
    uint64_t private_ws_bytes = 0;   // WorkingSetPrivateSize (fallback PrivatePageCount)
};

struct TopProcessResult {
    std::string top_cpu_name = "-";
    double top_cpu_pct = 0.0;
    uint32_t top_cpu_pid = 0;

    std::string top_mem_name = "-";
    uint64_t top_mem_bytes = 0;
    uint32_t top_mem_pid = 0;
};

// Task Manager Disk Active Time formula: clamp(100.0 - idle_pct, 0.0, 100.0)
double ComputeDiskActivePercentFromIdle(double idle_pct);

class TopProcessCalculator {
public:
    explicit TopProcessCalculator(uint32_t logical_core_count = 1);

    void SetLogicalCoreCount(uint32_t logical_core_count);
    uint32_t LogicalCoreCount() const { return logical_cores_; }

    // Groups and sums CPU % delta and Private Working Set RAM by case-insensitive image name,
    // excluding PID 0 / System Idle Process / Idle. Prunes dead PIDs every call.
    TopProcessResult Update(const std::vector<ProcessSample>& samples, uint64_t delta_wall_time_100ns);

    size_t TrackedPidCount() const { return prev_cpu_times_.size(); }
    void Reset();

    static std::string FormatBytes(uint64_t bytes);

private:
    static std::string ToLowerAscii(const std::string& input);
    static bool IsIdleProcess(uint32_t pid, const std::string& lower_name);

    uint32_t logical_cores_ = 1;
    std::unordered_map<uint32_t, uint64_t> prev_cpu_times_;
};

} // namespace kaishon
