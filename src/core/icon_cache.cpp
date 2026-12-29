#include "icon_cache.h"

#include <shellapi.h>
#include <shlobj.h>
#include <commoncontrols.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>

namespace kaishon {

std::wstring NormalizeExePath(const std::wstring& path) {
    if (path.empty()) {
        return {};
    }
    std::wstring out = path;
    // Strip surrounding quotes if present.
    if (out.size() >= 2 && out.front() == L'"' && out.back() == L'"') {
        out = out.substr(1, out.size() - 2);
    }
    std::replace(out.begin(), out.end(), L'/', L'\\');
    std::transform(out.begin(), out.end(), out.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return out;
}

std::wstring ExtractDisplayName(const std::wstring& path) {
    try {
        std::filesystem::path p(path);
        std::wstring stem = p.stem().wstring();
        if (!stem.empty()) {
            return stem;
        }
        return p.filename().wstring();
    } catch (...) {
        return path;
    }
}

bool ResolveShortcutPath(const std::wstring& lnk_path,
                         std::wstring& out_target_path,
                         std::wstring& out_display_name) {
    out_target_path = lnk_path;
    out_display_name = ExtractDisplayName(lnk_path);

    std::wstring lower = NormalizeExePath(lnk_path);
    if (lower.size() < 4 || lower.substr(lower.size() - 4) != L".lnk") {
        return true;
    }

    ComPtr<IShellLinkW> shell_link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&shell_link)))) {
        return false;
    }

    ComPtr<IPersistFile> persist_file;
    if (FAILED(shell_link.As(&persist_file))) {
        return false;
    }

    if (FAILED(persist_file->Load(lnk_path.c_str(), STGM_READ))) {
        return false;
    }

    wchar_t target[MAX_PATH] = {};
    WIN32_FIND_DATAW fd = {};
    if (SUCCEEDED(shell_link->GetPath(target, MAX_PATH, &fd, SLGP_RAWPATH)) && target[0] != L'\0') {
        wchar_t expanded[MAX_PATH] = {};
        DWORD ex = ExpandEnvironmentStringsW(target, expanded, MAX_PATH);
        out_target_path = (ex > 0 && ex < MAX_PATH) ? expanded : target;
    }

    return true;
}

void IconCache::Initialize(GraphicsDevice& gfx) {
    gfx_ = &gfx;
    cache_.clear();
    per_ctx_cache_.clear();
}

void IconCache::Clear() {
    cache_.clear();
    per_ctx_cache_.clear();
}

ComPtr<ID2D1Bitmap> IconCache::CreateBitmapFromHicon(ID2D1DeviceContext* ctx, HICON hicon) {
    if (!gfx_ || !gfx_->WICFactory() || !ctx || !hicon) {
        return nullptr;
    }

    ComPtr<IWICBitmap> wic_bmp;
    if (FAILED(gfx_->WICFactory()->CreateBitmapFromHICON(hicon, &wic_bmp))) {
        return nullptr;
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(gfx_->WICFactory()->CreateFormatConverter(&converter))) {
        return nullptr;
    }

    if (FAILED(converter->Initialize(wic_bmp.Get(),
                                     GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone,
                                     nullptr,
                                     0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return nullptr;
    }

    ComPtr<ID2D1Bitmap> d2d_bmp;
    if (FAILED(ctx->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &d2d_bmp))) {
        return nullptr;
    }

    return d2d_bmp;
}

ID2D1Bitmap* IconCache::GetIconForPath(ID2D1DeviceContext* ctx, const std::wstring& path) {
    if (!ctx || path.empty()) {
        return nullptr;
    }

    const std::wstring key = NormalizeExePath(path);
    auto& ctx_map = per_ctx_cache_[ctx];
    auto it = ctx_map.find(key);
    if (it != ctx_map.end()) {
        return it->second.Get();
    }

    HICON hicon = nullptr;
    bool owned = false;

    // Prefer high-DPI SHIL_EXTRALARGE (48x48) or SHIL_JUMBO via SHGetFileInfoW + SHGetImageList.
    SHFILEINFOW sfi = {};
    if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX)) {
        ComPtr<IImageList> image_list;
        if (SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, __uuidof(IImageList),
                                     reinterpret_cast<void**>(image_list.GetAddressOf())))) {
            if (SUCCEEDED(image_list->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hicon)) && hicon) {
                owned = true;
            }
        }
    }

    if (!hicon) {
        SHFILEINFOW sfi2 = {};
        if (SHGetFileInfoW(path.c_str(), 0, &sfi2, sizeof(sfi2), SHGFI_ICON | SHGFI_LARGEICON) && sfi2.hIcon) {
            hicon = sfi2.hIcon;
            owned = true;
        }
    }

    if (!hicon) {
        // Fallback to standard generic application icon.
        hicon = LoadIconW(nullptr, IDI_APPLICATION);
        owned = false;
    }

    ComPtr<ID2D1Bitmap> bmp = CreateBitmapFromHicon(ctx, hicon);
    if (owned && hicon) {
        DestroyIcon(hicon);
    }

    if (!bmp) {
        return nullptr;
    }

    ID2D1Bitmap* raw = bmp.Get();
    ctx_map[key] = std::move(bmp);
    return raw;
}

ID2D1Bitmap* IconCache::GetOrCreateFromHicon(ID2D1DeviceContext* ctx,
                                             const std::wstring& cache_key,
                                             HICON hicon,
                                             bool force_refresh) {
    if (!ctx || !hicon) {
        return nullptr;
    }
    auto& ctx_map = per_ctx_cache_[ctx];
    if (!force_refresh) {
        auto it = ctx_map.find(cache_key);
        if (it != ctx_map.end()) {
            return it->second.Get();
        }
    }

    ComPtr<ID2D1Bitmap> bmp = CreateBitmapFromHicon(ctx, hicon);
    if (!bmp) {
        return nullptr;
    }
    ID2D1Bitmap* raw = bmp.Get();
    ctx_map[cache_key] = std::move(bmp);
    return raw;
}

} // namespace kaishon
