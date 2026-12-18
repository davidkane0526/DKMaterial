#include "MaterialInternal.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace dk::material::detail {

namespace abiDesktop = ABI::Windows::UI::Composition::Desktop;

namespace {

class CompositionGlassDriver final : public IBackendDriver {
public:
    CompositionGlassDriver(
        HWND hwnd, SurfaceRole role, const GlassParamsV1& params, const EngineOptions& options)
        : hwnd_(hwnd), role_(role), params_(params), options_(options) {
        normalizeParams(params_);
    }

    ~CompositionGlassDriver() noexcept override {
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
                &CompositionGlassDriver::onHostSync,
                &CompositionGlassDriver::onHostVisible);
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
            sampleBrush_ = compositor_.CreateBackdropBrush();
            blurVisual_ = compositor_.CreateSpriteVisual();

            auto blurFx = makeGaussianBlurEffect(
                comp::CompositionEffectSourceParameter(L"Backdrop"), params_.blur);
            auto satFx = makeSaturationEffect(
                blurFx.as<winrt::Windows::Graphics::Effects::IGraphicsEffectSource>(),
                params_.saturation / 100.f);
            const auto animated = winrt::single_threaded_vector<winrt::hstring>(
                {L"Blur.BlurAmount", L"Saturation.Saturation"});
            blurBrush_ = compositor_.CreateEffectFactory(satFx, animated).CreateBrush();
            blurBrush_.SetSourceParameter(L"Backdrop", sampleBrush_);
            blurVisual_.Brush(blurBrush_);

            mask_ = compositor_.CreateContainerVisual();
            contour_ = compositor_.CreateRoundedRectangleGeometry();
            maskPathGeo_ = compositor_.CreatePathGeometry();
            clip_ = compositor_.CreateGeometricClip(contour_);
            mask_.Clip(clip_);
            mask_.Children().InsertAtTop(blurVisual_);

            lightVisual_ = compositor_.CreateSpriteVisual();
            lightBrush_ = compositor_.CreateColorBrush();
            lightVisual_.Brush(lightBrush_);
            mask_.Children().InsertAtTop(lightVisual_);

            tintVisual_ = compositor_.CreateSpriteVisual();
            tintBrush_ = compositor_.CreateColorBrush();
            tintVisual_.Brush(tintBrush_);
            mask_.Children().InsertAtTop(tintVisual_);

            root_.Children().InsertAtTop(mask_);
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

    Backend backendKind() const noexcept override { return Backend::CompositionGlass; }
    bool refracting() const noexcept override { return true; }

    bool update(const GlassParamsV1& params) noexcept override {
        try {
            const bool hadShadow = params_.shadowStrength > 0.f;
            const float prevRadius = params_.cornerRadiusDip;
            params_ = params;
            normalizeParams(params_);
            applyParameters();
            if (hadShadow != (params_.shadowStrength > 0.f) || prevRadius != params_.cornerRadiusDip) {
                layoutW_ = 0.f; // force relayout for shadow padding or corner radius change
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
            if (root_) {
                root_.Opacity(clampRange(opacity, 0.f, 1.f));
            }
        } catch (...) {
            lastHr_ = winrt::to_hresult();
        }
    }

    bool setBubbleBeak(float beakHeightDip, std::int32_t direction) noexcept override {
        try {
            const float bh = (direction != 0 && beakHeightDip > 0.f) ? beakHeightDip : 0.f;
            const int bd = bh > 0.f ? (direction > 0 ? 1 : -1) : 0;
            if (beakHeightDip_ != bh || beakDirection_ != bd) {
                beakHeightDip_ = bh;
                beakDirection_ = bd;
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

    bool paintControl(HWND child, const ControlShapeV1* shapes, std::size_t count) noexcept override {
        if (!mask_ || !child || !shapes || !count) return false;
        if (role_ == SurfaceRole::MainPanel) return false;
        try {
            RECT wr{}, cr{};
            POINT origin{};
            if (!getVisibleWindowRect(hwnd_, wr) || !GetClientRect(child, &cr) || !ClientToScreen(child, &origin)) {
                return false;
            }
            const float w = static_cast<float>(cr.right - cr.left);
            const float h = static_cast<float>(cr.bottom - cr.top);
            if (w <= 0.f || h <= 0.f) return false;

            auto& control = controls_[child];
            if (!control.visual) {
                control.visual = compositor_.CreateShapeVisual();
                mask_.Children().InsertAtTop(control.visual);
            }
            control.visual.Offset({static_cast<float>(origin.x - wr.left), static_cast<float>(origin.y - wr.top), 0.f});
            control.visual.Size({w, h});

            if (control.pieces.size() != count) {
                control.visual.Shapes().Clear();
                control.pieces.clear();
                for (std::size_t i = 0; i < count; ++i) {
                    auto geometry = compositor_.CreateRoundedRectangleGeometry();
                    auto brush = compositor_.CreateColorBrush();
                    auto shape = compositor_.CreateSpriteShape(geometry);
                    shape.FillBrush(brush);
                    control.visual.Shapes().Append(shape);
                    control.pieces.push_back({geometry, brush});
                }
            }
            for (std::size_t i = 0; i < count; ++i) {
                const auto& p = shapes[i];
                auto& v = control.pieces[i];
                const float width = static_cast<float>((std::max)(0L, static_cast<long>(p.right) - static_cast<long>(p.left)));
                const float height = static_cast<float>((std::max)(0L, static_cast<long>(p.bottom) - static_cast<long>(p.top)));
                const float radius = (std::min)({p.radius, width * 0.5f, height * 0.5f});
                v.geometry.Offset({static_cast<float>(p.left), static_cast<float>(p.top)});
                v.geometry.Size({width, height});
                v.geometry.CornerRadius({radius, radius});
                const COLORREF cref = static_cast<COLORREF>(p.colorRef);
                v.brush.Color({
                    static_cast<BYTE>(width > 0.f && height > 0.f ? 255 : 0),
                    GetRValue(cref),
                    GetGValue(cref),
                    GetBValue(cref),
                });
            }
            return true;
        } catch (...) {
            lastHr_ = winrt::to_hresult();
            removeControl(child);
            return false;
        }
    }

    void removeControl(HWND child) noexcept override {
        auto it = controls_.find(child);
        if (it == controls_.end()) return;
        try {
            if (it->second.visual && mask_) {
                mask_.Children().Remove(it->second.visual);
            }
        } catch (...) {
        }
        controls_.erase(it);
    }

    HWND hostHwnd() const noexcept override { return host_.host(); }
    std::uintptr_t generation() const noexcept override { return generation_; }
    HRESULT lastHResult() const noexcept override { return lastHr_; }
    int lastStage() const noexcept override { return stage_; }

private:
    struct ControlDrawing {
        comp::ShapeVisual visual{nullptr};
        struct Piece {
            comp::CompositionRoundedRectangleGeometry geometry{nullptr};
            comp::CompositionColorBrush brush{nullptr};
        };
        std::vector<Piece> pieces;
    };

    static void onHostSync(void* ctx) noexcept {
        if (auto* self = static_cast<CompositionGlassDriver*>(ctx)) {
            self->sync();
        }
    }

    static void onHostVisible(void*, bool) noexcept {}

    void applyParameters() {
        if (!blurBrush_ || !tintBrush_ || !lightBrush_) return;
        blurBrush_.Properties().InsertScalar(L"Blur.BlurAmount", params_.blur);
        blurBrush_.Properties().InsertScalar(L"Saturation.Saturation", params_.saturation / 100.f);

        const float light = (params_.brightness - 100.f) / 100.f;
        const BYTE lval = light >= 0.f ? 255 : 0;
        lightBrush_.Color({255, lval, lval, lval});
        lightVisual_.Opacity(std::abs(light));

        const int tintPct = static_cast<int>(std::floor(params_.tint + 0.5f));
        const int overlayPct = static_cast<int>(std::floor(params_.overlay + 0.5f));
        const int effOverlay = computeEffectiveOverlayPercent(role_, params_.blendPolicy, overlayPct);
        const BYTE alpha = computeTintAlphaByte(tintPct, effOverlay);
        const std::uint32_t rgb = params_.rgb;
        tintBrush_.Color({
            alpha,
            static_cast<BYTE>((rgb >> 16) & 0xFFu),
            static_cast<BYTE>((rgb >> 8) & 0xFFu),
            static_cast<BYTE>(rgb & 0xFFu),
        });

        const float scale = layoutScale_ > 0.f ? layoutScale_ : 1.f;
        shadow_.applyStrength(scale, params_.shadowStrength);
    }

    int shadowPadPx(float scale) const noexcept {
        if (params_.shadowStrength <= 0.f) return 0;
        return static_cast<int>(std::floor(32.f * scale + 0.5f));
    }

    void layout(float w, float h, float scale) {
        RECT wr{};
        if (getVisibleWindowRect(hwnd_, wr)) {
            w = static_cast<float>((std::max)(1L, wr.right - wr.left));
            h = static_cast<float>((std::max)(1L, wr.bottom - wr.top));
        }
        const int pad = shadowPadPx(scale);
        if (layingOut_ || (w == layoutW_ && h == layoutH_ && scale == layoutScale_ && pad == layoutPad_)) {
            return;
        }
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
        const float beakPx = (beakDirection_ != 0 && beakHeightDip_ > 0.f)
            ? (std::min)(std::floor(beakHeightDip_ * scale + 0.5f), h * 0.4f)
            : 0.f;
        const float bodyH = (std::max)(1.f, h - beakPx);
        const float rawRadius = (params_.cornerRadiusDip > 0.f)
            ? std::floor(params_.cornerRadiusDip * scale + 0.5f)
            : (isMainPanel ? std::floor(8.f * scale + 0.5f) : std::floor(16.f * scale + 0.5f));
        const float radius = (std::min)({rawRadius, w * 0.5f, bodyH * 0.5f});

        const float hostW = w + 2.f * padF;
        const float hostH = h + 2.f * padF;
        shadow_.updateLayout(
            hostW, hostH, padF, w, h, radius, beakPx, beakDirection_, scale, params_.shadowStrength);

        mask_.Offset({padF, padF, 0.f});
        mask_.Size({w, h});
        blurVisual_.Size({w, h});
        lightVisual_.Size({w, h});
        tintVisual_.Size({w, h});

        if (beakPx > 0.5f && beakDirection_ != 0) {
            auto bubbleSrc = makeBubbleGeometrySource(w, h, radius, beakPx, beakDirection_, scale);
            maskPathGeo_.Path(comp::CompositionPath(bubbleSrc));
            clip_.Geometry(maskPathGeo_);
        } else {
            contour_.Offset({0.f, 0.f});
            contour_.Size({w, h});
            contour_.CornerRadius({radius, radius});
            clip_.Geometry(contour_);
        }

        layoutW_ = w;
        layoutH_ = h;
        layoutScale_ = scale;
        layoutPad_ = pad;
    }

    void cleanup() noexcept {
        controls_.clear();
        shadow_.reset();
        try {
            if (target_) {
                target_.Root(nullptr);
                target_.Close();
            }
        } catch (...) {
        }
        tintVisual_ = nullptr;
        lightVisual_ = nullptr;
        blurVisual_ = nullptr;
        mask_ = nullptr;
        root_ = nullptr;
        contour_ = nullptr;
        maskPathGeo_ = nullptr;
        clip_ = nullptr;
        sampleBrush_ = nullptr;
        blurBrush_ = nullptr;
        lightBrush_ = nullptr;
        tintBrush_ = nullptr;
        target_ = nullptr;
        compositor_ = nullptr;
        host_.detach();
    }

    HWND hwnd_ = nullptr;
    SurfaceRole role_ = SurfaceRole::MainPanel;
    GlassParamsV1 params_{};
    EngineOptions options_{};
    BackdropHost host_;

    float beakHeightDip_ = 0.f;
    int beakDirection_ = 0;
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
    comp::ContainerVisual mask_{nullptr};
    comp::SpriteVisual blurVisual_{nullptr};
    comp::SpriteVisual lightVisual_{nullptr};
    comp::SpriteVisual tintVisual_{nullptr};
    comp::CompositionRoundedRectangleGeometry contour_{nullptr};
    comp::CompositionPathGeometry maskPathGeo_{nullptr};
    comp::CompositionGeometricClip clip_{nullptr};
    comp::CompositionBackdropBrush sampleBrush_{nullptr};
    comp::CompositionEffectBrush blurBrush_{nullptr};
    comp::CompositionColorBrush lightBrush_{nullptr};
    comp::CompositionColorBrush tintBrush_{nullptr};
    std::map<HWND, ControlDrawing> controls_;
};

} // namespace

std::unique_ptr<IBackendDriver> createCompositionGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, HRESULT& outHr, int& outStage) noexcept {
    try {
        auto driver = std::make_unique<CompositionGlassDriver>(hwnd, role, params, options);
        outHr = driver->initialize();
        outStage = driver->lastStage();
        if (FAILED(outHr)) {
            return nullptr;
        }
        return driver;
    } catch (...) {
        outHr = winrt::to_hresult();
        outStage = 0;
        return nullptr;
    }
}

} // namespace dk::material::detail
