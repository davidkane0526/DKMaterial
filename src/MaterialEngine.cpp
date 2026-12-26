#include "MaterialInternal.h"

namespace dk::material {

namespace {
bool isCompanionBackend(Backend backend) noexcept {
    return backend == Backend::CompositionGlass || backend == Backend::OpticalGlass ||
           backend == Backend::HostBackdrop || backend == Backend::SolidColor;
}

bool hostBackdropAvailable(const CapabilitiesSnapshot& caps) noexcept {
    return caps.backdropAllowed && (caps.osMajor > 10 || (caps.osMajor == 10 && caps.osBuild >= 22000));
}
} // namespace

struct MaterialSession::Impl {
    HWND hwnd = nullptr;
    SurfaceRole role = SurfaceRole::MainPanel;
    MaterialKind kind = MaterialKind::Solid;
    GlassParamsV1 params{};
    EngineOptions options{};
    MaterialResult result{};
    std::unique_ptr<detail::IBackendDriver> driver;
    DWORD threadId = 0;
    bool registered = false;
    // Glass edge set by the host; survives attach()/detach() on this session.
    GlassEdgeV1 edge{};
    bool customEdge = false;
    // Glass tone set by the host (floor / ceiling 0 = off); survives attach()/detach().
    GlassToneV1 tone{};
    // Elevation set by the host; survives attach()/detach().
    ElevationV1 elevation{};
    bool customElevation = false;
    // Glass style (1.3 preview); survives attach()/detach().
    GlassStyleV1 style{};
    bool styleOn = false;

    GlassEdgeV1 effectiveEdge() const noexcept {
        GlassEdgeV1 e = customEdge ? edge : defaultGlassEdge(kind);
        normalizeGlassEdge(e);
        return e;
    }

    // A session that goes away without detach() must not leave its window taken.
    ~Impl() noexcept { releaseBinding(); }

    // Drops the backend and the HWND registration but keeps `result`, so a failed
    // attach can still be inspected with queryResult().
    void releaseBinding() noexcept {
        driver.reset();
        if (registered && hwnd) {
            detail::unregisterActiveHost(hwnd, this);
        }
        registered = false;
        hwnd = nullptr;
    }

    void reset() noexcept {
        releaseBinding();
        result = MaterialResult{};
    }

    detail::InitialLook initialLook() const noexcept {
        detail::InitialLook look;
        look.edge = customEdge ? &edge : nullptr;
        look.style = styleOn ? &style : nullptr;
        look.tone = tone;
        look.kind = kind;
        look.elevation = customElevation ? &elevation : nullptr;
        return look;
    }

    bool succeed(Backend backend, FallbackReason fallback, HRESULT hr) noexcept {
        result.actual = backend;
        result.fallbackReason = static_cast<std::uint32_t>(fallback);
        result.hresult = hr;
        result.state = (fallback == FallbackReason::None) ? 1u : 2u;
        // Companion backends started with these (initialLook()); a value they already have
        // costs nothing.
        if (customEdge && driver) {
            (void)driver->setGlassEdge(edge);
        }
        if (glassToneOn(tone) && driver) {
            (void)driver->setGlassTone(tone);
        }
        if (styleOn && driver) {
            (void)driver->setGlassStyle(&style);
        }
        detail::setLastError(hr);
        return true;
    }

    bool fail(FallbackReason fallback, HRESULT hr) noexcept {
        result.actual = Backend::Solid;
        result.fallbackReason = static_cast<std::uint32_t>(fallback);
        result.hresult = hr;
        result.state = 2u;
        detail::setLastError(hr);
        releaseBinding();
        return false;
    }

    bool companionBound() const noexcept {
        return driver && isCompanionBackend(driver->backendKind());
    }

    // Companion backends hold thread-affine composition objects and a subclass that
    // runs on the window's thread, so they may only be driven from that thread.
    bool onBoundThread() const noexcept {
        return !companionBound() || threadId == GetCurrentThreadId();
    }
};

MaterialSession::MaterialSession() noexcept = default;
MaterialSession::~MaterialSession() noexcept = default;
MaterialSession::MaterialSession(MaterialSession&&) noexcept = default;
MaterialSession& MaterialSession::operator=(MaterialSession&&) noexcept = default;

bool MaterialSession::attach(
    std::uintptr_t hwndVal,
    SurfaceRole role,
    MaterialKind kind,
    const GlassParamsV1& params,
    const EngineOptions& options) noexcept {
    detach();
    HWND hwnd = reinterpret_cast<HWND>(hwndVal);
    if (!hwnd || !IsWindow(hwnd) ||
        static_cast<std::uint32_t>(kind) > static_cast<std::uint32_t>(MaterialKind::PersistentAcrylic) ||
        static_cast<std::uint32_t>(role) > static_cast<std::uint32_t>(SurfaceRole::Other)) {
        detail::setLastError(E_INVALIDARG);
        return false;
    }
    if (kind == MaterialKind::GaussianBlur) {
        detail::setLastError(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
        return false;
    }

    if (!impl_) {
        try {
            impl_ = std::make_unique<Impl>();
        } catch (...) {
            detail::setLastError(E_OUTOFMEMORY);
            return false;
        }
    }

    if (!detail::registerActiveHost(hwnd, impl_.get())) {
        detail::setLastError(HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
        return false;
    }

    Impl& s = *impl_;
    s.hwnd = hwnd;
    s.role = role;
    s.kind = kind;
    s.params = params;
    s.params.flags &= ~detail::kGlassFlagInternalLuminosityLayer;
    normalizeParams(s.params);
    s.options = options;
    s.threadId = GetCurrentThreadId();
    s.registered = true;
    s.result = MaterialResult{kind, Backend::Solid, 0u, S_OK, 0u};

    const bool onWindowThread = GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId();
    const bool solidFallback = (s.params.flags & kGlassFlagSolidFallback) != 0u;
    HRESULT hr = S_OK;
    int stage = 0;

    if (kind == MaterialKind::Solid) {
        if (solidFallback && onWindowThread) {
            s.driver = detail::createSolidFillDriver(
                hwnd, role, s.params, options, queryCapabilities().highContrastEnabled, hr);
            if (s.driver) {
                return s.succeed(Backend::SolidColor, FallbackReason::None, S_OK);
            }
            s.result.hresult = hr;
        }
        detail::setLastError(S_OK);
        return true;
    }

    if (!isMaterialAllowed()) {
        if (solidFallback && onWindowThread) {
            s.driver = detail::createSolidFillDriver(
                hwnd, role, s.params, options, queryCapabilities().highContrastEnabled, hr);
            if (s.driver) {
                return s.succeed(Backend::SolidColor, FallbackReason::PolicyDisallowed, S_OK);
            }
        }
        return s.fail(FallbackReason::PolicyDisallowed, HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
    }

    if (kind == MaterialKind::AlphaTransparency) {
        return s.succeed(Backend::AlphaSurface, FallbackReason::None, S_OK);
    }

    // Modes 3/8: optional in-window HostBackdrop first, then the companion window.
    FallbackReason hostBackdropFallback = FallbackReason::None;
    HRESULT hostBackdropHr = S_OK;
    auto createAcrylicDriver = [&](const GlassParamsV1& p) -> Backend {
        if ((p.flags & kGlassFlagPreferHostBackdrop) != 0u) {
            if (hostBackdropAvailable(queryCapabilities())) {
                s.driver = detail::createCompositionGlassDriver(
                    hwnd, role, p, options, s.initialLook(), hr, stage, true);
                if (s.driver) return Backend::HostBackdrop;
                hostBackdropFallback = FallbackReason::CompositionFailed;
                hostBackdropHr = hr;
            } else {
                hostBackdropFallback = FallbackReason::OsUnsupported;
                hostBackdropHr = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
            }
        }
        s.driver = detail::createCompositionGlassDriver(hwnd, role, p, options, s.initialLook(), hr, stage);
        return s.driver ? Backend::CompositionGlass : Backend::Solid;
    };
    // Reports a requested HostBackdrop that fell back to the companion window.
    auto succeedAcrylic = [&](Backend backend) {
        if (backend == Backend::CompositionGlass && hostBackdropFallback != FallbackReason::None) {
            return s.succeed(backend, hostBackdropFallback, hostBackdropHr);
        }
        return s.succeed(backend, FallbackReason::None, S_OK);
    };

    if (kind == MaterialKind::LiquidGlass || kind == MaterialKind::PersistentAcrylic) {
        if (!onWindowThread) {
            return s.fail(FallbackReason::CompositionFailed, RPC_E_WRONG_THREAD);
        }
        if (kind == MaterialKind::LiquidGlass) {
            s.driver = detail::createOpticalGlassDriver(hwnd, role, s.params, options, s.initialLook(), hr, stage);
            if (s.driver) {
                return s.succeed(Backend::OpticalGlass, FallbackReason::None, S_OK);
            }
            return s.fail(FallbackReason::CompositionFailed, hr);
        }
        const Backend backend = createAcrylicDriver(s.params);
        if (s.driver) {
            return succeedAcrylic(backend);
        }
        return s.fail(FallbackReason::CompositionFailed, hr);
    }

    // Desktop Acrylic: calibrated CompositionGlass first (when selected), then DWM/accent.
    bool compositionFailed = false;
    HRESULT compositionHr = S_OK;
    if (kind == MaterialKind::DesktopAcrylic &&
        options.acrylicStrategy == DesktopAcrylicStrategy::CalibratedComposition) {
        if (onWindowThread) {
            const GlassParamsV1 calibrated = calibrateDesktopAcrylicParams(s.params, role);
            const Backend backend = createAcrylicDriver(calibrated);
            if (s.driver) {
                return succeedAcrylic(backend);
            }
            compositionHr = hr;
        } else {
            compositionHr = RPC_E_WRONG_THREAD;
        }
        compositionFailed = true;
    }

    Backend actualBackend = Backend::Solid;
    FallbackReason fallback = FallbackReason::None;
    s.driver = detail::createSystemBackdropDriver(
        hwnd, role, kind, s.params, options, actualBackend, fallback, hr);
    if (s.driver) {
        // Report the failed calibrated path instead of looking like a clean DWM attach.
        if (compositionFailed && fallback == FallbackReason::None) {
            fallback = FallbackReason::CompositionFailed;
        }
        return s.succeed(actualBackend, fallback, compositionFailed && SUCCEEDED(hr) ? compositionHr : hr);
    }
    return s.fail(fallback, compositionFailed && SUCCEEDED(hr) ? compositionHr : hr);
}

bool MaterialSession::update(const GlassParamsV1& params) noexcept {
    if (!impl_ || !impl_->registered) {
        detail::setLastError(E_HANDLE);
        return false;
    }
    if (!impl_->onBoundThread()) {
        detail::setLastError(RPC_E_WRONG_THREAD);
        return false;
    }
    // These flags choose the backend, so a change rebuilds the session (new backend,
    // possibly a new or no companion window) instead of updating in place.
    constexpr std::uint32_t kAttachFlags = kGlassFlagPreferHostBackdrop | kGlassFlagSolidFallback;
    if (((impl_->params.flags ^ params.flags) & kAttachFlags) != 0u) {
        const auto hwnd = reinterpret_cast<std::uintptr_t>(impl_->hwnd);
        const SurfaceRole role = impl_->role;
        const MaterialKind kind = impl_->kind;
        const EngineOptions options = impl_->options;
        return attach(hwnd, role, kind, params, options);
    }
    impl_->params = params;
    impl_->params.flags &= ~detail::kGlassFlagInternalLuminosityLayer;
    normalizeParams(impl_->params);
    if (!impl_->driver) {
        const bool ok = impl_->kind == MaterialKind::Solid || impl_->kind == MaterialKind::AlphaTransparency;
        detail::setLastError(ok ? S_OK : E_HANDLE);
        return ok;
    }
    GlassParamsV1 effective = impl_->params;
    const Backend bound = impl_->driver->backendKind();
    if (impl_->kind == MaterialKind::DesktopAcrylic &&
        (bound == Backend::CompositionGlass || bound == Backend::HostBackdrop)) {
        effective = calibrateDesktopAcrylicParams(impl_->params, impl_->role);
    }
    const bool ok = impl_->driver->update(effective);
    const HRESULT hr = impl_->driver->lastHResult();
    if (!ok) {
        impl_->result.hresult = hr;
    }
    detail::setLastError(hr);
    return ok;
}

void MaterialSession::setVisible(bool visible) noexcept {
    if (impl_ && impl_->driver && impl_->onBoundThread()) {
        impl_->driver->setVisible(visible);
    }
}

void MaterialSession::setOpacity(float opacity) noexcept {
    if (impl_ && impl_->driver && impl_->onBoundThread()) {
        impl_->driver->setOpacity(opacity);
    }
}

bool MaterialSession::setBubbleBeak(float beakHeightDip, std::int32_t direction) noexcept {
    if (impl_ && impl_->driver && impl_->onBoundThread()) {
        return impl_->driver->setBubbleBeak(beakHeightDip, direction);
    }
    return false;
}

void MaterialSession::resize(std::uint32_t widthPx, std::uint32_t heightPx, float dpi) noexcept {
    if (impl_ && impl_->driver && impl_->onBoundThread()) {
        impl_->driver->resize(widthPx, heightPx, dpi);
    }
}

bool MaterialSession::ready() const noexcept {
    return !impl_ || !impl_->driver || !impl_->onBoundThread() || impl_->driver->ready();
}

void MaterialSession::sync() noexcept {
    if (impl_ && impl_->driver && impl_->onBoundThread()) {
        impl_->driver->sync();
    }
}

void MaterialSession::detach() noexcept {
    if (impl_) {
        impl_->reset();
    }
}

bool MaterialSession::paintControl(
    std::uintptr_t childHwnd, const ControlShapeV1* shapes, std::size_t count) noexcept {
    if (impl_ && impl_->driver && impl_->onBoundThread()) {
        return impl_->driver->paintControl(reinterpret_cast<HWND>(childHwnd), shapes, count);
    }
    return false;
}

void MaterialSession::removeControl(std::uintptr_t childHwnd) noexcept {
    if (impl_ && impl_->driver && impl_->onBoundThread()) {
        impl_->driver->removeControl(reinterpret_cast<HWND>(childHwnd));
    }
}

bool MaterialSession::setGlassEdge(const GlassEdgeV1& edge) noexcept {
    if (!impl_) {
        try {
            impl_ = std::make_unique<Impl>();
        } catch (...) {
            detail::setLastError(E_OUTOFMEMORY);
            return false;
        }
    }
    if (!impl_->onBoundThread()) {
        detail::setLastError(RPC_E_WRONG_THREAD);
        return false;
    }
    impl_->edge = edge;
    normalizeGlassEdge(impl_->edge);
    impl_->customEdge = true;
    if (!impl_->registered) {
        // Kept for the next attach.
        detail::setLastError(S_OK);
        return true;
    }
    if (!impl_->driver || (glassEdgeSpec().supported == 0u)) {
        detail::setLastError(E_NOTIMPL);
        return false;
    }
    if (!impl_->driver->setGlassEdge(impl_->edge)) {
        const HRESULT hr = impl_->driver->lastHResult();
        detail::setLastError(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    detail::setLastError(S_OK);
    return true;
}

void MaterialSession::resetGlassEdge() noexcept {
    if (!impl_ || !impl_->onBoundThread()) return;
    impl_->customEdge = false;
    impl_->edge = GlassEdgeV1{};
    if (impl_->driver) {
        (void)impl_->driver->setGlassEdge(defaultGlassEdge(impl_->kind));
    }
}

GlassEdgeV1 MaterialSession::glassEdge() const noexcept {
    if (!impl_) {
        GlassEdgeV1 e = defaultGlassEdge(MaterialKind::Solid);
        normalizeGlassEdge(e);
        return e;
    }
    return impl_->effectiveEdge();
}

bool MaterialSession::setElevation(const ElevationV1& elevation) noexcept {
    if (!impl_) {
        try {
            impl_ = std::make_unique<Impl>();
        } catch (...) {
            detail::setLastError(E_OUTOFMEMORY);
            return false;
        }
    }
    if (!impl_->onBoundThread()) {
        detail::setLastError(RPC_E_WRONG_THREAD);
        return false;
    }
    impl_->elevation = elevation;
    normalizeElevation(impl_->elevation);
    impl_->customElevation = true;
    if (!impl_->registered) {
        // Kept for the next attach.
        detail::setLastError(S_OK);
        return true;
    }
    if (!impl_->driver || (paramSpec().supported & kParamElevation) == 0u) {
        detail::setLastError(E_NOTIMPL);
        return false;
    }
    if (!impl_->driver->setElevation(&impl_->elevation)) {
        const HRESULT hr = impl_->driver->lastHResult();
        detail::setLastError(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    detail::setLastError(S_OK);
    return true;
}

void MaterialSession::resetElevation() noexcept {
    if (!impl_ || !impl_->onBoundThread()) return;
    impl_->customElevation = false;
    impl_->elevation = ElevationV1{};
    if (impl_->driver && (paramSpec().supported & kParamElevation) != 0u) {
        (void)impl_->driver->setElevation(nullptr);
    }
}

ElevationV1 MaterialSession::elevation() const noexcept {
    if (!impl_) return ElevationV1{};
    ElevationV1 e = impl_->customElevation
        ? impl_->elevation
        : defaultElevation(impl_->kind, impl_->role, isDark(impl_->params));
    normalizeElevation(e);
    return e;
}

bool MaterialSession::hasCustomElevation() const noexcept {
    return impl_ && impl_->customElevation;
}

bool MaterialSession::setGlassTone(const GlassToneV1& tone) noexcept {
    if (!impl_) {
        try {
            impl_ = std::make_unique<Impl>();
        } catch (...) {
            detail::setLastError(E_OUTOFMEMORY);
            return false;
        }
    }
    if (!impl_->onBoundThread()) {
        detail::setLastError(RPC_E_WRONG_THREAD);
        return false;
    }
    impl_->tone = tone;
    normalizeGlassTone(impl_->tone);
    if (!impl_->registered) {
        detail::setLastError(S_OK);
        return true;
    }
    if (!impl_->driver || (paramSpec().supported & kParamGlassTone) == 0u) {
        detail::setLastError(E_NOTIMPL);
        return false;
    }
    if (!impl_->driver->setGlassTone(impl_->tone)) {
        const HRESULT hr = impl_->driver->lastHResult();
        detail::setLastError(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    detail::setLastError(S_OK);
    return true;
}

GlassToneV1 MaterialSession::glassTone() const noexcept {
    GlassToneV1 t = impl_ ? impl_->tone : GlassToneV1{};
    normalizeGlassTone(t);
    return t;
}

bool MaterialSession::setGlassStyle(const GlassStyleV1& style) noexcept {
    if (!impl_) {
        try {
            impl_ = std::make_unique<Impl>();
        } catch (...) {
            detail::setLastError(E_OUTOFMEMORY);
            return false;
        }
    }
    if (!impl_->onBoundThread()) {
        detail::setLastError(RPC_E_WRONG_THREAD);
        return false;
    }
    impl_->style = style;
    normalizeGlassStyle(impl_->style);
    impl_->styleOn = true;
    if (!impl_->registered) {
        detail::setLastError(S_OK);
        return true;
    }
    if (!impl_->driver || (paramSpec().supported & kParamGlassStyle) == 0u) {
        detail::setLastError(E_NOTIMPL);
        return false;
    }
    if (!impl_->driver->setGlassStyle(&impl_->style)) {
        const HRESULT hr = impl_->driver->lastHResult();
        detail::setLastError(FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    detail::setLastError(S_OK);
    return true;
}

bool MaterialSession::clearGlassStyle() noexcept {
    if (!impl_ || !impl_->styleOn) {
        detail::setLastError(S_OK);
        return true;
    }
    if (!impl_->onBoundThread()) {
        detail::setLastError(RPC_E_WRONG_THREAD);
        return false;
    }
    impl_->styleOn = false;
    if (impl_->driver) (void)impl_->driver->setGlassStyle(nullptr);
    detail::setLastError(S_OK);
    return true;
}

bool MaterialSession::hasGlassStyle() const noexcept {
    return impl_ && impl_->styleOn;
}

GlassStyleV1 MaterialSession::glassStyle() const noexcept {
    GlassStyleV1 s = impl_ ? impl_->style : GlassStyleV1{};
    normalizeGlassStyle(s);
    return s;
}

std::uint32_t MaterialSession::glassStylePath() const noexcept {
    return (impl_ && impl_->driver && impl_->styleOn) ? impl_->driver->glassStylePath() : 0u;
}

bool MaterialSession::hasCustomGlassEdge() const noexcept {
    return impl_ && impl_->customEdge;
}

GlassEdgeSpecV1 MaterialSession::glassEdgeSpec() const noexcept {
    if (!active()) {
        GlassEdgeSpecV1 none = backendGlassEdgeSpec(impl_ ? impl_->kind : MaterialKind::Solid, Backend::Solid);
        return none;
    }
    return backendGlassEdgeSpec(impl_->kind, impl_->result.actual);
}

bool MaterialSession::active() const noexcept {
    return impl_ && impl_->registered && (impl_->driver != nullptr ||
           impl_->kind == MaterialKind::Solid || impl_->kind == MaterialKind::AlphaTransparency);
}

SurfaceRole MaterialSession::role() const noexcept {
    return impl_ ? impl_->role : SurfaceRole::MainPanel;
}

MaterialKind MaterialSession::kind() const noexcept {
    return impl_ ? impl_->kind : MaterialKind::Solid;
}

bool MaterialSession::callableFromCurrentThread() const noexcept {
    return !impl_ || impl_->onBoundThread();
}

bool MaterialSession::refracting() const noexcept {
    return impl_ && impl_->driver && impl_->driver->refracting();
}

MaterialResult MaterialSession::queryResult() const noexcept {
    return impl_ ? impl_->result : MaterialResult{};
}

MaterialParamSpecV1 MaterialSession::paramSpec() const noexcept {
    if (!active()) {
        MaterialParamSpecV1 none = backendParamSpec(MaterialKind::Solid, Backend::Solid);
        if (impl_) none.kind = impl_->kind;
        return none;
    }
    return backendParamSpec(impl_->kind, impl_->result.actual);
}

std::uintptr_t MaterialSession::hostHwnd() const noexcept {
    return (impl_ && impl_->driver) ? reinterpret_cast<std::uintptr_t>(impl_->driver->hostHwnd()) : 0u;
}

std::uintptr_t MaterialSession::generation() const noexcept {
    return (impl_ && impl_->driver) ? impl_->driver->generation() : 0u;
}

std::int32_t MaterialSession::lastHResult() const noexcept {
    if (impl_ && impl_->driver) return static_cast<std::int32_t>(impl_->driver->lastHResult());
    return impl_ ? impl_->result.hresult : static_cast<std::int32_t>(detail::getLastError());
}

int MaterialSession::lastStage() const noexcept {
    return (impl_ && impl_->driver) ? impl_->driver->lastStage() : 0;
}

} // namespace dk::material
