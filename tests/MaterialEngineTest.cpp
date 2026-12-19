#include "MaterialABI.h"
#include "MaterialCapabilities.h"
#include "MaterialEngine.h"
#include "MaterialParameters.h"
#include "../src/MaterialInternal.h"

#include <windows.h>
#include <psapi.h>
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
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

} // namespace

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
    if (stress) {
        runStressSoakTest();
    }
    const auto caps = queryCapabilities();
    std::cout << "DKMaterial test passed | OS build=" << caps.osBuild
              << " backdropAllowed=" << caps.backdropAllowed
              << " systemBackdropSupported=" << caps.systemBackdropSupported << "\n";
    return 0;
}
