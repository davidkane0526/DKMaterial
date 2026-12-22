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

constexpr float kAcrylicNoiseOpacity = 0.02f; // WinUI AcrylicBrush sc_noiseOpacity

// Mode 3 (calibrated Desktop Acrylic) and mode 8 (Persistent Acrylic), clipped to a
// rounded rectangle or bubble shape, plus optional child-control shapes.
//
// Mode 8: backdrop -> blur -> saturation -> exposure, then a tint layer.
// Mode 3: the WinUI AcrylicBrush luminosity recipe in one effect graph:
//   backdrop over an opaque fallback colour -> blur -> saturation
//   -> Blend(Color, LuminosityColor) -> Blend(Luminosity, TintColor) -> exposure
//   -> 2% tiled noise on top.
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
            control.visual.Offset({static_cast<float>(origin.x - body.left), static_cast<float>(origin.y - body.top), 0.f});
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
            if (!styleBuilt_ || styleDark_ != dark || !sameGlassStyle(styleBuiltFor_, style())) {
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
        refractVisual_ = nullptr;
        refractBrush_ = nullptr;
        refractMaskSurface_ = nullptr;
        refractMapSurface_ = nullptr;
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

    void rebuildGlassBrush() {
        dropRefractionBrush();
        styleBuilt_ = false;
        stylePath_ = 0u;
        if (styleOn()) {
            styleBuilt_ = true;
            styleDark_ = isDark(params());
            styleBuiltFor_ = style();
            if (auto brush = createStyleBrush()) {
                blurBrush_ = brush;
                acrylic_ = false;
                blurVisual_.Brush(blurBrush_);
                t_lastAcrylicRecipe = {false, false, false, acrylicNoise_, 0, static_cast<int>(stylePath_)};
                if (refractVisual_) {
                    mask_.Children().Remove(refractVisual_);
                    refractVisual_ = nullptr;
                }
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
    // optional accent cast and the 2% noise. Path 2 replaces the curved sample with a grey
    // at the band strength (the WinUI recipe), when the compositor refuses two samples.
    comp::CompositionEffectBrush createStyleBrush(bool refract = false) {
        GlassStyleRecipe r = glassStyleRecipe(style(), isDark(params()));
        // The refraction layer sees the backdrop bent at the rim (a displacement map, or a
        // lens when the compositor refuses it) with less blur, masked to the bevel band.
        if (refract) r.blur *= kRefractBlurScale;
        // Refraction ladder: displacement map, then lens, each with the size-dependent value
        // animatable (set in updateRefraction) or baked in (brush rebuilt on resize), then
        // the band layer without bending (sharper rim only).
        struct Try { int mode; bool anim; };
        std::vector<Try> modes{{0, false}};
        if (refract) modes = {{1, true}, {1, false}, {2, true}, {2, false}, {3, false}};
        for (const auto [mode, anim] : modes) {
        const auto& c = compositor();
        const auto noise = sharedNoiseBrush(c);
        wchar_t stage = L'G';
        for (const std::uint32_t path : {1u, 2u}) {
            if (path == 1u && r.forceLinear) continue;
            if (refract && path != stylePath_) continue;
            for (const int second : {0, 1}) {
                if (path == 2u && second == 1) continue;
                for (const bool withNoise : {true, false}) {
                    if (withNoise && !noise) continue;
                    try {
                        auto fbA = makeColorSourceEffect(L"FallbackA", r.fallback);
                        IGraphicsEffectSource srcA = comp::CompositionEffectSourceParameter(L"Backdrop");
                        srcA = bend(mode, L"RefractA", L"BevelMapA", srcA, anim);
                        auto onA = makeSourceOverEffect(L"BackdropOnFallbackA", fbA.as<IGraphicsEffectSource>(), srcA);
                        auto blurA = makeNamedBlurEffect(L"Blur", onA.as<IGraphicsEffectSource>(), r.blur);
                        auto satA = makeSaturationEffect(blurA.as<IGraphicsEffectSource>(), r.saturation);
                        IGraphicsEffect lum{nullptr};
                        if (path == 1u) {
                            auto fbB = makeColorSourceEffect(L"FallbackB", r.fallback);
                            IGraphicsEffectSource srcB = comp::CompositionEffectSourceParameter(L"Backdrop2");
                            srcB = bend(mode, L"RefractB", L"BevelMapB", srcB, anim);
                            auto onB = makeSourceOverEffect(L"BackdropOnFallbackB", fbB.as<IGraphicsEffectSource>(), srcB);
                            auto blurB = makeNamedBlurEffect(L"Blur2", onB.as<IGraphicsEffectSource>(), r.blur);
                            lum = makeGlassStyleCurveEffect(blurB.as<IGraphicsEffectSource>(), r);
                        } else {
                            const BYTE g = static_cast<BYTE>(clampRange(r.linearTarget, 0.f, 1.f) * 255.f + 0.5f);
                            const BYTE a = static_cast<BYTE>(clampRange(r.amount, 0.f, 1.f) * 255.f + 0.5f);
                            lum = makeColorSourceEffect(L"StyleTarget", {a, g, g, g});
                        }
                        // WinUI: the Color-named blend takes the foreground's lightness.
                        IGraphicsEffect out = makeBlendEffect(
                            L"StyleLuminosity", static_cast<UINT>(D2D1_BLEND_MODE_COLOR),
                            satA.as<IGraphicsEffectSource>(), lum.as<IGraphicsEffectSource>());
                        if (r.calm < 0.999f) {
                            // After the blend: before it, the lightness step pushes the
                            // colours back out to the gamut edge.
                            out = makeNamedSaturationEffect(L"StyleCalm", out.as<IGraphicsEffectSource>(), r.calm);
                        }
                        if (r.accent.A != 0) {
                            auto acc = makeColorSourceEffect(L"StyleAccent", r.accent);
                            out = makeBlendEffect(L"StyleAccentBlend", static_cast<UINT>(D2D1_BLEND_MODE_LUMINOSITY),
                                                  out.as<IGraphicsEffectSource>(), acc.as<IGraphicsEffectSource>());
                        }
                        if (r.fill.A != 0) {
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
                        if (refract) {
                            out = makeDestinationInEffect(L"BandMaskIn", out.as<IGraphicsEffectSource>(),
                                                          comp::CompositionEffectSourceParameter(L"BandMask"));
                            if (anim && mode != 3) {
                                animated.emplace_back(mode == 1 ? L"RefractA.Scale" : L"RefractA.TransformMatrix");
                                if (path == 1u) {
                                    animated.emplace_back(mode == 1 ? L"RefractB.Scale" : L"RefractB.TransformMatrix");
                                }
                            }
                        }
                        stage = L'F';
                        auto factory = c.CreateEffectFactory(out, winrt::single_threaded_vector<winrt::hstring>(std::move(animated)));
                        stage = L'B';
                        auto brush = factory.CreateBrush();
                        stage = L'P';
                        brush.SetSourceParameter(L"Backdrop", sampleBrush_);
                        if (refract) {
                            if (path == 1u) brush.SetSourceParameter(L"Backdrop2", sampleBrush_);
                            if (withNoise) brush.SetSourceParameter(L"Noise", noise);
                            brush.SetSourceParameter(L"BandMask", refractMaskSurface_);
                            if (mode == 1) {
                                brush.SetSourceParameter(L"BevelMapA", refractMapSurface_);
                                if (path == 1u) brush.SetSourceParameter(L"BevelMapB", refractMapSurface_);
                            }
                            refractTwo_ = path == 1u;
                            refractMode_ = mode;
                            refractAnimated_ = anim;
                            return brush;
                        }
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

    IGraphicsEffectSource bend(int mode, const wchar_t* name, const wchar_t* map, IGraphicsEffectSource const& src,
                               bool anim) {
        if (mode == 1) {
            return makeDisplacementMapEffect(name, src, comp::CompositionEffectSourceParameter(map),
                                             anim ? 1.f : refractScale())
                .as<IGraphicsEffectSource>();
        }
        if (mode == 2) return makeTransform2DEffect(name, src, anim ? kIdentity : refractLens()).as<IGraphicsEffectSource>();
        return src;
    }

    float refractScale() const noexcept { return (std::max)(1.f, 2.f * kRefractShift * refractBand_); }

    // Lens: the outline shows what lies one shift further in (magnify about the centre).
    std::array<float, 6> refractLens() const noexcept {
        const float w = refractInfo_.width, h = refractInfo_.height, shift = kRefractShift * refractBand_;
        const float sx = w / (w - 2.f * shift), sy = h / (h - 2.f * shift);
        return {sx, 0.f, 0.f, sy, w * 0.5f * (1.f - sx), h * 0.5f * (1.f - sy)};
    }

    // Bevel refraction (1.3 preview, style path only): a copy of the style graph whose
    // backdrop is magnified about the centre, so the outline shows what lies `d` further in,
    // masked to the bevel band. The lens plus the rim light is what reads as thickness.
    void layoutRefraction(const LayoutInfo& info, float bandPx) override {
        refractInfo_ = info;
        refractBand_ = bandPx;
        updateRefraction();
    }

    void hideRefraction() noexcept {
        if (refractVisual_) refractVisual_.IsVisible(false);
    }

    void updateRefraction() {
        const float w = refractInfo_.width, h = refractInfo_.height;
        if (refractFailed_ || !mask_ || !blurVisual_ || !styleOn() || stylePath_ == 0u || !(refractBand_ > 1.f) ||
            w < 4.f * refractBand_ || h < 4.f * refractBand_) {
            hideRefraction();
            return;
        }
        try {
            const auto& c = compositor();
            const float shift = kRefractShift * refractBand_;
            const float key[4] = {std::round(w), std::round(h), std::round(refractInfo_.radius * 4.f),
                                  std::round(refractBand_ * 4.f)};
            const bool newSize = !refractMaskSurface_ || !std::equal(std::begin(key), std::end(key), std::begin(refractKey_));
            if (newSize) {
                const UINT pw = static_cast<UINT>(std::lround(w)), ph = static_cast<UINT>(std::lround(h));
                auto m = makeBevelShadeBrush(c, pw, ph, refractInfo_.radius, refractBand_, 0.f, BevelShading{}, 1);
                auto d = makeBevelShadeBrush(c, pw, ph, refractInfo_.radius, refractBand_, 0.f, BevelShading{}, 2, shift);
                if (!m || !d) {
                    refractFailed_ = true;
                    recordRefractionState(-1);
                    hideRefraction();
                    return;
                }
                refractMaskSurface_ = m;
                refractMapSurface_ = d;
                std::copy(std::begin(key), std::end(key), std::begin(refractKey_));
            }
            if (newSize && refractBrush_ && !refractAnimated_ && refractMode_ != 3) refractBrush_ = nullptr; // baked values
            if (!refractBrush_) {
                refractLog_.clear();
                refractBrush_ = createStyleBrush(true);
                recordRefractionLog(refractLog_);
                if (!refractBrush_) {
                    refractFailed_ = true;
                    recordRefractionState(-1);
                    hideRefraction();
                    return;
                }
                recordRefractionState(refractMode_ * 10 + (refractAnimated_ ? 1 : 0));
            } else if (newSize) {
                refractBrush_.SetSourceParameter(L"BandMask", refractMaskSurface_);
                if (refractMode_ == 1) {
                    refractBrush_.SetSourceParameter(L"BevelMapA", refractMapSurface_);
                    if (refractTwo_) refractBrush_.SetSourceParameter(L"BevelMapB", refractMapSurface_);
                }
            }
            if (!refractVisual_) {
                refractVisual_ = c.CreateSpriteVisual();
                mask_.Children().InsertAbove(refractVisual_, blurVisual_);
            }
            refractVisual_.Brush(refractBrush_);
            refractVisual_.Size({w, h});
            if (refractAnimated_) {
                auto props = refractBrush_.Properties();
                if (refractMode_ == 1) {
                    props.InsertScalar(L"RefractA.Scale", refractScale());
                    if (refractTwo_) props.InsertScalar(L"RefractB.Scale", refractScale());
                } else if (refractMode_ == 2) {
                    const auto l = refractLens();
                    const winrt::Windows::Foundation::Numerics::float3x2 m{l[0], l[1], l[2], l[3], l[4], l[5]};
                    props.InsertMatrix3x2(L"RefractA.TransformMatrix", m);
                    if (refractTwo_) props.InsertMatrix3x2(L"RefractB.TransformMatrix", m);
                }
            }
            refractVisual_.IsVisible(true);
        } catch (...) {
            recordGlassToneError(compositor(), winrt::to_hresult());
            recordRefractionState(-1);
            refractFailed_ = true;
            hideRefraction();
        }
    }

    void dropRefractionBrush() noexcept {
        refractBrush_ = nullptr;
        refractFailed_ = false;
        if (refractVisual_) refractVisual_.IsVisible(false);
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
    static constexpr float kRefractBlurScale = 0.35f; // the rim shows the backdrop sharper
    static constexpr float kRefractShift = 1.0f;     // the outline samples one band further in
    static constexpr std::array<float, 6> kIdentity{1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
    comp::SpriteVisual refractVisual_{nullptr};
    comp::CompositionEffectBrush refractBrush_{nullptr};
    comp::CompositionSurfaceBrush refractMaskSurface_{nullptr};
    comp::CompositionSurfaceBrush refractMapSurface_{nullptr};
    int refractMode_ = 0;
    bool refractAnimated_ = false;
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
};

} // namespace

AcrylicRecipeState lastAcrylicRecipeState() noexcept {
    return t_lastAcrylicRecipe;
}

std::unique_ptr<IBackendDriver> createCompositionGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, HRESULT& outHr, int& outStage, bool inWindow) noexcept {
    try {
        auto driver = std::make_unique<CompositionGlassDriver>(hwnd, role, params, options, inWindow);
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
