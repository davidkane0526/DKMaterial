#include "MaterialABI.h"
#include "MaterialCapabilities.h"
#include "MaterialEngine.h"
#include "MaterialParameters.h"

#include <windows.h>
#include <psapi.h>
#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>

using namespace dk::material;

namespace {

HWND createTestWindow() {
    static bool registered = false;
    const wchar_t* clsName = L"DKMaterialUnitTestWindow";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = clsName;
        RegisterClassExW(&wc);
        registered = true;
    }
    return CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        clsName,
        L"DKMaterial Test",
        WS_POPUP,
        10, 10, 320, 200,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

void testParametersAndBlendMath() {
    GlassParamsV1 p{};
    p.rgb = 0xFF112233u;
    p.blur = 150.f;
    p.tint = -5.f;
    p.overlay = 200.f;
    p.saturation = 250.f;
    p.brightness = -10.f;
    p.systemLuminosity = 120.f;
    p.cornerRadiusDip = -4.f;
    p.shadowStrength = 140.f;
    normalizeParams(p);

    assert(p.structSize == sizeof(GlassParamsV1));
    assert(p.abiVersion == 1u);
    assert(p.rgb == 0x00112233u);
    assert(p.blur == 100.f);
    assert(p.tint == 0.f);
    assert(p.overlay == 100.f);
    assert(p.saturation == 200.f);
    assert(p.brightness == 0.f);
    assert(p.systemLuminosity == 100.f);
    assert(p.cornerRadiusDip == 0.f);
    assert(p.shadowStrength == 100.f);

    // Daste multi-layer policy: main panel backdrop keeps overlay = 0, popup floors at 30
    assert(computeEffectiveOverlayPercent(SurfaceRole::MainPanel, BlendPolicy::DasteMultiLayer, 12) == 0);
    assert(computeEffectiveOverlayPercent(SurfaceRole::Dialog, BlendPolicy::DasteMultiLayer, 12) == 30);
    assert(computeEffectiveOverlayPercent(SurfaceRole::Dialog, BlendPolicy::DasteMultiLayer, 55) == 55);

    // DNest single-layer host retains exact overlay
    assert(computeEffectiveOverlayPercent(SurfaceRole::MainPanel, BlendPolicy::SingleLayerHost, 12) == 12);

    // Effective tint alpha math: 100 - (100 - 12)*(100 - 30)/100 = 100 - 61.6 = 39
    assert(computeEffectiveTintPercent(12, 0) == 12);
    assert(computeEffectiveTintPercent(12, 30) == 39);
    assert(computeTintAlphaByte(12, 0) == 31);  // (12*255+50)/100 = 31

    // Popup policy parity
    assert(resolvePopupMaterialKind(false, 3) == MaterialKind::Solid);
    assert(resolvePopupMaterialKind(true, 0) == MaterialKind::Solid);
    assert(resolvePopupMaterialKind(true, 5) == MaterialKind::Solid);
    assert(resolvePopupMaterialKind(true, 9) == MaterialKind::Solid);
    for (std::uint32_t m : {1u, 2u, 3u, 4u, 6u, 7u, 8u}) {
        assert(resolvePopupMaterialKind(true, m) == MaterialKind::PersistentAcrylic);
    }
    assert(resolvePopupOverlayAlpha(12, true) == 77u);
    assert(resolvePopupOverlayAlpha(12, false) == 194u);
}

void testAbiValidationAndLifecycle() {
    GlassParamsV1 badSize{};
    badSize.structSize = 4;
    assert(dkm_attach_v1(0, 0, 8, &badSize) != 0);

    HWND hwnd = createTestWindow();
    assert(hwnd != nullptr);
    const auto hwndVal = reinterpret_cast<std::uintptr_t>(hwnd);

    GlassParamsV1 badVer{};
    badVer.abiVersion = 99;
    assert(dkm_attach_v1(hwndVal, 0, 8, &badVer) == E_INVALIDARG);
    assert(dkm_update_v1(hwndVal, &badVer) == E_INVALIDARG);

    GlassParamsV1 valid{};
    valid.flags = kGlassFlagDark | kGlassFlagPersistent;
    assert(dkm_update_v1(hwndVal, &valid) == E_HANDLE);

    // GaussianBlur (5) must remain disabled
    {
        MaterialSession s;
        assert(!s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::GaussianBlur, valid));
    }

    // Attach PersistentAcrylic via C++ API and enforce single-engine-per-HWND rule
    {
        MaterialSession primary;
        const bool ok = primary.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::PersistentAcrylic, valid);
        if (isMaterialAllowed()) {
            assert(ok);
            assert(primary.active());
            assert(primary.refracting());
            assert(primary.hostHwnd() != 0u);
            assert(primary.queryResult().actual == Backend::CompositionGlass);

            MaterialSession duplicate;
            assert(!duplicate.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::PersistentAcrylic, valid));

            valid.blur = 18.f;
            valid.shadowStrength = 25.f;
            assert(primary.update(valid));
            assert(primary.setBubbleBeak(8.f, 1));
            primary.setOpacity(0.85f);
            primary.setVisible(true);
            primary.resize(320, 200, 96.f);
            primary.sync();
        }
        primary.detach();
        primary.detach(); // double-detach must be safe
        assert(!primary.active());
    }

    // OpticalGlass (mode 6)
    {
        MaterialSession optical;
        const bool ok = optical.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::LiquidGlass, valid);
        if (isMaterialAllowed()) {
            assert(ok);
            assert(optical.refracting());
            assert(optical.queryResult().actual == Backend::OpticalGlass);
        }
        optical.detach();
    }

    // C ABI attach/update/query/detach cycle
    {
        valid.shadowStrength = 0.f;
        const HRESULT hr = dkm_attach_v1(
            hwndVal,
            static_cast<std::uint32_t>(SurfaceRole::Dialog),
            static_cast<std::uint32_t>(MaterialKind::PersistentAcrylic),
            &valid);
        if (isMaterialAllowed()) {
            assert(hr == 0);
            MaterialResult res{};
            assert(dkm_query_result_v1(hwndVal, &res) == 0);
            assert(res.actual == Backend::CompositionGlass);
            assert(dkm_set_visible(hwndVal, 1) == 0);
            assert(dkm_set_opacity(hwndVal, 0.9f) == 0);
            assert(dkm_set_bubble_beak(hwndVal, 8.f, -1) == 0);
            assert(dkm_resize(hwndVal, 360, 240, 96.f) == 0);
            assert(dkm_sync(hwndVal) == 0);
            valid.blur = 20.f;
            assert(dkm_update_v1(hwndVal, &valid) == 0);
            (void)dkm_last_error();
        }
        dkm_detach(hwndVal);
        dkm_detach(hwndVal);
    }

    // DWM / SystemBackdrop modes (1, 2, 3)
    const auto caps = queryCapabilities();
    {
        MaterialSession dwmMica;
        EngineOptions opts{};
        opts.acrylicStrategy = DesktopAcrylicStrategy::DwmTransient;
        const bool ok = dwmMica.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::Mica, valid, opts);
        if (caps.systemBackdropSupported) {
            assert(ok);
            assert(dwmMica.queryResult().actual == Backend::DwmSystem);
        }
        dwmMica.detach();
    }

    DestroyWindow(hwnd);
}

void pumpMessages() noexcept {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void runStressSoakTest() {
    HWND hwnd = createTestWindow();
    assert(hwnd != nullptr);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    pumpMessages();
    const auto hwndVal = reinterpret_cast<std::uintptr_t>(hwnd);
    const bool allowed = isMaterialAllowed();

    GlassParamsV1 gp{};
    gp.rgb = 0x20242Cu;
    gp.flags = kGlassFlagDark | kGlassFlagPersistent;
    gp.cornerRadiusDip = 8.f;
    EngineOptions opts{};
    opts.acrylicStrategy = DesktopAcrylicStrategy::CalibratedComposition;

    // Warm-up once so OS DX/DComp singletons initialize before baseline handles/working-set are sampled
    {
        MaterialSession warm;
        warm.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::DesktopAcrylic, gp, opts);
        warm.setVisible(true);
        warm.sync();
        pumpMessages();
        warm.detach();
        pumpMessages();
    }

    const HANDLE self = GetCurrentProcess();
    const DWORD gdiBefore = GetGuiResources(self, GR_GDIOBJECTS);
    const DWORD userBefore = GetGuiResources(self, GR_USEROBJECTS);
    PROCESS_MEMORY_COUNTERS pmcBefore{};
    pmcBefore.cb = sizeof(pmcBefore);
    GetProcessMemoryInfo(self, &pmcBefore, sizeof(pmcBefore));

    // 1. 1000 show/hide cycles on persistent CompositionGlass + DesktopAcrylic
    {
        MaterialSession s;
        const bool ok = s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::DesktopAcrylic, gp, opts);
        if (allowed) assert(ok);
        for (int i = 0; i < 1000; ++i) {
            s.setVisible((i & 1) == 0);
            s.sync();
            if ((i & 31) == 0) pumpMessages();
        }
        s.detach();
        pumpMessages();
    }

    // 2. 100 material switches across all supported modes (including disabled ID 5)
    {
        const MaterialKind cycle[] = {
            MaterialKind::Solid,
            MaterialKind::Mica,
            MaterialKind::MicaAlt,
            MaterialKind::DesktopAcrylic,
            MaterialKind::Aero,
            MaterialKind::GaussianBlur,
            MaterialKind::LiquidGlass,
            MaterialKind::AlphaTransparency,
            MaterialKind::PersistentAcrylic
        };
        MaterialSession s;
        for (int i = 0; i < 100; ++i) {
            const MaterialKind kind = cycle[i % (sizeof(cycle) / sizeof(cycle[0]))];
            const EngineOptions cycleOpts = (kind == MaterialKind::DesktopAcrylic && (i % 2 == 1))
                ? EngineOptions{DesktopAcrylicStrategy::DwmTransient, true}
                : opts;
            const bool ok = s.attach(hwndVal, SurfaceRole::MainPanel, kind, gp, cycleOpts);
            if (kind == MaterialKind::GaussianBlur) {
                assert(!ok);
            } else if (allowed && kind != MaterialKind::Solid && kind != MaterialKind::AlphaTransparency) {
                assert(ok);
                s.setVisible(true);
                s.sync();
            }
            if ((i & 7) == 0) pumpMessages();
        }
        s.detach();
        pumpMessages();
    }

    // 3. 50 dark/light theme switches in place
    {
        MaterialSession s;
        const bool ok = s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::DesktopAcrylic, gp, opts);
        if (allowed) assert(ok);
        s.setVisible(true);
        for (int i = 0; i < 50; ++i) {
            if ((i & 1) == 0) {
                gp.flags |= kGlassFlagDark;
                gp.rgb = 0x20242Cu;
            } else {
                gp.flags &= ~kGlassFlagDark;
                gp.rgb = 0xF4F7FAu;
            }
            if (allowed) assert(s.update(gp));
            s.sync();
            if ((i & 7) == 0) pumpMessages();
        }
        s.detach();
        pumpMessages();
    }

    // Verify no lingering host/backdrop companion HWND owned by this process remains
    const DWORD selfPid = GetCurrentProcessId();
    HWND lingering = nullptr;
    for (HWND h = FindWindowExW(nullptr, nullptr, L"DKMaterial.BackdropHost", nullptr);
         h != nullptr;
         h = FindWindowExW(nullptr, h, L"DKMaterial.BackdropHost", nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == selfPid) {
            lingering = h;
            break;
        }
    }
    assert(lingering == nullptr);
    DestroyWindow(hwnd);
    pumpMessages();

    const DWORD gdiAfter = GetGuiResources(self, GR_GDIOBJECTS);
    const DWORD userAfter = GetGuiResources(self, GR_USEROBJECTS);
    PROCESS_MEMORY_COUNTERS pmcAfter{};
    pmcAfter.cb = sizeof(pmcAfter);
    GetProcessMemoryInfo(self, &pmcAfter, sizeof(pmcAfter));

    const long gdiDelta = static_cast<long>(gdiAfter) - static_cast<long>(gdiBefore);
    const long userDelta = static_cast<long>(userAfter) - static_cast<long>(userBefore);
    const double wsBeforeMb = static_cast<double>(pmcBefore.WorkingSetSize) / (1024.0 * 1024.0);
    const double wsAfterMb = static_cast<double>(pmcAfter.WorkingSetSize) / (1024.0 * 1024.0);

    std::cout << "DKMaterial stress soak passed | showHide=1000 modeSwitch=100 themeSwitch=50"
              << " GDI=" << gdiBefore << "->" << gdiAfter << " (delta=" << gdiDelta << ")"
              << " USER=" << userBefore << "->" << userAfter << " (delta=" << userDelta << ")"
              << " WS_MiB=" << wsBeforeMb << "->" << wsAfterMb << "\n";

    assert(gdiDelta <= 8);
    assert(userDelta <= 8);
}

} // namespace

int main(int argc, char** argv) {
    bool stress = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--stress") == 0) {
            stress = true;
        }
    }
    testParametersAndBlendMath();
    testAbiValidationAndLifecycle();
    if (stress) {
        runStressSoakTest();
    }
    const auto caps = queryCapabilities();
    std::cout << "DKMaterial test passed | OS build=" << caps.osBuild
              << " backdropAllowed=" << caps.backdropAllowed
              << " systemBackdropSupported=" << caps.systemBackdropSupported << "\n";
    return 0;
}
