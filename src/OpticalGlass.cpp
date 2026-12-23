#include "CompanionDriver.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace dk::material::detail {

namespace {

using winrt::Windows::UI::Color;

// Mode 6 (Liquid Glass). Runs entirely inside DWM's Windows.UI.Composition graph:
//   1. Single clear low-blur, high-saturation BackdropBrush
//   2. Calibrated brightness + translucent tint/overlay layers
//   3. Top curved specular sheen + bottom ambient bounce glow (glass thickness cues)
//   4. Glass edge: the diagonal Fresnel prism rim (drawn by CompanionDriverBase; by
//      default the 1.1 two-stroke rim, adjustable with setGlassEdge)
//   5. Optional hollow-ring outer shadow (shared with CompositionGlass via the base)
class OpticalGlassDriver final : public CompanionDriverBase {
public:
    OpticalGlassDriver(
        HWND hwnd, SurfaceRole role, const GlassParamsV1& params, const EngineOptions& options)
        : CompanionDriverBase(hwnd, role, params, options) {}

    ~OpticalGlassDriver() noexcept override {
        cleanup();
    }

    Backend backendKind() const noexcept override { return Backend::OpticalGlass; }

protected:
    void buildScene() override {
        const auto& c = compositor();
        backdropBrush_ = c.CreateBackdropBrush();
        baseGlassBrush_ = createGlassBrush(backdropBrush_, glassBlur(), glassSaturation());

        outerMask_ = c.CreateContainerVisual();
        outerContour_ = c.CreateRoundedRectangleGeometry();
        outerClip_ = c.CreateGeometricClip(outerContour_);
        outerMask_.Clip(outerClip_);

        baseVisual_ = c.CreateSpriteVisual();
        baseVisual_.Brush(baseGlassBrush_);
        outerMask_.Children().InsertAtTop(baseVisual_);

        lightVisual_ = c.CreateSpriteVisual();
        lightBrush_ = c.CreateColorBrush();
        lightVisual_.Brush(lightBrush_);
        outerMask_.Children().InsertAtTop(lightVisual_);

        tintVisual_ = c.CreateSpriteVisual();
        tintBrush_ = c.CreateColorBrush();
        tintVisual_.Brush(tintBrush_);
        outerMask_.Children().InsertAtTop(tintVisual_);

        setStage(6);
        topSheenVisual_ = c.CreateSpriteVisual();
        topSheenBrush_ = makeLinearBrush({0.5f, 0.0f}, {0.5f, 0.56f});
        topSheenVisual_.Brush(topSheenBrush_);
        outerMask_.Children().InsertAtTop(topSheenVisual_);

        bottomGlowVisual_ = c.CreateSpriteVisual();
        bottomGlowBrush_ = makeLinearBrush({0.5f, 0.70f}, {0.5f, 1.0f});
        bottomGlowVisual_.Brush(bottomGlowBrush_);
        outerMask_.Children().InsertAtTop(bottomGlowVisual_);

        root().Children().InsertAtTop(outerMask_);
    }

    void applyScene() override {
        if (!baseGlassBrush_ || !tintBrush_ || !lightBrush_) return;

        // Clearer, more vibrant optical glass than matte acrylic.
        applyGlassBrush(baseGlassBrush_, glassBlur(), glassSaturation());
        applyLightLayer(lightVisual_, lightBrush_, 0.85f);

        const bool dark = isDark(params());
        tintBrush_.Color(tintColor(dark ? 0.48f : 0.52f));

        // The highlight gradients only depend on the theme. Rebuilding their colour
        // stops on every update allocated ~15 composition objects per slider tick.
        const int theme = dark ? 1 : 0;
        if (theme != stopsTheme_) {
            applyHighlightStops(dark);
            stopsTheme_ = theme;
        }
    }

    comp::ContainerVisual edgeParent() const noexcept override { return outerMask_; }
    GlassEdgeV1 defaultEdge() const noexcept override { return defaultGlassEdge(MaterialKind::LiquidGlass); }

    void layoutScene(const LayoutInfo& info) override {
        const float w = info.width;
        const float h = info.height;
        const float radius = info.radius;

        outerMask_.Offset({info.originX, info.originY, 0.f});
        outerMask_.Size({w, h});
        outerContour_.Offset({0.f, 0.f});
        outerContour_.Size({w, h});
        outerContour_.CornerRadius({radius, radius});

        baseVisual_.Size({w, h});
        lightVisual_.Size({w, h});
        tintVisual_.Size({w, h});
        topSheenVisual_.Size({w, h});
        bottomGlowVisual_.Size({w, h});
    }

    void releaseScene() noexcept override {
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
        stopsTheme_ = -1;
    }

private:
    float glassBlur() const noexcept { return clampRange(params().blur * 0.42f, 0.f, 36.f); }
    float glassSaturation() const noexcept { return clampRange(params().saturation * 1.18f / 100.f, 0.f, 2.f); }

    comp::CompositionLinearGradientBrush makeLinearBrush(
        winrt::Windows::Foundation::Numerics::float2 start,
        winrt::Windows::Foundation::Numerics::float2 end) const {
        auto brush = compositor().CreateLinearGradientBrush();
        brush.MappingMode(comp::CompositionMappingMode::Relative);
        brush.StartPoint(start);
        brush.EndPoint(end);
        return brush;
    }

    void setStops(comp::CompositionLinearGradientBrush const& brush,
                  std::initializer_list<std::pair<float, Color>> stops) const {
        auto collection = brush.ColorStops();
        collection.Clear();
        for (const auto& [offset, color] : stops) {
            collection.Append(compositor().CreateColorGradientStop(offset, color));
        }
    }

    void applyHighlightStops(bool dark) const {
        // 1. Top curved overhead specular catchlight
        setStops(topSheenBrush_, {
            {0.00f, dark ? Color{42, 255, 255, 255} : Color{118, 255, 255, 255}},
            {0.28f, dark ? Color{14, 232, 242, 255} : Color{38, 242, 248, 255}},
            {1.00f, Color{0, 255, 255, 255}},
        });
        // 2. Bottom ambient bounce glow (subtle glass volume)
        setStops(bottomGlowBrush_, {
            {0.00f, Color{0, 224, 238, 255}},
            {1.00f, dark ? Color{22, 214, 234, 255} : Color{50, 238, 246, 255}},
        });
        // 3. The Fresnel prism rim colours live in glassEdgeStops() (GlassEdge.cpp).
    }

    int stopsTheme_ = -1; // -1 = not built yet, 0 = light, 1 = dark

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
};

} // namespace

std::unique_ptr<IBackendDriver> createOpticalGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, const InitialLook& look, HRESULT& outHr, int& outStage) noexcept {
    try {
        auto driver = std::make_unique<OpticalGlassDriver>(hwnd, role, params, options);
        outHr = driver->initialize(look);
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
