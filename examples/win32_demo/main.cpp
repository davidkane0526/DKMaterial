#include <DKMaterial/MaterialEngine.h>

#include <windows.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwrite.lib")

namespace {

using Microsoft::WRL::ComPtr;
using namespace dk::material;

struct DemoState {
    MaterialSession session;
    MaterialKind kind = MaterialKind::DesktopAcrylic;
    bool dark = true;
    float blur = 26.f;
    float cornerRadius = 12.f;
    UINT swapW = 0;
    UINT swapH = 0;

    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2dDevice;
    ComPtr<ID2D1DeviceContext> d2dContext;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID2D1Bitmap1> targetBitmap;
    ComPtr<IDCompositionDevice> dcompDevice;
    ComPtr<IDCompositionTarget> dcompTarget;
    ComPtr<IDCompositionVisual> dcompVisual;
    ComPtr<IDWriteFactory> dwriteFactory;
    ComPtr<IDWriteTextFormat> textFormat;
};

const wchar_t* kindName(MaterialKind k) noexcept {
    switch (k) {
    case MaterialKind::Solid: return L"0: Solid";
    case MaterialKind::Mica: return L"1: Mica (DWMSBT_MAINWINDOW)";
    case MaterialKind::MicaAlt: return L"2: Mica Alt (DWMSBT_TABBEDWINDOW)";
    case MaterialKind::DesktopAcrylic: return L"3: Desktop Acrylic";
    case MaterialKind::Aero: return L"4: Aero";
    case MaterialKind::GaussianBlur: return L"5: Gaussian Blur (Disabled)";
    case MaterialKind::LiquidGlass: return L"6: Optical Liquid Glass";
    case MaterialKind::AlphaTransparency: return L"7: Alpha Transparency";
    case MaterialKind::PersistentAcrylic: return L"8: Persistent Acrylic";
    default: return L"Unknown";
    }
}

const wchar_t* backendName(Backend b) noexcept {
    switch (b) {
    case Backend::Solid: return L"Solid";
    case Backend::DwmSystem: return L"DwmSystem";
    case Backend::CompositionGlass: return L"CompositionGlass";
    case Backend::OpticalGlass: return L"OpticalGlass";
    case Backend::AlphaSurface: return L"AlphaSurface";
    case Backend::LegacyAccent: return L"LegacyAccent";
    case Backend::LegacyAppSdk: return L"LegacyAppSdk";
    default: return L"Unknown";
    }
}

GlassParamsV1 buildParams(const DemoState& st) noexcept {
    GlassParamsV1 gp{};
    gp.rgb = st.dark ? 0x20242Cu : 0xF4F7FAu;
    gp.blur = st.blur;
    gp.tint = 16.f;
    gp.overlay = st.dark ? 24.f : 42.f;
    gp.saturation = 115.f;
    gp.brightness = 100.f;
    gp.systemLuminosity = 65.f;
    gp.cornerRadiusDip = st.cornerRadius;
    gp.blendPolicy = BlendPolicy::SingleLayerHost;
    gp.flags = st.dark ? kGlassFlagDark : kGlassFlagNone;
    if (st.kind == MaterialKind::PersistentAcrylic) {
        gp.flags |= kGlassFlagPersistent;
    }
    return gp;
}

bool createSwapChainTarget(DemoState& st, UINT w, UINT h, float dpi) {
    if (!st.swapChain || !st.d2dContext) return false;
    st.d2dContext->SetTarget(nullptr);
    st.targetBitmap.Reset();

    if (st.swapW != w || st.swapH != h) {
        if (FAILED(st.swapChain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0))) {
            return false;
        }
        st.swapW = w;
        st.swapH = h;
    }

    ComPtr<IDXGISurface> surface;
    if (FAILED(st.swapChain->GetBuffer(0, IID_PPV_ARGS(&surface)))) {
        return false;
    }
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi,
        dpi);
    if (FAILED(st.d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &st.targetBitmap))) {
        return false;
    }
    st.d2dContext->SetTarget(st.targetBitmap.Get());
    st.d2dContext->SetDpi(dpi, dpi);
    return true;
}

bool initGraphics(HWND hwnd, DemoState& st) {
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        nullptr, 0, D3D11_SDK_VERSION, &st.d3dDevice, nullptr, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            nullptr, 0, D3D11_SDK_VERSION, &st.d3dDevice, nullptr, nullptr);
        if (FAILED(hr)) return false;
    }
    if (FAILED(st.d3dDevice.As(&st.dxgiDevice))) return false;

    D2D1_FACTORY_OPTIONS d2dOpts{};
    if (FAILED(D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            __uuidof(ID2D1Factory1),
            &d2dOpts,
            reinterpret_cast<void**>(st.d2dFactory.GetAddressOf())))) {
        return false;
    }
    if (FAILED(st.d2dFactory->CreateDevice(st.dxgiDevice.Get(), &st.d2dDevice))) return false;
    if (FAILED(st.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &st.d2dContext))) return false;

    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> dxgiFactory;
    if (FAILED(st.dxgiDevice->GetAdapter(&adapter))) return false;
    if (FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) return false;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const UINT w = static_cast<UINT>(rc.right > rc.left ? rc.right - rc.left : 1);
    const UINT h = static_cast<UINT>(rc.bottom > rc.top ? rc.bottom - rc.top : 1);

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = w;
    scDesc.Height = h;
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(dxgiFactory->CreateSwapChainForComposition(
            st.dxgiDevice.Get(), &scDesc, nullptr, &st.swapChain))) {
        return false;
    }
    st.swapW = w;
    st.swapH = h;

    if (FAILED(DCompositionCreateDevice(
            st.dxgiDevice.Get(),
            __uuidof(IDCompositionDevice),
            reinterpret_cast<void**>(st.dcompDevice.GetAddressOf())))) {
        return false;
    }
    if (FAILED(st.dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &st.dcompTarget))) return false;
    if (FAILED(st.dcompDevice->CreateVisual(&st.dcompVisual))) return false;
    if (FAILED(st.dcompVisual->SetContent(st.swapChain.Get()))) return false;
    if (FAILED(st.dcompTarget->SetRoot(st.dcompVisual.Get()))) return false;
    if (FAILED(st.dcompDevice->Commit())) return false;

    const float dpi = static_cast<float>(GetDpiForWindow(hwnd) ? GetDpiForWindow(hwnd) : 96u);
    return createSwapChainTarget(st, w, h, dpi);
}

void applyMaterial(HWND hwnd, DemoState& st) {
    const BOOL darkMode = st.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
    const auto gp = buildParams(st);
    st.session.detach();
    st.session.attach(
        reinterpret_cast<std::uintptr_t>(hwnd),
        SurfaceRole::MainPanel,
        st.kind,
        gp);
    st.session.setVisible(true);
    st.session.sync();
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void render(HWND hwnd, DemoState& st) {
    if (!st.d2dContext || !st.swapChain) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const UINT w = static_cast<UINT>(rc.right - rc.left);
    const UINT h = static_cast<UINT>(rc.bottom - rc.top);
    if (w == 0 || h == 0) return;

    const UINT dpiU = GetDpiForWindow(hwnd);
    const float dpi = static_cast<float>(dpiU ? dpiU : 96u);
    const float scale = dpi / 96.f;

    if (!st.targetBitmap || st.swapW != w || st.swapH != h) {
        if (!createSwapChainTarget(st, w, h, dpi)) {
            return;
        }
    }

    const auto res = st.session.queryResult();
    wchar_t text[640]{};
    std::swprintf(
        text,
        640,
        L"DKMaterial Win32 Demo (Transparent DirectComposition Foreground)\n"
        L"Mode: %ls\n"
        L"Backend: %ls (state=%u, fallback=%u, hr=0x%08X)\n"
        L"Theme: %ls | Blur: %.0f | Corner: %.0f dip\n\n"
        L"Keys: [0-8] Mode | [D] Dark/Light | [ ] Blur | -/= Corner | [Esc] Exit",
        kindName(st.kind),
        backendName(res.actual),
        res.state,
        res.fallbackReason,
        static_cast<unsigned>(res.hresult),
        st.dark ? L"Dark" : L"Light",
        st.blur,
        st.cornerRadius);

    st.d2dContext->BeginDraw();
    if (st.kind == MaterialKind::Solid) {
        st.d2dContext->Clear(st.dark
            ? D2D1::ColorF(0.125f, 0.141f, 0.173f, 1.0f)
            : D2D1::ColorF(0.957f, 0.969f, 0.980f, 1.0f));
    } else if (st.kind == MaterialKind::AlphaTransparency) {
        st.d2dContext->Clear(st.dark
            ? D2D1::ColorF(0.08f, 0.10f, 0.14f, 0.35f)
            : D2D1::ColorF(0.95f, 0.96f, 0.98f, 0.35f));
    } else {
        // Clear to fully transparent so DWM Mica/MicaAlt and BackdropHost materials show unobstructed.
        st.d2dContext->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
    }

    ComPtr<ID2D1SolidColorBrush> textBrush;
    st.d2dContext->CreateSolidColorBrush(
        st.dark ? D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f) : D2D1::ColorF(0.10f, 0.12f, 0.16f, 1.0f),
        &textBrush);
    if (textBrush && st.textFormat) {
        const float dipW = static_cast<float>(w) / scale;
        const float dipH = static_cast<float>(h) / scale;
        const D2D1_RECT_F layoutRect = D2D1::RectF(24.f, 24.f, dipW - 24.f, dipH - 24.f);
        st.d2dContext->DrawTextW(text, static_cast<UINT32>(wcslen(text)), st.textFormat.Get(), layoutRect, textBrush.Get());
    }
    const HRESULT endHr = st.d2dContext->EndDraw();
    if (SUCCEEDED(endHr)) {
        st.swapChain->Present(1, 0);
        if (st.dcompDevice) {
            st.dcompDevice->Commit();
        }
    }
}

LRESULT CALLBACK demoWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<DemoState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        if (st) render(hwnd, *st);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        if (st) {
            const UINT w = LOWORD(lp);
            const UINT h = HIWORD(lp);
            const float dpi = static_cast<float>(GetDpiForWindow(hwnd));
            st->session.resize(w, h, dpi);
            st->session.sync();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (!st) break;
        if (wp == VK_ESCAPE) {
            DestroyWindow(hwnd);
            return 0;
        }
        if (wp >= '0' && wp <= '8') {
            st->kind = static_cast<MaterialKind>(wp - '0');
            applyMaterial(hwnd, *st);
            return 0;
        }
        if (wp == 'D') {
            st->dark = !st->dark;
            applyMaterial(hwnd, *st);
            return 0;
        }
        if (wp == VK_OEM_4) {
            st->blur = clampRange(st->blur - 4.f, 0.f, 100.f);
            st->session.update(buildParams(*st));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_OEM_6) {
            st->blur = clampRange(st->blur + 4.f, 0.f, 100.f);
            st->session.update(buildParams(*st));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_OEM_MINUS) {
            st->cornerRadius = clampRange(st->cornerRadius - 2.f, 0.f, 32.f);
            st->session.update(buildParams(*st));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_OEM_PLUS) {
            st->cornerRadius = clampRange(st->cornerRadius + 2.f, 0.f, 32.f);
            st->session.update(buildParams(*st));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_DESTROY:
        if (st) st->session.detach();
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int showCmd) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    DemoState st;
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(st.dwriteFactory.GetAddressOf())))) {
        return 1;
    }
    st.dwriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, 16.f, L"", &st.textFormat);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = demoWndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"DKMaterialWin32DemoWindow";
    if (!RegisterClassExW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP,
        wc.lpszClassName,
        L"DKMaterial Demo",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 640, 340,
        nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;

    if (!initGraphics(hwnd, st)) {
        DestroyWindow(hwnd);
        return 1;
    }

    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);
    applyMaterial(hwnd, st);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
