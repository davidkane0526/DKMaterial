#include "MaterialInternal.h"
#include <algorithm>
#include <cmath>

namespace dk::material::detail {

namespace abiDesktop = ABI::Windows::UI::Composition::Desktop;

namespace {

// Minimalist, zero-capture, zero-drag-latency optical glass driver.
// Runs entirely inside DWM's native Windows.UI.Composition graph:
//   1. Single clear low-blur, high-saturation BackdropBrush (no multi-band scaling artifacts)
//   2. Calibrated brightness + translucent tint/overlay layers
//   3. Top curved specular sheen + bottom ambient bounce glow (glass thickness cues)
//   4. Diagonal Fresnel prism rim highlight (luminous edge, no harsh dark border)
//   5. Optional hollow-ring outer shadow via ShadowLayerState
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
                clampRange(params_.blur * 0.42f, 0.f, 36.f));
            auto satFx = makeSaturationEffect(
                blurFx.as<winrt::Windows::Graphics::Effects::IGraphicsEffectSource>(),
                clampRange(params_.saturation * 1.18f / 100.f, 0.f, 2.f));
            const auto animated = winrt::single_threaded_vector<winrt::hstring>(
                {L"Blur.BlurAmount", L"Saturation.Saturation"});
            baseGlassBrush_ = compositor_.CreateEffectFactory(satFx, animated).CreateBrush();
            baseGlassBrush_.SetSourceParameter(L"Backdrop", backdropBrush_);

            outerMask_ = compositor_.CreateContainerVisual();
            outerContour_ = compositor_.CreateRoundedRectangleGeometry();
            outerClip_ = compositor_.CreateGeometricClip(outerContour_);
            outerMask_.Clip(outerClip_);

            baseVisual_ = compositor_.CreateSpriteVisual();
            baseVisual_.Brush(baseGlassBrush_);
            outerMask_.Children().InsertAtTop(baseVisual_);

            lightVisual_ = compositor_.CreateSpriteVisual();
            lightBrush_ = compositor_.CreateColorBrush();
            lightVisual_.Brush(lightBrush_);
            outerMask_.Children().InsertAtTop(lightVisual_);

            tintVisual_ = compositor_.CreateSpriteVisual();
            tintBrush_ = compositor_.CreateColorBrush();
            tintVisual_.Brush(tintBrush_);
            outerMask_.Children().InsertAtTop(tintVisual_);

            stage_ = 6;
            topSheenVisual_ = compositor_.CreateSpriteVisual();
            topSheenBrush_ = compositor_.CreateLinearGradientBrush();
            topSheenBrush_.MappingMode(comp::CompositionMappingMode::Relative);
            topSheenBrush_.StartPoint({0.5f, 0.0f});
            topSheenBrush_.EndPoint({0.5f, 0.56f});
            topSheenVisual_.Brush(topSheenBrush_);
            outerMask_.Children().InsertAtTop(topSheenVisual_);

            bottomGlowVisual_ = compositor_.CreateSpriteVisual();
            bottomGlowBrush_ = compositor_.CreateLinearGradientBrush();
            bottomGlowBrush_.MappingMode(comp::CompositionMappingMode::Relative);
            bottomGlowBrush_.StartPoint({0.5f, 0.70f});
            bottomGlowBrush_.EndPoint({0.5f, 1.0f});
            bottomGlowVisual_.Brush(bottomGlowBrush_);
            outerMask_.Children().InsertAtTop(bottomGlowVisual_);

            rimVisual_ = compositor_.CreateShapeVisual();
            outerRimGeo_ = compositor_.CreateRoundedRectangleGeometry();
            outerRimBrush_ = compositor_.CreateLinearGradientBrush();
            outerRimBrush_.MappingMode(comp::CompositionMappingMode::Relative);
            outerRimBrush_.StartPoint({0.0f, 0.0f});
            outerRimBrush_.EndPoint({1.0f, 1.0f});
            outerRimShape_ = compositor_.CreateSpriteShape(outerRimGeo_);
            outerRimShape_.StrokeBrush(outerRimBrush_);
            rimVisual_.Shapes().Append(outerRimShape_);

            innerRimGeo_ = compositor_.CreateRoundedRectangleGeometry();
            innerRimBrush_ = compositor_.CreateLinearGradientBrush();
            innerRimBrush_.MappingMode(comp::CompositionMappingMode::Relative);
            innerRimBrush_.StartPoint({0.0f, 0.0f});
            innerRimBrush_.EndPoint({1.0f, 1.0f});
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
    static void onHostSync(void* ctx) noexcept {
        if (auto* self = static_cast<OpticalGlassDriver*>(ctx)) self->sync();
    }
    static void onHostVisible(void*, bool) noexcept {}

    int shadowPadPx(float scale) const noexcept {
        if (params_.shadowStrength <= 0.f) return 0;
        return static_cast<int>(std::floor(32.f * scale + 0.5f));
    }

    void applyParameters() {
        if (!baseGlassBrush_ || !tintBrush_ || !lightBrush_) return;

        // Clearer, more vibrant optical glass than matte acrylic, with zero banding artifacts.
        const float glassBlur = clampRange(params_.blur * 0.42f, 0.f, 36.f);
        const float glassSat = clampRange(params_.saturation * 1.18f / 100.f, 0.f, 2.f);
        baseGlassBrush_.Properties().InsertScalar(L"Blur.BlurAmount", glassBlur);
        baseGlassBrush_.Properties().InsertScalar(L"Saturation.Saturation", glassSat);

        const float light = (params_.brightness - 100.f) / 100.f;
        const BYTE lval = light >= 0.f ? 255 : 0;
        lightBrush_.Color({255, lval, lval, lval});
        lightVisual_.Opacity(std::abs(light) * 0.85f);

        const bool dark = isDark(params_);
        const int tintPct = static_cast<int>(std::floor(params_.tint + 0.5f));
        const int overlayPct = static_cast<int>(std::floor(params_.overlay + 0.5f));
        const int effOverlay = computeEffectiveOverlayPercent(role_, params_.blendPolicy, overlayPct);
        const BYTE rawAlpha = computeTintAlphaByte(tintPct, effOverlay);
        const float tintScale = dark ? 0.48f : 0.52f;
        const BYTE alpha = static_cast<BYTE>(std::floor(static_cast<float>(rawAlpha) * tintScale + 0.5f));
        const std::uint32_t rgb = params_.rgb;
        tintBrush_.Color({
            alpha,
            static_cast<BYTE>((rgb >> 16) & 0xFFu),
            static_cast<BYTE>((rgb >> 8) & 0xFFu),
            static_cast<BYTE>(rgb & 0xFFu),
        });

        // 1. Top curved overhead specular catchlight
        if (topSheenBrush_) {
            topSheenBrush_.ColorStops().Clear();
            topSheenBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.00f, dark ? winrt::Windows::UI::Color{42, 255, 255, 255}
                                                                : winrt::Windows::UI::Color{118, 255, 255, 255}));
            topSheenBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.28f, dark ? winrt::Windows::UI::Color{14, 232, 242, 255}
                                                                : winrt::Windows::UI::Color{38, 242, 248, 255}));
            topSheenBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(1.00f, winrt::Windows::UI::Color{0, 255, 255, 255}));
        }

        // 2. Bottom ambient bounce glow (subtle glass volume)
        if (bottomGlowBrush_) {
            bottomGlowBrush_.ColorStops().Clear();
            bottomGlowBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.00f, winrt::Windows::UI::Color{0, 224, 238, 255}));
            bottomGlowBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(1.00f, dark ? winrt::Windows::UI::Color{22, 214, 234, 255}
                                                                : winrt::Windows::UI::Color{50, 238, 246, 255}));
        }

        // 3. Diagonal Fresnel prism specular rim (luminous icy highlights, no dark wireframe border)
        if (outerRimBrush_ && innerRimBrush_) {
            outerRimBrush_.ColorStops().Clear();
            outerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.00f, dark ? winrt::Windows::UI::Color{176, 255, 255, 255}
                                                                : winrt::Windows::UI::Color{235, 255, 255, 255}));
            outerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.28f, dark ? winrt::Windows::UI::Color{54, 224, 238, 255}
                                                                : winrt::Windows::UI::Color{112, 244, 252, 255}));
            outerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.55f, dark ? winrt::Windows::UI::Color{24, 200, 222, 255}
                                                                : winrt::Windows::UI::Color{64, 236, 246, 255}));
            outerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(1.00f, dark ? winrt::Windows::UI::Color{116, 236, 248, 255}
                                                                : winrt::Windows::UI::Color{188, 255, 255, 255}));

            innerRimBrush_.ColorStops().Clear();
            innerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.00f, dark ? winrt::Windows::UI::Color{48, 255, 255, 255}
                                                                : winrt::Windows::UI::Color{96, 255, 255, 255}));
            innerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(0.45f, dark ? winrt::Windows::UI::Color{10, 220, 236, 255}
                                                                : winrt::Windows::UI::Color{24, 240, 248, 255}));
            innerRimBrush_.ColorStops().Append(
                compositor_.CreateColorGradientStop(1.00f, dark ? winrt::Windows::UI::Color{30, 224, 240, 255}
                                                                : winrt::Windows::UI::Color{54, 246, 252, 255}));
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
        topSheenVisual_.Size({w, h});
        bottomGlowVisual_.Size({w, h});
        rimVisual_.Size({w, h});

        const float outerStroke = (std::max)(1.f, 1.25f * scale);
        const float outerInset = outerStroke * 0.5f;
        const float outerRimR = (std::max)(0.f, radius - outerInset);
        outerRimGeo_.Offset({outerInset, outerInset});
        outerRimGeo_.Size({(std::max)(1.f, w - 2.f * outerInset), (std::max)(1.f, h - 2.f * outerInset)});
        outerRimGeo_.CornerRadius({outerRimR, outerRimR});
        outerRimShape_.StrokeThickness(outerStroke);

        const float innerStroke = (std::max)(1.f, 1.4f * scale);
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
        innerRimShape_ = nullptr;
        outerRimShape_ = nullptr;
        innerRimBrush_ = nullptr;
        outerRimBrush_ = nullptr;
        innerRimGeo_ = nullptr;
        outerRimGeo_ = nullptr;
        rimVisual_ = nullptr;
        bottomGlowBrush_ = nullptr;
        bottomGlowVisual_ = nullptr;
        topSheenBrush_ = nullptr;
        topSheenVisual_ = nullptr;
        tintVisual_ = nullptr;
        lightVisual_ = nullptr;
        baseVisual_ = nullptr;
        tintBrush_ = nullptr;
        lightBrush_ = nullptr;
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
    comp::SpriteVisual baseVisual_{nullptr};
    comp::SpriteVisual lightVisual_{nullptr};
    comp::SpriteVisual tintVisual_{nullptr};
    comp::CompositionColorBrush lightBrush_{nullptr};
    comp::CompositionColorBrush tintBrush_{nullptr};
    comp::SpriteVisual topSheenVisual_{nullptr};
    comp::CompositionLinearGradientBrush topSheenBrush_{nullptr};
    comp::SpriteVisual bottomGlowVisual_{nullptr};
    comp::CompositionLinearGradientBrush bottomGlowBrush_{nullptr};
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
