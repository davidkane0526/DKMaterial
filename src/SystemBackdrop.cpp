#include "MaterialInternal.h"
#include <algorithm>
#include <cmath>

namespace dk::material::detail {

namespace {

bool setAccentPolicy(HWND hwnd, int state, DWORD abgrColor) noexcept {
    struct Policy { int state; int flags; DWORD color; int animation; };
    struct Data { int attribute; void* data; SIZE_T size; };
    using Fn = BOOL(WINAPI*)(HWND, Data*);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn) return false;
    Policy policy{state, 0, abgrColor, 0};
    Data data{19, &policy, sizeof(policy)};
    return fn(hwnd, &data) != FALSE;
}

DWORD computeAccentAbgr(const GlassParamsV1& params, SurfaceRole role) noexcept {
    const bool dark = isDark(params);
    const int tintPct = static_cast<int>(std::floor(params.tint + 0.5f));
    const int overlayPct = static_cast<int>(std::floor(params.overlay + 0.5f));
    const int effOverlay = computeEffectiveOverlayPercent(role, params.blendPolicy, overlayPct);
    const BYTE rawAlpha = computeTintAlphaByte(tintPct, effOverlay);
    const BYTE minAlpha = dark ? 0x38u : 0x24u;
    const BYTE alpha = (std::max)(rawAlpha, minAlpha);
    const DWORD r = (params.rgb >> 16) & 0xFFu;
    const DWORD g = (params.rgb >> 8) & 0xFFu;
    const DWORD b = params.rgb & 0xFFu;
    return (static_cast<DWORD>(alpha) << 24) | (b << 16) | (g << 8) | r;
}

DWORD dwmCornerPreferenceFor(float cornerRadiusDip) noexcept {
    if (cornerRadiusDip <= 0.5f) return dwm::kCornerDoNotRound;
    if (cornerRadiusDip <= 5.5f) return dwm::kCornerRoundSmall;
    return dwm::kCornerRound;
}

void setDword(HWND hwnd, DWORD attribute, DWORD value) noexcept {
    DwmSetWindowAttribute(hwnd, attribute, &value, sizeof(value));
}

void setDarkMode(HWND hwnd, bool dark) noexcept {
    const BOOL value = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, dwm::kUseImmersiveDarkMode, &value, sizeof(value));
}

// State captured before DKMaterial touched the window, restored on detach.
struct OriginalFrame {
    bool darkModeKnown = false;
    BOOL darkMode = FALSE;
};

class SystemBackdropDriver final : public IBackendDriver {
public:
    SystemBackdropDriver(
        HWND hwnd,
        SurfaceRole role,
        MaterialKind kind,
        Backend actualBackend,
        const GlassParamsV1& params,
        bool manageDwmFrame,
        bool extendedFrame,
        bool appliedCornerPref,
        DWORD cornerPref,
        OriginalFrame original,
        HRESULT hr,
        bool legacyMica = false)
        : hwnd_(hwnd),
          role_(role),
          kind_(kind),
          backend_(actualBackend),
          params_(params),
          manageDwmFrame_(manageDwmFrame),
          extendedFrame_(extendedFrame),
          appliedCornerPref_(appliedCornerPref),
          lastCornerPref_(cornerPref),
          lastDark_(isDark(params)),
          original_(original),
          lastHr_(hr),
          legacyMica_(legacyMica) {}

    ~SystemBackdropDriver() noexcept override {
        cleanup();
    }

    Backend backendKind() const noexcept override { return backend_; }
    bool refracting() const noexcept override { return false; }

    bool update(const GlassParamsV1& params) noexcept override {
        params_ = params;
        normalizeParams(params_);
        if (!hwnd_ || !IsWindow(hwnd_)) return false;

        bool frameChanged = false;
        const bool dark = isDark(params_);
        setDarkMode(hwnd_, dark);
        if (dark != lastDark_) {
            lastDark_ = dark;
            frameChanged = true;
        }

        if (manageDwmFrame_ && (params_.flags & kGlassFlagDisableDwmChrome) == 0u) {
            const DWORD cornerPref = dwmCornerPreferenceFor(params_.cornerRadiusDip);
            if (!appliedCornerPref_ || cornerPref != lastCornerPref_) {
                if (SUCCEEDED(DwmSetWindowAttribute(hwnd_, dwm::kWindowCornerPreference, &cornerPref, sizeof(cornerPref)))) {
                    appliedCornerPref_ = true;
                    lastCornerPref_ = cornerPref;
                    frameChanged = true;
                }
            }
        }

        if (backend_ == Backend::LegacyAccent) {
            const int state = (kind_ == MaterialKind::Aero) ? 3 : 4;
            const DWORD color = computeAccentAbgr(params_, role_);
            return setAccentPolicy(hwnd_, state, color);
        }

        if (frameChanged) {
            SetWindowPos(
                hwnd_,
                nullptr,
                0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        return true;
    }

    void setVisible(bool) noexcept override {}
    void setOpacity(float) noexcept override {}
    bool setBubbleBeak(float, std::int32_t) noexcept override { return false; }
    void resize(std::uint32_t, std::uint32_t, float) noexcept override {}
    void sync() noexcept override {}
    bool paintControl(HWND, const ControlShapeV1*, std::size_t) noexcept override { return false; }
    void removeControl(HWND) noexcept override {}
    HWND hostHwnd() const noexcept override { return nullptr; }
    std::uintptr_t generation() const noexcept override { return 0; }
    HRESULT lastHResult() const noexcept override { return lastHr_; }
    int lastStage() const noexcept override { return 10; }

private:
    void cleanup() noexcept {
        if (!hwnd_ || !IsWindow(hwnd_)) return;
        if (backend_ == Backend::LegacyAccent) {
            setAccentPolicy(hwnd_, 0, 0);
        } else if (backend_ == Backend::DwmSystem) {
            if (legacyMica_) {
                const BOOL off = FALSE;
                DwmSetWindowAttribute(hwnd_, dwm::kMicaEffect, &off, sizeof(off));
            } else {
                // DWMSBT_AUTO restores the default Win11 titlebar chrome.
                setDword(hwnd_, dwm::kSystemBackdropType, dwm::kBackdropAuto);
            }
            if (extendedFrame_) {
                MARGINS zero{};
                DwmExtendFrameIntoClientArea(hwnd_, &zero);
            }
        }
        if (appliedCornerPref_) {
            setDword(hwnd_, dwm::kWindowCornerPreference, dwm::kCornerDefault);
        }
        if (original_.darkModeKnown) {
            DwmSetWindowAttribute(hwnd_, dwm::kUseImmersiveDarkMode, &original_.darkMode, sizeof(original_.darkMode));
        }
        hwnd_ = nullptr;
    }

    HWND hwnd_ = nullptr;
    SurfaceRole role_ = SurfaceRole::MainPanel;
    MaterialKind kind_ = MaterialKind::DesktopAcrylic;
    Backend backend_ = Backend::DwmSystem;
    GlassParamsV1 params_{};
    bool manageDwmFrame_ = true;
    bool extendedFrame_ = false;
    bool appliedCornerPref_ = false;
    DWORD lastCornerPref_ = 0;
    bool lastDark_ = false;
    OriginalFrame original_{};
    HRESULT lastHr_ = S_OK;
    bool legacyMica_ = false;
};

bool isMicaKind(MaterialKind kind) noexcept {
    return kind == MaterialKind::Mica || kind == MaterialKind::MicaAlt;
}

DWORD dwmBackdropTypeFor(MaterialKind kind) noexcept {
    switch (kind) {
    case MaterialKind::Mica: return dwm::kBackdropMainWindow;
    case MaterialKind::DesktopAcrylic: return dwm::kBackdropTransient;
    case MaterialKind::MicaAlt: return dwm::kBackdropTabbed;
    default: return dwm::kBackdropNone;
    }
}

} // namespace

std::unique_ptr<IBackendDriver> createSystemBackdropDriver(
    HWND hwnd, SurfaceRole role, MaterialKind kind, const GlassParamsV1& params,
    const EngineOptions& options, Backend& outActualBackend,
    FallbackReason& outFallback, HRESULT& outHr) noexcept {
    outActualBackend = Backend::Solid;
    outFallback = FallbackReason::None;
    outHr = S_OK;

    if (!hwnd || !IsWindow(hwnd)) {
        outFallback = FallbackReason::InvalidWindow;
        outHr = E_INVALIDARG;
        return nullptr;
    }

    const auto caps = queryCapabilities();
    if (!caps.backdropAllowed) {
        outFallback = FallbackReason::PolicyDisallowed;
        outHr = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        return nullptr;
    }

    GlassParamsV1 normParams = params;
    normalizeParams(normParams);

    const bool manageFrame = options.manageDwmFrame;
    OriginalFrame original;
    original.darkModeKnown = SUCCEEDED(DwmGetWindowAttribute(
        hwnd, dwm::kUseImmersiveDarkMode, &original.darkMode, sizeof(original.darkMode)));
    setDarkMode(hwnd, isDark(normParams));
    setDword(hwnd, dwm::kSystemBackdropType, dwm::kBackdropNone);

    bool appliedCornerPref = false;
    DWORD cornerPref = 0;
    if (manageFrame && (normParams.flags & kGlassFlagDisableDwmChrome) == 0u) {
        cornerPref = dwmCornerPreferenceFor(normParams.cornerRadiusDip);
        if (SUCCEEDED(DwmSetWindowAttribute(hwnd, dwm::kWindowCornerPreference, &cornerPref, sizeof(cornerPref)))) {
            appliedCornerPref = true;
        }
    }

    auto restoreOnFailure = [&]() noexcept {
        if (appliedCornerPref) {
            setDword(hwnd, dwm::kWindowCornerPreference, dwm::kCornerDefault);
        }
        if (original.darkModeKnown) {
            DwmSetWindowAttribute(hwnd, dwm::kUseImmersiveDarkMode, &original.darkMode, sizeof(original.darkMode));
        }
    };

    if (kind == MaterialKind::Aero) {
        if (manageFrame) {
            MARGINS clear{};
            DwmExtendFrameIntoClientArea(hwnd, &clear);
        }
        if (setAccentPolicy(hwnd, 3, computeAccentAbgr(normParams, role))) {
            outActualBackend = Backend::LegacyAccent;
            outHr = S_OK;
            return std::make_unique<SystemBackdropDriver>(
                hwnd, role, kind, Backend::LegacyAccent, normParams,
                manageFrame, false, appliedCornerPref, cornerPref, original, S_OK);
        }
        outFallback = FallbackReason::AccentFailed;
    }

    if (caps.systemBackdropSupported &&
        (kind == MaterialKind::Mica || kind == MaterialKind::MicaAlt || kind == MaterialKind::DesktopAcrylic)) {
        DWORD type = dwmBackdropTypeFor(kind);
        const HRESULT attrHr = DwmSetWindowAttribute(hwnd, dwm::kSystemBackdropType, &type, sizeof(type));
        HRESULT frameHr = S_OK;
        bool extendedFrame = false;
        if (SUCCEEDED(attrHr) && manageFrame) {
            MARGINS frame{-1, -1, -1, -1};
            frameHr = DwmExtendFrameIntoClientArea(hwnd, &frame);
            extendedFrame = SUCCEEDED(frameHr);
        }
        if (SUCCEEDED(attrHr) && SUCCEEDED(frameHr)) {
            SetWindowPos(
                hwnd,
                nullptr,
                0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            outActualBackend = Backend::DwmSystem;
            outHr = S_OK;
            return std::make_unique<SystemBackdropDriver>(
                hwnd, role, kind, Backend::DwmSystem, normParams,
                manageFrame, extendedFrame, appliedCornerPref, cornerPref, original, S_OK);
        }
        outHr = FAILED(attrHr) ? attrHr : frameHr;
        outFallback = FallbackReason::DwmFailed;
    } else if (isMicaKind(kind)) {
        // Windows 11 21H2 (22000..22620) has Mica but not DWMSBT: it is switched on with
        // the undocumented attribute 1029 (DWMWA_MICA_EFFECT), as Windows Terminal and
        // other apps do there. Mica Alt does not exist before 22621, so it gets plain
        // Mica and reports OsUnsupported.
        if (caps.backdropAllowed && caps.osMajor == 10 && caps.osBuild >= 22000) {
            const BOOL on = TRUE;
            const HRESULT attrHr = DwmSetWindowAttribute(hwnd, dwm::kMicaEffect, &on, sizeof(on));
            HRESULT frameHr = S_OK;
            bool extendedFrame = false;
            if (SUCCEEDED(attrHr) && manageFrame) {
                MARGINS frame{-1, -1, -1, -1};
                frameHr = DwmExtendFrameIntoClientArea(hwnd, &frame);
                extendedFrame = SUCCEEDED(frameHr);
            }
            if (SUCCEEDED(attrHr) && SUCCEEDED(frameHr)) {
                SetWindowPos(
                    hwnd, nullptr, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
                outActualBackend = Backend::DwmSystem;
                outHr = S_OK;
                if (kind == MaterialKind::MicaAlt) {
                    outFallback = FallbackReason::OsUnsupported;
                }
                return std::make_unique<SystemBackdropDriver>(
                    hwnd, role, kind, Backend::DwmSystem, normParams,
                    manageFrame, extendedFrame, appliedCornerPref, cornerPref, original, S_OK, true);
            }
            if (SUCCEEDED(attrHr)) {
                const BOOL off = FALSE;
                DwmSetWindowAttribute(hwnd, dwm::kMicaEffect, &off, sizeof(off));
            }
        }
        // Record OsUnsupported so callers can see that the accent blur applied below is a
        // stand-in, not Mica.
        outFallback = FallbackReason::OsUnsupported;
        outHr = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    }

    // Legacy Accent fallback for DesktopAcrylic / pre-22621 systems when DWM backdrop unavailable
    if (kind == MaterialKind::DesktopAcrylic || kind == MaterialKind::Aero || kind == MaterialKind::Mica || kind == MaterialKind::MicaAlt) {
        if (manageFrame) {
            MARGINS clear{};
            DwmExtendFrameIntoClientArea(hwnd, &clear);
        }
        if (setAccentPolicy(hwnd, 4, computeAccentAbgr(normParams, role))) {
            outActualBackend = Backend::LegacyAccent;
            if (outFallback == FallbackReason::None) {
                outFallback = FallbackReason::DwmFailed;
            }
            return std::make_unique<SystemBackdropDriver>(
                hwnd, role, kind, Backend::LegacyAccent, normParams,
                manageFrame, false, appliedCornerPref, cornerPref, original, outHr);
        }
        if (outFallback == FallbackReason::None) {
            outFallback = FallbackReason::AccentFailed;
        }
        if (SUCCEEDED(outHr)) {
            outHr = E_FAIL;
        }
    }

    restoreOnFailure();
    return nullptr;
}

} // namespace dk::material::detail
