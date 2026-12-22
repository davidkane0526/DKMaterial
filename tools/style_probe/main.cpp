// Glass style (1.3 preview) probe: measures glass over six backdrops (black, 50% grey,
// white / red, green, blue) - brightness for the grey row, chroma (max - min channel) for
// the colour row - for the 1.2 look, the 1.2 floor / ceiling and the new glass style.
// Temporary tool for the prototype branch; not part of the library build.
#include <DKMaterial/MaterialEngine.h>
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstdio>
#include <string>
#pragma comment(lib, "dwmapi.lib")
using namespace dk::material;
namespace dk::material::detail {
int lastRefractionState() noexcept;
std::wstring lastGlassToneError();
std::wstring lastRefractionLog();
}

namespace {
const COLORREF kCols[6] = {RGB(0, 0, 0), RGB(128, 128, 128), RGB(255, 255, 255),
                           RGB(220, 40, 50), RGB(40, 170, 70), RGB(50, 90, 230)};
constexpr int kW = 900, kH = 600;
LRESULT CALLBACK bgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        for (int i = 0; i < 6; ++i) {
            RECT r{(i % 3) * kW / 3, (i / 3) * kH / 2, (i % 3 + 1) * kW / 3, (i / 3 + 1) * kH / 2};
            HBRUSH b = CreateSolidBrush(kCols[i]);
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
LRESULT CALLBACK greyProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r{0, 0, kW, kH};
        HBRUSH b = CreateSolidBrush(RGB(128, 128, 128));
        FillRect(dc, &r, b);
        DeleteObject(b);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
LRESULT CALLBACK stripesProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        // Wide vertical bands (dark blue / white) and a red band across the top edge of the
        // glass, so the lens at the rim shows as bent lines.
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        for (int x = 0; x < kW; x += 60) {
            RECT r{x, 0, x + 60, kH};
            HBRUSH b = CreateSolidBrush((x / 60) % 2 ? RGB(250, 250, 250) : RGB(30, 50, 140));
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
        RECT band{0, 70, kW, 110};
        HBRUSH red = CreateSolidBrush(RGB(220, 40, 40));
        FillRect(dc, &band, red);
        DeleteObject(red);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
void pump(int ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) {
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        DwmFlush();
        Sleep(10);
    }
}
void sample(int cx, int cy, double out[3], int half = 20) {
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    const int n = half * 2;
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, n, n, screen, cx - half, cy - half, SRCCOPY | CAPTUREBLT);
    SelectObject(mem, old);
    const unsigned char* p = static_cast<const unsigned char*>(bits);
    double s[3] = {0, 0, 0};
    for (int i = 0; i < n * n; ++i) { s[0] += p[i * 4 + 2]; s[1] += p[i * 4 + 1]; s[2] += p[i * 4]; }
    for (int k = 0; k < 3; ++k) out[k] = s[k] / static_cast<double>(n * n);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
}
void saveBmp(const std::wstring& path) {
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = kW;
    bi.bmiHeader.biHeight = kH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, kW, kH, screen, 0, 0, SRCCOPY | CAPTUREBLT);
    SelectObject(mem, old);
    const DWORD stride = ((kW * 3 + 3) / 4) * 4, size = stride * kH;
    BITMAPFILEHEADER fh{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + size;
    if (FILE* f = _wfopen(path.c_str(), L"wb")) {
        fwrite(&fh, sizeof(fh), 1, f);
        fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
        fwrite(bits, size, 1, f);
        fclose(f);
    }
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
}
struct Scene {
    const wchar_t* name; MaterialKind kind; bool dark;
    int what;            // 0 = 1.2 params, 1 = 1.2 + tone, 2 = style
    float a = 0.f;       // tone floor / ceiling, or style thickness
    std::uint32_t flags = 0; // style flags
    const wchar_t* file = nullptr;
    std::uint32_t accentRgb = 0;
    float accent = 0.f;
    float fill = 0.f;
    float edgeDip = 0.f;
    float lightDeg = 315.f;
    bool stripes = false;
};
int luma(const double v[3]) { return static_cast<int>(0.299 * v[0] + 0.587 * v[1] + 0.114 * v[2] + 0.5); }
int chroma(const double v[3]) { return static_cast<int>((std::max)({v[0], v[1], v[2]}) - (std::min)({v[0], v[1], v[2]}) + 0.5); }
} // namespace

int wmain(int argc, wchar_t** argv) {
    const std::wstring outDir = argc > 1 ? argv[1] : L".";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW bg{sizeof(bg)}; bg.lpfnWndProc = bgProc; bg.hInstance = inst; bg.lpszClassName = L"StyleBg"; RegisterClassExW(&bg);
    WNDCLASSEXW ow{sizeof(ow)}; ow.lpfnWndProc = DefWindowProcW; ow.hInstance = inst; ow.lpszClassName = L"StyleOwner"; RegisterClassExW(&ow);
    HWND bgWnd = CreateWindowExW(WS_EX_TOOLWINDOW, bg.lpszClassName, L"bg", WS_POPUP | WS_VISIBLE, 0, 0, kW, kH, nullptr, nullptr, inst, nullptr);
    pump(500);
    auto measure = [&](const wchar_t* name, unsigned path) {
        double v[6][3];
        for (int i = 0; i < 6; ++i) sample(150 + (i % 3) * 300, 150 + (i / 3) * 300, v[i]);
        wprintf(L"%-30ls | path %u | L black %3d grey %3d white %3d | chroma red %3d green %3d blue %3d | grey (%3.0f,%3.0f,%3.0f) white (%3.0f,%3.0f,%3.0f) red (%3.0f,%3.0f,%3.0f)\n",
                name, path, luma(v[0]), luma(v[1]), luma(v[2]), chroma(v[3]), chroma(v[4]), chroma(v[5]),
                v[1][0], v[1][1], v[1][2], v[2][0], v[2][1], v[2][2], v[3][0], v[3][1], v[3][2]);
        fflush(stdout);
    };
    measure(L"backdrop", 0);
    const Scene scenes[] = {
        {L"light 1.2 m8", MaterialKind::PersistentAcrylic, false, 0, 0.f, 0, L"l_12"},
        {L"light 1.2 m8 floor 0.6", MaterialKind::PersistentAcrylic, false, 1, 0.6f, 0, L"l_12_floor"},
        {L"light 1.2 m3 lum80", MaterialKind::DesktopAcrylic, false, 0, 0.f, 0, L"l_12_m3"},
        {L"light style ultra thin", MaterialKind::PersistentAcrylic, false, 2, 0.f, 0, L"l_s0"},
        {L"light style thin", MaterialKind::PersistentAcrylic, false, 2, 1.f / 3.f, 0, L"l_s1"},
        {L"light style regular", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"l_s2"},
        {L"light style thick", MaterialKind::PersistentAcrylic, false, 2, 1.f, 0, L"l_s3"},
        {L"light style regular linear", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, kGlassStyleFlagLinear, L"l_s2_lin"},
        {L"light style regular m3", MaterialKind::DesktopAcrylic, false, 2, 2.f / 3.f, 0},
        {L"dark 1.2 m8", MaterialKind::PersistentAcrylic, true, 0, 0.f, 0, L"d_12"},
        {L"dark 1.2 m8 ceiling 0.45", MaterialKind::PersistentAcrylic, true, 1, 0.45f, 0, L"d_12_ceiling"},
        {L"dark style ultra thin", MaterialKind::PersistentAcrylic, true, 2, 0.f, 0, L"d_s0"},
        {L"dark style regular", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, L"d_s2"},
        {L"dark style thick", MaterialKind::PersistentAcrylic, true, 2, 1.f, 0, L"d_s3"},
        {L"dark style regular linear", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, kGlassStyleFlagLinear, L"d_s2_lin"},
        // Accent (demo swatches Indigo 2B3A67, Rose 5B2638, Teal 1A4A4F) at several strengths.
        {L"light indigo 0.3", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"l_ind30", 0x2B3A67u, 0.3f},
        {L"light indigo 0.6", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0x2B3A67u, 0.6f},
        {L"light indigo 0.8", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"l_ind80", 0x2B3A67u, 0.8f},
        {L"light indigo 1.0", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0x2B3A67u, 1.0f},
        {L"light rose 0.3", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0x5B2638u, 0.3f},
        {L"light rose 0.8", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0x5B2638u, 0.8f},
        {L"dark indigo 0.3", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, L"d_ind30", 0x2B3A67u, 0.3f},
        {L"dark indigo 0.6", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, nullptr, 0x2B3A67u, 0.6f},
        {L"dark indigo 0.8", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, L"d_ind80", 0x2B3A67u, 0.8f},
        {L"dark indigo 1.0", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, nullptr, 0x2B3A67u, 1.0f},
        {L"dark teal 0.3", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, nullptr, 0x1A4A4Fu, 0.3f},
        {L"dark teal 0.8", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, nullptr, 0x1A4A4Fu, 0.8f},
        // Card overlay: plain blur + the demo card colour (what == 3) vs the style + fill.
        {L"light blur + card only", MaterialKind::PersistentAcrylic, false, 3, 0.f, 0, L"l_card_only"},
        {L"light style regular + card", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"l_style_card", 0, 0.f, 1.f},
        {L"light style thin + card", MaterialKind::PersistentAcrylic, false, 2, 1.f / 3.f, 0, nullptr, 0, 0.f, 1.f},
        {L"dark blur + card only", MaterialKind::PersistentAcrylic, true, 3, 0.f, 0, L"d_card_only"},
        {L"dark style regular + card", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, L"d_style_card", 0, 0.f, 1.f},
        {L"dark style thin + card", MaterialKind::PersistentAcrylic, true, 2, 1.f / 3.f, 0, nullptr, 0, 0.f, 1.f},
        // Bevel edge on a flat grey backdrop (light from the top left unless noted).
        {L"edge light 4 dip", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"e_l4", 0, 0.f, 0.f, 4.f},
        {L"edge light 8 dip", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"e_l8", 0, 0.f, 0.f, 8.f},
        {L"edge light 14 dip", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"e_l14", 0, 0.f, 0.f, 14.f},
        {L"edge light 8 dip light 135", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"e_l8_135", 0, 0.f, 0.f, 8.f, 135.f},
        {L"edge 14 light from top", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0, 0.f, 0.f, 14.f, 0.f},
        {L"edge 14 light from right", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0, 0.f, 0.f, 14.f, 90.f},
        {L"edge 14 light from bottom", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0, 0.f, 0.f, 14.f, 180.f},
        {L"edge 14 light from left", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, nullptr, 0, 0.f, 0.f, 14.f, 270.f},
        {L"edge dark 8 dip", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, L"e_d8", 0, 0.f, 0.f, 8.f},
        {L"edge dark 14 dip", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, L"e_d14", 0, 0.f, 0.f, 14.f},
        {L"edge light 8 dip m3 1.2 look", MaterialKind::DesktopAcrylic, false, 0, 0.f, 0, L"e_l8_m3", 0, 0.f, 0.f, 8.f},
        // Refraction: style glass over bands, with and without the bevel.
        {L"refract light none", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"r_l0", 0, 0.f, 0.f, 0.f, 315.f, true},
        {L"refract light 14 dip", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"r_l14", 0, 0.f, 0.f, 14.f, 315.f, true},
        {L"refract light 24 dip", MaterialKind::PersistentAcrylic, false, 2, 2.f / 3.f, 0, L"r_l24", 0, 0.f, 0.f, 24.f, 315.f, true},
        {L"refract dark 14 dip", MaterialKind::PersistentAcrylic, true, 2, 2.f / 3.f, 0, L"r_d14", 0, 0.f, 0.f, 14.f, 315.f, true},
    };
    WNDCLASSEXW gc{sizeof(gc)}; gc.lpfnWndProc = greyProc; gc.hInstance = inst; gc.lpszClassName = L"StyleGrey"; RegisterClassExW(&gc);
    HWND greyWnd = nullptr;
    WNDCLASSEXW sw{sizeof(sw)}; sw.lpfnWndProc = stripesProc; sw.hInstance = inst; sw.lpszClassName = L"StyleStripes"; RegisterClassExW(&sw);
    HWND stripesWnd = nullptr;
    for (const auto& sc : scenes) {
        if (sc.stripes && !stripesWnd) {
            stripesWnd = CreateWindowExW(WS_EX_TOOLWINDOW, sw.lpszClassName, L"stripes", WS_POPUP | WS_VISIBLE, 0, 0, kW, kH, nullptr, nullptr, inst, nullptr);
            pump(400);
        }
        if (sc.edgeDip > 0.f && !greyWnd) {
            // Edge scenes: a flat 50 % grey backdrop so the lit and shaded sides compare.
            greyWnd = CreateWindowExW(WS_EX_TOOLWINDOW, gc.lpszClassName, L"grey", WS_POPUP | WS_VISIBLE, 0, 0, kW, kH, nullptr, nullptr, inst, nullptr);
            pump(400);
        }
        HWND owner = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, ow.lpszClassName, L"o",
                                     WS_POPUP, 30, 40, kW - 60, kH - 80, nullptr, nullptr, inst, nullptr);
        ShowWindow(owner, SW_SHOWNOACTIVATE);
        MaterialSession s;
        GlassParamsV1 p{};
        p.rgb = sc.dark ? 0x202020 : 0xF4F7FA; p.blur = 26; p.tint = 16; p.overlay = sc.dark ? 24.f : 42.f;
        p.saturation = 115; p.systemLuminosity = 80; p.cornerRadiusDip = 12;
        p.blendPolicy = BlendPolicy::SingleLayerHost;
        if (sc.dark) p.flags = kGlassFlagDark;
        if (sc.what == 3) {
            // Plain blurred backdrop with the demo's card colour on top, nothing else.
            p.rgb = sc.dark ? 0x131720u : 0xF6F8FCu;
            p.tint = sc.dark ? 62.f : 68.f;
            p.overlay = 0.f;
            p.saturation = 100.f;
        }
        if (sc.what == 1) {
            GlassToneV1 t{};
            if (sc.dark) t.ceiling = sc.a; else t.floor = sc.a;
            s.setGlassTone(t);
        } else if (sc.what == 2) {
            GlassStyleV1 st{};
            st.thickness = sc.a;
            st.flags = sc.flags;
            st.accentRgb = sc.accentRgb;
            st.accent = sc.accent;
            st.fill = sc.fill;
            s.setGlassStyle(st);
        }
        if (sc.edgeDip > 0.f) {
            GlassEdgeV1 e{};
            e.thicknessDip = sc.edgeDip;
            e.layers = 6;
            e.lightAngleDeg = sc.lightDeg;
            e.intensity = 100.f;
            s.setGlassEdge(e);
        }
        s.attach(reinterpret_cast<std::uintptr_t>(owner), SurfaceRole::MainPanel, sc.kind, p);
        s.setVisible(true); s.sync();
        pump(1500);
        if (sc.stripes) {
            measure(sc.name, s.glassStylePath());
            wprintf(L"%-30ls | refraction state %d (10s: 1 displacement, 2 lens, 3 band only; +1 animated; -1 refused) | tries %ls\n", sc.name,
                    detail::lastRefractionState(), detail::lastRefractionLog().c_str());
            fflush(stdout);
        } else if (sc.edgeDip > 0.f) {
            // Glass body is 30..870 x 40..560: sample just inside each side.
            double t[3], b[3], l[3], r[3], c[3];
            const int in = (std::max)(2, static_cast<int>(sc.edgeDip * 0.4f + 0.5f)); // mid band (96 dpi)
            sample(450, 40 + in, t, 2); sample(450, 560 - 1 - in, b, 2); sample(30 + in, 300, l, 2); sample(870 - 1 - in, 300, r, 2); sample(450, 300, c, 2);
            wprintf(L"%-30ls | edge top %3d bottom %3d left %3d right %3d centre %3d\n", sc.name, luma(t), luma(b), luma(l), luma(r), luma(c));
            fflush(stdout);
        } else {
            measure(sc.name, s.glassStylePath());
        }
        if (sc.file) saveBmp(outDir + L"\\" + sc.file + L".bmp");
        s.detach(); DestroyWindow(owner); pump(300);
    }
    if (stripesWnd) DestroyWindow(stripesWnd);
    if (greyWnd) DestroyWindow(greyWnd);
    DestroyWindow(bgWnd);
    return 0;
}
