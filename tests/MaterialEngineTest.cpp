#include "MaterialABI.h"
#include "MaterialCapabilities.h"
#include "MaterialEngine.h"
#include "MaterialParameters.h"
#include "../src/MaterialInternal.h"

#include <windows.h>
#include <psapi.h>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <thread>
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

// Window whose procedure calls back into the C ABI from the messages DKMaterial
// itself triggers (SetWindowPos / FRAMECHANGED during attach), like a host that
// follows the integration guide and syncs in WM_SIZE.
std::uintptr_t g_reentrantHwnd = 0;
int g_reentrantCalls = 0;

LRESULT CALLBACK reentrantWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if ((msg == WM_WINDOWPOSCHANGED || msg == WM_SIZE) && g_reentrantHwnd != 0) {
        ++g_reentrantCalls;
        (void)dkm_sync(g_reentrantHwnd);
        MaterialResult res{};
        (void)dkm_query_result_v1(g_reentrantHwnd, &res);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND createReentrantWindow() {
    static bool registered = false;
    const wchar_t* clsName = L"DKMaterialReentrantTestWindow";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = reentrantWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = clsName;
        RegisterClassExW(&wc);
        registered = true;
    }
    return CreateWindowExW(
        WS_EX_NOACTIVATE,
        clsName,
        L"DKMaterial Reentrant Test",
        WS_OVERLAPPEDWINDOW,
        40, 40, 360, 240,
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

bool approx(float a, float b) noexcept {
    return std::fabs(a - b) < 0.01f;
}

void testBrightnessAndCalibration() {
    using namespace dk::material::detail;

    // brightness -> Exposure (2^value gain), clamped to 25..200
    assert(approx(exposureForBrightness(100.f), 0.f));
    assert(approx(exposureForBrightness(200.f), 1.f));
    assert(approx(exposureForBrightness(50.f), -1.f));
    assert(approx(exposureForBrightness(0.f), -2.f));

    // Mode 3 calibration now scales the caller's settings instead of replacing them.
    GlassParamsV1 d{};
    d.flags = kGlassFlagDark;
    d.shadowStrength = 25.f;
    GlassParamsV1 c = calibrateDesktopAcrylicParams(d, SurfaceRole::MainPanel);
    assert(approx(c.blur, 34.f));         // default blur 26 -> the calibrated 34
    assert(approx(c.saturation, 116.f));  // dark boost
    assert(approx(c.brightness, 100.f));  // passes through
    assert(approx(c.shadowStrength, 25.f));
    assert(c.blendPolicy == BlendPolicy::MultiLayerHost);
    assert((c.flags & kGlassFlagInternalLuminosityLayer) != 0u);
    // Same luminosity layer as the 1.0 calibration: dark 65 -> 44.2% black.
    assert(approx(calibratedLuminosityOverlay(c), -0.442f));

    d.blur = 13.f;
    d.saturation = 50.f;
    d.brightness = 150.f;
    c = calibrateDesktopAcrylicParams(d, SurfaceRole::MainPanel);
    assert(approx(c.blur, 17.f));
    assert(approx(c.saturation, 58.f));
    assert(approx(c.brightness, 150.f));

    GlassParamsV1 l{};
    c = calibrateDesktopAcrylicParams(l, SurfaceRole::Dialog);
    assert(approx(c.saturation, 112.f));
    assert(c.blendPolicy == BlendPolicy::SingleLayerHost);
    assert(approx(calibratedLuminosityOverlay(c), 0.5015f)); // light 65 -> 50.15% white

    // The Exposure effect must be accepted by the system compositor; otherwise
    // brightness silently falls back to the old white/black layer.
    if (SUCCEEDED(ensureDispatcherQueue()) && isMaterialAllowed()) {
        using winrt::Windows::Graphics::Effects::IGraphicsEffectSource;
        auto compositor = sharedThreadCompositor();
        auto blurFx = makeGaussianBlurEffect(comp::CompositionEffectSourceParameter(L"Backdrop"), 10.f);
        auto satFx = makeSaturationEffect(blurFx.as<IGraphicsEffectSource>(), 1.f);
        auto expFx = makeExposureEffect(satFx.as<IGraphicsEffectSource>(), exposureForBrightness(150.f));
        bool exposureOk = false;
        try {
            auto factory = compositor.CreateEffectFactory(
                expFx,
                winrt::single_threaded_vector<winrt::hstring>(
                    {L"Blur.BlurAmount", L"Saturation.Saturation", L"Exposure.ExposureValue"}));
            auto brush = factory.CreateBrush();
            brush.Properties().InsertScalar(L"Exposure.ExposureValue", -1.f);
            exposureOk = true;
        } catch (...) {
        }
        std::cout << "Exposure effect supported=" << exposureOk << "\n";
        assert(exposureOk);
    }
}

void testParamSpecs() {
    constexpr std::uint32_t tinted = kParamColor | kParamTint | kParamOverlay;
    // Each material declares its own controls; nothing is shared by default.
    assert(materialParamSpec(MaterialKind::Solid).supported == kParamNone);
    assert(materialParamSpec(MaterialKind::GaussianBlur).supported == kParamNone);
    assert(materialParamSpec(MaterialKind::AlphaTransparency).supported == kParamNone);
    assert(materialParamSpec(MaterialKind::Mica).supported == (kParamDarkTheme | kParamCornerRadius));
    assert(materialParamSpec(MaterialKind::MicaAlt).backend == Backend::DwmSystem);
    assert(materialParamSpec(MaterialKind::Aero).supported == (tinted | kParamDarkTheme | kParamCornerRadius));

    const auto acrylic = materialParamSpec(MaterialKind::DesktopAcrylic);
    assert(acrylic.backend == Backend::CompositionGlass);
    assert((acrylic.supported & (kParamLuminosity | kParamDarkTheme | kParamBubbleBeak)) ==
           (kParamLuminosity | kParamDarkTheme | kParamBubbleBeak));
    const auto transient = materialParamSpec(MaterialKind::DesktopAcrylic, DesktopAcrylicStrategy::DwmTransient);
    assert(transient.backend == Backend::DwmSystem);
    assert((transient.supported & kParamBlur) == 0u);

    const auto persistent = materialParamSpec(MaterialKind::PersistentAcrylic);
    assert((persistent.supported & kParamLuminosity) == 0u);   // calibrated layer is mode 3 only
    assert((persistent.supported & kParamDarkTheme) == 0u);    // the flag changes nothing here
    assert((persistent.supported & kParamControlShapes) != 0u);

    const auto liquid = materialParamSpec(MaterialKind::LiquidGlass);
    assert((liquid.supported & kParamBubbleBeak) == 0u);
    assert((liquid.supported & kParamControlShapes) == 0u);
    assert((liquid.supported & kParamDarkTheme) != 0u);
    assert(approx(liquid.brightness.minValue, 25.f) && approx(liquid.brightness.maxValue, 200.f));
    assert(approx(liquid.blur.defaultValue, 26.f));

    // C ABI mirrors the C++ table
    DkmMaterialParamSpecV1 spec{};
    spec.structSize = sizeof(spec);
    assert(dkm_query_param_spec_v1(static_cast<std::uint32_t>(MaterialKind::PersistentAcrylic), &spec) == 0);
    assert(spec.supported == persistent.supported);
    assert(dkm_query_param_spec_v1(42u, &spec) == E_INVALIDARG);

    // In-window HostBackdrop: the same glass without the outer shadow.
    const auto host = backendParamSpec(MaterialKind::PersistentAcrylic, Backend::HostBackdrop);
    assert((host.supported & kParamShadow) == 0u);
    assert((host.supported & (kParamBlur | kParamControlShapes)) == (kParamBlur | kParamControlShapes));
    assert((backendParamSpec(MaterialKind::DesktopAcrylic, Backend::HostBackdrop).supported & kParamLuminosity) != 0u);
    // Solid fallback: colour, shape, shadow and opacity only.
    assert(backendParamSpec(MaterialKind::Solid, Backend::SolidColor).supported ==
           (kParamColor | kParamCornerRadius | kParamShadow | kParamOpacity));
}

// The three opt-in paths added in 1.1: the WinUI acrylic recipe in mode 3, the
// in-window HostBackdrop mode, and the opaque solid fallback.
void testAcrylicRecipeHostBackdropAndSolid() {
    HWND hwnd = createTestWindow();
    assert(hwnd != nullptr);
    const auto hwndVal = reinterpret_cast<std::uintptr_t>(hwnd);
    const auto caps = queryCapabilities();

    // Mode 3: the compositor must accept the recipe graph (blends, flood, composite, noise).
    {
        MaterialSession s;
        GlassParamsV1 p{};
        p.flags = kGlassFlagDark;
        const bool ok = s.attach(hwndVal, SurfaceRole::Menu, MaterialKind::DesktopAcrylic, p);
        if (caps.backdropAllowed) {
            assert(ok);
            assert(s.queryResult().actual == Backend::CompositionGlass);
            const auto recipe = detail::lastAcrylicRecipeState();
            std::cout << "Acrylic recipe requested=" << recipe.requested << " active=" << recipe.active
                      << " exposure=" << recipe.exposure << " noise=" << recipe.noise << "\n";
            assert(recipe.requested && recipe.active);
            // Light theme, other luminosity and brightness update the graph in place.
            p.flags = kGlassFlagNone;
            p.systemLuminosity = 90.f;
            p.brightness = 140.f;
            p.rgb = 0x3366CCu;
            assert(s.update(p));
            s.setVisible(true);
            s.sync();
        }
        s.detach();
    }

    // Mode 8 stays on the plain chain (no recipe).
    {
        MaterialSession s;
        GlassParamsV1 p{};
        if (s.attach(hwndVal, SurfaceRole::Menu, MaterialKind::PersistentAcrylic, p)) {
            assert(!detail::lastAcrylicRecipeState().requested);
        }
        s.detach();
    }

    // In-window HostBackdrop (opt-in): either it attaches without a companion window, or
    // it reports why it fell back to the companion window.
    for (const MaterialKind kind : {MaterialKind::PersistentAcrylic, MaterialKind::DesktopAcrylic}) {
        MaterialSession s;
        GlassParamsV1 p{};
        p.flags = kGlassFlagPreferHostBackdrop;
        p.shadowStrength = 30.f;
        const bool ok = s.attach(hwndVal, SurfaceRole::MainPanel, kind, p);
        if (caps.backdropAllowed) {
            assert(ok);
            const MaterialResult r = s.queryResult();
            std::cout << "HostBackdrop kind=" << static_cast<int>(kind) << " actual=" << static_cast<int>(r.actual)
                      << " fallback=" << r.fallbackReason << " hr=0x" << std::hex << r.hresult << std::dec << "\n";
            if (r.actual == Backend::HostBackdrop) {
                assert(r.state == 1u);
                assert(s.hostHwnd() == 0u);
                assert(s.refracting());
                assert((s.paramSpec().supported & kParamShadow) == 0u);
                assert(s.callableFromCurrentThread());
                p.blur = 12.f;
                p.flags |= kGlassFlagDark;
                assert(s.update(p));
                assert(s.setBubbleBeak(6.f, 1));
                s.setOpacity(0.9f);
                s.setVisible(true);
                s.resize(320, 200, 96.f);
                s.sync();
                s.setVisible(false);
                s.sync();
            } else {
                assert(r.actual == Backend::CompositionGlass);
                assert(r.state == 2u);
                assert(r.fallbackReason == static_cast<std::uint32_t>(FallbackReason::OsUnsupported) ||
                       r.fallbackReason == static_cast<std::uint32_t>(FallbackReason::CompositionFailed));
                assert(s.hostHwnd() != 0u);
            }
        }
        s.detach();
        assert(!s.active());
    }

    // Solid fallback with mode 0: an opaque companion fill; without the flag, nothing.
    {
        MaterialSession plain;
        GlassParamsV1 p{};
        assert(plain.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::Solid, p));
        assert(plain.queryResult().actual == Backend::Solid);
        assert(plain.hostHwnd() == 0u);
        plain.detach();

        MaterialSession solid;
        p.flags = kGlassFlagSolidFallback;
        p.rgb = 0x202020u;
        p.shadowStrength = 20.f;
        assert(solid.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::Solid, p));
        const MaterialResult r = solid.queryResult();
        assert(r.actual == Backend::SolidColor);
        assert(r.state == 1u);
        assert(solid.hostHwnd() != 0u);
        assert(!solid.refracting());
        assert(solid.paramSpec().supported == (kParamColor | kParamCornerRadius | kParamShadow | kParamOpacity));
        p.rgb = 0xF0F0F0u;
        p.cornerRadiusDip = 0.f;
        assert(solid.update(p));
        solid.setVisible(true);
        solid.sync();
        // Clearing the flag rebuilds the session as plain Solid (no companion window).
        p.flags = kGlassFlagNone;
        assert(solid.update(p));
        assert(solid.queryResult().actual == Backend::Solid);
        assert(solid.hostHwnd() == 0u);
        p.flags = kGlassFlagSolidFallback;
        assert(solid.update(p));
        assert(solid.queryResult().actual == Backend::SolidColor);
        solid.detach();

        // C ABI path
        assert(dkm_attach_v1(hwndVal, 0u, 0u, &p) == 0);
        MaterialResult cr{};
        assert(dkm_query_result_v1(hwndVal, &cr) == 0);
        assert(cr.actual == static_cast<Backend>(DKM_BACKEND_SOLID_COLOR));
        dkm_detach(hwndVal);
    }

    DestroyWindow(hwnd);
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

    // GaussianBlur (5) must remain disabled, out-of-range kinds/roles are rejected
    {
        MaterialSession s;
        assert(!s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::GaussianBlur, valid));
        assert(!s.attach(hwndVal, SurfaceRole::MainPanel, static_cast<MaterialKind>(9), valid));
        assert(!s.attach(hwndVal, static_cast<SurfaceRole>(6), MaterialKind::PersistentAcrylic, valid));
        assert(!s.active());
    }

    // Unknown windows report E_HANDLE through both the return value and dkm_last_error
    {
        const std::uintptr_t unknown = hwndVal + 0x10;
        assert(dkm_set_visible(unknown, 1) == E_HANDLE);
        assert(dkm_last_error() == E_HANDLE);
        std::uintptr_t host = 1;
        assert(dkm_query_host_hwnd(unknown, &host) == E_HANDLE);
        assert(host == 0);
        assert(dkm_query_host_hwnd(hwndVal, nullptr) == E_POINTER);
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
            valid.brightness = 150.f;
            assert(primary.update(valid));
            valid.brightness = 60.f;
            assert(primary.update(valid));
            valid.brightness = 100.f;
            assert(primary.setBubbleBeak(8.f, 1));
            primary.setOpacity(0.85f);
            primary.setVisible(true);
            primary.resize(320, 200, 96.f);
            primary.sync();

            // Square corners, client-area-only glass and a corner-radius change in place
            valid.cornerRadiusDip = 0.f;
            valid.flags |= kGlassFlagClientAreaOnly;
            assert(primary.update(valid));
            primary.sync();
            valid.cornerRadiusDip = 8.f;
            valid.flags &= ~kGlassFlagClientAreaOnly;
            assert(primary.update(valid));
            assert(primary.role() == SurfaceRole::MainPanel);
            assert(primary.kind() == MaterialKind::PersistentAcrylic);
            assert(primary.callableFromCurrentThread());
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
            assert(optical.paramSpec().backend == Backend::OpticalGlass);
            assert(!optical.setBubbleBeak(8.f, 1)); // not in its spec
        }
        optical.detach();
        assert(optical.paramSpec().supported == kParamNone);
    }

    // Through the C ABI an unsupported control reports E_NOTIMPL, not a generic failure.
    if (isMaterialAllowed()) {
        assert(dkm_attach_v1(hwndVal, 0u, static_cast<std::uint32_t>(MaterialKind::LiquidGlass), &valid) == 0);
        assert(dkm_set_bubble_beak(hwndVal, 8.f, 1) == E_NOTIMPL);
        dkm_detach(hwndVal);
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
            assert(dkm_last_error() == 0);

            std::uintptr_t host = 0;
            assert(dkm_query_host_hwnd(hwndVal, &host) == 0);
            assert(host != 0);

            DkmMaterialParamSpecV1 sessionSpec{};
            sessionSpec.structSize = sizeof(sessionSpec);
            assert(dkm_query_session_param_spec_v1(hwndVal, &sessionSpec) == 0);
            assert(sessionSpec.backend == Backend::CompositionGlass);
            assert((sessionSpec.supported & kParamBubbleBeak) != 0u);

            // Companion sessions are bound to the window's thread; reads stay allowed.
            HRESULT otherSync = S_OK;
            HRESULT otherLastError = S_OK;
            HRESULT otherQuery = E_FAIL;
            std::thread worker([&] {
                otherSync = dkm_sync(hwndVal);
                otherLastError = dkm_last_error();
                MaterialResult r{};
                otherQuery = dkm_query_result_v1(hwndVal, &r);
            });
            worker.join();
            assert(otherSync == RPC_E_WRONG_THREAD);
            assert(otherLastError == RPC_E_WRONG_THREAD);
            assert(otherQuery == 0);

            // Same kind but a new role must rebuild the session, not silently keep the old role.
            assert(dkm_attach_v1(
                       hwndVal,
                       static_cast<std::uint32_t>(SurfaceRole::MainPanel),
                       static_cast<std::uint32_t>(MaterialKind::PersistentAcrylic),
                       &valid) == 0);
            std::uintptr_t host2 = 0;
            assert(dkm_query_host_hwnd(hwndVal, &host2) == 0);
            assert(host2 != 0 && host2 != host);
            assert(!IsWindow(reinterpret_cast<HWND>(host)));

            // Same kind and role again: parameters update in place, the host window stays.
            valid.blur = 24.f;
            assert(dkm_attach_v1(
                       hwndVal,
                       static_cast<std::uint32_t>(SurfaceRole::MainPanel),
                       static_cast<std::uint32_t>(MaterialKind::PersistentAcrylic),
                       &valid) == 0);
            std::uintptr_t host3 = 0;
            assert(dkm_query_host_hwnd(hwndVal, &host3) == 0);
            assert(host3 == host2);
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

    // Re-entrant host: its window procedure calls dkm_* while DKMaterial is attaching
    // and moving the window. This used to re-lock the ABI mutex on the same thread.
    {
        HWND re = createReentrantWindow();
        assert(re != nullptr);
        ShowWindow(re, SW_SHOWNOACTIVATE);
        const auto reVal = reinterpret_cast<std::uintptr_t>(re);
        g_reentrantHwnd = reVal;
        g_reentrantCalls = 0;
        GlassParamsV1 rp{};
        rp.flags = kGlassFlagDark;
        for (std::uint32_t kind : {1u, 3u, 8u, 6u}) {
            const HRESULT hr = dkm_attach_v1(
                reVal, static_cast<std::uint32_t>(SurfaceRole::MainPanel), kind, &rp);
            if (isMaterialAllowed() && (kind != 1u || caps.systemBackdropSupported)) {
                assert(hr == 0);
            }
            SetWindowPos(re, nullptr, 60, 60, 400, 260, SWP_NOZORDER | SWP_NOACTIVATE);
            assert(dkm_sync(reVal) == 0 || FAILED(hr));
        }
        dkm_detach(reVal);
        g_reentrantHwnd = 0;
        assert(g_reentrantCalls > 0);
        DestroyWindow(re);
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

// Glass edge ("thickness", 1.2): defaults keep the 1.1 look, geometry, spec and C ABI.
void testGlassEdge() {
    // Defaults: mode 6 keeps the 1.1 two-stroke rim, everything else draws none.
    const GlassEdgeV1 liquidDefault = defaultGlassEdge(MaterialKind::LiquidGlass);
    assert(approx(liquidDefault.thicknessDip, kLegacyLiquidGlassEdgeDip) && liquidDefault.layers == 2u);
    assert(approx(liquidDefault.lightAngleDeg, 315.f) && approx(liquidDefault.intensity, 100.f));
    assert(defaultGlassEdge(MaterialKind::DesktopAcrylic).thicknessDip == 0.f);
    assert(defaultGlassEdge(MaterialKind::PersistentAcrylic).thicknessDip == 0.f);

    // The 1.1 rim, stroke for stroke: outer 1.25 dip centred at 0.625, inner 1.4 at 1.95.
    for (const float scale : {1.f, 1.5f, 2.f}) {
        detail::GlassEdgeStroke strokes[kMaxGlassEdgeLayers]{};
        const float radius = std::floor(14.f * scale + 0.5f);
        assert(detail::computeGlassEdgeStrokes(liquidDefault, scale, radius, 400.f, 300.f, strokes) == 2u);
        const float outer = (std::max)(1.f, 1.25f * scale);
        const float inner = (std::max)(1.f, 1.4f * scale);
        assert(std::fabs(strokes[0].width - outer) < 1e-4f && std::fabs(strokes[0].centerInset - outer * 0.5f) < 1e-4f);
        assert(std::fabs(strokes[1].width - inner) < 1e-4f && std::fabs(strokes[1].centerInset - (outer + inner * 0.5f)) < 1e-4f);
        assert(std::fabs(strokes[0].cornerRadius - (radius - outer * 0.5f)) < 1e-4f);
        assert(strokes[0].outer && !strokes[1].outer);
        assert(strokes[0].alphaScale == 1.f && strokes[1].alphaScale == 1.f);
    }
    // Four layers across 4 dip: the band fills the thickness and fades inwards.
    {
        GlassEdgeV1 e{};
        e.thicknessDip = 4.f;
        e.layers = 4u;
        detail::GlassEdgeStroke strokes[kMaxGlassEdgeLayers]{};
        assert(detail::computeGlassEdgeStrokes(e, 1.f, 8.f, 400.f, 300.f, strokes) == 4u);
        const float band = strokes[3].centerInset + strokes[3].width * 0.5f;
        assert(std::fabs(band - 4.f) < 1e-3f);
        assert(strokes[2].alphaScale < 1.f && strokes[3].alphaScale < strokes[2].alphaScale);
        // A window too small for the band gets fewer strokes, never crossing ones.
        assert(detail::computeGlassEdgeStrokes(e, 1.f, 0.f, 5.f, 5.f, strokes) < 4u);
        e.intensity = 0.f;
        assert(detail::computeGlassEdgeStrokes(e, 1.f, 8.f, 400.f, 300.f, strokes) == 0u);
    }
    // Light from the top left is the 1.1 diagonal; from the top it runs downwards.
    {
        float sx = 0.f, sy = 0.f, ex = 0.f, ey = 0.f;
        detail::glassEdgeGradientPoints(315.f, sx, sy, ex, ey);
        assert(approx(sx, 0.f) && approx(sy, 0.f) && approx(ex, 1.f) && approx(ey, 1.f));
        detail::glassEdgeGradientPoints(0.f, sx, sy, ex, ey);
        assert(approx(sx, 0.5f) && sy < 0.f && approx(ex, 0.5f) && ey > 1.f);
        detail::GlassEdgeStop stops[4]{};
        assert(detail::glassEdgeStops(true, false, 100.f, 1.f, stops) == 4u && stops[0].a == 235 && stops[3].a == 188);
        assert(detail::glassEdgeStops(false, true, 100.f, 1.f, stops) == 3u && stops[0].a == 48);
        assert(detail::glassEdgeStops(true, false, 200.f, 1.f, stops) == 4u && stops[0].a == 255);
    }
    // Normalisation.
    {
        GlassEdgeV1 e{};
        e.thicknessDip = 99.f;
        e.layers = 0u;
        e.lightAngleDeg = -45.f;
        e.intensity = 500.f;
        normalizeGlassEdge(e);
        assert(approx(e.thicknessDip, kMaxGlassEdgeDip) && e.layers == 1u);
        assert(approx(e.lightAngleDeg, 315.f) && approx(e.intensity, 200.f));
    }
    // Spec: the companion backends draw the edge, the system ones do not.
    {
        assert((materialParamSpec(MaterialKind::LiquidGlass).supported & kParamGlassEdge) != 0u);
        assert((materialParamSpec(MaterialKind::DesktopAcrylic).supported & kParamGlassEdge) != 0u);
        assert((materialParamSpec(MaterialKind::PersistentAcrylic).supported & kParamGlassEdge) != 0u);
        assert((materialParamSpec(MaterialKind::Mica).supported & kParamGlassEdge) == 0u);
        assert((backendParamSpec(MaterialKind::PersistentAcrylic, Backend::HostBackdrop).supported & kParamGlassEdge) != 0u);
        assert((backendParamSpec(MaterialKind::Solid, Backend::SolidColor).supported & kParamGlassEdge) == 0u);
        const auto spec = glassEdgeSpec(MaterialKind::LiquidGlass);
        assert(spec.supported == 1u && approx(spec.thickness.defaultValue, kLegacyLiquidGlassEdgeDip));
        assert(approx(spec.layers.maxValue, 8.f) && approx(spec.thickness.maxValue, 16.f));
        assert(glassEdgeSpec(MaterialKind::Aero).supported == 0u);
        DkmGlassEdgeSpecV1 cspec{};
        cspec.structSize = sizeof(cspec);
        assert(dkm_query_glass_edge_spec_v1(static_cast<std::uint32_t>(MaterialKind::DesktopAcrylic), &cspec) == 0);
        assert(cspec.supported == 1u && cspec.thickness.defaultValue == 0.f);
        cspec.structSize = 4;
        assert(dkm_query_glass_edge_spec_v1(6u, &cspec) == E_INVALIDARG);
    }

    HWND hwnd = createTestWindow();
    assert(hwnd != nullptr);
    const auto hwndVal = reinterpret_cast<std::uintptr_t>(hwnd);
    const auto caps = queryCapabilities();

    // C++ session: the edge belongs to the session and survives re-attach.
    {
        MaterialSession s;
        GlassEdgeV1 e{};
        e.thicknessDip = 6.f;
        e.layers = 4u;
        e.lightAngleDeg = 300.f;
        e.intensity = 120.f;
        assert(s.setGlassEdge(e));          // not attached yet: kept for attach
        assert(s.hasCustomGlassEdge());
        GlassParamsV1 p{};
        if (s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::LiquidGlass, p)) {
            assert(approx(s.glassEdge().thicknessDip, 6.f) && s.glassEdge().layers == 4u);
            assert(s.glassEdgeSpec().supported == 1u);
            s.setVisible(true);
            s.sync();
            for (float a = 0.f; a < 360.f; a += 15.f) { // light animation: points only
                e.lightAngleDeg = a;
                assert(s.setGlassEdge(e));
            }
            e.layers = 8u;
            e.thicknessDip = 12.f;
            assert(s.setGlassEdge(e));
            p.flags = kGlassFlagDark;
            assert(s.update(p));
            s.resetGlassEdge();
            assert(!s.hasCustomGlassEdge());
            assert(approx(s.glassEdge().thicknessDip, kLegacyLiquidGlassEdgeDip));
            assert(s.setGlassEdge(e));
            // Same session, other kind: the custom edge goes with it.
            if (s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::PersistentAcrylic, p)) {
                assert(approx(s.glassEdge().thicknessDip, 12.f) && s.glassEdge().layers == 8u);
            }
        } else {
            assert(!caps.backdropAllowed);
        }
        s.detach();
        assert(s.hasCustomGlassEdge());
    }

    // C ABI.
    {
        GlassParamsV1 p{};
        DkmGlassEdgeV1 e{};
        e.thicknessDip = 4.f;
        e.layers = 4u;
        assert(dkm_set_glass_edge_v1(hwndVal, &e) == E_HANDLE);
        if (dkm_attach_v1(hwndVal, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_LIQUID_GLASS, &p) == 0) {
            DkmGlassEdgeV1 q{};
            q.structSize = sizeof(q);
            assert(dkm_query_glass_edge_v1(hwndVal, &q) == 0 && q.layers == 2u);
            assert(dkm_set_glass_edge_v1(hwndVal, &e) == 0);
            assert(dkm_query_glass_edge_v1(hwndVal, &q) == 0 && q.layers == 4u && approx(q.thicknessDip, 4.f));
            DkmGlassEdgeV1 bad = e;
            bad.structSize = 8;
            assert(dkm_set_glass_edge_v1(hwndVal, &bad) == E_INVALIDARG);
            // Kind change re-creates the session; the edge stays.
            assert(dkm_attach_v1(hwndVal, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_PERSISTENT_ACRYLIC, &p) == 0);
            assert(dkm_query_glass_edge_v1(hwndVal, &q) == 0 && q.layers == 4u);
            // A backend without an edge keeps the value and says so.
            if (dkm_attach_v1(hwndVal, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_ALPHA_TRANSPARENCY, &p) == 0) {
                assert(dkm_set_glass_edge_v1(hwndVal, &e) == E_NOTIMPL);
                assert(dkm_query_glass_edge_v1(hwndVal, &q) == 0 && q.layers == 4u);
            }
            assert(dkm_attach_v1(hwndVal, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_LIQUID_GLASS, &p) == 0);
            assert(dkm_set_glass_edge_v1(hwndVal, nullptr) == 0); // back to the 1.1 rim
            assert(dkm_query_glass_edge_v1(hwndVal, &q) == 0 && q.layers == 2u);
            dkm_detach(hwndVal);
        } else {
            assert(!caps.backdropAllowed);
        }
    }
    DestroyWindow(hwnd);
    std::cout << "Glass edge tests passed\n";
}

// Outline and shadow (1.4): defaults, geometry, the priority over shadowStrength, C ABI.
void testElevation() {
    for (const MaterialKind kind : {MaterialKind::DesktopAcrylic, MaterialKind::PersistentAcrylic}) {
        for (const SurfaceRole role : {SurfaceRole::Menu, SurfaceRole::Dialog, SurfaceRole::Tooltip}) {
            assert(sameElevation(defaultElevation(kind, role, true), menuElevation(true)));
            assert(sameElevation(defaultElevation(kind, role, false), menuElevation(false)));
        }
        assert(sameElevation(defaultElevation(kind, SurfaceRole::MainPanel, true), ElevationV1{}));
    }
    assert(sameElevation(defaultElevation(MaterialKind::LiquidGlass, SurfaceRole::Menu, true), ElevationV1{}));
    assert(menuElevation(true).outlineOpacity == 20.f && menuElevation(false).outlineOpacity == 8.f);
    assert(menuElevation(true).shadowOpacity == 18.f && menuElevation(true).shadowBlurDip == 22.f);
    assert(menuElevation(true).flags == 0u && menuElevation(false).flags == kElevationOutlineOnGlass);

    ElevationV1 wild{};
    wild.outlineDip = 99.f;
    wild.outlineOpacity = -5.f;
    wild.shadowOpacity = 300.f;
    wild.shadowBlurDip = std::numeric_limits<float>::quiet_NaN();
    wild.shadowOffsetDip = 99.f;
    wild.flags = ~0u;
    normalizeElevation(wild);
    assert(wild.flags == kElevationOutlineOnGlass);
    assert(wild.outlineDip == 4.f && wild.outlineOpacity == 0.f && wild.shadowOpacity == 100.f);
    assert(wild.shadowBlurDip == 0.f && wild.shadowOffsetDip == 32.f);

    // The outline is whole pixels: 1 dip is 2 px at 150 %, as on a Windows menu.
    const ElevationV1 menu = menuElevation(true);
    assert(detail::elevationOutlinePx(menu, 1.f, 200.f, 200.f) == 1);
    assert(detail::elevationOutlinePx(menu, 1.5f, 200.f, 200.f) == 2);
    assert(detail::elevationOutlinePx(menu, 2.f, 200.f, 200.f) == 2);
    assert(detail::elevationOutlinePx(menu, 2.f, 200.f, 6.f) == 0);
    assert(detail::elevationOutlinePx(ElevationV1{}, 1.f, 200.f, 200.f) == 0);

    // shadowStrength keeps its 1.0 numbers.
    const auto legacy = detail::ShadowSpec::fromStrength(100.f);
    assert(legacy.alpha == 96u && approx(legacy.blurDip, 26.f) && approx(legacy.offsetDip, 6.f) && legacy.padDip == 32.f);
    assert(!detail::ShadowSpec::fromStrength(0.f).on() && !detail::ShadowSpec::fromElevation(ElevationV1{}).on());
    assert(detail::ShadowSpec::fromElevation(menu).alpha == 46u);

    assert((materialParamSpec(MaterialKind::PersistentAcrylic).supported & kParamElevation) != 0u);
    assert((materialParamSpec(MaterialKind::Mica).supported & kParamElevation) == 0u);

    HWND hwnd = createTestWindow();
    assert(hwnd != nullptr);
    const auto hwndVal = reinterpret_cast<std::uintptr_t>(hwnd);
    const auto caps = queryCapabilities();
    const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.f;
    // How far the companion window reaches past the owner = the room for the shadow.
    const auto padOf = [&](const MaterialSession& s) {
        RECT host{}, own{};
        GetWindowRect(reinterpret_cast<HWND>(s.hostHwnd()), &host);
        // This process is not DPI aware: only the DWM frame is in the engine's coordinates.
        assert(detail::getVisibleWindowRect(hwnd, own));
        return static_cast<int>(own.left - host.left);
    };
    const auto px = [&](float dip) { return static_cast<int>(std::floor(dip * scale + 0.5f)); };
    {
        MaterialSession s;
        GlassParamsV1 p{};
        if (s.attach(hwndVal, SurfaceRole::Menu, MaterialKind::PersistentAcrylic, p)) {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            s.setVisible(true);
            s.sync();
            assert(!s.hasCustomElevation() && sameElevation(s.elevation(), menuElevation(false)));
            assert(padOf(s) == px(24.f)); // default light shadow: 13 blur + 10 offset + 1
            p.flags = kGlassFlagDark;     // the default follows the theme
            assert(s.update(p) && sameElevation(s.elevation(), menuElevation(true)));
            assert(padOf(s) == px(31.f)); // 22 + 8 + 1
            p.shadowStrength = 40.f;      // the one-knob shadow replaces the default one ...
            assert(s.update(p) && padOf(s) == px(32.f));
            assert(s.setElevation(ElevationV1{})); // ... and an elevation set here replaces both
            assert(s.hasCustomElevation() && padOf(s) == 0);
            assert(s.setBubbleBeak(6.f, 1)); // the outline follows the bubble shape
            assert(s.setElevation(menuElevation(true)) && s.lastHResult() == S_OK);
            assert(s.setBubbleBeak(0.f, 0));
            // The custom value survives a re-attach, the default comes back on reset.
            assert(s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::LiquidGlass, p));
            assert(sameElevation(s.elevation(), menuElevation(true)));
            s.resetElevation();
            assert(sameElevation(s.elevation(), ElevationV1{}));
        } else {
            assert(!caps.backdropAllowed);
        }
        s.detach();
    }
    {
        GlassParamsV1 p{};
        DkmElevationV1 e = menuElevation(true);
        assert(dkm_set_elevation_v1(hwndVal, &e) == E_HANDLE);
        if (dkm_attach_v1(hwndVal, DKM_ROLE_MENU, DKM_MATERIAL_PERSISTENT_ACRYLIC, &p) == 0) {
            DkmElevationV1 q{};
            assert(dkm_query_elevation_v1(hwndVal, &q) == 0 && sameElevation(q, menuElevation(false)));
            e.shadowOffsetDip = 3.f;
            assert(dkm_set_elevation_v1(hwndVal, &e) == 0);
            assert(dkm_attach_v1(hwndVal, DKM_ROLE_MENU, DKM_MATERIAL_DESKTOP_ACRYLIC, &p) == 0);
            assert(dkm_query_elevation_v1(hwndVal, &q) == 0 && approx(q.shadowOffsetDip, 3.f));
            assert(dkm_set_elevation_v1(hwndVal, nullptr) == 0);
            assert(dkm_query_elevation_v1(hwndVal, &q) == 0 && sameElevation(q, menuElevation(false)));
            e.structSize = 8;
            assert(dkm_set_elevation_v1(hwndVal, &e) == E_INVALIDARG);
            dkm_detach(hwndVal);
        } else {
            assert(!caps.backdropAllowed);
        }
    }
    DestroyWindow(hwnd);
    std::cout << "Elevation tests passed\n";
}

void testGlassTone() {
    // Normalisation.
    {
        GlassToneV1 t{};
        assert(!glassToneOn(t) && approx(t.exponent, kDefaultGlassToneExponent));
        static_assert(sizeof(GlassToneV1) == 20, "GlassToneV1 layout");
        t.floor = 2.f;
        t.ceiling = 0.05f;
        t.exponent = 0.1f;
        normalizeGlassTone(t);
        assert(approx(t.floor, kMaxGlassToneFloor) && approx(t.ceiling, kMinGlassToneCeiling) && approx(t.exponent, 0.5f));
        t.floor = std::numeric_limits<float>::quiet_NaN();
        t.ceiling = std::numeric_limits<float>::quiet_NaN();
        t.exponent = std::numeric_limits<float>::quiet_NaN();
        normalizeGlassTone(t);
        assert(t.floor == 0.f && t.ceiling == 0.f && approx(t.exponent, kDefaultGlassToneExponent));
        t.ceiling = -1.f;
        normalizeGlassTone(t);
        assert(t.ceiling == 0.f);
        GlassToneV1 a{}, b{};
        b.exponent = 0.6f; // exponent is irrelevant while off
        assert(sameGlassTone(a, b));
        a.ceiling = b.ceiling = 0.3f;
        assert(!sameGlassTone(a, b));
        assert(glassToneOn(a) && glassToneActive(a, true) && !glassToneActive(a, false));
    }
    // Curve maths. Light: L' = offset + amplitude * L ^ e; dark: L' = offset + amplitude * (1 - L) ^ e.
    {
        GlassToneV1 off{};
        auto c = detail::glassToneCurve(off, false, 1.f, 0.2f);
        assert(!c.active && c.amplitude == 1.f && c.offset == 0.f && c.exponent == 1.f);

        GlassToneV1 t{};
        t.floor = 0.78f;
        t.ceiling = 0.3f;
        t.exponent = 0.75f;
        // Nothing on top (mode 3): black -> floor, white -> white.
        c = detail::glassToneCurve(t, false, 0.f, 0.f);
        assert(c.active && !c.dark && approx(c.offset, 0.78f) && approx(c.offset + c.amplitude, 1.f) && approx(c.exponent, 0.75f));
        assert(approx(c.saturation, 4.f)); // 1 / 0.22, capped at 4
        // Dark (the curve runs on 1 - x): white (0) -> ceiling, black (1) -> 0.
        c = detail::glassToneCurve(t, true, 0.f, 0.f);
        assert(c.active && c.dark && approx(c.offset, 0.3f) && approx(c.offset + c.amplitude, 0.f));
        assert(std::fabs(c.saturation - 1.f / 0.3f) < 1e-3f);
        assert(approx(detail::glassToneCurve(off, true, 0.f, 0.f).saturation, 1.f));
        // White tint at 20 % on top (mode 8, light): the result over black is the floor.
        c = detail::glassToneCurve(t, false, 1.f, 0.2f);
        assert(std::fabs(0.8f * c.offset + 0.2f - 0.78f) < 1e-4f);
        assert(std::fabs(0.8f * (c.offset + c.amplitude) + 0.2f - 1.f) < 1e-4f);
        // Dark tint at 30 % (luma 0.1) on top (mode 8, dark): the result over white is the ceiling.
        c = detail::glassToneCurve(t, true, 0.1f, 0.3f);
        assert(std::fabs(0.7f * c.offset + 0.3f * 0.1f - 0.3f) < 1e-4f);
        // A tint that already passes the target cannot be undone: the end stays at the target.
        c = detail::glassToneCurve(t, false, 0.f, 0.2f);
        assert(approx(c.offset, 0.78f));
        c = detail::glassToneCurve(t, true, 1.f, 0.5f);
        assert(approx(c.offset, 0.3f));
        // Only the theme's own value counts.
        GlassToneV1 floorOnly{};
        floorOnly.floor = 0.5f;
        assert(!detail::glassToneCurve(floorOnly, true, 0.f, 0.f).active);
    }
    // Specs: modes 3 and 8 on CompositionGlass / HostBackdrop, not mode 6 or Solid.
    assert((backendParamSpec(MaterialKind::DesktopAcrylic, Backend::CompositionGlass).supported & kParamGlassTone) != 0u);
    assert((backendParamSpec(MaterialKind::PersistentAcrylic, Backend::CompositionGlass).supported & kParamGlassTone) != 0u);
    assert((backendParamSpec(MaterialKind::PersistentAcrylic, Backend::HostBackdrop).supported & kParamGlassTone) != 0u);
    assert((backendParamSpec(MaterialKind::LiquidGlass, Backend::OpticalGlass).supported & kParamGlassTone) == 0u);
    assert((backendParamSpec(MaterialKind::Solid, Backend::SolidColor).supported & kParamGlassTone) == 0u);

    HWND hwnd = createTestWindow();
    assert(hwnd != nullptr);
    const auto hwndVal = reinterpret_cast<std::uintptr_t>(hwnd);
    const auto caps = queryCapabilities();
    GlassToneV1 tone{};
    tone.floor = 0.78f;
    tone.exponent = 0.75f;

    tone.ceiling = 0.3f;

    // C++ session: the compositor must accept the tone in both glass graphs and themes.
    for (const MaterialKind kind : {MaterialKind::DesktopAcrylic, MaterialKind::PersistentAcrylic}) {
        MaterialSession s;
        assert(s.setGlassTone(tone)); // before attach: kept
        GlassParamsV1 p{};
        if (s.attach(hwndVal, SurfaceRole::MainPanel, kind, p)) {
            auto r = detail::lastAcrylicRecipeState();
            std::cout << "Glass tone kind=" << static_cast<int>(kind) << " tone=" << r.tone
                      << " acrylic=" << r.active << std::endl;
            {
                const auto err = detail::lastGlassToneError();
                std::cout << "Glass tone error: " << std::string(err.begin(), err.end()) << std::endl;
            }
            assert(r.tone == 1);
            assert(approx(s.glassTone().floor, 0.78f) && approx(s.glassTone().ceiling, 0.3f));
            s.setVisible(true);
            s.sync();
            tone.floor = 0.6f; // in place
            assert(s.setGlassTone(tone));
            p.flags = kGlassFlagDark; // dark theme: the ceiling curve
            assert(s.update(p));
            std::cout << "Glass tone dark kind=" << static_cast<int>(kind) << " tone=" << detail::lastAcrylicRecipeState().tone << "\n";
            assert(detail::lastAcrylicRecipeState().tone == 2);
            GlassToneV1 floorOnly = tone;
            floorOnly.ceiling = 0.f; // dark without a ceiling: no curve
            assert(s.setGlassTone(floorOnly));
            assert(detail::lastAcrylicRecipeState().tone == 0);
            p.flags = kGlassFlagNone;
            assert(s.update(p));
            assert(detail::lastAcrylicRecipeState().tone == 1);
            assert(s.setGlassTone(GlassToneV1{})); // off: the 1.1 graph
            assert(detail::lastAcrylicRecipeState().tone == 0);
            tone.floor = 0.78f;
            assert(s.setGlassTone(tone));
        } else {
            assert(!caps.backdropAllowed);
        }
        s.detach();
        assert(approx(s.glassTone().floor, 0.78f));
    }
    // Mode 6 has no tone.
    {
        MaterialSession s;
        GlassParamsV1 p{};
        if (s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::LiquidGlass, p)) {
            assert(!s.setGlassTone(tone));
            assert(detail::getLastError() == E_NOTIMPL);
            assert(approx(s.glassTone().floor, 0.78f)); // kept
        }
        s.detach();
    }

    // C ABI.
    {
        GlassParamsV1 p{};
        DkmGlassToneV1 t{};
        t.structSize = sizeof(t);
        t.abiVersion = DKM_ABI_VERSION_1;
        t.floor = 0.7f;
        t.exponent = 0.8f;
        assert(dkm_set_glass_tone_v1(hwndVal, &t) == E_HANDLE);
        if (dkm_attach_v1(hwndVal, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_DESKTOP_ACRYLIC, &p) == 0) {
            DkmGlassToneV1 q{};
            q.structSize = sizeof(q);
            assert(dkm_query_glass_tone_v1(hwndVal, &q) == 0 && q.floor == 0.f);
            assert(dkm_set_glass_tone_v1(hwndVal, &t) == 0);
            assert(dkm_query_glass_tone_v1(hwndVal, &q) == 0 && approx(q.floor, 0.7f) && approx(q.exponent, 0.8f));
            DkmGlassToneV1 bad = t;
            bad.structSize = 8;
            assert(dkm_set_glass_tone_v1(hwndVal, &bad) == E_INVALIDARG);
            // Kind change re-creates the session; the tone stays.
            assert(dkm_attach_v1(hwndVal, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_PERSISTENT_ACRYLIC, &p) == 0);
            assert(dkm_query_glass_tone_v1(hwndVal, &q) == 0 && approx(q.floor, 0.7f));
            assert(detail::lastAcrylicRecipeState().tone == 1);
            if (dkm_attach_v1(hwndVal, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_LIQUID_GLASS, &p) == 0) {
                assert(dkm_set_glass_tone_v1(hwndVal, &t) == E_NOTIMPL);
            }
            assert(dkm_set_glass_tone_v1(hwndVal, nullptr) == 0 || dkm_last_error() == E_NOTIMPL);
            assert(dkm_query_glass_tone_v1(hwndVal, &q) == 0 && q.floor == 0.f);
            dkm_detach(hwndVal);
        } else {
            assert(!caps.backdropAllowed);
        }
    }
    DestroyWindow(hwnd);
    std::cout << "Glass tone tests passed\n";
}

} // namespace

void testGlassStyle() {
    // Normalisation and recipe numbers.
    {
        GlassStyleV1 st{};
        st.thickness = 5.f;
        st.accent = -1.f;
        st.flags = 0xFFu;
        normalizeGlassStyle(st);
        assert(approx(st.thickness, 1.f) && st.accent == 0.f && st.flags == kGlassStyleFlagLinear);
        GlassStyleV1 card{};
        card.fill = 1.f;
        assert(detail::glassStyleRecipe(card, true).fill.A == 158 && detail::glassStyleRecipe(card, false).fill.A == 173);
        assert(detail::glassStyleRecipe(GlassStyleV1{}, true).fill.A == 0);
        GlassStyleV1 reg{};
        auto light = detail::glassStyleRecipe(reg, false);
        auto dark = detail::glassStyleRecipe(reg, true);
        assert(approx(light.amount, 0.75f) && approx(light.lo + light.span, 0.98f) && light.lo > 0.7f);
        assert(approx(dark.lo, 0.07f) && dark.lo + dark.span < 0.35f);
        GlassStyleV1 thin{};
        thin.thickness = 0.f;
        assert(detail::glassStyleRecipe(thin, false).lo < light.lo); // thinner shows more backdrop
        // The backdrop's own colour weighs the same at every accent; the accent is a hint.
        GlassStyleV1 weak{}, strong{};
        weak.accent = 0.3f;
        strong.accent = 0.8f;
        weak.accentRgb = strong.accentRgb = 0x2B3A67u;
        const auto rw = detail::glassStyleRecipe(weak, true);
        const auto rs = detail::glassStyleRecipe(strong, true);
        const float ww = rw.calm * (1.f - rw.accent.A / 255.f);
        const float ws = rs.calm * (1.f - rs.accent.A / 255.f);
        assert(std::fabs(ww - ws) < 0.01f && std::fabs(ww - dark.calm * (1.f - dark.accent.A / 255.f)) < 0.01f);
        assert(rw.accent.A < rs.accent.A && rs.accent.A < 0.6f * 255.f);
        assert(ww > 0.4f && ww < light.calm && light.calm < 0.7f && light.accent.A == 0);
        // Dark glass keeps a cool base: the cast it puts on a grey backdrop leans blue without
        // an accent and at full strength of every accent colour, a warm orange included.
        for (const float t : {0.f, 0.33f, 0.67f, 1.f}) {
            for (const float strength : {0.f, 0.5f, 1.f}) {
                for (const std::uint32_t rgb : {0xFF9F0Au, 0xFFB020u, 0xEF5DA8u, 0x3B82F6u}) {
                    GlassStyleV1 c{};
                    c.thickness = t;
                    c.accent = strength;
                    c.accentRgb = rgb;
                    const auto cast = detail::glassStyleRecipe(c, true).accent;
                    assert(cast.A > 0 && cast.B > cast.R);
                }
            }
        }
        assert((backendParamSpec(MaterialKind::DesktopAcrylic, Backend::CompositionGlass).supported & kParamGlassStyle) != 0u);
        assert((backendParamSpec(MaterialKind::PersistentAcrylic, Backend::HostBackdrop).supported & kParamGlassStyle) != 0u);
        assert((backendParamSpec(MaterialKind::LiquidGlass, Backend::OpticalGlass).supported & kParamGlassStyle) == 0u);
    }
    HWND hwnd = createTestWindow();
    assert(hwnd != nullptr);
    const auto hwndVal = reinterpret_cast<std::uintptr_t>(hwnd);
    const auto caps = queryCapabilities();
    for (const MaterialKind kind : {MaterialKind::DesktopAcrylic, MaterialKind::PersistentAcrylic}) {
        MaterialSession s;
        assert(s.ready()); // nothing attached, nothing to wait for
        GlassStyleV1 st{};
        assert(s.setGlassStyle(st)); // before attach: kept
        GlassParamsV1 p{};
        if (s.attach(hwndVal, SurfaceRole::MainPanel, kind, p)) {
            {
                // The effects compile on the compositor's thread; ready() must turn true
                // through the message loop, and stay true once nothing changes.
                const bool atOnce = s.ready();
                const auto start = std::chrono::steady_clock::now();
                const auto waited = [&] {
                    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                };
                while (!s.ready() && waited() < 10000.0) {
                    pumpMessages();
                    Sleep(1);
                }
                std::cout << "Glass ready kind=" << static_cast<int>(kind) << " at once=" << atOnce
                          << " after ms=" << waited() << std::endl;
                assert(s.ready());
                pumpMessages();
                assert(s.ready());
            }
            s.setVisible(true);
            s.sync();
            const auto err = detail::lastGlassToneError();
            std::cout << "Glass style kind=" << static_cast<int>(kind) << " path=" << s.glassStylePath()
                      << " recipe=" << detail::lastAcrylicRecipeState().style
                      << " err=" << std::string(err.begin(), err.end()) << std::endl;
            assert(s.glassStylePath() != 0u);
            p.flags = kGlassFlagDark;
            assert(s.update(p));
            assert(s.glassStylePath() != 0u);
            st.thickness = 1.f;
            st.accent = 0.5f;
            st.accentRgb = 0x3070E0u;
            assert(s.setGlassStyle(st));
            assert(s.glassStylePath() != 0u);
            {
                // A slider drag, with the bevel edge that dialogs use (four more brushes):
                // values move on the live graph, no step may build a new one.
                GlassEdgeV1 edge{};
                edge.thicknessDip = 4.f;
                assert(s.setGlassEdge(edge));
                using Clock = std::chrono::steady_clock;
                auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
                const auto before = detail::glassStyleGraphBuilds();
                const auto t0 = Clock::now();
                constexpr int kSteps = 100;
                for (int i = 0; i <= kSteps; ++i) {
                    st.thickness = static_cast<float>(i) / kSteps;
                    st.accent = 1.f - st.thickness;
                    st.fill = st.thickness;
                    assert(s.setGlassStyle(st));
                }
                const auto t1 = Clock::now();
                const auto built = detail::glassStyleGraphBuilds() - before;
                // What a step cost before: the theme flag still rebuilds every graph.
                const auto b0 = detail::glassStyleGraphBuilds();
                const auto t2 = Clock::now();
                for (int i = 0; i < 10; ++i) {
                    p.flags ^= kGlassFlagDark;
                    assert(s.update(p));
                }
                const auto t3 = Clock::now();
                std::cout << "Glass style drag kind=" << static_cast<int>(kind) << " graphs built=" << built
                          << " ms/step=" << ms(t1 - t0) / (kSteps + 1)
                          << " | rebuild: graphs/step=" << (detail::glassStyleGraphBuilds() - b0) / 10.0
                          << " ms/step=" << ms(t3 - t2) / 10 << std::endl;
                assert(built == 0u);
                edge.thicknessDip = 0.f;
                assert(s.setGlassEdge(edge));
            }
            st.flags = kGlassStyleFlagLinear;
            assert(s.setGlassStyle(st));
            assert(s.glassStylePath() == 2u);
            assert(s.clearGlassStyle());
            assert(s.glassStylePath() == 0u && !s.hasGlassStyle());
        } else {
            assert(!caps.backdropAllowed);
        }
        s.detach();
    }
    {
        // A style and an edge that are known before attach() are built once: the glass, and
        // one graph shared by the four sides of the bevel.
        GlassEdgeV1 edge{};
        edge.thicknessDip = 4.f;
        std::uint32_t built[2]{};
        bool drawn = false;
        for (const bool first : {false, true}) {
            MaterialSession s;
            GlassParamsV1 p{};
            const auto before = detail::glassStyleGraphBuilds();
            if (first) assert(s.setGlassStyle(GlassStyleV1{}) && s.setGlassEdge(edge));
            const bool ok = s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::PersistentAcrylic, p);
            assert(ok || !caps.backdropAllowed);
            if (ok && !first) assert(s.setGlassStyle(GlassStyleV1{}) && s.setGlassEdge(edge));
            built[first ? 1 : 0] = detail::glassStyleGraphBuilds() - before;
            drawn = ok && s.glassStylePath() != 0u;
            // No detach(): the session gives the window back when it goes away.
        }
        std::cout << "Style and edge set after / before attach: graphs built=" << built[0] << " / " << built[1] << std::endl;
        if (drawn) assert(built[1] <= 2u && built[1] < built[0]);
    }
    {
        MaterialSession s;
        GlassParamsV1 p{};
        if (s.attach(hwndVal, SurfaceRole::MainPanel, MaterialKind::LiquidGlass, p)) {
            assert(!s.setGlassStyle(GlassStyleV1{}));
            assert(detail::getLastError() == E_NOTIMPL);
            assert(s.hasGlassStyle()); // kept for a later attach
        }
        s.detach();
    }
    // Every pixel of the edge band lies in the strip of at least one side, also on corners.
    for (const float radius : {0.f, 3.f, 9.f, 18.f, 40.f}) {
        for (const float band : {1.5f, 4.6f, 9.2f, 18.3f}) {
            const float depth = detail::bevelSideDepthPx(radius, band);
            assert(depth >= band);
            for (float y = 0.5f; y < radius; y += 1.f) {
                for (float x = 0.5f; x < radius; x += 1.f) {
                    const float inside = radius - std::hypot(radius - x, radius - y);
                    if (inside > 0.f && inside < band) assert(x < depth || y < depth);
                }
            }
        }
    }
    DestroyWindow(hwnd);
    std::cout << "Glass style tests passed\n";
}

int main(int argc, char** argv) {
    bool stress = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--stress") == 0) {
            stress = true;
        }
    }
    testParametersAndBlendMath();
    testBrightnessAndCalibration();
    testParamSpecs();
    testAbiValidationAndLifecycle();
    testAcrylicRecipeHostBackdropAndSolid();
    testGlassEdge();
    testElevation();
    testGlassTone();
    testGlassStyle();
    if (stress) {
        runStressSoakTest();
    }
    const auto caps = queryCapabilities();
    std::cout << "DKMaterial test passed | OS build=" << caps.osBuild
              << " backdropAllowed=" << caps.backdropAllowed
              << " systemBackdropSupported=" << caps.systemBackdropSupported << "\n";
    return 0;
}
