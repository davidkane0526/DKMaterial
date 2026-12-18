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
    if (cornerRadiusDip <= 0.5f) return 1u; // DWMWCP_DONOTROUND
    if (cornerRadiusDip <= 5.5f) return 3u; // DWMWCP_ROUNDSMALL
    return 2u;                              // DWMWCP_ROUND
}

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
        HRESULT hr)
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
          lastHr_(hr) {}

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
        const BOOL darkMode = dark ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, 20, &darkMode, sizeof(darkMode));
        if (dark != lastDark_) {
            lastDark_ = dark;
            frameChanged = true;
        }

        if (manageDwmFrame_ && (params_.flags & kGlassFlagDisableDwmChrome) == 0u) {
            const DWORD cornerPref = dwmCornerPreferenceFor(params_.cornerRadiusDip);
            if (!appliedCornerPref_ || cornerPref != lastCornerPref_) {
                if (SUCCEEDED(DwmSetWindowAttribute(hwnd_, 33, &cornerPref, sizeof(cornerPref)))) {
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
            DWORD autoBackdrop = 0; // DWMSBT_AUTO (restore default Win11 titlebar chrome)
            DwmSetWindowAttribute(hwnd_, 38, &autoBackdrop, sizeof(autoBackdrop));
            if (extendedFrame_) {
                MARGINS zero{};
                DwmExtendFrameIntoClientArea(hwnd_, &zero);
            }
        }
        if (appliedCornerPref_) {
            DWORD defCorner = 0; // DWMWCP_DEFAULT
            DwmSetWindowAttribute(hwnd_, 33, &defCorner, sizeof(defCorner));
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
    HRESULT lastHr_ = S_OK;
};

DWORD dwmBackdropTypeFor(MaterialKind kind) noexcept {
    switch (kind) {
    case MaterialKind::Mica: return 2;           // DWMSBT_MAINWINDOW
    case MaterialKind::DesktopAcrylic: return 3; // DWMSBT_TRANSIENTWINDOW
    case MaterialKind::MicaAlt: return 4;        // DWMSBT_TABBEDWINDOW
    default: return 1;                           // DWMSBT_NONE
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
    const BOOL darkMode = isDark(normParams) ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &darkMode, sizeof(darkMode));
    DWORD none = 1;
    DwmSetWindowAttribute(hwnd, 38, &none, sizeof(none));

    bool appliedCornerPref = false;
    DWORD cornerPref = 0;
    if (manageFrame && (normParams.flags & kGlassFlagDisableDwmChrome) == 0u) {
        cornerPref = dwmCornerPreferenceFor(normParams.cornerRadiusDip);
        if (SUCCEEDED(DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref)))) {
            appliedCornerPref = true;
        }
    }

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
                manageFrame, false, appliedCornerPref, cornerPref, S_OK);
        }
        outFallback = FallbackReason::AccentFailed;
    }

    if (caps.systemBackdropSupported &&
        (kind == MaterialKind::Mica || kind == MaterialKind::MicaAlt || kind == MaterialKind::DesktopAcrylic)) {
        DWORD type = dwmBackdropTypeFor(kind);
        const HRESULT attrHr = DwmSetWindowAttribute(hwnd, 38, &type, sizeof(type));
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
                manageFrame, extendedFrame, appliedCornerPref, cornerPref, S_OK);
        }
        outHr = FAILED(attrHr) ? attrHr : frameHr;
        outFallback = FallbackReason::DwmFailed;
    } else if (kind == MaterialKind::Mica || kind == MaterialKind::MicaAlt) {
        // Do not impersonate Mica with live blur on pre-22621 systems; record explicit OS unsupported + fallback.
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
                manageFrame, false, appliedCornerPref, cornerPref, outHr);
        }
        if (outFallback == FallbackReason::None) {
            outFallback = FallbackReason::AccentFailed;
        }
        if (SUCCEEDED(outHr)) {
            outHr = E_FAIL;
        }
    }

    if (appliedCornerPref) {
        DWORD defCorner = 0;
        DwmSetWindowAttribute(hwnd, 33, &defCorner, sizeof(defCorner));
    }
    return nullptr;
}

} // namespace dk::material::detail
