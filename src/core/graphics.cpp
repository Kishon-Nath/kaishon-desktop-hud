#include "graphics.h"

#include <algorithm>

namespace kaishon {

namespace {
bool FontFamilyExists(IDWriteFontCollection* collection, const wchar_t* family_name) {
    if (!collection || !family_name) {
        return false;
    }
    UINT32 index = 0;
    BOOL exists = FALSE;
    return SUCCEEDED(collection->FindFamilyName(family_name, &index, &exists)) && exists;
}
} // namespace

bool GraphicsDevice::Initialize() {
    D3D_FEATURE_LEVEL feature_levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL actual_level = D3D_FEATURE_LEVEL_11_0;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        feature_levels,
        ARRAYSIZE(feature_levels),
        D3D11_SDK_VERSION,
        &d3d_device_,
        &actual_level,
        &d3d_context_);

    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            flags,
            feature_levels,
            ARRAYSIZE(feature_levels),
            D3D11_SDK_VERSION,
            &d3d_device_,
            &actual_level,
            &d3d_context_);
        if (FAILED(hr)) {
            return false;
        }
    }

    ComPtr<IDXGIDevice> dxgi_device;
    if (FAILED(d3d_device_.As(&dxgi_device))) {
        return false;
    }

    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgi_device->GetAdapter(&adapter))) {
        return false;
    }

    if (FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgi_factory_)))) {
        return false;
    }

    D2D1_FACTORY_OPTIONS options = {};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                 __uuidof(ID2D1Factory1),
                                 &options,
                                 reinterpret_cast<void**>(d2d_factory_.GetAddressOf())))) {
        return false;
    }

    if (FAILED(d2d_factory_->CreateDevice(dxgi_device.Get(), &d2d_device_))) {
        return false;
    }

    if (FAILED(DCompositionCreateDevice(dxgi_device.Get(), IID_PPV_ARGS(&dcomp_device_)))) {
        return false;
    }

    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                   __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf())))) {
        return false;
    }

    ComPtr<IDWriteFontCollection> sys_fonts;
    if (SUCCEEDED(dwrite_factory_->GetSystemFontCollection(&sys_fonts, FALSE))) {
        if (FontFamilyExists(sys_fonts.Get(), L"Segoe UI Variable Display")) {
            ui_font_family_ = L"Segoe UI Variable Display";
        } else {
            ui_font_family_ = L"Segoe UI";
        }

        if (FontFamilyExists(sys_fonts.Get(), L"Cascadia Mono")) {
            mono_font_family_ = L"Cascadia Mono";
        } else {
            mono_font_family_ = L"Consolas";
        }
    }

    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,
                                nullptr,
                                CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wic_factory_)))) {
        return false;
    }

    return true;
}

void GraphicsDevice::Shutdown() {
    wic_factory_.Reset();
    dwrite_factory_.Reset();
    dcomp_device_.Reset();
    d2d_device_.Reset();
    d2d_factory_.Reset();
    dxgi_factory_.Reset();
    d3d_context_.Reset();
    d3d_device_.Reset();
}

HRESULT GraphicsDevice::CreateTextFormat(const wchar_t* family,
                                         float size_dip,
                                         DWRITE_FONT_WEIGHT weight,
                                         DWRITE_TEXT_ALIGNMENT h_align,
                                         DWRITE_PARAGRAPH_ALIGNMENT v_align,
                                         IDWriteTextFormat** out_format) const {
    if (!dwrite_factory_ || !out_format) {
        return E_POINTER;
    }
    ComPtr<IDWriteTextFormat> fmt;
    HRESULT hr = dwrite_factory_->CreateTextFormat(
        family,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        size_dip,
        L"en-US",
        &fmt);
    if (FAILED(hr)) {
        return hr;
    }
    fmt->SetTextAlignment(h_align);
    fmt->SetParagraphAlignment(v_align);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    *out_format = fmt.Detach();
    return S_OK;
}

bool WindowSurface::Initialize(GraphicsDevice& gfx,
                               HWND hwnd,
                               uint32_t width_px,
                               uint32_t height_px,
                               float dpi_scale) {
    Shutdown();

    gfx_ = &gfx;
    hwnd_ = hwnd;
    width_px_ = std::max(1u, width_px);
    height_px_ = std::max(1u, height_px);
    dpi_scale_ = std::max(0.5f, dpi_scale);

    if (FAILED(gfx_->D2DDevice()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2d_context_))) {
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 sc_desc = {};
    sc_desc.Width = width_px_;
    sc_desc.Height = height_px_;
    sc_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sc_desc.Stereo = FALSE;
    sc_desc.SampleDesc.Count = 1;
    sc_desc.SampleDesc.Quality = 0;
    sc_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc_desc.BufferCount = 2;
    sc_desc.Scaling = DXGI_SCALING_STRETCH;
    sc_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sc_desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    if (FAILED(gfx_->DXGIFactory()->CreateSwapChainForComposition(gfx_->D3DDevice(),
                                                                  &sc_desc,
                                                                  nullptr,
                                                                  &swap_chain_))) {
        Shutdown();
        return false;
    }

    if (!CreateTargetBitmap()) {
        Shutdown();
        return false;
    }

    if (FAILED(gfx_->DCompDevice()->CreateTargetForHwnd(hwnd_, TRUE, &dcomp_target_))) {
        Shutdown();
        return false;
    }

    if (FAILED(gfx_->DCompDevice()->CreateVisual(&dcomp_visual_))) {
        Shutdown();
        return false;
    }

    if (FAILED(dcomp_visual_->SetContent(swap_chain_.Get()))) {
        Shutdown();
        return false;
    }

    if (FAILED(dcomp_target_->SetRoot(dcomp_visual_.Get()))) {
        Shutdown();
        return false;
    }

    if (FAILED(gfx_->DCompDevice()->Commit())) {
        Shutdown();
        return false;
    }

    return true;
}

bool WindowSurface::CreateTargetBitmap() {
    ComPtr<IDXGISurface> surface;
    if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&surface)))) {
        return false;
    }

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * dpi_scale_,
        96.0f * dpi_scale_);

    if (FAILED(d2d_context_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target_bitmap_))) {
        return false;
    }

    d2d_context_->SetTarget(target_bitmap_.Get());
    d2d_context_->SetDpi(96.0f * dpi_scale_, 96.0f * dpi_scale_);
    d2d_context_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return true;
}

bool WindowSurface::Resize(uint32_t width_px, uint32_t height_px, float dpi_scale) {
    if (!swap_chain_ || !d2d_context_) {
        return false;
    }
    const uint32_t nw = std::max(1u, width_px);
    const uint32_t nh = std::max(1u, height_px);
    const float ndpi = std::max(0.5f, dpi_scale);

    if (nw == width_px_ && nh == height_px_ && ndpi == dpi_scale_) {
        return true;
    }

    width_px_ = nw;
    height_px_ = nh;
    dpi_scale_ = ndpi;

    d2d_context_->SetTarget(nullptr);
    target_bitmap_.Reset();

    if (FAILED(swap_chain_->ResizeBuffers(0, width_px_, height_px_, DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
        return false;
    }

    if (!CreateTargetBitmap()) {
        return false;
    }

    if (gfx_ && gfx_->DCompDevice()) {
        gfx_->DCompDevice()->Commit();
    }
    return true;
}

void WindowSurface::Shutdown() {
    if (d2d_context_) {
        d2d_context_->SetTarget(nullptr);
    }
    target_bitmap_.Reset();
    dcomp_visual_.Reset();
    dcomp_target_.Reset();
    swap_chain_.Reset();
    d2d_context_.Reset();
    gfx_ = nullptr;
    hwnd_ = nullptr;
}

ID2D1DeviceContext* WindowSurface::BeginDraw() {
    if (!IsValid()) {
        return nullptr;
    }
    d2d_context_->SetTarget(target_bitmap_.Get());
    d2d_context_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2d_context_->BeginDraw();
    d2d_context_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    return d2d_context_.Get();
}

bool WindowSurface::EndDraw() {
    if (!IsValid()) {
        return false;
    }
    HRESULT hr = d2d_context_->EndDraw();
    if (FAILED(hr)) {
        return false;
    }
    hr = swap_chain_->Present(0, 0);
    return SUCCEEDED(hr);
}

float GetWindowDpiScale(HWND hwnd) {
    UINT dpi = 96;
    if (hwnd) {
        dpi = GetDpiForWindow(hwnd);
    } else {
        dpi = GetDpiForSystem();
    }
    return dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
}

void DrawRoundedRectFill(ID2D1DeviceContext* ctx,
                         const D2D1_RECT_F& rect,
                         float radius,
                         D2D1_COLOR_F color) {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(ctx->CreateSolidColorBrush(color, &brush))) {
        return;
    }
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    ctx->FillRoundedRectangle(&rr, brush.Get());
}

void DrawRoundedRectStroke(ID2D1DeviceContext* ctx,
                           const D2D1_RECT_F& rect,
                           float radius,
                           D2D1_COLOR_F color,
                           float stroke_width) {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(ctx->CreateSolidColorBrush(color, &brush))) {
        return;
    }
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    ctx->DrawRoundedRectangle(&rr, brush.Get(), stroke_width);
}

void DrawGlassPanel(ID2D1DeviceContext* ctx,
                    const D2D1_RECT_F& rect,
                    float radius,
                    D2D1_COLOR_F fill,
                    D2D1_COLOR_F border) {
    D2D1_RECT_F inset = D2D1::RectF(rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f);
    DrawRoundedRectFill(ctx, inset, radius, fill);
    DrawRoundedRectStroke(ctx, inset, radius, border, 1.0f);
}

} // namespace kaishon
