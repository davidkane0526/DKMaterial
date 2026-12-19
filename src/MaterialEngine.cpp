#include "MaterialInternal.h"

namespace dk::material {

namespace {
bool isCompanionBackend(Backend backend) noexcept {
    return backend == Backend::CompositionGlass || backend == Backend::OpticalGlass;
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

    bool succeed(Backend backend, FallbackReason fallback, HRESULT hr) noexcept {
        result.actual = backend;
        result.fallbackReason = static_cast<std::uint32_t>(fallback);
        result.hresult = hr;
        result.state = (fallback == FallbackReason::None) ? 1u : 2u;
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

    if (kind == MaterialKind::Solid) {
        detail::setLastError(S_OK);
        return true;
    }

    if (!isMaterialAllowed()) {
        return s.fail(FallbackReason::PolicyDisallowed, HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
    }

    if (kind == MaterialKind::AlphaTransparency) {
        return s.succeed(Backend::AlphaSurface, FallbackReason::None, S_OK);
    }

    const bool onWindowThread = GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId();
    HRESULT hr = S_OK;
    int stage = 0;

    if (kind == MaterialKind::LiquidGlass || kind == MaterialKind::PersistentAcrylic) {
        if (!onWindowThread) {
            return s.fail(FallbackReason::CompositionFailed, RPC_E_WRONG_THREAD);
        }
        const bool optical = kind == MaterialKind::LiquidGlass;
        s.driver = optical
            ? detail::createOpticalGlassDriver(hwnd, role, s.params, options, hr, stage)
            : detail::createCompositionGlassDriver(hwnd, role, s.params, options, hr, stage);
        if (s.driver) {
            return s.succeed(optical ? Backend::OpticalGlass : Backend::CompositionGlass, FallbackReason::None, S_OK);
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
            s.driver = detail::createCompositionGlassDriver(hwnd, role, calibrated, options, hr, stage);
            if (s.driver) {
                return s.succeed(Backend::CompositionGlass, FallbackReason::None, S_OK);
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
    impl_->params = params;
    impl_->params.flags &= ~detail::kGlassFlagInternalLuminosityLayer;
    normalizeParams(impl_->params);
    if (!impl_->driver) {
        const bool ok = impl_->kind == MaterialKind::Solid || impl_->kind == MaterialKind::AlphaTransparency;
        detail::setLastError(ok ? S_OK : E_HANDLE);
        return ok;
    }
    GlassParamsV1 effective = impl_->params;
    if (impl_->kind == MaterialKind::DesktopAcrylic &&
        impl_->driver->backendKind() == Backend::CompositionGlass) {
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
