#pragma once

#include "graphics.h"

#include <string>
#include <unordered_map>

namespace kaishon {

// Resolves .lnk shortcuts to target paths using IShellLinkW.
bool ResolveShortcutPath(const std::wstring& lnk_path,
                         std::wstring& out_target_path,
                         std::wstring& out_display_name);

// Normalizes executable paths for reliable case-insensitive matching across docks and running windows.
std::wstring NormalizeExePath(const std::wstring& path);

// Extracts display name from an executable/shortcut path (filename without extension).
std::wstring ExtractDisplayName(const std::wstring& path);

// Caches Direct2D bitmaps extracted from high-DPI shell icons / window HICONs.
class IconCache {
public:
    void Initialize(GraphicsDevice& gfx);
    void Clear();

    // Returns a cached ID2D1Bitmap for a file path (.exe/.lnk/etc.). Caller must NOT release it.
    ID2D1Bitmap* GetIconForPath(ID2D1DeviceContext* ctx, const std::wstring& path);

    // Converts an HICON (borrowed, not destroyed) into a cached ID2D1Bitmap keyed by cache_key.
    ID2D1Bitmap* GetOrCreateFromHicon(ID2D1DeviceContext* ctx,
                                      const std::wstring& cache_key,
                                      HICON hicon,
                                      bool force_refresh = false);

private:
    ComPtr<ID2D1Bitmap> CreateBitmapFromHicon(ID2D1DeviceContext* ctx, HICON hicon);

    GraphicsDevice* gfx_ = nullptr;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> cache_;
    std::unordered_map<ID2D1DeviceContext*, std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>>> per_ctx_cache_;
};

} // namespace kaishon
