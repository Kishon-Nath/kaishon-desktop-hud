#pragma once

#include "config.h"

#include <cstdint>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace kaishon {

struct RectInt {
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;

    bool operator==(const RectInt& other) const = default;
};

// Pure testable state machine for CustomDock <-> NativeTaskbar transitions and work-area invariants.
class TaskbarStateMachine {
public:
    void Initialize(const RectInt& original_work_area, const RectInt& full_monitor_area, TaskbarMode initial_mode);

    void SetMode(TaskbarMode mode);
    TaskbarMode Mode() const { return mode_; }
    TaskbarMode ToggleMode();

    bool ShouldHideNativeTaskbar() const { return mode_ == TaskbarMode::CustomDock; }
    RectInt ActiveWorkArea() const {
        return mode_ == TaskbarMode::CustomDock ? full_monitor_area_ : original_work_area_;
    }
    RectInt OriginalWorkArea() const { return original_work_area_; }
    RectInt FullMonitorArea() const { return full_monitor_area_; }

    // Called on shutdown/restore: always yields original work area and NativeTaskbar state.
    RectInt ComputeRestoredWorkArea() const { return original_work_area_; }

private:
    TaskbarMode mode_ = TaskbarMode::CustomDock;
    RectInt original_work_area_{};
    RectInt full_monitor_area_{};
};

#ifdef _WIN32
class TaskbarManager {
public:
    TaskbarManager() = default;
    ~TaskbarManager();

    TaskbarManager(const TaskbarManager&) = delete;
    TaskbarManager& operator=(const TaskbarManager&) = delete;

    // Captures original work area & monitor rect, applies initial mode, installs crash/atexit guards.
    bool Initialize(bool hide_native_taskbar);

    // Sets CustomDock (hides native taskbar, expands work area) or NativeTaskbar (shows & restores).
    void SetHideTaskbarMode(bool hide_native_taskbar);
    bool IsHidingTaskbar() const { return state_.ShouldHideNativeTaskbar(); }
    TaskbarMode Mode() const { return state_.Mode(); }
    bool ToggleMode();

    // Watchdog called every 1000ms: re-hides native taskbar if Win11 brought it back unexpectedly
    // (unless Start Menu / Search is currently foreground).
    void EnforceWatchdog();

    // Restores native primary + secondary taskbars and original work area safely (idempotent).
    void RestoreNow();

    RECT OriginalWorkArea() const { return original_work_area_; }
    RECT FullMonitorRect() const { return full_monitor_rect_; }

    // Emergency CLI recovery (--restore-taskbar): shows all taskbars and resets standard work area.
    static void EmergencyRestoreAllTaskbars();

private:
    static bool IsStartMenuOrSearchForeground();
    static void SetAllTaskbarsVisible(bool visible);
    static void GlobalSafetyRestore();
    static LONG WINAPI UnhandledCrashFilter(EXCEPTION_POINTERS* info);

    TaskbarStateMachine state_;
    RECT original_work_area_{};
    RECT full_monitor_rect_{};
    bool initialized_ = false;
    bool needs_restore_ = false;
};
#endif // _WIN32

} // namespace kaishon
