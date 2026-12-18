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
                options_.manageDwmFrame && (params_.flags & kGlassFlagDisableDwmChrome) == 0u,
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
            backdropBrush_ = compositor_.CreateBackdropBrush();
            auto blurFx = makeGaussianBlurEffect(
                comp::CompositionEffectSourceParameter(L"Backdrop"),
                clampRange(params_.blur * 0.45f, 0.f, 40.f));
            auto satFx = makeSaturationEffect(
                blurFx.as<winrt::Windows::Graphics::Effects::IGraphicsEffectSource>(),
                clampRange(params_.saturation * 1.12f / 100.f, 0.f, 2.f));
            const auto animated = winrt::single_threaded_vector<winrt::hstring>(
                {L"Blur.BlurAmount", L"Saturation.Saturation"});
            auto effectFactory = compositor_.CreateEffectFactory(satFx, animated);

            baseGlassBrush_ = effectFactory.CreateBrush();
            baseGlassBrush_.SetSourceParameter(L"Backdrop", backdropBrush_);
            refractGlassBrush_ = effectFactory.CreateBrush();
            refractGlassBrush_.SetSourceParameter(L"Backdrop", backdropBrush_);

            outerMask_ = compositor_.CreateContainerVisual();
            outerContour_ = compositor_.CreateRoundedRectangleGeometry();
            outerClip_ = compositor_.CreateGeometricClip(outerContour_);
            outerMask_.Clip(outerClip_);

            baseVisual_ = compositor_.CreateSpriteVisual();
            baseVisual_.Brush(baseGlassBrush_);
            outerMask_.Children().InsertAtTop(baseVisual_);

            for (std::size_t i = 0; i < bands_.size(); ++i) {
                auto& band = bands_[i];
                const int diagnosticBase = 60 + static_cast<int>(i) * 4;
                stage_ = diagnosticBase + 0;
                band.visual = compositor_.CreateSpriteVisual();
                band.visual.Brush((i + 1 == bands_.size()) ? baseGlassBrush_ : refractGlassBrush_);
                stage_ = diagnosticBase + 1;
                band.mask = compositor_.CreateContainerVisual();
                band.contour = compositor_.CreateRoundedRectangleGeometry();
                stage_ = diagnosticBase + 2;
                band.clip = compositor_.CreateGeometricClip(band.contour);
                band.mask.Clip(band.clip);
                stage_ = diagnosticBase + 3;
                band.mask.Children().InsertAtTop(band.visual);
                outerMask_.Children().InsertAtTop(band.mask);
            }

            lightVisual_ = compositor_.CreateSpriteVisual();
            lightBrush_ = compositor_.CreateColorBrush();
            lightVisual_.Brush(lightBrush_);
            outerMask_.Children().InsertAtTop(lightVisual_);

            tintVisual_ = compositor_.CreateSpriteVisual();
            tintBrush_ = compositor_.CreateColorBrush();
            tintVisual_.Brush(tintBrush_);
            outerMask_.Children().InsertAtTop(tintVisual_);

            rimVisual_ = compositor_.CreateShapeVisual();
            outerRimGeo_ = compositor_.CreateRoundedRectangleGeometry();
            outerRimBrush_ = compositor_.CreateLinearGradientBrush();
            outerRimBrush_.MappingMode(comp::CompositionMappingMode::Relative);
            outerRimBrush_.StartPoint({0.f, 0.f});
            outerRimBrush_.EndPoint({1.f, 1.f});
            outerRimShape_ = compositor_.CreateSpriteShape(outerRimGeo_);
            outerRimShape_.StrokeBrush(outerRimBrush_);
            rimVisual_.Shapes().Append(outerRimShape_);

            innerRimGeo_ = compositor_.CreateRoundedRectangleGeometry();
            innerRimBrush_ = compositor_.CreateLinearGradientBrush();
            innerRimBrush_.MappingMode(comp::CompositionMappingMode::Relative);
            innerRimBrush_.StartPoint({0.f, 0.f});
            innerRimBrush_.EndPoint({1.f, 1.f});
            innerRimShape_ = compositor_.CreateSpriteShape(innerRimGeo_);
            innerRimShape_.StrokeBrush(innerRimBrush_);
            rimVisual_.Shapes().Append(innerRimShape_);

            outerMask_.Children().InsertAtTop(rimVisual_);
            root_.Children().InsertAtTop(outerMask_);
            shadow_.initialize(compositor_, root_);

            stage_ = 7;
            target_.Root(root_);
            static std::uintptr_t nextGen = 0;
            generation_ = ++nextGen;

            applyParameters();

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
        try {
            const bool hadShadow = params_.shadowStrength > 0.f;
            const float prevRadius = params_.cornerRadiusDip;
            params_ = params;
            normalizeParams(params_);
            applyParameters();
            if (hadShadow != (params_.shadowStrength > 0.f) || prevRadius != params_.cornerRadiusDip) {
                layoutW_ = 0.f;
                sync();
            }
            lastHr_ = S_OK;
            return true;
        } catch (...) {
            lastHr_ = winrt::to_hresult();
            return false;
        }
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
        if (!getVisibleWindowRect(hwnd_, wr) || !GetClientRect(hwnd_, &rc) || wr.right <= wr.left || wr.bottom <= wr.top) {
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
        host_.updatePosition(layoutPad_ > 0 ? layoutPad_ : 0, true);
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
    };

    static void onHostSync(void* ctx) noexcept {
        if (auto* self = static_cast<OpticalGlassDriver*>(ctx)) self->sync();
    }
    static void onHostVisible(void*, bool) noexcept {}

    int shadowPadPx(float scale) const noexcept {
        if (params_.shadowStrength <= 0.f) return 0;
        return static_cast<int>(std::floor(32.f * scale + 0.5f));
    }

    void applyParameters() {
        if (!baseGlassBrush_ || !refractGlassBrush_ || !tintBrush_ || !lightBrush_) return;

        // Liquid glass keeps a clearer refractive rim and softer frosted core.
        const float baseBlur = clampRange(params_.blur * 0.45f, 0.f, 40.f);
        const float refractBlur = clampRange(params_.blur * 0.14f, 0.f, 10.f);
        const float baseSat = clampRange(params_.saturation * 1.12f / 100.f, 0.f, 2.f);
        const float refractSat = clampRange(params_.saturation * 1.25f / 100.f, 0.f, 2.f);

        baseGlassBrush_.Properties().InsertScalar(L"Blur.BlurAmount", baseBlur);
        baseGlassBrush_.Properties().InsertScalar(L"Saturation.Saturation", baseSat);
        refractGlassBrush_.Properties().InsertScalar(L"Blur.BlurAmount", refractBlur);
        refractGlassBrush_.Properties().InsertScalar(L"Saturation.Saturation", refractSat);

        const float light = (params_.brightness - 100.f) / 100.f;
        const BYTE lval = light >= 0.f ? 255 : 0;
        lightBrush_.Color({255, lval, lval, lval});
        lightVisual_.Opacity(std::abs(light) * 0.85f);

        const int tintPct = static_cast<int>(std::floor(params_.tint + 0.5f));
        const int overlayPct = static_cast<int>(std::floor(params_.overlay + 0.5f));
        const int effOverlay = computeEffectiveOverlayPercent(role_, params_.blendPolicy, overlayPct);
        const BYTE rawAlpha = computeTintAlphaByte(tintPct, effOverlay);
        const BYTE alpha = static_cast<BYTE>(std::floor(static_cast<float>(rawAlpha) * 0.65f + 0.5f));
        const std::uint32_t rgb = params_.rgb;
        tintBrush_.Color({
            alpha,
            static_cast<BYTE>((rgb >> 16) & 0xFFu),
            static_cast<BYTE>((rgb >> 8) & 0xFFu),
            static_cast<BYTE>(rgb & 0xFFu),
        });

        const bool dark = isDark(params_);
        if (outerRimBrush_ && innerRimBrush_) {
            outerRimBrush_.ColorStops().Clear();
            outerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.0f, dark ? winrt::Windows::UI::Color{140, 255, 255, 255}
                                                               : winrt::Windows::UI::Color{210, 255, 255, 255}));
            outerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.5f, dark ? winrt::Windows::UI::Color{38, 220, 232, 255}
                                                               : winrt::Windows::UI::Color{80, 255, 255, 255}));
            outerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(1.0f, dark ? winrt::Windows::UI::Color{96, 255, 255, 255}
                                                               : winrt::Windows::UI::Color{170, 255, 255, 255}));

            innerRimBrush_.ColorStops().Clear();
            innerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.0f, dark ? winrt::Windows::UI::Color{44, 255, 255, 255}
                                                               : winrt::Windows::UI::Color{90, 255, 255, 255}));
            innerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.5f, dark ? winrt::Windows::UI::Color{24, 0, 0, 0}
                                                               : winrt::Windows::UI::Color{26, 20, 30, 48}));
            innerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(1.0f, dark ? winrt::Windows::UI::Color{56, 0, 0, 0}
                                                               : winrt::Windows::UI::Color{48, 20, 30, 48}));
        }

        const float scale = layoutScale_ > 0.f ? layoutScale_ : 1.f;
        shadow_.applyStrength(scale, params_.shadowStrength);
    }

    void layout(float w, float h, float scale) {
        RECT wr{};
        if (getVisibleWindowRect(hwnd_, wr)) {
            w = static_cast<float>((std::max)(1L, wr.right - wr.left));
            h = static_cast<float>((std::max)(1L, wr.bottom - wr.top));
        }
        const int pad = shadowPadPx(scale);
        if (layingOut_ || (w == layoutW_ && h == layoutH_ && scale == layoutScale_ && pad == layoutPad_)) return;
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

        const float padF = static_cast<float>(pad);
        const float baseRadius = params_.cornerRadiusDip > 0.f
            ? std::floor(params_.cornerRadiusDip * scale + 0.5f)
            : (isMainPanel ? std::floor(10.f * scale + 0.5f) : std::floor(14.f * scale + 0.5f));
        const float radius = (std::min)({baseRadius, w * 0.5f, h * 0.5f});

        const float hostW = w + 2.f * padF;
        const float hostH = h + 2.f * padF;
        shadow_.updateLayout(
            hostW, hostH, padF, w, h, radius, 0.f, 0, scale, params_.shadowStrength);

        outerMask_.Offset({padF, padF, 0.f});
        outerMask_.Size({w, h});
        outerContour_.Offset({0.f, 0.f});
        outerContour_.Size({w, h});
        outerContour_.CornerRadius({radius, radius});

        baseVisual_.Size({w, h});
        lightVisual_.Size({w, h});
        tintVisual_.Size({w, h});

        // Decouple refractive bevel thickness from corner radius so optical edges remain visible even on crisp corners.
        const float bevel = (std::min)({18.f * scale, w * 0.18f, h * 0.18f});
        for (std::size_t i = 0; i < bands_.size(); ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(bands_.size() - 1);
            const float inset = u * bevel;
            const float innerW = (std::max)(1.f, w - 2.f * inset);
            const float innerH = (std::max)(1.f, h - 2.f * inset);
            const float innerR = (std::min)({(std::max)(0.f, radius - inset * 0.65f), innerW * 0.5f, innerH * 0.5f});

            float sx = 1.f;
            float sy = 1.f;
            if (i + 1 < bands_.size()) {
                const float incidence = std::asin(0.90f * (1.f - u));
                const float offset = bevel * 0.72f * std::tan(incidence - std::asin(std::sin(incidence) / 1.50f));
                sx = 1.f + 2.f * offset / w;
                sy = 1.f + 2.f * offset / h;
            }

            auto& band = bands_[i];
            band.mask.Size({w, h});
            band.visual.Size({w, h});
            band.visual.CenterPoint({w * 0.5f, h * 0.5f, 0.f});
            band.visual.Scale({sx, sy, 1.f});
            band.visual.Offset({0.f, 0.f, 0.f});
            band.contour.Offset({inset, inset});
            band.contour.Size({innerW, innerH});
            band.contour.CornerRadius({innerR, innerR});
        }

        rimVisual_.Size({w, h});
        const float outerStroke = (std::max)(1.f, 1.25f * scale);
        const float outerInset = outerStroke * 0.5f;
        const float outerRimR = (std::max)(0.f, radius - outerInset);
        outerRimGeo_.Offset({outerInset, outerInset});
        outerRimGeo_.Size({(std::max)(1.f, w - 2.f * outerInset), (std::max)(1.f, h - 2.f * outerInset)});
        outerRimGeo_.CornerRadius({outerRimR, outerRimR});
        outerRimShape_.StrokeThickness(outerStroke);

        const float innerStroke = (std::max)(1.f, 1.0f * scale);
        const float innerInset = outerStroke + innerStroke * 0.5f;
        const float innerRimR = (std::max)(0.f, radius - innerInset);
        innerRimGeo_.Offset({innerInset, innerInset});
        innerRimGeo_.Size({(std::max)(1.f, w - 2.f * innerInset), (std::max)(1.f, h - 2.f * innerInset)});
        innerRimGeo_.CornerRadius({innerRimR, innerRimR});
        innerRimShape_.StrokeThickness(innerStroke);

        layoutW_ = w;
        layoutH_ = h;
        layoutScale_ = scale;
        layoutPad_ = pad;
    }

    void cleanup() noexcept {
        shadow_.reset();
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
        innerRimShape_ = nullptr;
        outerRimShape_ = nullptr;
        innerRimBrush_ = nullptr;
        outerRimBrush_ = nullptr;
        innerRimGeo_ = nullptr;
        outerRimGeo_ = nullptr;
        rimVisual_ = nullptr;
        tintVisual_ = nullptr;
        lightVisual_ = nullptr;
        baseVisual_ = nullptr;
        tintBrush_ = nullptr;
        lightBrush_ = nullptr;
        refractGlassBrush_ = nullptr;
        baseGlassBrush_ = nullptr;
        backdropBrush_ = nullptr;
        outerClip_ = nullptr;
        outerContour_ = nullptr;
        outerMask_ = nullptr;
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
    int layoutPad_ = -1;
    bool syncing_ = false;
    bool layingOut_ = false;
    std::uintptr_t generation_ = 0;
    HRESULT lastHr_ = S_OK;
    int stage_ = 0;

    comp::Compositor compositor_{nullptr};
    comp::Desktop::DesktopWindowTarget target_{nullptr};
    comp::ContainerVisual root_{nullptr};
    ShadowLayerState shadow_;
    comp::ContainerVisual outerMask_{nullptr};
    comp::CompositionRoundedRectangleGeometry outerContour_{nullptr};
    comp::CompositionGeometricClip outerClip_{nullptr};
    comp::CompositionBackdropBrush backdropBrush_{nullptr};
    comp::CompositionEffectBrush baseGlassBrush_{nullptr};
    comp::CompositionEffectBrush refractGlassBrush_{nullptr};
    comp::SpriteVisual baseVisual_{nullptr};
    std::array<Band, 7> bands_;
    comp::SpriteVisual lightVisual_{nullptr};
    comp::SpriteVisual tintVisual_{nullptr};
    comp::CompositionColorBrush lightBrush_{nullptr};
    comp::CompositionColorBrush tintBrush_{nullptr};
    comp::ShapeVisual rimVisual_{nullptr};
    comp::CompositionRoundedRectangleGeometry outerRimGeo_{nullptr};
    comp::CompositionRoundedRectangleGeometry innerRimGeo_{nullptr};
    comp::CompositionSpriteShape outerRimShape_{nullptr};
    comp::CompositionSpriteShape innerRimShape_{nullptr};
    comp::CompositionLinearGradientBrush outerRimBrush_{nullptr};
    comp::CompositionLinearGradientBrush innerRimBrush_{nullptr};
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
