#include <DKMaterial/MaterialEngine.h>

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>

#pragma comment(lib, "dwrite.lib")

namespace {

using Microsoft::WRL::ComPtr;
using namespace dk::material;

struct DemoState {
    MaterialSession session;
    MaterialKind kind = MaterialKind::DesktopAcrylic;
    bool dark = true;
    float blur = 26.f;

    ComPtr<ID2D1Factory> d2dFactory;
    ComPtr<IDWriteFactory> dwriteFactory;
    ComPtr<ID2D1HwndRenderTarget> renderTarget;
    ComPtr<IDWriteTextFormat> textFormat;
};

const wchar_t* kindName(MaterialKind k) noexcept {
    switch (k) {
    case MaterialKind::Solid: return L"0: Solid";
    case MaterialKind::Mica: return L"1: Mica";
    case MaterialKind::MicaAlt: return L"2: Mica Alt";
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
    gp.overlay = st.dark ? 28.f : 52.f;
    gp.saturation = 115.f;
    gp.brightness = 100.f;
    gp.systemLuminosity = 65.f;
    gp.cornerRadiusDip = 10.f;
    gp.blendPolicy = BlendPolicy::MultiLayerHost;
    gp.flags = st.dark ? kGlassFlagDark : kGlassFlagNone;
    if (st.kind == MaterialKind::PersistentAcrylic) {
        gp.flags |= kGlassFlagPersistent;
    }
    return gp;
}

void applyMaterial(HWND hwnd, DemoState& st) {
    const auto gp = buildParams(st);
    st.session.detach();
    st.session.attach(
        reinterpret_cast<std::uintptr_t>(hwnd),
        SurfaceRole::MainPanel,
        st.kind,
        gp);
    st.session.setVisible(true);
    st.session.sync();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void render(HWND hwnd, DemoState& st) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const UINT w = static_cast<UINT>(rc.right - rc.left);
    const UINT h = static_cast<UINT>(rc.bottom - rc.top);
    if (w == 0 || h == 0) return;

    if (!st.renderTarget) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
            hwnd, D2D1::SizeU(w, h));
        if (FAILED(st.d2dFactory->CreateHwndRenderTarget(rtProps, hwndProps, &st.renderTarget))) {
            return;
        }
    } else {
        st.renderTarget->Resize(D2D1::SizeU(w, h));
    }

    const auto res = st.session.queryResult();
    wchar_t text[512]{};
    std::swprintf(
        text,
        512,
        L"DKMaterial Win32 Demo\n"
        L"Mode: %ls\n"
        L"Backend: %ls (state=%u, fallback=%u, hr=0x%08X)\n"
        L"Theme: %ls | Blur: %.0f\n\n"
        L"Keys: [0-8] Mode | [D] Dark/Light | [ ] Blur | [Esc] Exit",
        kindName(st.kind),
        backendName(res.actual),
        res.state,
        res.fallbackReason,
        static_cast<unsigned>(res.hresult),
        st.dark ? L"Dark" : L"Light",
        st.blur);

    st.renderTarget->BeginDraw();
    st.renderTarget->Clear(st.dark
        ? D2D1::ColorF(0.08f, 0.09f, 0.12f, st.kind == MaterialKind::Solid ? 1.0f : 0.35f)
        : D2D1::ColorF(0.95f, 0.96f, 0.98f, st.kind == MaterialKind::Solid ? 1.0f : 0.45f));

    ComPtr<ID2D1SolidColorBrush> textBrush;
    st.renderTarget->CreateSolidColorBrush(
        st.dark ? D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f) : D2D1::ColorF(0.10f, 0.12f, 0.16f, 1.0f),
        &textBrush);
    if (textBrush && st.textFormat) {
        const D2D1_RECT_F layoutRect = D2D1::RectF(24.f, 24.f, static_cast<float>(w) - 24.f, static_cast<float>(h) - 24.f);
        st.renderTarget->DrawTextW(text, static_cast<UINT32>(wcslen(text)), st.textFormat.Get(), layoutRect, textBrush.Get());
    }
    if (st.renderTarget->EndDraw() == D2DERR_RECREATE_TARGET) {
        st.renderTarget.Reset();
    }
}

LRESULT CALLBACK demoWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<DemoState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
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
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, st.d2dFactory.GetAddressOf()))) {
        return 1;
    }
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
    wc.lpszClassName = L"DKMaterialWin32DemoWindow";
    if (!RegisterClassExW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED,
        wc.lpszClassName,
        L"DKMaterial Demo",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 560, 320,
        nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;

    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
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
