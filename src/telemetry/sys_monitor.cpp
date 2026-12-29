#include "sys_monitor.h"

#include "../core/config.h"

#include <winternl.h>

#include <algorithm>
#include <cstddef>

namespace kaishon {

namespace {
constexpr ULONG kSystemProcessInformation = 5;
constexpr LONG kStatusInfoLengthMismatch = static_cast<LONG>(0xC0000004L);

// Exact documented Windows x64 ABI layout for SYSTEM_PROCESS_INFORMATION
// (winternl.h hides CreateTime/UserTime/KernelTime/WorkingSetSize inside Reserved arrays).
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
};

#if defined(_M_X64) || defined(__x86_64__)
static_assert(offsetof(KaishonSystemProcessInfo, UserTime) == 0x28, "UserTime offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, KernelTime) == 0x30, "KernelTime offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, ImageName) == 0x38, "ImageName offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, UniqueProcessId) == 0x50, "UniqueProcessId offset mismatch");
static_assert(offsetof(KaishonSystemProcessInfo, WorkingSetSize) == 0x90, "WorkingSetSize offset mismatch");
#endif

uint64_t FileTimeToU64(const FILETIME& ft) {
    ULARGE_INTEGER uli = {};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    return uli.QuadPart;
}

uint64_t CurrentWallTime100ns() {
    FILETIME ft = {};
    GetSystemTimeAsFileTime(&ft);
    return FileTimeToU64(ft);
}
} // namespace

SystemMonitor::SystemMonitor() = default;

SystemMonitor::~SystemMonitor() {
    Shutdown();
}

bool SystemMonitor::Initialize() {
    if (initialized_) {
        return true;
    }

    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    logical_cores_ = std::max(1u, static_cast<uint32_t>(si.dwNumberOfProcessors));
    top_calc_.SetLogicalCoreCount(logical_cores_);

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        nt_query_sys_info_ = reinterpret_cast<NtQuerySystemInformationFn>(
            GetProcAddress(ntdll, "NtQuerySystemInformation"));
    }

    // Pre-allocate a single reusable buffer (256 KB covers typical Windows 11 process tables).
    proc_buffer_.resize(256 * 1024);

    if (PdhOpenQueryW(nullptr, 0, &pdh_query_) == ERROR_SUCCESS) {
        if (PdhAddEnglishCounterW(pdh_query_,
                                  L"\\PhysicalDisk(_Total)\\% Disk Time",
                                  0,
                                  &pdh_disk_counter_) == ERROR_SUCCESS) {
            PdhCollectQueryData(pdh_query_);
            pdh_primed_ = false;
        } else {
            PdhCloseQuery(pdh_query_);
            pdh_query_ = nullptr;
            pdh_disk_counter_ = nullptr;
        }
    }

    ResetBaseline();
    initialized_ = true;
    return true;
}

void SystemMonitor::Shutdown() {
    if (pdh_query_) {
        PdhCloseQuery(pdh_query_);
        pdh_query_ = nullptr;
        pdh_disk_counter_ = nullptr;
    }
    pdh_primed_ = false;
    has_sys_times_ = false;
    prev_wall_time_ = 0;
    top_calc_.Reset();
    initialized_ = false;
}

void SystemMonitor::ResetBaseline() {
    FILETIME idle = {}, kernel = {}, user = {};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        prev_idle_ = FileTimeToU64(idle);
        prev_kernel_ = FileTimeToU64(kernel);
        prev_user_ = FileTimeToU64(user);
        has_sys_times_ = true;
    } else {
        has_sys_times_ = false;
    }

    prev_wall_time_ = CurrentWallTime100ns();
    top_calc_.Reset();
    // Prime process baseline once without reporting stale spikes.
    SampleTopProcesses(0);

    if (pdh_query_) {
        PdhCollectQueryData(pdh_query_);
        pdh_primed_ = true;
    }
}

void SystemMonitor::PushHistory(std::array<float, kHistoryPoints>& hist, float value) {
    std::move(hist.begin() + 1, hist.end(), hist.begin());
    hist.back() = std::clamp(value, 0.0f, 100.0f);
}

double SystemMonitor::SampleCpuPercent() {
    FILETIME idle = {}, kernel = {}, user = {};
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return snapshot_.cpu_pct;
    }

    const uint64_t cur_idle = FileTimeToU64(idle);
    const uint64_t cur_kernel = FileTimeToU64(kernel);
    const uint64_t cur_user = FileTimeToU64(user);

    if (!has_sys_times_) {
        prev_idle_ = cur_idle;
        prev_kernel_ = cur_kernel;
        prev_user_ = cur_user;
        has_sys_times_ = true;
        return 0.0;
    }

    const uint64_t d_idle = cur_idle >= prev_idle_ ? cur_idle - prev_idle_ : 0;
    const uint64_t d_kernel = cur_kernel >= prev_kernel_ ? cur_kernel - prev_kernel_ : 0;
    const uint64_t d_user = cur_user >= prev_user_ ? cur_user - prev_user_ : 0;

    prev_idle_ = cur_idle;
    prev_kernel_ = cur_kernel;
    prev_user_ = cur_user;

    const uint64_t total = d_kernel + d_user;
    if (total == 0) {
        return snapshot_.cpu_pct;
    }

    const uint64_t busy = total >= d_idle ? total - d_idle : 0;
    return std::clamp((100.0 * static_cast<double>(busy)) / static_cast<double>(total), 0.0, 100.0);
}

void SystemMonitor::SampleMemory() {
    MEMORYSTATUSEX ms = {};
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) {
        return;
    }
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;
    snapshot_.mem_total_gb = static_cast<double>(ms.ullTotalPhys) / kGB;
    const uint64_t used = ms.ullTotalPhys >= ms.ullAvailPhys ? ms.ullTotalPhys - ms.ullAvailPhys : 0;
    snapshot_.mem_used_gb = static_cast<double>(used) / kGB;
    snapshot_.mem_pct = std::clamp(static_cast<double>(ms.dwMemoryLoad), 0.0, 100.0);
}

double SystemMonitor::SampleDiskPercent() {
    if (!pdh_query_ || !pdh_disk_counter_) {
        return 0.0;
    }

    if (PdhCollectQueryData(pdh_query_) != ERROR_SUCCESS) {
        return 0.0;
    }

    if (!pdh_primed_) {
        pdh_primed_ = true;
        return 0.0;
    }

    PDH_FMT_COUNTERVALUE value = {};
    DWORD type = 0;
    if (PdhGetFormattedCounterValue(pdh_disk_counter_, PDH_FMT_DOUBLE, &type, &value) != ERROR_SUCCESS) {
        return 0.0;
    }
    if (value.CStatus != PDH_CSTATUS_VALID_DATA && value.CStatus != PDH_CSTATUS_NEW_DATA) {
        return 0.0;
    }
    return std::clamp(value.doubleValue, 0.0, 100.0);
}

TopProcessResult SystemMonitor::SampleTopProcesses(uint64_t delta_wall_100ns) {
    if (!nt_query_sys_info_) {
        return {};
    }

    if (proc_buffer_.empty()) {
        proc_buffer_.resize(256 * 1024);
    }

    ULONG ret_len = 0;
    LONG status = kStatusInfoLengthMismatch;
    for (int attempt = 0; attempt < 5; ++attempt) {
        status = nt_query_sys_info_(kSystemProcessInformation,
                                    proc_buffer_.data(),
                                    static_cast<ULONG>(proc_buffer_.size()),
                                    &ret_len);
        if (status == kStatusInfoLengthMismatch) {
            const size_t new_size = std::max(proc_buffer_.size() * 2,
                                             static_cast<size_t>(ret_len) + 65536);
            proc_buffer_.resize(std::min<size_t>(new_size, 16 * 1024 * 1024));
            continue;
        }
        break;
    }

    if (status < 0) {
        return snapshot_.top_procs;
    }

    std::vector<ProcessSample> samples;
    samples.reserve(256);

    const uint8_t* ptr = proc_buffer_.data();
    const uint8_t* end = proc_buffer_.data() + proc_buffer_.size();

    while (ptr + sizeof(KaishonSystemProcessInfo) <= end) {
        const auto* info = reinterpret_cast<const KaishonSystemProcessInfo*>(ptr);
        const uint32_t pid = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(info->UniqueProcessId));

        if (pid != 0) {
            ProcessSample sample;
            sample.pid = pid;
            sample.cpu_time_100ns = static_cast<uint64_t>(std::max<LONGLONG>(0, info->KernelTime.QuadPart)) +
                                    static_cast<uint64_t>(std::max<LONGLONG>(0, info->UserTime.QuadPart));
            sample.working_set_bytes = static_cast<uint64_t>(info->WorkingSetSize);

            if (info->ImageName.Buffer && info->ImageName.Length > 0) {
                const size_t wlen = info->ImageName.Length / sizeof(wchar_t);
                sample.name = WideToUtf8(std::wstring(info->ImageName.Buffer, wlen));
            } else {
                sample.name = "System";
            }
            samples.push_back(std::move(sample));
        }

        if (info->NextEntryOffset == 0) {
            break;
        }
        if (info->NextEntryOffset > static_cast<ULONG>(end - ptr)) {
            break;
        }
        ptr += info->NextEntryOffset;
    }

    return top_calc_.Update(samples, delta_wall_100ns);
}

void SystemMonitor::Sample() {
    if (!initialized_) {
        Initialize();
    }

    const uint64_t now_wall = CurrentWallTime100ns();
    const uint64_t delta_wall = (prev_wall_time_ > 0 && now_wall >= prev_wall_time_)
                                    ? (now_wall - prev_wall_time_)
                                    : 0;
    prev_wall_time_ = now_wall;

    snapshot_.cpu_pct = SampleCpuPercent();
    SampleMemory();
    snapshot_.disk_pct = SampleDiskPercent();
    snapshot_.top_procs = SampleTopProcesses(delta_wall);

    PushHistory(snapshot_.cpu_history, static_cast<float>(snapshot_.cpu_pct));
    PushHistory(snapshot_.mem_history, static_cast<float>(snapshot_.mem_pct));
    PushHistory(snapshot_.disk_history, static_cast<float>(snapshot_.disk_pct));
}

} // namespace kaishon
