#include "MaterialInternal.h"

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

class SystemBackdropDriver final : public IBackendDriver {
public:
    SystemBackdropDriver(
        HWND hwnd, MaterialKind kind, Backend actualBackend, const GlassParamsV1& params, HRESULT hr)
        : hwnd_(hwnd), kind_(kind), backend_(actualBackend), params_(params), lastHr_(hr) {}

    ~SystemBackdropDriver() noexcept override {
        cleanup();
    }

    Backend backendKind() const noexcept override { return backend_; }
    bool refracting() const noexcept override { return false; }

    bool update(const GlassParamsV1& params) noexcept override {
        params_ = params;
        normalizeParams(params_);
        if (!hwnd_ || !IsWindow(hwnd_)) return false;
        const BOOL darkMode = isDark(params_) ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, 20, &darkMode, sizeof(darkMode));
        if (backend_ == Backend::LegacyAccent) {
            const int state = (kind_ == MaterialKind::Aero) ? 3 : 4;
            const DWORD color = darkMode ? 0xA010141Cu : 0x22F4F7FAu;
            return setAccentPolicy(hwnd_, state, color);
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
            DWORD none = 1; // DWMSBT_NONE
            DwmSetWindowAttribute(hwnd_, 38, &none, sizeof(none));
            MARGINS zero{};
            DwmExtendFrameIntoClientArea(hwnd_, &zero);
        }
        hwnd_ = nullptr;
    }

    HWND hwnd_ = nullptr;
    MaterialKind kind_ = MaterialKind::DesktopAcrylic;
    Backend backend_ = Backend::DwmSystem;
    GlassParamsV1 params_{};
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
    HWND hwnd, SurfaceRole, MaterialKind kind, const GlassParamsV1& params,
    const EngineOptions&, Backend& outActualBackend,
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

    const BOOL darkMode = isDark(params) ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &darkMode, sizeof(darkMode));
    DWORD none = 1;
    DwmSetWindowAttribute(hwnd, 38, &none, sizeof(none));

    if (kind == MaterialKind::Aero) {
        MARGINS clear{};
        DwmExtendFrameIntoClientArea(hwnd, &clear);
        if (setAccentPolicy(hwnd, 3, darkMode ? 0xA010141Cu : 0x22F4F7FAu)) {
            outActualBackend = Backend::LegacyAccent;
            outHr = S_OK;
            return std::make_unique<SystemBackdropDriver>(hwnd, kind, Backend::LegacyAccent, params, S_OK);
        }
        outFallback = FallbackReason::AccentFailed;
    }

    if (caps.systemBackdropSupported &&
        (kind == MaterialKind::Mica || kind == MaterialKind::MicaAlt || kind == MaterialKind::DesktopAcrylic)) {
        DWORD type = dwmBackdropTypeFor(kind);
        MARGINS frame{-1, -1, -1, -1};
        const HRESULT attrHr = DwmSetWindowAttribute(hwnd, 38, &type, sizeof(type));
        const HRESULT frameHr = SUCCEEDED(attrHr) ? DwmExtendFrameIntoClientArea(hwnd, &frame) : attrHr;
        if (SUCCEEDED(attrHr) && SUCCEEDED(frameHr)) {
            outActualBackend = Backend::DwmSystem;
            outHr = S_OK;
            return std::make_unique<SystemBackdropDriver>(hwnd, kind, Backend::DwmSystem, params, S_OK);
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
        MARGINS clear{};
        DwmExtendFrameIntoClientArea(hwnd, &clear);
        if (setAccentPolicy(hwnd, 4, darkMode ? 0xA010141Cu : 0x22F4F7FAu)) {
            outActualBackend = Backend::LegacyAccent;
            if (outFallback == FallbackReason::None) {
                outFallback = FallbackReason::DwmFailed;
            }
            return std::make_unique<SystemBackdropDriver>(hwnd, kind, Backend::LegacyAccent, params, outHr);
        }
        if (outFallback == FallbackReason::None) {
            outFallback = FallbackReason::AccentFailed;
        }
        if (SUCCEEDED(outHr)) {
            outHr = E_FAIL;
        }
    }

    return nullptr;
}

} // namespace dk::material::detail
