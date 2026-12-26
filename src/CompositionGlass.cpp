#include "CompanionDriver.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <vector>

namespace dk::material::detail {

namespace {

thread_local AcrylicRecipeState t_lastAcrylicRecipe{};

using winrt::Windows::Graphics::Effects::IGraphicsEffect;
using winrt::Windows::Graphics::Effects::IGraphicsEffectSource;

constexpr float kAcrylicNoiseOpacity = 0.01f; // WinUI uses 0.02 with a coarser tile

// Mode 3 (calibrated Desktop Acrylic) and mode 8 (Persistent Acrylic), clipped to a
// rounded rectangle or bubble shape, plus optional child-control shapes.
//
// Mode 8: backdrop -> blur -> saturation -> exposure, then a tint layer.
// Mode 3: the WinUI AcrylicBrush luminosity recipe in one effect graph:
//   backdrop over an opaque fallback colour -> blur -> saturation
//   -> Blend(Color, LuminosityColor) -> Blend(Luminosity, TintColor) -> exposure
//   -> 1% tiled noise on top.
// If the compositor rejects that graph, mode 3 falls back to the mode 8 layers plus
// the calibrated luminosity overlay (the 1.0 look).
class CompositionGlassDriver final : public CompanionDriverBase {
public:
    CompositionGlassDriver(
        HWND hwnd, SurfaceRole role, const GlassParamsV1& params, const EngineOptions& options, bool inWindow)
        : CompanionDriverBase(hwnd, role, params, options, inWindow) {}

    ~CompositionGlassDriver() noexcept override {
        cleanup();
    }

    Backend backendKind() const noexcept override {
        return inWindow() ? Backend::HostBackdrop : Backend::CompositionGlass;
    }

    bool paintControl(HWND child, const ControlShapeV1* shapes, std::size_t count) noexcept override {
        if (!mask_ || !child || !shapes || !count) return false;
        if (role() == SurfaceRole::MainPanel) return false;
        try {
            RECT body{}, cr{};
            POINT origin{};
            if (!bodyRect(body) || !GetClientRect(child, &cr) || !ClientToScreen(child, &origin)) {
                return false;
            }
            const float w = static_cast<float>(cr.right - cr.left);
            const float h = static_cast<float>(cr.bottom - cr.top);
            if (w <= 0.f || h <= 0.f) return false;

            auto& control = controls_[child];
            if (!control.visual) {
                control.visual = compositor().CreateShapeVisual();
                mask_.Children().InsertAtTop(control.visual);
            }
            control.visual.Offset({static_cast<float>(origin.x - body.left) - glassInset(),
                                   static_cast<float>(origin.y - body.top) - glassInset(), 0.f});
            control.visual.Size({w, h});

            if (control.pieces.size() != count) {
                control.visual.Shapes().Clear();
                control.pieces.clear();
                for (std::size_t i = 0; i < count; ++i) {
                    auto geometry = compositor().CreateRoundedRectangleGeometry();
                    auto brush = compositor().CreateColorBrush();
                    auto shape = compositor().CreateSpriteShape(geometry);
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

protected:
    bool supportsBubbleBeak() const noexcept override { return true; }
    bool supportsGlassTone() const noexcept override { return true; }
    comp::ContainerVisual edgeParent() const noexcept override { return mask_; }

    void buildScene() override {
        const auto& c = compositor();
        sampleBrush_ = createBackdropBrush();
        blurVisual_ = c.CreateSpriteVisual();
        // A bevel changes the glass graph, so build for the edge the first layout will have.
        if (styleOn() && measureGlassLayout(refractInfo_)) refractBand_ = bevelBandPx(refractInfo_);
        rebuildGlassBrush();

        mask_ = c.CreateContainerVisual();
        contour_ = c.CreateRoundedRectangleGeometry();
        maskPathGeo_ = c.CreatePathGeometry();
        clip_ = c.CreateGeometricClip(contour_);
        mask_.Clip(clip_);
        mask_.Children().InsertAtTop(blurVisual_);

        lightVisual_ = c.CreateSpriteVisual();
        lightBrush_ = c.CreateColorBrush();
        lightVisual_.Brush(lightBrush_);
        mask_.Children().InsertAtTop(lightVisual_);

        tintVisual_ = c.CreateSpriteVisual();
        tintBrush_ = c.CreateColorBrush();
        tintVisual_.Brush(tintBrush_);
        mask_.Children().InsertAtTop(tintVisual_);

        root().Children().InsertAtTop(mask_);
    }

    void applyScene() override {
        if (!blurVisual_ || !tintBrush_ || !lightBrush_) return;
        if (styleOn()) {
            const bool dark = isDark(params());
            if (!styleBuilt_ || styleDark_ != dark || !updateStyleBrushes()) {
                rebuildGlassBrush();
            }
            if (stylePath_ != 0u) {
                // The style graph is the whole glass: no light or tint layer on top.
                lightVisual_.IsVisible(false);
                tintVisual_.IsVisible(false);
                return;
            }
        } else if (styleBuilt_) {
            rebuildGlassBrush(); // style turned off: back to the GlassParamsV1 look
        }
        if (wantsAcrylicRecipe() != acrylicRequested_ || toneMode() != toneRequested_ ||
            (toneRequested_ != 0 && std::fabs(toneCurve(!acrylicRequested_).saturation - toneSaturation_) > 0.02f)) {
            // The tone's saturation matrix is fixed in the graph, so a new floor / ceiling
            // (or tint, in mode 8) that changes it rebuilds the brush too.
            // mode 3 <-> mode 8 on the same window, or the tone curve turned on, off or
            // to the other direction (a theme change switches floor and ceiling).
            rebuildGlassBrush();
        }
        if (!blurBrush_) return;
        if (acrylic_) {
            auto props = blurBrush_.Properties();
            props.InsertScalar(L"Blur.BlurAmount", params().blur);
            props.InsertScalar(L"Saturation.Saturation", params().saturation / 100.f);
            props.InsertColor(L"Fallback.Color", acrylicFallbackColor());
            props.InsertColor(L"LuminosityColor.Color", acrylicLuminosityColor());
            props.InsertColor(L"TintColor.Color", acrylicTintColor());
            if (acrylicTone_) {
                applyGlassToneCurve(props, toneCurve(false)); // acrylic blends follow in the graph
            }
            if (acrylicExposure_) {
                props.InsertScalar(L"Exposure.ExposureValue", exposureForBrightness(params().brightness));
                lightVisual_.IsVisible(false);
            } else {
                // No Exposure effect: brightness as a white / black layer, as in 1.0.
                const float signedOpacity = clampRange((params().brightness - 100.f) / 100.f, -1.f, 1.f);
                const BYTE lval = signedOpacity >= 0.f ? 255 : 0;
                lightBrush_.Color({255, lval, lval, lval});
                lightVisual_.Opacity(std::abs(signedOpacity));
                lightVisual_.IsVisible(true);
            }
            tintVisual_.IsVisible(false); // the tint is inside the graph
            return;
        }
        applyGlassBrush(blurBrush_, params().blur, params().saturation / 100.f);
        lightVisual_.IsVisible(true);
        tintVisual_.IsVisible(true);
        applyLightLayer(lightVisual_, lightBrush_, 1.f);
        tintBrush_.Color(tintColor(1.f));
    }

    void layoutScene(const LayoutInfo& info) override {
        const float w = info.width;
        const float h = info.height;
        mask_.Offset({info.originX, info.originY, 0.f});
        mask_.Size({w, h});
        if (info.inset != controlInset_) {
            // Controls keep their place on the owner when the outline changes.
            const float shift = controlInset_ - info.inset;
            for (auto& entry : controls_) {
                if (!entry.second.visual) continue;
                const auto at = entry.second.visual.Offset();
                entry.second.visual.Offset({at.x + shift, at.y + shift, 0.f});
            }
            controlInset_ = info.inset;
        }
        blurVisual_.Size({w, h});
        lightVisual_.Size({w, h});
        tintVisual_.Size({w, h});

        if (info.beakPx > 0.5f && info.beakDir != 0) {
            auto bubbleSrc = makeBubbleGeometrySource(w, h, info.radius, info.beakPx, info.beakDir, info.scale);
            maskPathGeo_.Path(comp::CompositionPath(bubbleSrc));
            clip_.Geometry(maskPathGeo_);
        } else {
            contour_.Offset({0.f, 0.f});
            contour_.Size({w, h});
            contour_.CornerRadius({info.radius, info.radius});
            clip_.Geometry(contour_);
        }
    }

    void releaseScene() noexcept override {
        controls_.clear();
        tintVisual_ = nullptr;
        lightVisual_ = nullptr;
        blurVisual_ = nullptr;
        mask_ = nullptr;
        contour_ = nullptr;
        maskPathGeo_ = nullptr;
        clip_ = nullptr;
        sampleBrush_ = nullptr;
        sampleBrush2_ = nullptr;
        for (auto& side : refractSides_) side = RefractSide{};
        bodyMask_ = nullptr;
        bodyMaskOn_ = false;
        std::fill(std::begin(bodyKey_), std::end(bodyKey_), 0.f);
        refractFailed_ = false;
        std::fill(std::begin(refractKey_), std::end(refractKey_), 0.f);
        styleBuilt_ = false;
        stylePath_ = 0u;
        blurBrush_ = nullptr;
        lightBrush_ = nullptr;
        tintBrush_ = nullptr;
    }

private:
    bool wantsAcrylicRecipe() const noexcept {
        return (params().flags & kGlassFlagInternalLuminosityLayer) != 0u;
    }

    // A new thickness, accent or fill on the graph that is already there. Building a graph
    // makes DWM compile shaders, which dropped frames on every step of a slider (and up to
    // five graphs per window with a glass edge). False: the graph itself has to change.
    bool updateStyleBrushes() {
        if (sameGlassStyle(styleBuiltFor_, style())) return true;
        if (!styleLive_ || stylePath_ == 0u || !blurBrush_ || styleBuiltFor_.flags != style().flags) return false;
        const GlassStyleRecipe r = glassStyleRecipe(style(), styleDark_);
        applyGlassStyleRecipe(blurBrush_.Properties(), r, stylePath_, 1.f);
        for (auto& side : refractSides_) {
            if (!side.brush) continue;
            if (side.live) applyGlassStyleRecipe(side.brush.Properties(), r, stylePath_, kRefractBlurScale);
            else side.brush = nullptr; // rebuilt by updateRefraction()
        }
        styleBuiltFor_ = style();
        updateRefraction();
        return true;
    }

    void rebuildGlassBrush() {
        dropRefractionBrush();
        dropTrackedEffects();
        bodyMaskOn_ = false;
        styleBuilt_ = false;
        stylePath_ = 0u;
        if (styleOn()) {
            styleBuilt_ = true;
            styleDark_ = isDark(params());
            styleBuiltFor_ = style();
            comp::CompositionSurfaceBrush body{nullptr};
            if (refractionWanted() && !inWindow()) {
                body = bodyMaskSurface();
                bodyMaskOn_ = static_cast<bool>(body);
                if (!body) refractFailed_ = true;
            }
            auto brush = createStyleBrush(false, nullptr, body);
            if (!brush && bodyMaskOn_) {
                // Refused with the body mask: no refraction, the plain style glass.
                bodyMaskOn_ = false;
                refractFailed_ = true;
                brush = createStyleBrush();
            }
            if (brush) {
                blurBrush_ = brush;
                styleLive_ = lastBuildLive_;
                acrylic_ = false;
                blurVisual_.Brush(blurBrush_);
                t_lastAcrylicRecipe = {false, false, false, acrylicNoise_, 0, static_cast<int>(stylePath_)};
                updateRefraction();
                return;
            }
            // Refused: fall through to the GlassParamsV1 look (stylePath_ stays 0).
        }
        acrylicRequested_ = wantsAcrylicRecipe();
        toneRequested_ = toneMode();
        toneSaturation_ = toneCurve(!acrylicRequested_).saturation;
        acrylic_ = false;
        acrylicExposure_ = false;
        acrylicNoise_ = false;
        acrylicTone_ = false;
        blurBrush_ = nullptr;
        if (acrylicRequested_) {
            blurBrush_ = createAcrylicBrush();
        }
        acrylic_ = static_cast<bool>(blurBrush_);
        if (!blurBrush_) {
            blurBrush_ = createGlassBrush(sampleBrush_, params().blur, params().saturation / 100.f, toneRequested_ != 0);
        }
        blurVisual_.Brush(blurBrush_);
        t_lastAcrylicRecipe = {acrylicRequested_, acrylic_, acrylicExposure_, acrylicNoise_,
                               (acrylic_ ? acrylicTone_ : glassBrushTone()) ? toneRequested_ : 0, 0};
    }

    // WinUI AcrylicBrush (microsoft-ui-xaml, MIT): TintLuminosityOpacity is given
    // explicitly (systemLuminosity), so the tint keeps the caller's alpha and the
    // luminosity colour is the tint RGB at that opacity.
    winrt::Windows::UI::Color acrylicTintColor() const noexcept { return tintColor(1.f); }

    winrt::Windows::UI::Color acrylicLuminosityColor() const noexcept {
        auto c = tintColor(1.f);
        c.A = static_cast<BYTE>(std::floor(clampRange(params().systemLuminosity, 0.f, 100.f) * 2.55f + 0.5f));
        return c;
    }

    winrt::Windows::UI::Color acrylicFallbackColor() const noexcept {
        // Opaque layer under the backdrop so the blur never mixes with transparency.
        auto c = tintColor(1.f);
        c.A = 255;
        return c;
    }

    comp::CompositionEffectBrush createAcrylicBrush() {
        const auto& c = compositor();
        const auto noise = sharedNoiseBrush(c);
        for (const bool withTone : {toneRequested_ != 0, false}) {
            for (const bool withExposure : {true, false}) {
                for (const bool withNoise : {true, false}) {
                    if (withNoise && !noise) continue;
                    try {
                        auto fallbackFx = makeColorSourceEffect(L"Fallback", acrylicFallbackColor());
                        auto backdropOnFallback = makeSourceOverEffect(
                            L"BackdropOnFallback", fallbackFx.as<IGraphicsEffectSource>(),
                            comp::CompositionEffectSourceParameter(L"Backdrop"));
                        auto blurFx = makeGaussianBlurEffect(backdropOnFallback.as<IGraphicsEffectSource>(), params().blur);
                        auto satFx = makeSaturationEffect(blurFx.as<IGraphicsEffectSource>(), params().saturation / 100.f);
                        // The tone remaps the blurred backdrop's brightness before the
                        // acrylic blends, which take their luminosity from it.
                        IGraphicsEffect backdropFx = satFx;
                        if (withTone) {
                            backdropFx = makeGlassToneEffect(satFx.as<IGraphicsEffectSource>(), toneCurve(false));
                        }
                        // Mode values copied from WinUI, which notes that the Color and
                        // Luminosity names are swapped relative to what each step does.
                        auto lumFx = makeColorSourceEffect(L"LuminosityColor", acrylicLuminosityColor());
                        auto lumBlend = makeBlendEffect(
                            L"LuminosityBlend", static_cast<UINT>(D2D1_BLEND_MODE_COLOR),
                            backdropFx.as<IGraphicsEffectSource>(), lumFx.as<IGraphicsEffectSource>());
                        auto tintFx = makeColorSourceEffect(L"TintColor", acrylicTintColor());
                        IGraphicsEffect out = makeBlendEffect(
                            L"TintBlend", static_cast<UINT>(D2D1_BLEND_MODE_LUMINOSITY),
                            lumBlend.as<IGraphicsEffectSource>(), tintFx.as<IGraphicsEffectSource>());

                        std::vector<winrt::hstring> animated{
                            L"Blur.BlurAmount", L"Saturation.Saturation", L"Fallback.Color",
                            L"LuminosityColor.Color", L"TintColor.Color"};
                        if (withTone) appendGlassToneAnimatable(animated);
                        if (withExposure) {
                            // After the blends, which would otherwise replace the luminosity.
                            out = makeExposureEffect(out.as<IGraphicsEffectSource>(),
                                                     exposureForBrightness(params().brightness));
                            animated.emplace_back(L"Exposure.ExposureValue");
                        }
                        if (withNoise) {
                            auto wrap = makeWrapEffect(comp::CompositionEffectSourceParameter(L"Noise"));
                            auto noiseFx = makeOpacityEffect(L"NoiseOpacity", wrap.as<IGraphicsEffectSource>(),
                                                             kAcrylicNoiseOpacity);
                            out = makeSourceOverEffect(L"WithNoise", out.as<IGraphicsEffectSource>(),
                                                       noiseFx.as<IGraphicsEffectSource>());
                        }
                        auto factory = c.CreateEffectFactory(out, winrt::single_threaded_vector<winrt::hstring>(std::move(animated)));
                        trackEffect(factory);
                        auto brush = factory.CreateBrush();
                        brush.SetSourceParameter(L"Backdrop", sampleBrush_);
                        if (withNoise) brush.SetSourceParameter(L"Noise", noise);
                        acrylicExposure_ = withExposure;
                        acrylicNoise_ = withNoise;
                        acrylicTone_ = withTone;
                        return brush;
                    } catch (...) {
                        if (withTone) recordGlassToneError(c, winrt::to_hresult());
                    }
                }
            }
            if (toneRequested_ == 0) break; // without the tone there is nothing else to try
        }
        return nullptr;
    }

    // Glass style (1.3 preview): blur -> saturation for the colour, a curved second sample
    // for the lightness, joined by the luminosity blend (WinUI's Color-named step), then an
    // optional accent cast and the 1% noise. Path 2 replaces the curved sample with a grey
    // at the band strength (the WinUI recipe), when the compositor refuses two samples.
    comp::CompositionEffectBrush createStyleBrush(bool refract = false,
                                                  comp::CompositionSurfaceBrush const& bandMask = nullptr,
                                                  comp::CompositionSurfaceBrush const& bodyMask = nullptr) {
        GlassStyleRecipe r = glassStyleRecipe(style(), isDark(params()));
        // The refraction layer sees the backdrop through a lens (magnified about the centre,
        // so the rim shows what lies further in) with less blur, masked to the bevel band.
        if (refract) r.blur *= kRefractBlurScale;
        // The lens goes after the blur: the compositor refuses D2D's displacement map, and a
        // transform on the backdrop sample or the fallback composite.
        struct Try { int mode; bool anim; bool live; };
        // live: the values that follow GlassStyleV1 are animatable, so a new style needs no
        // new graph. Without it (compositor refused) every change builds one, as in 1.3.0.
        std::vector<Try> modes{{0, false, true}, {0, false, false}};
        if (refract) modes = {{4, true, true}, {4, true, false}};
        for (const auto [mode, anim, live] : modes) {
        const auto& c = compositor();
        const auto noise = sharedNoiseBrush(c);
        wchar_t stage = L'G';
        for (const std::uint32_t path : {1u, 2u}) {
            if (path == 1u && r.forceLinear) continue;
            if (refract && path != stylePath_) continue;
            // The soft curve comes first, even if it only works with fixed values.
            if (live && !refract && path == 2u && !r.forceLinear) continue;
            for (const int second : {0, 1}) {
                if (path == 2u && second == 1) continue;
                for (const bool withNoise : {true, false}) {
                    if (withNoise && !noise) continue;
                    try {
                        auto fbA = makeColorSourceEffect(L"FallbackA", r.fallback);
                        IGraphicsEffectSource srcA = comp::CompositionEffectSourceParameter(L"Backdrop");
                        IGraphicsEffectSource onA = makeSourceOverEffect(L"BackdropOnFallbackA", fbA.as<IGraphicsEffectSource>(), srcA)
                                                        .as<IGraphicsEffectSource>();
                        if (mode == 2) onA = bend(mode, L"RefractA", nullptr, onA, anim);
                        IGraphicsEffectSource blurA = makeNamedBlurEffect(L"Blur", onA, r.blur).as<IGraphicsEffectSource>();
                        if (mode == 4) blurA = bend(2, L"RefractA", nullptr, blurA, anim);
                        auto satA = makeSaturationEffect(blurA, r.saturation);
                        IGraphicsEffect lum{nullptr};
                        if (path == 1u) {
                            auto fbB = makeColorSourceEffect(L"FallbackB", r.fallback);
                            IGraphicsEffectSource srcB = comp::CompositionEffectSourceParameter(L"Backdrop2");
                            IGraphicsEffectSource onB = makeSourceOverEffect(L"BackdropOnFallbackB", fbB.as<IGraphicsEffectSource>(), srcB)
                                                            .as<IGraphicsEffectSource>();
                            if (mode == 2) onB = bend(mode, L"RefractB", nullptr, onB, anim);
                            IGraphicsEffectSource blurB = makeNamedBlurEffect(L"Blur2", onB, r.blur).as<IGraphicsEffectSource>();
                            if (mode == 4) blurB = bend(2, L"RefractB", nullptr, blurB, anim);
                            lum = makeGlassStyleCurveEffect(blurB, r);
                        } else {
                            lum = makeColorSourceEffect(L"StyleTarget", glassStyleLinearColor(r));
                        }
                        // WinUI: the Color-named blend takes the foreground's lightness.
                        IGraphicsEffect out = makeBlendEffect(
                            L"StyleLuminosity", static_cast<UINT>(D2D1_BLEND_MODE_COLOR),
                            satA.as<IGraphicsEffectSource>(), lum.as<IGraphicsEffectSource>());
                        // After the blend: before it, the lightness step pushes the
                        // colours back out to the gamut edge.
                        out = makeNamedSaturationEffect(L"StyleCalm", out.as<IGraphicsEffectSource>(), r.calm);
                        // A live graph always holds the accent and fill steps (at opacity 0
                        // they change nothing), so moving off 0 needs no new graph either.
                        if (live || r.accent.A != 0) {
                            auto acc = makeColorSourceEffect(L"StyleAccent", r.accent);
                            out = makeBlendEffect(L"StyleAccentBlend", static_cast<UINT>(D2D1_BLEND_MODE_LUMINOSITY),
                                                  out.as<IGraphicsEffectSource>(), acc.as<IGraphicsEffectSource>());
                        }
                        if (live || r.fill.A != 0) {
                            auto fill = makeColorSourceEffect(L"StyleFill", r.fill);
                            out = makeSourceOverEffect(L"StyleFillOver", out.as<IGraphicsEffectSource>(),
                                                       fill.as<IGraphicsEffectSource>());
                        }
                        if (withNoise) {
                            auto wrap = makeWrapEffect(comp::CompositionEffectSourceParameter(L"Noise"));
                            auto noiseFx = makeOpacityEffect(L"NoiseOpacity", wrap.as<IGraphicsEffectSource>(),
                                                             kAcrylicNoiseOpacity);
                            out = makeSourceOverEffect(L"WithNoise", out.as<IGraphicsEffectSource>(),
                                                       noiseFx.as<IGraphicsEffectSource>());
                        }
                        std::vector<winrt::hstring> animated;
                        if (live) appendGlassStyleAnimatable(animated, path);
                        if (!refract && bodyMask) {
                            // The band belongs to the refraction layers, which must see the
                            // desktop there, not this glass (their backdrop is what lies below).
                            out = makeDestinationInEffect(L"BodyMaskIn", out.as<IGraphicsEffectSource>(),
                                                          comp::CompositionEffectSourceParameter(L"BodyMask"));
                        }
                        if (refract) {
                            out = makeDestinationInEffect(L"BandMaskIn", out.as<IGraphicsEffectSource>(),
                                                          comp::CompositionEffectSourceParameter(L"BandMask"));
                            if (anim && mode != 3) {
                                animated.emplace_back(L"RefractA.TransformMatrix");
                                if (path == 1u) animated.emplace_back(L"RefractB.TransformMatrix");
                            }
                        }
                        stage = L'F';
                        recordGlassStyleGraphBuild();
                        auto factory = c.CreateEffectFactory(out, winrt::single_threaded_vector<winrt::hstring>(std::move(animated)));
                        stage = L'B';
                        trackEffect(factory);
                        auto brush = factory.CreateBrush();
                        stage = L'P';
                        if (live) applyGlassStyleRecipe(brush.Properties(), glassStyleRecipe(style(), isDark(params())), path,
                                                        refract ? kRefractBlurScale : 1.f);
                        lastBuildLive_ = live;
                        brush.SetSourceParameter(L"Backdrop", sampleBrush_);
                        if (refract) {
                            if (path == 1u) brush.SetSourceParameter(L"Backdrop2", sampleBrush_);
                            if (withNoise) brush.SetSourceParameter(L"Noise", noise);
                            brush.SetSourceParameter(L"BandMask", bandMask);
                            refractTwo_ = path == 1u;
                            refractMode_ = mode;
                            refractAnimated_ = anim;
                            refractNoise_ = withNoise;
                            refractFactory_ = factory;
                            return brush;
                        }
                        if (!refract && bodyMask) brush.SetSourceParameter(L"BodyMask", bodyMask);
                        if (path == 1u) {
                            if (second == 0) {
                                brush.SetSourceParameter(L"Backdrop2", sampleBrush_);
                            } else {
                                if (!sampleBrush2_) sampleBrush2_ = createBackdropBrush();
                                brush.SetSourceParameter(L"Backdrop2", sampleBrush2_);
                            }
                        }
                        if (withNoise) brush.SetSourceParameter(L"Noise", noise);
                        stylePath_ = path;
                        acrylicNoise_ = withNoise;
                        return brush;
                    } catch (...) {
                        const HRESULT hr = winrt::to_hresult();
                        recordGlassToneError(c, hr);
                        if (refract) {
                            wchar_t buf[48]{};
                            swprintf_s(buf, L"m%d%ls %lc%08X ", mode, anim ? L"a" : L"f", stage, static_cast<unsigned>(hr));
                            refractLog_ += buf;
                        }
                    }
                }
            }
        }
        }
        if (!refract) stylePath_ = 0u;
        return nullptr;
    }

    IGraphicsEffectSource bend(int mode, const wchar_t* name, const wchar_t* /*unused*/, IGraphicsEffectSource const& src,
                               bool anim) {
        if (mode == 2) return makeTransform2DEffect(name, src, kIdentity).as<IGraphicsEffectSource>(); // matrix set later
        return src;
    }


    // One more brush of the band graph createStyleBrush() has just built. The four sides
    // differ only in their mask and matrix, so the compositor compiles one graph for them.
    comp::CompositionEffectBrush bandBrush(comp::CompositionSurfaceBrush const& bandMask) {
        auto brush = refractFactory_.CreateBrush();
        if (lastBuildLive_) {
            applyGlassStyleRecipe(brush.Properties(), glassStyleRecipe(style(), isDark(params())), stylePath_,
                                  kRefractBlurScale);
        }
        brush.SetSourceParameter(L"Backdrop", sampleBrush_);
        if (refractTwo_) brush.SetSourceParameter(L"Backdrop2", sampleBrush_);
        if (refractNoise_) brush.SetSourceParameter(L"Noise", sharedNoiseBrush(compositor()));
        brush.SetSourceParameter(L"BandMask", bandMask);
        return brush;
    }

    // Bevel refraction (1.3 preview, style path only): the rim magnifies what lies under
    // it, like the rounded edge of a thick glass pane. Each side's band is its own small
    // layer, a copy of the style graph with less blur, stretched outwards from the band's
    // inner end (so the outline shows what lies kRefractShift bands further in and the
    // inner end joins the body), masked to that side's share of the band.
    void layoutRefraction(const LayoutInfo& info, float bandPx) override {
        refractInfo_ = info;
        refractBand_ = bandPx;
        updateRefraction();
    }

    void hideRefraction() noexcept {
        for (auto& side : refractSides_) {
            if (side.visual) side.visual.IsVisible(false);
        }
    }

    bool refractionWanted() const noexcept {
        const float w = refractInfo_.width, h = refractInfo_.height;
        return !refractFailed_ && styleOn() && refractBand_ > 1.f && w >= 4.f * refractBand_ && h >= 4.f * refractBand_;
    }

    // Full-size body mask (1 - band), rebuilt when the size or the band changes.
    comp::CompositionSurfaceBrush bodyMaskSurface() {
        const float w = refractInfo_.width, h = refractInfo_.height;
        const float key[4] = {std::round(w), std::round(h), std::round(refractInfo_.radius * 4.f),
                              std::round(refractBand_ * 4.f)};
        if (!bodyMask_ || !std::equal(std::begin(key), std::end(key), std::begin(bodyKey_))) {
            bodyMask_ = makeBevelShadeBrush(compositor(), static_cast<UINT>(std::lround(w)), static_cast<UINT>(std::lround(h)),
                                            refractInfo_.radius, refractBand_, 0.f, BevelShading{}, 2);
            std::copy(std::begin(key), std::end(key), std::begin(bodyKey_));
        }
        return bodyMask_;
    }

    void updateRefraction() {
        if (!mask_ || !blurVisual_ || !styleOn() || stylePath_ == 0u) {
            hideRefraction();
            return;
        }
        // The body mask is in the main graph: turning it on or off rebuilds the glass.
        const bool wantBody = refractionWanted() && !inWindow();
        if (wantBody != bodyMaskOn_) {
            rebuildGlassBrush(); // calls back here once built, with the two in step
            return;
        }
        if (!refractionWanted()) {
            hideRefraction();
            return;
        }
        if (bodyMaskOn_) {
            const auto body = bodyMaskSurface();
            if (body && blurBrush_) blurBrush_.SetSourceParameter(L"BodyMask", body);
        }
        try {
            const auto& c = compositor();
            const float w = refractInfo_.width, h = refractInfo_.height;
            const float key[4] = {std::round(w), std::round(h), std::round(refractInfo_.radius * 4.f),
                                  std::round(refractBand_ * 4.f) + (bodyMaskOn_ ? 0.5f : 0.f)};
            const bool newSize = !refractSides_[0].mask || !std::equal(std::begin(key), std::end(key), std::begin(refractKey_));
            const UINT pw = static_cast<UINT>(std::lround(w)), ph = static_cast<UINT>(std::lround(h));
            const float bw = std::ceil(refractBand_);
            const float depth = bevelSideDepthPx(refractInfo_.radius, refractBand_);
            refractFactory_ = nullptr;
            for (int i = 0; i < 4; ++i) {
                auto& side = refractSides_[i];
                if (newSize) {
                    // Under the body (companion): the body fades out over the band, so these
                    // layers are opaque there, or the desktop below would show through. Over
                    // the body (in-window, host backdrop): they fade in themselves.
                    side.mask = makeBevelShadeBrush(c, pw, ph, refractInfo_.radius, refractBand_, 0.f, BevelShading{},
                                                    bodyMaskOn_ ? 3 : 1, i);
                    if (!side.mask) throw winrt::hresult_error(E_FAIL);
                    if (side.brush) side.brush.SetSourceParameter(L"BandMask", side.mask);
                }
                if (!side.brush) {
                    refractLog_.clear();
                    side.brush = refractFactory_ ? bandBrush(side.mask) : createStyleBrush(true, side.mask);
                    side.live = lastBuildLive_;
                    recordRefractionLog(refractLog_);
                    if (!side.brush) throw winrt::hresult_error(E_NOINTERFACE);
                }
                if (!side.visual || side.under != bodyMaskOn_) {
                    if (side.visual) mask_.Children().Remove(side.visual);
                    side.visual = c.CreateSpriteVisual();
                    // Under the body they sample the desktop; over it, the glass.
                    if (bodyMaskOn_) mask_.Children().InsertBelow(side.visual, blurVisual_);
                    else mask_.Children().InsertAbove(side.visual, blurVisual_);
                    side.under = bodyMaskOn_;
                }
                side.visual.Brush(side.brush);
                // The side's strip, and the stretch about the band's inner end (k > 1 magnifies).
                const bool vertical = i == 0 || i == 2; // left / right
                const float bandW = vertical ? (std::min)(depth, w) : w, bandH = vertical ? h : (std::min)(depth, h);
                side.visual.Offset({i == 2 ? w - bandW : 0.f, i == 3 ? h - bandH : 0.f, 0.f});
                side.visual.Size({bandW, bandH});
                const float shift = kRefractShift * refractBand_;
                const float k = refractBand_ / (refractBand_ - shift);
                winrt::Windows::Foundation::Numerics::float3x2 m{1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
                if (i == 0) { m.m11 = k; m.m31 = bw * (1.f - k); }           // inner end at x = bw
                if (i == 2) { m.m11 = k; m.m31 = (bandW - bw) * (1.f - k); } // and from the right
                if (i == 1) { m.m22 = k; m.m32 = bw * (1.f - k); }
                if (i == 3) { m.m22 = k; m.m32 = (bandH - bw) * (1.f - k); }
                auto props = side.brush.Properties();
                props.InsertMatrix3x2(L"RefractA.TransformMatrix", m);
                if (refractTwo_) props.InsertMatrix3x2(L"RefractB.TransformMatrix", m);
                side.visual.IsVisible(true);
            }
            refractFactory_ = nullptr;
            if (newSize) std::copy(std::begin(key), std::end(key), std::begin(refractKey_));
            recordRefractionState(refractMode_ * 10 + 1);
        } catch (...) {
            recordGlassToneError(compositor(), winrt::to_hresult());
            recordRefractionState(-1);
            refractFactory_ = nullptr;
            refractFailed_ = true;
            hideRefraction();
            if (bodyMaskOn_) rebuildGlassBrush(); // give the band back to the body
        }
    }

    void dropRefractionBrush() noexcept {
        for (auto& side : refractSides_) side.brush = nullptr;
        hideRefraction();
    }

public:
    std::uint32_t glassStylePath() const noexcept override { return stylePath_; }

private:
    struct ControlDrawing {
        comp::ShapeVisual visual{nullptr};
        struct Piece {
            comp::CompositionRoundedRectangleGeometry geometry{nullptr};
            comp::CompositionColorBrush brush{nullptr};
        };
        std::vector<Piece> pieces;
    };

    comp::ContainerVisual mask_{nullptr};
    comp::SpriteVisual blurVisual_{nullptr};
    comp::SpriteVisual lightVisual_{nullptr};
    comp::SpriteVisual tintVisual_{nullptr};
    comp::CompositionRoundedRectangleGeometry contour_{nullptr};
    comp::CompositionPathGeometry maskPathGeo_{nullptr};
    comp::CompositionGeometricClip clip_{nullptr};
    comp::CompositionBackdropBrush sampleBrush_{nullptr};
    comp::CompositionBackdropBrush sampleBrush2_{nullptr};
    static constexpr float kRefractBlurScale = 0.45f; // the rim shows the backdrop a little sharper
    static constexpr float kRefractShift = 0.6f;     // the outline shows what lies 0.6 band further in
    static constexpr std::array<float, 6> kIdentity{1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    struct RefractSide {
        comp::SpriteVisual visual{nullptr};
        comp::CompositionEffectBrush brush{nullptr};
        comp::CompositionSurfaceBrush mask{nullptr};
        bool under = false;
        bool live = false; // takes applyGlassStyleRecipe()
    };
    RefractSide refractSides_[4]; // left, top, right, bottom
    comp::CompositionSurfaceBrush bodyMask_{nullptr};
    float bodyKey_[4]{};
    bool bodyMaskOn_ = false;
    int refractMode_ = 0;
    bool refractAnimated_ = false;
    bool refractNoise_ = false;
    comp::CompositionEffectFactory refractFactory_{nullptr}; // set only while the sides are built
    std::wstring refractLog_;
    LayoutInfo refractInfo_{};
    float refractBand_ = 0.f;
    float refractKey_[4]{};
    bool refractTwo_ = false;
    bool refractFailed_ = false;
    comp::CompositionEffectBrush blurBrush_{nullptr};
    comp::CompositionColorBrush lightBrush_{nullptr};
    comp::CompositionColorBrush tintBrush_{nullptr};
    std::map<HWND, ControlDrawing> controls_;
    float controlInset_ = 0.f; // glass inset the control offsets were made for
    bool acrylicRequested_ = false;
    bool acrylic_ = false;
    bool acrylicExposure_ = false;
    bool acrylicNoise_ = false;
    bool acrylicTone_ = false;
    int toneRequested_ = 0; // toneMode() the brush was built for
    float toneSaturation_ = 1.f;
    bool styleBuilt_ = false;
    bool styleDark_ = false;
    GlassStyleV1 styleBuiltFor_{};
    std::uint32_t stylePath_ = 0u;
    bool styleLive_ = false;     // blurBrush_ takes applyGlassStyleRecipe()
    bool lastBuildLive_ = false; // what createStyleBrush() built last
};

} // namespace

AcrylicRecipeState lastAcrylicRecipeState() noexcept {
    return t_lastAcrylicRecipe;
}

std::unique_ptr<IBackendDriver> createCompositionGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, const InitialLook& look, HRESULT& outHr, int& outStage, bool inWindow) noexcept {
    try {
        auto driver = std::make_unique<CompositionGlassDriver>(hwnd, role, params, options, inWindow);
        outHr = driver->initialize(look);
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
