#include "MaterialInternal.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace dk::material::detail {

namespace abiDesktop = ABI::Windows::UI::Composition::Desktop;

namespace {

class OpticalGlassDriver final : public IBackendDriver {
public:
    OpticalGlassDriver(
        HWND hwnd, SurfaceRole role, const GlassParamsV1& params, const EngineOptions& options)
        : hwnd_(hwnd), role_(role), params_(params), options_(options) {
        normalizeParams(params_);
    }

    ~OpticalGlassDriver() noexcept override {
        cleanup();
    }

    HRESULT initialize() noexcept {
        try {
            stage_ = 1;
            const HRESULT dqHr = ensureDispatcherQueue();
            if (FAILED(dqHr)) {
                lastHr_ = dqHr;
                return dqHr;
            }

            stage_ = 2;
            const bool isPopup = (role_ == SurfaceRole::Menu || role_ == SurfaceRole::Dialog || role_ == SurfaceRole::Tooltip);
            const bool isMainPanel = (role_ == SurfaceRole::MainPanel);
            const HRESULT hostHr = host_.attach(
                hwnd_,
                options_.manageDwmFrame,
                isPopup,
                isMainPanel,
                this,
                &OpticalGlassDriver::onHostSync,
                &OpticalGlassDriver::onHostVisible);
            if (FAILED(hostHr)) {
                lastHr_ = hostHr;
                return hostHr;
            }

            stage_ = 3;
            compositor_ = sharedThreadCompositor();
            winrt::check_hresult(
                compositor_.as<abiDesktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(
                    host_.host(),
                    TRUE,
                    reinterpret_cast<abiDesktop::IDesktopWindowTarget**>(winrt::put_abi(target_))));

            stage_ = 4;
            root_ = compositor_.CreateContainerVisual();
            stage_ = 5;
            for (std::size_t i = 0; i < bands_.size(); ++i) {
                auto& band = bands_[i];
                const int diagnosticBase = 60 + static_cast<int>(i) * 8;
                stage_ = diagnosticBase + 0;
                band.sample = compositor_.CreateBackdropBrush();
                stage_ = diagnosticBase + 1;
                band.visual = compositor_.CreateSpriteVisual();
                stage_ = diagnosticBase + 2;
                band.visual.Brush(band.sample);
                stage_ = diagnosticBase + 3;
                band.mask = compositor_.CreateContainerVisual();
                stage_ = diagnosticBase + 4;
                band.contour = compositor_.CreateRoundedRectangleGeometry();
                stage_ = diagnosticBase + 5;
                band.clip = compositor_.CreateGeometricClip(band.contour);
                stage_ = diagnosticBase + 6;
                band.mask.Clip(band.clip);
                stage_ = diagnosticBase + 7;
                band.mask.Children().InsertAtTop(band.visual);
                root_.Children().InsertAtTop(band.mask);
            }

            stage_ = 7;
            target_.Root(root_);
            static std::uintptr_t nextGen = 0;
            generation_ = ++nextGen;

            RECT rc{};
            GetClientRect(hwnd_, &rc);
            const UINT dpi = GetDpiForWindow(hwnd_);
            layout(
                static_cast<float>((std::max)(1L, rc.right)),
                static_cast<float>((std::max)(1L, rc.bottom)),
                static_cast<float>(dpi ? dpi : 96u) / 96.f);

            if ((params_.flags & kGlassFlagInitiallyVisible) != 0u) {
                host_.setVisible(true);
            }
            lastHr_ = S_OK;
            return S_OK;
        } catch (...) {
            lastHr_ = winrt::to_hresult();
            cleanup();
            return lastHr_;
        }
    }

    Backend backendKind() const noexcept override { return Backend::OpticalGlass; }
    bool refracting() const noexcept override { return true; }

    bool update(const GlassParamsV1& params) noexcept override {
        const float prevRadius = params_.cornerRadiusDip;
        params_ = params;
        normalizeParams(params_);
        if (prevRadius != params_.cornerRadiusDip) {
            layoutW_ = 0.f;
            sync();
        }
        return true;
    }

    void setVisible(bool visible) noexcept override {
        host_.setVisible(visible);
    }

    void setOpacity(float opacity) noexcept override {
        try {
            if (root_) root_.Opacity(clampRange(opacity, 0.f, 1.f));
        } catch (...) {
            lastHr_ = winrt::to_hresult();
        }
    }

    bool setBubbleBeak(float, std::int32_t) noexcept override { return false; }

    void resize(std::uint32_t widthPx, std::uint32_t heightPx, float dpi) noexcept override {
        if (!widthPx || !heightPx) return;
        try {
            layout(static_cast<float>(widthPx), static_cast<float>(heightPx), (dpi > 0.f ? dpi : 96.f) / 96.f);
            sync();
        } catch (...) {
            lastHr_ = winrt::to_hresult();
        }
    }

    void sync() noexcept override {
        if (syncing_ || layingOut_ || !host_.isVisibleFlag() || !host_.host() || !IsWindow(hwnd_)) {
            return;
        }
        if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) {
            host_.updatePosition(0, false);
            return;
        }
        struct Guard {
            bool& f;
            explicit Guard(bool& v) : f(v) { f = true; }
            ~Guard() { f = false; }
        } guard(syncing_);

        RECT wr{}, rc{};
        if (!GetWindowRect(hwnd_, &wr) || !GetClientRect(hwnd_, &rc) || wr.right <= wr.left || wr.bottom <= wr.top) {
            return;
        }
        try {
            const UINT dpi = GetDpiForWindow(hwnd_);
            layout(
                static_cast<float>((std::max)(1L, rc.right - rc.left)),
                static_cast<float>((std::max)(1L, rc.bottom - rc.top)),
                static_cast<float>(dpi ? dpi : 96u) / 96.f);
        } catch (...) {
            lastHr_ = winrt::to_hresult();
            return;
        }
        host_.updatePosition(0, true);
    }

    bool paintControl(HWND, const ControlShapeV1*, std::size_t) noexcept override { return false; }
    void removeControl(HWND) noexcept override {}
    HWND hostHwnd() const noexcept override { return host_.host(); }
    std::uintptr_t generation() const noexcept override { return generation_; }
    HRESULT lastHResult() const noexcept override { return lastHr_; }
    int lastStage() const noexcept override { return stage_; }

private:
    struct Band {
        comp::ContainerVisual mask{nullptr};
        comp::SpriteVisual visual{nullptr};
        comp::CompositionRoundedRectangleGeometry contour{nullptr};
        comp::CompositionGeometricClip clip{nullptr};
        comp::CompositionBackdropBrush sample{nullptr};
    };

    static void onHostSync(void* ctx) noexcept {
        if (auto* self = static_cast<OpticalGlassDriver*>(ctx)) self->sync();
    }
    static void onHostVisible(void*, bool) noexcept {}

    void layout(float w, float h, float scale) {
        if (layingOut_ || (w == layoutW_ && h == layoutH_ && scale == layoutScale_)) return;
        struct Guard {
            bool& f;
            explicit Guard(bool& v) : f(v) { f = true; }
            ~Guard() { f = false; }
        } guard(layingOut_);

        stage_ = 8;
        const bool isPopup = (role_ == SurfaceRole::Menu || role_ == SurfaceRole::Dialog || role_ == SurfaceRole::Tooltip);
        const bool isMainPanel = (role_ == SurfaceRole::MainPanel);
        host_.configureChromeIfNeeded(
            options_.manageDwmFrame && (params_.flags & kGlassFlagDisableDwmChrome) == 0u,
            isPopup,
            isMainPanel,
            (params_.flags & kGlassFlagDisableOwnerChrome) != 0u);

        const float baseRadius = params_.cornerRadiusDip > 0.f
            ? params_.cornerRadiusDip * scale
            : (isMainPanel ? 8.f * scale : 14.f * scale);
        const float radius = (std::min)({baseRadius, w * 0.5f, h * 0.5f});
        const float bevel = (std::min)({12.f * scale, w * 0.22f, h * 0.22f, (std::max)(0.f, radius - 1.f)});
        for (std::size_t i = 0; i < bands_.size(); ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(bands_.size() - 1);
            const float inset = u * bevel;
            const float incidence = std::asin(0.93f * (1.f - u));
            const float offset = bevel * 0.82f * std::tan(incidence - std::asin(std::sin(incidence) / 1.48f));
            const float sx = 1.f + 2.f * offset / w;
            const float sy = 1.f + 2.f * offset / h;
            auto& band = bands_[i];
            band.mask.Size({w, h});
            band.visual.Size({w, h});
            band.visual.CenterPoint({w * 0.5f, h * 0.5f, 0.f});
            band.visual.Scale({sx, sy, 1.f});
            band.visual.Offset({0.f, 0.f, 0.f});
            band.contour.Offset({inset, inset});
            band.contour.Size({w - 2.f * inset, h - 2.f * inset});
            band.contour.CornerRadius({radius - inset, radius - inset});
        }
        layoutW_ = w;
        layoutH_ = h;
        layoutScale_ = scale;
    }

    void cleanup() noexcept {
        try {
            if (target_) {
                target_.Root(nullptr);
                target_.Close();
            }
        } catch (...) {
        }
        for (auto& band : bands_) {
            band = Band{};
        }
        root_ = nullptr;
        target_ = nullptr;
        compositor_ = nullptr;
        host_.detach();
    }

    HWND hwnd_ = nullptr;
    SurfaceRole role_ = SurfaceRole::MainPanel;
    GlassParamsV1 params_{};
    EngineOptions options_{};
    BackdropHost host_;
    float layoutW_ = 0.f;
    float layoutH_ = 0.f;
    float layoutScale_ = 0.f;
    bool syncing_ = false;
    bool layingOut_ = false;
    std::uintptr_t generation_ = 0;
    HRESULT lastHr_ = S_OK;
    int stage_ = 0;

    comp::Compositor compositor_{nullptr};
    comp::Desktop::DesktopWindowTarget target_{nullptr};
    comp::ContainerVisual root_{nullptr};
    std::array<Band, 9> bands_;
};

} // namespace

std::unique_ptr<IBackendDriver> createOpticalGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, HRESULT& outHr, int& outStage) noexcept {
    try {
        auto driver = std::make_unique<OpticalGlassDriver>(hwnd, role, params, options);
        outHr = driver->initialize();
        outStage = driver->lastStage();
        if (FAILED(outHr)) return nullptr;
        return driver;
    } catch (...) {
        outHr = winrt::to_hresult();
        outStage = 0;
        return nullptr;
    }
}

} // namespace dk::material::detail
