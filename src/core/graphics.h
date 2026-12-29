#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>

namespace kaishon {

using Microsoft::WRL::ComPtr;

namespace theme {
// V2.0 True-Transparent Ink & Halo Palette (zero gray panel boxes!)
const D2D1_COLOR_F kShadowText   = D2D1::ColorF(5 / 255.0f, 10 / 255.0f, 22 / 255.0f, 0.85f);
const D2D1_COLOR_F kShadowPath   = D2D1::ColorF(5 / 255.0f, 10 / 255.0f, 22 / 255.0f, 0.65f);
const D2D1_COLOR_F kShadowIcon   = D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.32f);

const D2D1_COLOR_F kTextPrimary  = D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);                 // #FFFFFF
const D2D1_COLOR_F kTextSecondary= D2D1::ColorF(0xE2 / 255.0f, 0xE8 / 255.0f, 0xF0 / 255.0f, 1.0f); // #E2E8F0
const D2D1_COLOR_F kTextHeader   = D2D1::ColorF(0xCB / 255.0f, 0xD5 / 255.0f, 0xE1 / 255.0f, 1.0f); // #CBD5E1
const D2D1_COLOR_F kTextMuted    = D2D1::ColorF(0x94 / 255.0f, 0xA3 / 255.0f, 0xB8 / 255.0f, 1.0f); // #94A3B8

const D2D1_COLOR_F kHairline     = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f);
const D2D1_COLOR_F kDivider      = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f);
const D2D1_COLOR_F kPausedLine   = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.28f);

const D2D1_COLOR_F kHoverFill    = D2D1::ColorF(10 / 255.0f, 16 / 255.0f, 30 / 255.0f, 0.35f);
const D2D1_COLOR_F kHoverBorder  = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.25f);
const D2D1_COLOR_F kTooltipFill  = D2D1::ColorF(8 / 255.0f, 12 / 255.0f, 22 / 255.0f, 0.82f);
const D2D1_COLOR_F kTooltipBorder= D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f);

const D2D1_COLOR_F kCpuCyan      = D2D1::ColorF(0x38 / 255.0f, 0xBD / 255.0f, 0xF8 / 255.0f, 1.0f); // #38BDF8
const D2D1_COLOR_F kMemViolet    = D2D1::ColorF(0xC0 / 255.0f, 0x84 / 255.0f, 0xFC / 255.0f, 1.0f); // #C084FC
const D2D1_COLOR_F kDiskAmber    = D2D1::ColorF(0xFB / 255.0f, 0xBF / 255.0f, 0x24 / 255.0f, 1.0f); // #FBBF24
const D2D1_COLOR_F kDiskCoral    = D2D1::ColorF(0xF8 / 255.0f, 0x71 / 255.0f, 0x71 / 255.0f, 1.0f); // #F87171
const D2D1_COLOR_F kVizTop       = D2D1::ColorF(0x81 / 255.0f, 0x8C / 255.0f, 0xF8 / 255.0f, 1.0f); // #818CF8
const D2D1_COLOR_F kVizPeak      = D2D1::ColorF(0xE0 / 255.0f, 0xF2 / 255.0f, 0xFE / 255.0f, 1.0f); // #E0F2FE
const D2D1_COLOR_F kToggleOn     = D2D1::ColorF(0x10 / 255.0f, 0xB9 / 255.0f, 0x81 / 255.0f, 1.0f); // #10B981
const D2D1_COLOR_F kToggleOff    = D2D1::ColorF(0x94 / 255.0f, 0xA3 / 255.0f, 0xB8 / 255.0f, 1.0f); // #94A3B8

constexpr float kRadiusTooltip = 8.0f;
} // namespace theme

// Verified Windows 11 Segoe Fluent Icons / Segoe MDL2 Assets codepoints
namespace glyphs {
constexpr const wchar_t* kPlay       = L"\uE768";
constexpr const wchar_t* kPause      = L"\uE769";
constexpr const wchar_t* kPrev       = L"\uE892";
constexpr const wchar_t* kNext       = L"\uE893";
constexpr const wchar_t* kVolume     = L"\uE767";
constexpr const wchar_t* kMute       = L"\uE74F";
constexpr const wchar_t* kFolder     = L"\uE8B7";
constexpr const wchar_t* kRescan     = L"\uE72C";
constexpr const wchar_t* kShuffle    = L"\uE8B1";
constexpr const wchar_t* kRepeatAll  = L"\uE8EE";
constexpr const wchar_t* kRepeatOne  = L"\uE8ED";
constexpr const wchar_t* kPower      = L"\uE7E8";
constexpr const wchar_t* kSequence   = L"\uE8FD";
constexpr const wchar_t* kRandom     = L"\uE945"; // LightningBolt in Segoe Fluent Icons / MDL2 Assets
} // namespace glyphs

class GraphicsDevice {
public:
    bool Initialize();
    void Shutdown();

    ID3D11Device* D3DDevice() const { return d3d_device_.Get(); }
    IDXGIFactory2* DXGIFactory() const { return dxgi_factory_.Get(); }
    ID2D1Factory1* D2DFactory() const { return d2d_factory_.Get(); }
    ID2D1Device* D2DDevice() const { return d2d_device_.Get(); }
    IDCompositionDevice* DCompDevice() const { return dcomp_device_.Get(); }
    IDWriteFactory* DWriteFactory() const { return dwrite_factory_.Get(); }
    IWICImagingFactory* WICFactory() const { return wic_factory_.Get(); }

    const wchar_t* UiFontFamily() const { return ui_font_family_; }
    const wchar_t* MonoFontFamily() const { return mono_font_family_; }
    const wchar_t* IconFontFamily() const { return icon_font_family_; }

    HRESULT CreateTextFormat(const wchar_t* family,
                             float size_dip,
                             DWRITE_FONT_WEIGHT weight,
                             DWRITE_TEXT_ALIGNMENT h_align,
                             DWRITE_PARAGRAPH_ALIGNMENT v_align,
                             IDWriteTextFormat** out_format,
                             bool enable_ellipsis_trimming = false) const;

private:
    ComPtr<ID3D11Device> d3d_device_;
    ComPtr<ID3D11DeviceContext> d3d_context_;
    ComPtr<IDXGIFactory2> dxgi_factory_;
    ComPtr<ID2D1Factory1> d2d_factory_;
    ComPtr<ID2D1Device> d2d_device_;
    ComPtr<IDCompositionDevice> dcomp_device_;
    ComPtr<IDWriteFactory> dwrite_factory_;
    ComPtr<IWICImagingFactory> wic_factory_;

    const wchar_t* ui_font_family_ = L"Segoe UI";
    const wchar_t* mono_font_family_ = L"Consolas";
    const wchar_t* icon_font_family_ = L"Segoe MDL2 Assets";
};

class WindowSurface {
public:
    bool Initialize(GraphicsDevice& gfx, HWND hwnd, uint32_t width_px, uint32_t height_px, float dpi_scale);
    bool Resize(uint32_t width_px, uint32_t height_px, float dpi_scale);
    void Shutdown();

    ID2D1DeviceContext* BeginDraw();
    bool EndDraw();

    ID2D1DeviceContext* Context() const { return d2d_context_.Get(); }
    float DpiScale() const { return dpi_scale_; }
    uint32_t WidthPx() const { return width_px_; }
    uint32_t HeightPx() const { return height_px_; }
    float WidthDip() const { return dpi_scale_ > 0.0f ? width_px_ / dpi_scale_ : static_cast<float>(width_px_); }
    float HeightDip() const { return dpi_scale_ > 0.0f ? height_px_ / dpi_scale_ : static_cast<float>(height_px_); }

    bool IsValid() const { return d2d_context_ && swap_chain_ && target_bitmap_; }

private:
    bool CreateTargetBitmap();

    GraphicsDevice* gfx_ = nullptr;
    HWND hwnd_ = nullptr;
    uint32_t width_px_ = 1;
    uint32_t height_px_ = 1;
    float dpi_scale_ = 1.0f;

    ComPtr<ID2D1DeviceContext> d2d_context_;
    ComPtr<IDXGISwapChain1> swap_chain_;
    ComPtr<ID2D1Bitmap1> target_bitmap_;
    ComPtr<IDCompositionTarget> dcomp_target_;
    ComPtr<IDCompositionVisual> dcomp_visual_;
};

// V2.0 True-Transparency Direct2D Readability Helpers (zero blur, zero gray boxes!)
float GetWindowDpiScale(HWND hwnd);

// Pass 1: dark halo at (+0.0f, +1.5f) and (+1.0f, +1.0f) in rgba(5,10,22,0.85)
// Pass 2: crisp bright ink foreground at (0,0)
void DrawShadowedText(ID2D1DeviceContext* ctx,
                      IDWriteFactory* dwrite,
                      const wchar_t* text,
                      uint32_t length,
                      IDWriteTextFormat* format,
                      const D2D1_RECT_F& rect,
                      D2D1_COLOR_F color,
                      bool ellipsis_trim = true);

void DrawShadowedTextLayout(ID2D1DeviceContext* ctx,
                            IDWriteTextLayout* layout,
                            D2D1_POINT_2F origin,
                            D2D1_COLOR_F color);

// Pass 1: stroke at (+0.0f, +1.5f) with strokeWidth+2.0f in rgba(5,10,22,0.65)
// Pass 2: crisp foreground stroke at (0,0)
void DrawShadowedPath(ID2D1DeviceContext* ctx,
                      ID2D1Geometry* geometry,
                      D2D1_COLOR_F accent,
                      float stroke_width = 1.6f);

void DrawShadowedLine(ID2D1DeviceContext* ctx,
                      D2D1_POINT_2F p0,
                      D2D1_POINT_2F p1,
                      D2D1_COLOR_F color,
                      float stroke_width = 1.0f);

// Hover-only highlight directly around a single hovered button/icon.
void DrawHoverHighlight(ID2D1DeviceContext* ctx,
                        const D2D1_RECT_F& rect,
                        float radius);

// Tight tooltip pill ONLY for dock/mode hover tooltips.
void DrawTooltipPill(ID2D1DeviceContext* ctx,
                     const D2D1_RECT_F& rect,
                     float radius = theme::kRadiusTooltip);

// Soft dark radial shadow drawn directly beneath floating dock icons.
void DrawIconDropShadow(ID2D1DeviceContext* ctx,
                        const D2D1_RECT_F& icon_rect);

void DrawRoundedRectFill(ID2D1DeviceContext* ctx,
                         const D2D1_RECT_F& rect,
                         float radius,
                         D2D1_COLOR_F color);
void DrawRoundedRectStroke(ID2D1DeviceContext* ctx,
                           const D2D1_RECT_F& rect,
                           float radius,
                           D2D1_COLOR_F color,
                           float stroke_width = 1.0f);

} // namespace kaishon
