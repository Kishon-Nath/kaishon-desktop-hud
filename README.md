# Kaishon Desktop HUD

An ultra-lightweight, zero-install, **100% native C++20 Win32** desktop customization suite built specifically for **Windows 11** laptops with integrated graphics and HDD storage.

No Electron, no WebView2, no Python, no .NET, no WMI/PowerShell polling, and no live Acrylic/Mica blur — just pure Win32, Direct3D 11, Direct2D 1.1, DirectComposition, DirectWrite, WIC, PDH, `NtQuerySystemInformation`, and `miniaudio` (WASAPI) compiled into a single statically linked portable executable (`KaishonHUD.exe`).

## Features (5 Independent Micro-Windows + Tray Controller)

1. **Top-Left System Monitor (`SysMonWindow`)**
   - Unified Translucent Obsidian Glass panel readable over bright sky wallpapers.
   - Real-time 60-point rolling area graphs for **CPU**, **MEM** (with used/total GB), and **DISK** (Amber, turning Coral Red at ≥ 85%).
   - **TOP CPU** and **TOP MEM** consumers computed via a single reusable `NtQuerySystemInformation` call (excluding PID 0).
   - Polls strictly every **2 seconds**. Toggle OFF to stop all telemetry calls and timers (0.0% CPU).
2. **Bottom-Right Monitor Toggle (`ToggleWindow`)**
   - Zero-timer pill showing `SYS: ON` (Emerald) / `SYS: OFF` (Slate).
   - Persists state in `config.json`.
3. **Bottom-Left Music Player + Live Visualizer (`MusicWindow`)**
   - Standalone local playback for `.mp3`, `.wav`, and `.flac` via `miniaudio` (WASAPI) with lock-free SPSC ring buffer.
   - **28-bar logarithmic FFT visualizer** powered by an in-house 1024-point Radix-2 Cooley-Tukey FFT with Hann windowing and peak-hold caps.
   - 5 playback modes: **Sequence**, **Loop All**, **Loop One**, **Shuffle** (Fisher-Yates), and **Random** (no immediate repeats).
   - Interactive seek bar, volume slider, mute toggle, marquee title (when playing), folder picker, and rescan button.
   - Stops visualizer repaint timer completely once paused bars settle to zero.
4. **Center-Right Vertical Favorites Dock (`RightDockWindow`)**
   - macOS-style `cos²` magnification expanding leftward with floating tooltip pills and launch bounce.
   - Drag-and-drop any `.exe` or `.lnk` file to add it immediately; right-click to Launch, Add, Move Up/Down, or Remove.
5. **Bottom-Center Horizontal Taskbar Dock (`BottomDockWindow`)**
   - Pinned apps + live running Windows 11 apps filtered via `DWMWA_CLOAKED` (tracked via `SetWinEventHook`).
   - Running indicator dot (Slate) and focused foreground pill (Sky Cyan).
   - Drag-and-drop `.exe`/`.lnk` to pin; right-click to Pin/Unpin, New Instance, Close Window, or Add App.

### Smart Sleep & Dock Modes
- **Smart Sleep:** Automatically pauses visual timers when a fullscreen app, game, presentation, or maximized window covers ≥ 95% of the primary monitor work area — while keeping audio playback running smoothly in the background.
- **System Tray Modes:** Switch between **Edge Auto-Reveal** (default: move cursor within 3px of right/bottom edge to reveal dock over apps) and **Desktop Only** (`HWND_BOTTOM` always).

## Quick-Start Guide (3 Steps)

1. **Auto-Hide the Native Windows 11 Taskbar (Optional, Recommended):**
   Right-click the Windows taskbar → **Taskbar settings** → **Taskbar behaviors** → check **Automatically hide the taskbar**.
   *(Kaishon Desktop HUD never kills `explorer.exe` or modifies system files, and works cleanly with the native taskbar either shown or auto-hidden.)*
2. **Pick Your Music Folder:**
   Launch `KaishonHUD.exe`, click the **folder icon** on the bottom-left Music Player (or right-click the **Kaishon HUD tray icon** → **Select Music Folder...**), and choose a folder containing `.mp3`, `.wav`, or `.flac` files.
3. **Customize Your Docks:**
   Drag and drop any `.exe` or `.lnk` shortcut directly onto the **Center-Right Favorites Dock** or the **Bottom-Center Taskbar Dock**. Right-click any dock icon to reorder, pin/unpin, or remove items. All changes are saved immediately to `config.json`.

## Configuration (`config.json`)

- Stored right beside `KaishonHUD.exe` when the directory is writable (portable mode), otherwise in `%APPDATA%\KaishonHUD\config.json`.
- Disk writes happen **only** when you explicitly change a setting (zero periodic disk I/O).
- Use the System Tray menu to toggle **Run on Windows Startup** (`HKCU\Software\Microsoft\Windows\CurrentVersion\Run\KaishonHUD`), open the config folder, inspect live Working Set RAM (**About**), or exit cleanly.

## Building from Source (Windows 11)

Requirements: Visual Studio 2022 (Desktop development with C++), CMake ≥ 3.24, internet access on first configure (for pinned `miniaudio` `0.11.26` and `nlohmann/json` `v3.11.3`).

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build --output-on-failure -C Release
```

The standalone executable is emitted at `build\Release\KaishonHUD.exe`.
