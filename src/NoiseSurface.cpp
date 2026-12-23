#include "MaterialInternal.h"
#include <d3d11.h>
#include <dxgi1_6.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace dk::material::detail {

namespace {

namespace abiComp = ABI::Windows::UI::Composition;
using PFN_D3D11CreateDeviceFn = HRESULT(WINAPI*)(
    IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
    ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

constexpr UINT kNoiseSize = 128; // power of two: makeNoisePixels() wraps with a mask

// d3d11.dll and dxgi.dll are loaded on demand so static-library consumers (e.g. Din's
// Rust build) do not need new import libraries just for the noise tile.
using PFN_CreateDXGIFactory1Fn = HRESULT(WINAPI*)(REFIID, void**);

// Only used when WARP is unavailable. On a hybrid laptop the default adapter can be the
// discrete GPU, which would then stay awake for the life of the process, so the
// minimum-power hardware adapter is tried before it.
Microsoft::WRL::ComPtr<IDXGIAdapter1> minimumPowerAdapter() noexcept {
    static PFN_CreateDXGIFactory1Fn createFactory = []() noexcept -> PFN_CreateDXGIFactory1Fn {
        HMODULE mod = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return mod ? reinterpret_cast<PFN_CreateDXGIFactory1Fn>(GetProcAddress(mod, "CreateDXGIFactory1")) : nullptr;
    }();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory;
    if (!createFactory || FAILED(createFactory(IID_PPV_ARGS(factory.GetAddressOf())))) return nullptr;
    for (UINT i = 0; i < 16; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_MINIMUM_POWER, IID_PPV_ARGS(adapter.GetAddressOf()))))
            break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) return adapter;
    }
    return nullptr;
}

// The device only uploads small images computed on the CPU; the system compositor does the
// blur and blending. A hardware device would load the whole GPU driver into the process
// (over 50 MB of private memory) for that, so WARP comes first, then the minimum-power
// adapter, then the default one.
HRESULT createD3DDevice(ID3D11Device** out) noexcept {
    static PFN_D3D11CreateDeviceFn create = []() noexcept -> PFN_D3D11CreateDeviceFn {
        HMODULE mod = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return mod ? reinterpret_cast<PFN_D3D11CreateDeviceFn>(GetProcAddress(mod, "D3D11CreateDevice")) : nullptr;
    }();
    if (!create) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                        D3D11_SDK_VERSION, out, nullptr, nullptr);
    if (FAILED(hr)) {
        if (auto adapter = minimumPowerAdapter()) {
            hr = create(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, nullptr, 0,
                        D3D11_SDK_VERSION, out, nullptr, nullptr);
        }
    }
    if (FAILED(hr)) {
        hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0,
                    D3D11_SDK_VERSION, out, nullptr, nullptr);
    }
    return hr;
}

std::vector<std::uint8_t> makeNoisePixels() {
    // Deterministic grey "blue" noise (premultiplied BGRA, opaque). Plain random pixels form
    // clumps several pixels wide that read as coarse grain, so each pass removes what a small
    // blur keeps and then ranks the pixels to restore a flat histogram. The blur wraps, so the
    // tile has no seams.
    constexpr int n = static_cast<int>(kNoiseSize);
    constexpr int count = n * n;
    constexpr int reach = 4;
    constexpr int passes = 4;
    float kernel[2 * reach + 1];
    float sum = 0.f;
    for (int i = -reach; i <= reach; ++i) {
        kernel[i + reach] = std::exp(-0.5f * static_cast<float>(i * i) / (1.5f * 1.5f));
        sum += kernel[i + reach];
    }
    for (float& k : kernel) k /= sum;

    std::vector<float> value(count), rows(count), low(count);
    std::vector<int> order(count);
    std::uint32_t state = 0x9E3779B9u;
    for (float& v : value) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        v = static_cast<float>(state >> 8) / 16777216.f;
    }
    for (int pass = 0; pass < passes; ++pass) {
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                float a = 0.f;
                for (int i = -reach; i <= reach; ++i) a += kernel[i + reach] * value[y * n + ((x + i) & (n - 1))];
                rows[y * n + x] = a;
            }
        }
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                float a = 0.f;
                for (int i = -reach; i <= reach; ++i) a += kernel[i + reach] * rows[((y + i) & (n - 1)) * n + x];
                low[y * n + x] = a;
            }
        }
        for (int i = 0; i < count; ++i) {
            value[i] -= low[i];
            order[i] = i;
        }
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return value[a] != value[b] ? value[a] < value[b] : a < b;
        });
        for (int i = 0; i < count; ++i) value[order[i]] = (static_cast<float>(i) + 0.5f) / count;
    }

    std::vector<std::uint8_t> px(static_cast<std::size_t>(count) * 4u);
    for (int i = 0; i < count; ++i) {
        const auto v = static_cast<std::uint8_t>(value[i] * 256.f);
        px[i * 4 + 0] = v;
        px[i * 4 + 1] = v;
        px[i * 4 + 2] = v;
        px[i * 4 + 3] = 255;
    }
    return px;
}

// The thread's device for the noise tile and the glass edge images. A D3D device costs
// several MB for as long as a surface made with it lives, so both share one.
comp::CompositionGraphicsDevice const& sharedGraphicsDevice(comp::Compositor const& compositor) {
    static thread_local comp::CompositionGraphicsDevice graphics{nullptr};
    if (!graphics) {
        Microsoft::WRL::ComPtr<ID3D11Device> d3d;
        winrt::check_hresult(createD3DDevice(&d3d));
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
        winrt::check_hresult(d3d.As(&dxgi));
        Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice;
        winrt::check_hresult(D2D1CreateDevice(dxgi.Get(), nullptr, &d2dDevice));
        winrt::check_hresult(compositor.as<abiComp::ICompositorInterop>()->CreateGraphicsDevice(
            d2dDevice.Get(),
            reinterpret_cast<abiComp::ICompositionGraphicsDevice**>(winrt::put_abi(graphics))));
    }
    return graphics;
}

comp::CompositionSurfaceBrush buildNoiseBrush(comp::Compositor const& compositor) {
    const auto graphics = sharedGraphicsDevice(compositor);
    auto surface = graphics.CreateDrawingSurface(
        {static_cast<float>(kNoiseSize), static_cast<float>(kNoiseSize)},
        winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
        winrt::Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);

    auto interop = surface.as<abiComp::ICompositionDrawingSurfaceInterop>();
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> dc;
    POINT offset{};
    winrt::check_hresult(interop->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext),
                                            reinterpret_cast<void**>(dc.GetAddressOf()), &offset));
    HRESULT drawHr = S_OK;
    {
        const auto pixels = makeNoisePixels();
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        drawHr = dc->CreateBitmap(D2D1::SizeU(kNoiseSize, kNoiseSize), pixels.data(), kNoiseSize * 4u, props, &bitmap);
        if (SUCCEEDED(drawHr)) {
            const D2D1_RECT_F dest = D2D1::RectF(
                static_cast<float>(offset.x), static_cast<float>(offset.y),
                static_cast<float>(offset.x + static_cast<LONG>(kNoiseSize)),
                static_cast<float>(offset.y + static_cast<LONG>(kNoiseSize)));
            dc->DrawBitmap(bitmap.Get(), dest);
        }
    }
    const HRESULT endHr = interop->EndDraw();
    winrt::check_hresult(drawHr);
    winrt::check_hresult(endHr);

    auto brush = compositor.CreateSurfaceBrush(surface);
    brush.Stretch(comp::CompositionStretch::None);
    return brush;
}

} // namespace

BevelShading bevelShading(bool dark, float intensity) noexcept {
    const float k = clampRange(intensity, 0.f, 200.f) / 100.f;
    BevelShading b{};
    b.rim = (dark ? 0.5f : 0.75f) * k;
    b.glow = (dark ? 0.12f : 0.18f) * k;
    b.darkLine = (dark ? 0.2f : 0.1f) * k;
    return b;
}

float bevelSideDepthPx(float radiusPx, float bevelPx) noexcept {
    // The band's inner outline is an arc of radius (r - band); at 45 degrees it lies
    // r - (r - band) / sqrt(2) from both sides. One more pixel keeps the share above 0 there.
    const float inner = (std::max)(0.f, radiusPx - bevelPx);
    return std::ceil((std::max)(bevelPx, radiusPx - inner * 0.70710678f) + 1.f);
}

comp::CompositionSurfaceBrush makeBevelShadeBrush(comp::Compositor const& compositor, UINT w, UINT h,
                                                  float radiusPx, float bevelPx, float lightAngleDeg,
                                                  const BevelShading& sh, int kind, int side) noexcept {
    static thread_local bool failed = false;
    if (failed || w == 0u || h == 0u || !(bevelPx > 0.f)) return nullptr;
    try {
        const auto graphics = sharedGraphicsDevice(compositor);
        constexpr float kPi = 3.14159265358979f;
        constexpr float kTiltScale = 1.4f;                // bevel slope at the outline (about 54 degrees)
        const float kEdgeFacing = 1.f - 1.f / std::sqrt(1.f + kTiltScale * kTiltScale);
        const float a = lightAngleDeg * kPi / 180.f;
        const float lx = std::sin(a), ly = -std::cos(a); // towards the light, screen y down

        // Side masks cover only that side's strip: left / right are depth x h, top / bottom w x depth.
        const float depth = bevelSideDepthPx((std::min)({radiusPx, w * 0.5f, h * 0.5f}), bevelPx);
        const UINT bandW = (std::min)(w, static_cast<UINT>(depth));
        const UINT bandH = (std::min)(h, static_cast<UINT>(depth));
        UINT rx0 = 0, ry0 = 0, rw = w, rh = h;
        if ((kind == 1 || kind == 3) && side >= 0) {
            if (side == 0 || side == 2) rw = bandW; else rh = bandH;
            if (side == 2) rx0 = w - bandW;
            if (side == 3) ry0 = h - bandH;
        }
        // kind 2 (the body's share): opaque everywhere except the band, 1 - the band mask.
        std::vector<std::uint8_t> px(static_cast<std::size_t>(rw) * rh * 4u, kind == 2 ? 255u : 0u);

        const float hw = static_cast<float>(w) * 0.5f, hh = static_cast<float>(h) * 0.5f;
        const float r = (std::min)({radiusPx, hw, hh});
        const float band = (std::min)(bevelPx, (std::min)(hw, hh));
        for (UINT y = ry0; y < ry0 + rh; ++y) {
            const float dy = static_cast<float>(y) + 0.5f - hh;
            const float py = std::fabs(dy);
            const bool rowInBand = py > hh - band - r - 1.f;
            for (UINT x = rx0; x < rx0 + rw; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - hw;
                const float pxv = std::fabs(dx);
                if (!rowInBand && pxv < hw - band - r - 1.f) continue; // flat middle: nothing
                const float qx = pxv - (hw - r), qy = py - (hh - r);
                const float ox = (std::max)(qx, 0.f), oy = (std::max)(qy, 0.f);
                const float olen = std::sqrt(ox * ox + oy * oy);
                const float inside = -(olen + (std::min)((std::max)(qx, qy), 0.f) - r);
                if (inside <= 0.f || inside >= band) continue;
                // The clip anti-aliases every layer on its own, and stacked half-covered pixels
                // add up to a hard, jagged outline: the outermost pixel is left to the body.
                if ((kind == 2 || kind == 3) && inside < 1.f) continue;
                const float t = inside / band;
                const float edgeFade = clampRange(inside, 0.f, 1.f); // the clip's anti-aliased first pixel
                std::uint8_t* p = &px[(static_cast<std::size_t>(y - ry0) * rw + (x - rx0)) * 4u];
                // Outward direction of the outline here.
                float nx = 0.f, ny = 0.f;
                if (qx > 0.f && qy > 0.f && olen > 0.f) {
                    nx = ox / olen; ny = oy / olen;
                } else if (qx > qy) {
                    nx = 1.f;
                } else {
                    ny = 1.f;
                }
                if (dx < 0.f) nx = -nx;
                if (dy < 0.f) ny = -ny;
                if (kind == 2) {
                    const auto v = static_cast<std::uint8_t>(
                        clampRange((1.f - std::pow(1.f - t, 1.3f)) * 255.f + 0.5f, 0.f, 255.f));
                    p[0] = p[1] = p[2] = p[3] = v;
                    continue;
                }
                if (kind == 1 || kind == 3) {
                    float m = kind == 3 ? 1.f : std::pow(1.f - t, 1.3f) * edgeFade;
                    if (side >= 0) {
                        // Share the corners smoothly: each side weighs (1 - its distance / depth)^2,
                        // so neighbouring sides cross-fade with no mitre line. The sides are stacked
                        // in order (left, top, right, bottom), so each takes its share of what is
                        // stacked so far: the lowest one is opaque and nothing below shows through.
                        const float fx = static_cast<float>(x) + 0.5f, fy = static_cast<float>(y) + 0.5f;
                        const float dist[4] = {fx, fy, static_cast<float>(w) - fx, static_cast<float>(h) - fy};
                        float wsum = 0.f, wside = 0.f;
                        for (int k = 0; k <= side; ++k) {
                            const float u = (std::max)(0.f, 1.f - dist[k] / depth);
                            wsum += u * u;
                            if (k == side) wside = u * u;
                        }
                        m *= wsum > 0.f ? wside / wsum : 0.f;
                    }
                    const auto v = static_cast<std::uint8_t>(clampRange(m * 255.f + 0.5f, 0.f, 255.f));
                    p[0] = p[1] = p[2] = p[3] = v;
                    continue;
                }
                const float facing = nx * lx + ny * ly;
                // Fresnel-like rim: 1 where the bevel is steepest (the outline), falling inwards.
                const float slope = kTiltScale * (1.f - t);
                const float nv = 1.f / std::sqrt(1.f + slope * slope);
                const float fresnel = std::pow(clampRange((1.f - nv) / kEdgeFacing, 0.f, 1.f), 2.2f);
                const float lit = (std::max)(0.f, facing);
                const float back = (std::max)(0.f, -facing);
                const float rim = clampRange(sh.rim * fresnel * (0.22f + 0.78f * lit + 0.4f * back * back), 0.f, 1.f);
                const float glow = clampRange(sh.glow * std::pow(1.f - t, 1.2f) * lit, 0.f, 1.f);
                const float dark = clampRange(sh.darkLine * back * clampRange(1.f - inside / 1.5f, 0.f, 1.f), 0.f, 1.f);
                // Dark line, then glow and rim (white) over it; premultiplied.
                float c = glow, al = glow + dark * (1.f - glow);
                c = rim + c * (1.f - rim);
                al = rim + al * (1.f - rim);
                c *= edgeFade;
                al *= edgeFade;
                const auto cv = static_cast<std::uint8_t>(clampRange(c * 255.f + 0.5f, 0.f, 255.f));
                p[0] = p[1] = p[2] = cv;
                p[3] = static_cast<std::uint8_t>(clampRange(al * 255.f + 0.5f, 0.f, 255.f));
            }
        }
        w = rw;
        h = rh;
        auto surface = graphics.CreateDrawingSurface(
            {static_cast<float>(w), static_cast<float>(h)},
            winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
            winrt::Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        auto interop = surface.as<abiComp::ICompositionDrawingSurfaceInterop>();
        Microsoft::WRL::ComPtr<ID2D1DeviceContext> dc;
        POINT offset{};
        winrt::check_hresult(interop->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext),
                                                reinterpret_cast<void**>(dc.GetAddressOf()), &offset));
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        HRESULT drawHr = dc->CreateBitmap(D2D1::SizeU(w, h), px.data(), w * 4u, props, &bitmap);
        if (SUCCEEDED(drawHr)) {
            dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            dc->DrawBitmap(bitmap.Get(), D2D1::RectF(static_cast<float>(offset.x), static_cast<float>(offset.y),
                                                     static_cast<float>(offset.x + static_cast<LONG>(w)),
                                                     static_cast<float>(offset.y + static_cast<LONG>(h))));
        }
        const HRESULT endHr = interop->EndDraw();
        winrt::check_hresult(drawHr);
        winrt::check_hresult(endHr);
        auto brush = compositor.CreateSurfaceBrush(surface);
        brush.Stretch(comp::CompositionStretch::None);
        return brush;
    } catch (...) {
        failed = true;
        return nullptr;
    }
}

comp::CompositionSurfaceBrush sharedNoiseBrush(comp::Compositor const& compositor) noexcept {
    static thread_local comp::CompositionSurfaceBrush cached{nullptr};
    static thread_local bool failed = false;
    if (cached || failed) return cached;
    try {
        cached = buildNoiseBrush(compositor);
    } catch (...) {
        failed = true;
        cached = nullptr;
    }
    return cached;
}

} // namespace dk::material::detail
