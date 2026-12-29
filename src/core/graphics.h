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
inline D2D1_COLOR_F Rgba(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) {
    return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

inline D2D1_COLOR_F Hex(uint32_t rgb, float a = 1.0f) {
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.0f,
                        ((rgb >> 8) & 0xFF) / 255.0f,
                        (rgb & 0xFF) / 255.0f,
                        a);
}

// Translucent Obsidian Glass palette optimized for bright cyan/white sky wallpaper.
const D2D1_COLOR_F kPanelFill    = D2D1::ColorF(12 / 255.0f, 16 / 255.0f, 26 / 255.0f, 0.72f);
const D2D1_COLOR_F kPanelFillHi  = D2D1::ColorF(18 / 255.0f, 24 / 255.0f, 38 / 255.0f, 0.84f);
const D2D1_COLOR_F kPanelBorder  = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f);
const D2D1_COLOR_F kDivider      = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f);
const D2D1_COLOR_F kHoverFill    = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f);
const D2D1_COLOR_F kTextPrimary  = D2D1::ColorF(0xF8 / 255.0f, 0xFA / 255.0f, 0xFC / 255.0f, 1.0f);
const D2D1_COLOR_F kTextMuted    = D2D1::ColorF(0x94 / 255.0f, 0xA3 / 255.0f, 0xB8 / 255.0f, 1.0f);
const D2D1_COLOR_F kCpuCyan      = D2D1::ColorF(0x38 / 255.0f, 0xBD / 255.0f, 0xF8 / 255.0f, 1.0f);
const D2D1_COLOR_F kMemViolet    = D2D1::ColorF(0xA7 / 255.0f, 0x8B / 255.0f, 0xFA / 255.0f, 1.0f);
const D2D1_COLOR_F kDiskAmber    = D2D1::ColorF(0xFB / 255.0f, 0xBF / 255.0f, 0x24 / 255.0f, 1.0f);
const D2D1_COLOR_F kDiskCoral    = D2D1::ColorF(0xF8 / 255.0f, 0x71 / 255.0f, 0x71 / 255.0f, 1.0f);
const D2D1_COLOR_F kVizTop       = D2D1::ColorF(0x81 / 255.0f, 0x8C / 255.0f, 0xF8 / 255.0f, 1.0f);
const D2D1_COLOR_F kVizPeak      = D2D1::ColorF(0xE0 / 255.0f, 0xF2 / 255.0f, 0xFE / 255.0f, 1.0f);
const D2D1_COLOR_F kToggleOn     = D2D1::ColorF(0x10 / 255.0f, 0xB9 / 255.0f, 0x81 / 255.0f, 1.0f);
const D2D1_COLOR_F kToggleOff    = D2D1::ColorF(0x64 / 255.0f, 0x74 / 255.0f, 0x8B / 255.0f, 1.0f);

constexpr float kRadiusPanel  = 14.0f;
constexpr float kRadiusButton = 10.0f;
constexpr float kRadiusDock   = 18.0f;
} // namespace theme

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

    HRESULT CreateTextFormat(const wchar_t* family,
                             float size_dip,
                             DWRITE_FONT_WEIGHT weight,
                             DWRITE_TEXT_ALIGNMENT h_align,
                             DWRITE_PARAGRAPH_ALIGNMENT v_align,
                             IDWriteTextFormat** out_format) const;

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

// Utility helpers for Direct2D glass styling and DPI scaling.
float GetWindowDpiScale(HWND hwnd);
void DrawGlassPanel(ID2D1DeviceContext* ctx,
                    const D2D1_RECT_F& rect,
                    float radius,
                    D2D1_COLOR_F fill = theme::kPanelFill,
                    D2D1_COLOR_F border = theme::kPanelBorder);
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
