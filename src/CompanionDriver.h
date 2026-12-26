#pragma once
#include "MaterialInternal.h"
#include <vector>

namespace dk::material::detail {

// Shared base for the backends that draw into a companion BackdropHost window placed
// right behind the owner (CompositionGlass and OpticalGlass). It owns the host window,
// the DesktopWindowTarget, the root visual and the optional outer shadow, and runs the
// common attach / sync / layout / teardown flow. Derived classes only build and lay out
// their own visual tree under root().
class CompanionDriverBase : public IBackendDriver {
public:
    ~CompanionDriverBase() noexcept override;

    HRESULT initialize(const InitialLook& look = {}) noexcept;

    bool refracting() const noexcept override { return true; }
    bool update(const GlassParamsV1& params) noexcept override;
    void setVisible(bool visible) noexcept override;
    void setOpacity(float opacity) noexcept override;
    bool setBubbleBeak(float beakHeightDip, std::int32_t direction) noexcept override;
    void resize(std::uint32_t widthPx, std::uint32_t heightPx, float dpi) noexcept override;
    void sync() noexcept override;
    bool paintControl(HWND, const ControlShapeV1*, std::size_t) noexcept override { return false; }
    void removeControl(HWND) noexcept override {}
    HWND hostHwnd() const noexcept override { return host_.host(); }
    std::uintptr_t generation() const noexcept override { return generation_; }
    HRESULT lastHResult() const noexcept override { return lastHr_; }
    int lastStage() const noexcept override { return stage_; }
    bool setGlassEdge(const GlassEdgeV1& edge) noexcept override;
    bool setGlassTone(const GlassToneV1& tone) noexcept override;
    bool setGlassStyle(const GlassStyleV1* style) noexcept override;
    bool setElevation(const ElevationV1* elevation) noexcept override;
    bool ready() noexcept override;

protected:
    struct LayoutInfo {
        float originX = 0.f;  // where the body starts inside the target (pad, or client offset)
        float originY = 0.f;
        float width = 1.f;    // body width in physical pixels
        float height = 1.f;   // body height (beak included) in physical pixels
        float scale = 1.f;    // DPI / 96
        float pad = 0.f;      // shadow padding around the body
        float radius = 0.f;   // clamped corner radius in pixels
        float beakPx = 0.f;   // bubble beak height in pixels (0 when none)
        int beakDir = 0;      // -1 top, +1 bottom
        float inset = 0.f;    // glass layouts: how far the glass starts inside the body
    };

    CompanionDriverBase(HWND hwnd, SurfaceRole role, const GlassParamsV1& params, const EngineOptions& options,
                        bool inWindow = false);

    // Desktop backdrop brush: HostBackdropBrush when drawing inside the owner, else a
    // BackdropBrush that samples what is behind the companion window.
    comp::CompositionBackdropBrush createBackdropBrush() const;
    bool inWindow() const noexcept { return inWindow_; }

    // Creates the backend's visuals and inserts them under root(). May throw.
    virtual void buildScene() = 0;
    // Pushes params() into the backend's brushes. May throw.
    virtual void applyScene() = 0;
    // Sizes the backend's visuals for a new layout. May throw.
    virtual void layoutScene(const LayoutInfo& info) = 0;
    // Drops every backend-owned composition object.
    virtual void releaseScene() noexcept = 0;
    virtual bool supportsBubbleBeak() const noexcept { return false; }
    // Container the glass edge strokes go into (on top): the backend's clipped body,
    // positioned at the body origin and sized to it. Null = this backend has no edge.
    virtual comp::ContainerVisual edgeParent() const noexcept { return comp::ContainerVisual{nullptr}; }
    // Bevel refraction (1.3 preview): called on every edge layout with the bevel band in
    // pixels (0 = no bevel). Backends that can refract the backdrop there override it.
    virtual void layoutRefraction(const LayoutInfo&, float /*bandPx*/) {}
    // Edge drawn until the session sets another one.
    virtual GlassEdgeV1 defaultEdge() const noexcept { return GlassEdgeV1{}; }

    // Bevel band in pixels for a layout (0 = no bevel edge there).
    float bevelBandPx(const LayoutInfo& info) const noexcept;
    // The layout the owner's current size gives; false when it has none.
    bool measureLayout(LayoutInfo& info) const noexcept;
    // The body without an elevation outline outside the glass: what layoutScene() gets.
    LayoutInfo glassLayout(const LayoutInfo& body) const noexcept;
    // Both in one: buildScene() can use it to build for the size the first layout will have.
    bool measureGlassLayout(LayoutInfo& info) const noexcept;
    // Glass inset of the current layout.
    float glassInset() const noexcept { return layoutInset_; }

    // Must be called from the derived destructor (virtual calls are not allowed later).
    void cleanup() noexcept;

    // Screen rectangle the glass body covers: the visible window frame, or only the
    // client area when kGlassFlagClientAreaOnly is set.
    bool bodyRect(RECT& out) const noexcept;

    // Effect chain BackdropBrush -> GaussianBlur("Blur") -> Saturation("Saturation")
    // -> Exposure("Exposure"). Falls back to a chain without Exposure when the system
    // compositor refuses it; brightness is then approximated by the light layer.
    // withTone appends the glass tone curve ("Tone", for the current theme) at the end;
    // glassBrushTone() then reports whether the compositor accepted it.
    comp::CompositionEffectBrush createGlassBrush(
        comp::CompositionBackdropBrush const& backdrop, float blur, float saturation, bool withTone = false);
    // Pushes blur / saturation / brightness (and the tone) into a brush made by createGlassBrush.
    void applyGlassBrush(comp::CompositionEffectBrush const& brush, float blur, float saturation) const;
    bool glassBrushTone() const noexcept { return glassBrushTone_; }
    // Black or white layer: the calibrated mode-3 luminosity layer, plus the brightness
    // approximation when Exposure is unavailable. lightStrength scales the latter.
    void applyLightLayer(
        comp::SpriteVisual const& visual, comp::CompositionColorBrush const& brush,
        float lightStrength) const;
    // Every effect factory a brush on screen comes from: the compositor compiles it later,
    // on its own thread, and draws nothing for the brush until then. See ready().
    void trackEffect(comp::CompositionEffectFactory const& factory) { pendingEffects_.push_back(factory); }
    // The backend is about to replace every effect brush it has.
    void dropTrackedEffects() noexcept { pendingEffects_.clear(); }
    // Tint colour after the blend policy; alphaScale trims the final alpha.
    winrt::Windows::UI::Color tintColor(float alphaScale) const noexcept;

    // Glass tone: backends that draw it override supportsGlassTone(). toneMode() is the
    // curve the current theme draws: 0 none, 1 light floor, 2 dark ceiling.
    virtual bool supportsGlassTone() const noexcept { return false; }
    int toneMode() const noexcept {
        const bool dark = isDark(params_);
        return glassToneActive(tone_, dark) ? (dark ? 2 : 1) : 0;
    }
    // Curve values for the tone; tintOnTop = a tint layer is drawn over the brush.
    GlassToneCurve toneCurve(bool tintOnTop) const noexcept;
    // Glass style (1.3 preview), drawn by the backends that draw the tone.
    bool styleOn() const noexcept { return styleOn_; }
    const GlassStyleV1& style() const noexcept { return style_; }

    HWND owner() const noexcept { return hwnd_; }
    SurfaceRole role() const noexcept { return role_; }
    const GlassParamsV1& params() const noexcept { return params_; }
    comp::Compositor const& compositor() const noexcept { return compositor_; }
    comp::ContainerVisual const& root() const noexcept { return root_; }
    void setStage(int stage) noexcept { stage_ = stage; }

private:
    static void onHostSync(void* ctx) noexcept;
    void applyParameters();
    void layout();
    void buildEdge();
    void applyEdgeStyle();
    void layoutEdge(const LayoutInfo& info);
    void releaseEdge() noexcept;
    int shadowPadPx(float scale) const noexcept;
    ElevationV1 effectiveElevation() const noexcept;
    float outlinePx(const LayoutInfo& body) const noexcept;
    ShadowSpec shadowSpec() const noexcept;
    void buildOutline();
    void applyOutline();
    void layoutOutline(const LayoutInfo& body, float widthPx);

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
    float layoutInset_ = 0.f;
    bool layoutDirty_ = true;
    bool syncing_ = false;
    bool layingOut_ = false;
    bool cleaned_ = false;
    bool exposureAvailable_ = false;
    bool glassBrushTone_ = false;
    GlassToneV1 tone_{};
    GlassStyleV1 style_{};
    bool styleOn_ = false;
    bool inWindow_ = false;
    bool hostBackdropAttrSet_ = false;
    std::uintptr_t generation_ = 0;
    std::vector<comp::CompositionEffectFactory> pendingEffects_;
    HRESULT lastHr_ = S_OK;
    int stage_ = 0;

    comp::Compositor compositor_{nullptr};
    comp::Desktop::DesktopWindowTarget target_{nullptr};
    comp::ContainerVisual root_{nullptr};
    ShadowLayerState shadow_;

    // Elevation: the default follows the material, the role and the theme.
    MaterialKind kind_ = MaterialKind::Solid;
    ElevationV1 elevation_{};
    bool customElevation_ = false;
    comp::ShapeVisual outlineVisual_{nullptr};
    comp::CompositionSpriteShape outlineShape_{nullptr};
    comp::CompositionColorBrush outlineBrush_{nullptr};
    comp::CompositionRoundedRectangleGeometry outlineRect_{nullptr};
    comp::CompositionPathGeometry outlinePath_{nullptr}; // bubble shapes

    // Glass edge ("thickness"): one stroked rounded rectangle per layer.
    struct EdgeShape {
        comp::CompositionRoundedRectangleGeometry geometry{nullptr};
        comp::CompositionSpriteShape shape{nullptr};
        comp::CompositionLinearGradientBrush brush{nullptr};
    };
    GlassEdgeV1 edge_{};
    comp::ShapeVisual edgeVisual_{nullptr};
    std::vector<EdgeShape> edgeShapes_;
    int edgeStopsTheme_ = -1;          // -1 = stops not built
    float edgeStopsIntensity_ = -1.f;
    float edgeLightAngle_ = -1.f;
    LayoutInfo edgeLayout_{};
    bool edgeLayoutValid_ = false;

    // Bevel edge (1.3 preview): a glass rim computed per pixel (bright Fresnel rim on the
    // side facing the light, weaker reflection opposite, soft inner glow). Used for any edge
    // other than the backend's default; the strokes above are the fallback.
    bool wantsBevel() const noexcept;
    bool layoutBevel(const LayoutInfo& info, float bevelPx);
    void dropBevel() noexcept;
    comp::SpriteVisual bevelVisual_{nullptr};
    comp::CompositionSurfaceBrush bevelHeight_{nullptr}; // the shading image
    float bevelKey_[4] = {-1.f, -1.f, -1.f, -1.f};   // height map: w, h, radius, band
    float bevelLightKey_[4] = {-1.f, -1.f, -1.f, -1.f}; // lighting: angle, intensity, theme, band
    bool bevelFailed_ = false;
};


} // namespace dk::material::detail
