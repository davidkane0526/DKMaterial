#include "MaterialInternal.h"

namespace dk::material {

struct MaterialSession::Impl {
    HWND hwnd = nullptr;
    SurfaceRole role = SurfaceRole::MainPanel;
    MaterialKind kind = MaterialKind::Solid;
    GlassParamsV1 params{};
    EngineOptions options{};
    MaterialResult result{};
    std::unique_ptr<detail::IBackendDriver> driver;
    bool registered = false;

    void reset() noexcept {
        driver.reset();
        if (registered && hwnd) {
            detail::unregisterActiveHost(hwnd, this);
            registered = false;
        }
        hwnd = nullptr;
        result = MaterialResult{};
    }

    ~Impl() noexcept {
        reset();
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
    if (!hwnd || !IsWindow(hwnd)) {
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

    impl_->hwnd = hwnd;
    impl_->role = role;
    impl_->kind = kind;
    impl_->params = params;
    normalizeParams(impl_->params);
    impl_->options = options;
    impl_->registered = true;
    impl_->result = MaterialResult{kind, Backend::Solid, 0u, S_OK, 0u};

    if (kind == MaterialKind::Solid) {
        detail::setLastError(S_OK);
        return true;
    }

    if (!isMaterialAllowed()) {
        impl_->result.fallbackReason = static_cast<std::uint32_t>(FallbackReason::PolicyDisallowed);
        impl_->result.hresult = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        impl_->result.state = 2u;
        detail::setLastError(impl_->result.hresult);
        return false;
    }

    if (kind == MaterialKind::AlphaTransparency) {
        impl_->result.actual = Backend::AlphaSurface;
        impl_->result.state = 1u;
        detail::setLastError(S_OK);
        return true;
    }

    HRESULT hr = S_OK;
    int stage = 0;

    if (kind == MaterialKind::LiquidGlass) {
        impl_->driver = detail::createOpticalGlassDriver(hwnd, role, impl_->params, options, hr, stage);
        if (impl_->driver) {
            impl_->result.actual = Backend::OpticalGlass;
            impl_->result.state = 1u;
            impl_->result.hresult = S_OK;
            detail::setLastError(S_OK);
            return true;
        }
        impl_->result.fallbackReason = static_cast<std::uint32_t>(FallbackReason::CompositionFailed);
        impl_->result.hresult = hr;
        impl_->result.state = 2u;
        detail::setLastError(hr);
        impl_->reset();
        return false;
    }

    if (kind == MaterialKind::PersistentAcrylic) {
        impl_->driver = detail::createCompositionGlassDriver(hwnd, role, impl_->params, options, hr, stage);
        if (impl_->driver) {
            impl_->result.actual = Backend::CompositionGlass;
            impl_->result.state = 1u;
            impl_->result.hresult = S_OK;
            detail::setLastError(S_OK);
            return true;
        }
        impl_->result.fallbackReason = static_cast<std::uint32_t>(FallbackReason::CompositionFailed);
        impl_->result.hresult = hr;
        impl_->result.state = 2u;
        detail::setLastError(hr);
        impl_->reset();
        return false;
    }

    if (kind == MaterialKind::DesktopAcrylic &&
        options.acrylicStrategy == DesktopAcrylicStrategy::CalibratedComposition) {
        const GlassParamsV1 calibrated = calibrateDesktopAcrylicParams(impl_->params, role);
        impl_->driver = detail::createCompositionGlassDriver(hwnd, role, calibrated, options, hr, stage);
        if (impl_->driver) {
            impl_->result.actual = Backend::CompositionGlass;
            impl_->result.state = 1u;
            impl_->result.hresult = S_OK;
            detail::setLastError(S_OK);
            return true;
        }
    }

    Backend actualBackend = Backend::Solid;
    FallbackReason fallback = FallbackReason::None;
    impl_->driver = detail::createSystemBackdropDriver(
        hwnd, role, kind, impl_->params, options, actualBackend, fallback, hr);
    if (impl_->driver) {
        impl_->result.actual = actualBackend;
        impl_->result.fallbackReason = static_cast<std::uint32_t>(fallback);
        impl_->result.hresult = hr;
        impl_->result.state = (fallback == FallbackReason::None) ? 1u : 2u;
        detail::setLastError(hr);
        return true;
    }

    impl_->result.fallbackReason = static_cast<std::uint32_t>(fallback);
    impl_->result.hresult = hr;
    impl_->result.state = 2u;
    detail::setLastError(hr);
    impl_->reset();
    return false;
}

bool MaterialSession::update(const GlassParamsV1& params) noexcept {
    if (!impl_ || !impl_->registered) return false;
    impl_->params = params;
    normalizeParams(impl_->params);
    if (!impl_->driver) {
        return impl_->kind == MaterialKind::Solid || impl_->kind == MaterialKind::AlphaTransparency;
    }
    GlassParamsV1 effective = impl_->params;
    if (impl_->kind == MaterialKind::DesktopAcrylic &&
        impl_->driver->backendKind() == Backend::CompositionGlass) {
        effective = calibrateDesktopAcrylicParams(impl_->params, impl_->role);
    }
    const bool ok = impl_->driver->update(effective);
    impl_->result.hresult = impl_->driver->lastHResult();
    detail::setLastError(impl_->result.hresult);
    return ok;
}

void MaterialSession::setVisible(bool visible) noexcept {
    if (impl_ && impl_->driver) {
        impl_->driver->setVisible(visible);
    }
}

void MaterialSession::setOpacity(float opacity) noexcept {
    if (impl_ && impl_->driver) {
        impl_->driver->setOpacity(opacity);
    }
}

bool MaterialSession::setBubbleBeak(float beakHeightDip, std::int32_t direction) noexcept {
    if (impl_ && impl_->driver) {
        return impl_->driver->setBubbleBeak(beakHeightDip, direction);
    }
    return false;
}

void MaterialSession::resize(std::uint32_t widthPx, std::uint32_t heightPx, float dpi) noexcept {
    if (impl_ && impl_->driver) {
        impl_->driver->resize(widthPx, heightPx, dpi);
    }
}

void MaterialSession::sync() noexcept {
    if (impl_ && impl_->driver) {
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
    if (impl_ && impl_->driver) {
        return impl_->driver->paintControl(reinterpret_cast<HWND>(childHwnd), shapes, count);
    }
    return false;
}

void MaterialSession::removeControl(std::uintptr_t childHwnd) noexcept {
    if (impl_ && impl_->driver) {
        impl_->driver->removeControl(reinterpret_cast<HWND>(childHwnd));
    }
}

bool MaterialSession::active() const noexcept {
    return impl_ && impl_->registered && (impl_->driver != nullptr ||
           impl_->kind == MaterialKind::Solid || impl_->kind == MaterialKind::AlphaTransparency);
}

bool MaterialSession::refracting() const noexcept {
    return impl_ && impl_->driver && impl_->driver->refracting();
}

MaterialResult MaterialSession::queryResult() const noexcept {
    return impl_ ? impl_->result : MaterialResult{};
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
