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

namespace {
std::wstring ExpandEnv(const wchar_t* raw) {
    if (!raw || raw[0] == L'\0') return {};
    wchar_t expanded[MAX_PATH * 2] = {};
    DWORD ex = ExpandEnvironmentStringsW(raw, expanded, ARRAYSIZE(expanded));
    return (ex > 0 && ex < ARRAYSIZE(expanded)) ? std::wstring(expanded) : std::wstring(raw);
}
} // namespace

bool ResolveShortcutFull(const std::wstring& lnk_path, ResolvedShortcut& out_info) {
    out_info = {};
    out_info.target_path = lnk_path;
    out_info.display_name = ExtractDisplayName(lnk_path);

    std::wstring lower = NormalizeExePath(lnk_path);
    if (lower.size() < 4 || lower.substr(lower.size() - 4) != L".lnk") {
        try {
            out_info.working_dir = std::filesystem::path(lnk_path).parent_path().wstring();
        } catch (...) {
        }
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

    wchar_t target[MAX_PATH * 2] = {};
    WIN32_FIND_DATAW fd = {};
    if (SUCCEEDED(shell_link->GetPath(target, ARRAYSIZE(target), &fd, SLGP_RAWPATH)) && target[0] != L'\0') {
        out_info.target_path = ExpandEnv(target);
    }

    wchar_t args[1024] = {};
    if (SUCCEEDED(shell_link->GetArguments(args, ARRAYSIZE(args))) && args[0] != L'\0') {
        out_info.arguments = args;
    }

    wchar_t workdir[MAX_PATH * 2] = {};
    if (SUCCEEDED(shell_link->GetWorkingDirectory(workdir, ARRAYSIZE(workdir))) && workdir[0] != L'\0') {
        out_info.working_dir = ExpandEnv(workdir);
    } else if (!out_info.target_path.empty()) {
        try {
            out_info.working_dir = std::filesystem::path(out_info.target_path).parent_path().wstring();
        } catch (...) {
        }
    }

    return true;
}

bool ResolveShortcutPath(const std::wstring& lnk_path,
                         std::wstring& out_target_path,
                         std::wstring& out_display_name) {
    ResolvedShortcut info;
    const bool ok = ResolveShortcutFull(lnk_path, info);
    out_target_path = std::move(info.target_path);
    out_display_name = std::move(info.display_name);
    return ok;
}

bool LaunchAppReliably(const std::wstring& raw_path) {
    if (raw_path.empty()) return false;

    ResolvedShortcut info;
    ResolveShortcutFull(raw_path, info);
    if (info.target_path.empty()) return false;

    if (info.working_dir.empty()) {
        try {
            info.working_dir = std::filesystem::path(info.target_path).parent_path().wstring();
        } catch (...) {
        }
    }

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"open";
    sei.lpFile = info.target_path.c_str();
    sei.lpParameters = info.arguments.empty() ? nullptr : info.arguments.c_str();
    sei.lpDirectory = info.working_dir.empty() ? nullptr : info.working_dir.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (ShellExecuteExW(&sei)) {
        return true;
    }

    // Fallback: try launching the original path directly (e.g., UWP shell shortcut).
    if (info.target_path != raw_path) {
        SHELLEXECUTEINFOW sei2 = {};
        sei2.cbSize = sizeof(sei2);
        sei2.lpVerb = L"open";
        sei2.lpFile = raw_path.c_str();
        sei2.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&sei2) == TRUE;
    }
    return false;
}

void IconCache::Initialize(GraphicsDevice& gfx) {
    gfx_ = &gfx;
    per_ctx_cache_.clear();
}

void IconCache::Clear() {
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
