#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <array>

namespace kaishon {

// Detects fullscreen apps, presentations, games, or maximized/occluding windows covering >= 95% of primary work area.
bool IsDesktopOccludedOrFullscreen(const std::array<HWND, 5>& own_windows);

// Returns true specifically if a fullscreen/D3D/presentation mode app is active (used for Edge Auto-Reveal suppression).
bool IsFullscreenAppActive(const std::array<HWND, 5>& own_windows);

} // namespace kaishon
