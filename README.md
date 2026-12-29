# Kaishon Desktop HUD v2.0

An ultra-lightweight, zero-install, **100% native C++20 Win32** desktop customization suite for **Windows 11**.

**V2.0** delivers **100% true transparency** (zero gray panel boxes — crisp halo-shadowed ink floating directly over bright sky/cloud wallpapers), native **`Segoe Fluent Icons`**, automatic **Windows 11 taskbar replacement with bulletproof restore**, Task Manager-accurate telemetry (**Disk Active % = 100 − `% Idle Time`**, grouped **Private Working Set** RAM), and silky-smooth QPC-timed magnification docks.

## What's New in V2.0

1. **100% True Transparency:** Zero opaque/semi-opaque boxes behind any widget. Direct2D dark-halo text & sparkline shadows guarantee razor-sharp readability over white clouds with zero GPU blur overhead.
2. **Automatic Taskbar Replacement (`TaskbarManager`):** Hides `Shell_TrayWnd` + secondary taskbars cleanly and expands the work area so `BottomDockWindow` sits seamlessly at the bottom edge — with Start Menu-aware watchdog, `WM_ENDSESSION`, crash filter, `std::atexit`, and RAII restore guarantees.
3. **Global Hotkeys & Emergency Recovery:**
   - **`Ctrl + Alt + T`** — Toggle **Custom Dock Mode** ↔ **Native Taskbar Mode** instantly.
   - **`Ctrl + Alt + Q`** — Instant clean quit (restores native taskbar & work area immediately).
   - **`KaishonHUD.exe --restore-taskbar`** — Emergency CLI recovery flag.
4. **Task Manager-Accurate Telemetry:** Uses `\PhysicalDisk(_Total)\% Idle Time` (`100 - idle`), reads `WorkingSetPrivateSize` at verified x64 offset `0x08`, and groups/sums CPU % and Private Working Set by image name (e.g., all `brave.exe` subprocesses combined).
5. **Native `Segoe Fluent Icons` & Reliable Dock Clicks:** Zero crude hand-drawn icons, ellipsis-trimmed text everywhere, `ShellExecuteExW` with full `.lnk` argument/directory resolution, `lastExternalForegroundHwnd_` tracking, live magnified hit-testing, and `timeBeginPeriod(1)` + `QueryPerformanceCounter` 60 FPS zoom (automatically released on settle for **0.0% idle CPU**).

## Quick-Start Guide

1. **Run `KaishonHUD.exe`:** It automatically hides the native Windows 11 taskbar and floats all 5 transparent HUD widgets over your wallpaper. *(Press **`Ctrl + Alt + T`** anytime to toggle the native taskbar back, or **`Ctrl + Alt + Q`** to exit cleanly.)*
2. **Pick Your Music Folder:** Click the **Folder icon** on the bottom-left Music Player (or right-click the **tray icon** → **Select Music Folder...**) to load `.mp3`, `.wav`, or `.flac` tracks.
3. **Customize Your Docks:** Drag and drop any `.exe` or `.lnk` file onto the **Center-Right Favorites Dock** or **Bottom-Center Taskbar Dock**. Right-click icons to Launch, Move Up/Down, Pin/Unpin, Close Window, or Remove.

## Building from Source (Windows 11)

Requirements: Visual Studio 2022/2026 (Desktop development with C++), CMake ≥ 3.24.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build --output-on-failure -C Release
```

The single statically linked portable executable is emitted at `build\Release\KaishonHUD.exe` (< 1.5 MB).
