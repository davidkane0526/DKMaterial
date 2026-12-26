#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "../include/MaterialEngine.h"
#include "../include/MaterialCapabilities.h"

#include <windows.h>
#include <array>
#include <d2d1.h>
#include <d2d1effects.h>
#include <d2d1_1.h>
#include <d2d1effects_2.h>
#include <vector>
#include <dwmapi.h>
#include <DispatcherQueue.h>
#include <windows.foundation.h>
#include <windows.graphics.h>
#include <windows.graphics.interop.h>
#include <windows.graphics.effects.h>
#include <windows.graphics.effects.interop.h>
#include <windows.ui.composition.interop.h>
#include <wrl.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Graphics.Effects.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <winrt/Windows.UI.h>

#include <memory>

namespace dk::material::detail {

namespace comp = winrt::Windows::UI::Composition;
namespace sys = winrt::Windows::System;

// Internal-only flag set by calibrateDesktopAcrylicParams(): draw the calibrated
// Windows-acrylic luminosity layer derived from systemLuminosity. Stripped from
// caller-supplied params so it cannot be switched on from outside.
constexpr std::uint32_t kGlassFlagInternalLuminosityLayer = 1u << 31;

// Signed opacity of the calibrated luminosity layer for mode 3: < 0 black, > 0 white.
float calibratedLuminosityOverlay(const GlassParamsV1& params) noexcept;

// Maps brightness (0..200, 100 = unchanged) to a D2D Exposure value (2^value gain).
// Effective range is 25..200; lower values clamp to a quarter of the light.
float exposureForBrightness(float brightness) noexcept;

// Thread-local last HRESULT diagnostics
void setLastError(HRESULT hr) noexcept;
HRESULT getLastError() noexcept;

// Returns visible DWM frame bounds when available, falling back to GetWindowRect.
bool getVisibleWindowRect(HWND hwnd, RECT& outRect) noexcept;

// Ensure STA DispatcherQueue on current thread without replacing host's queue.
HRESULT ensureDispatcherQueue() noexcept;

// Shared thread-local Compositor to reduce DWM resource overhead across multi-window hosts.
comp::Compositor sharedThreadCompositor();

// Shared thread-local D2D factory for geometry creation.
ID2D1Factory* sharedD2DFactory();

// D2D1 GaussianBlur + Saturation WinRT effect interop
winrt::Windows::Graphics::Effects::IGraphicsEffect makeGaussianBlurEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source,
    float amount);

winrt::Windows::Graphics::Effects::IGraphicsEffect makeSaturationEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source,
    float saturation);

winrt::Windows::Graphics::Effects::IGraphicsEffect makeExposureEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source,
    float exposure);

// D2D Flood (ColorSourceEffect); "<name>.Color" is animatable with InsertColor.
winrt::Windows::Graphics::Effects::IGraphicsEffect makeColorSourceEffect(
    const wchar_t* name, winrt::Windows::UI::Color color);

// D2D Blend with a raw D2D1_BLEND_MODE value.
winrt::Windows::Graphics::Effects::IGraphicsEffect makeBlendEffect(
    const wchar_t* name, UINT d2dBlendMode,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& background,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& foreground);

// D2D Composite, SourceOver: `source` drawn over `destination`.
winrt::Windows::Graphics::Effects::IGraphicsEffect makeSourceOverEffect(
    const wchar_t* name,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& destination,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source);

// D2D Opacity (multiplies alpha).
winrt::Windows::Graphics::Effects::IGraphicsEffect makeOpacityEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float opacity);
// D2D Border with wrap on both axes (tiles a texture infinitely).
winrt::Windows::Graphics::Effects::IGraphicsEffect makeWrapEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source);

// Diagnostics for tests: what the last mode 3 glass brush built on this thread used.
struct AcrylicRecipeState {
    bool requested = false;  // mode 3 asked for the WinUI recipe
    bool active = false;     // the compositor accepted the recipe graph
    bool exposure = false;   // ...with the Exposure stage
    bool noise = false;      // ...with the noise layer
    int tone = 0;            // the glass brush (mode 3 or 8) includes the tone curve: 1 light, 2 dark
    int style = 0;           // glass style graph: 0 none, 1 soft curve, 2 linear fallback
};
AcrylicRecipeState lastAcrylicRecipeState() noexcept;

// Grey noise tile for the acrylic recipe, shared per thread; null when the
// D3D/D2D devices needed to draw it are unavailable.
comp::CompositionSurfaceBrush sharedNoiseBrush(comp::Compositor const& compositor) noexcept;

// Bubble / rounded-rect & hollow-ring geometry sources
winrt::Windows::Graphics::IGeometrySource2D makeBubbleGeometrySource(
    float w, float h, float radius, float beakH, int beakDir, float scale);

winrt::Windows::Graphics::IGeometrySource2D makeHollowRingGeometrySource(
    float hostW, float hostH, float pad, float w, float h,
    float radius, float beakH, int beakDir, float scale);

// Shadow helper (zero overhead when shadowStrength <= 0)
// Shadow in dips. fromStrength() is GlassParamsV1::shadowStrength, the one-knob shadow.
struct ShadowSpec {
    std::uint8_t alpha = 0;   // black; 0 = no shadow
    float blurDip = 0.f;
    float offsetDip = 0.f;
    float insetDip = 0.f;     // the caster is this much smaller than the body
    float padDip = 0.f;       // room the shadow needs around the body

    bool on() const noexcept { return alpha > 0u; }
    static ShadowSpec fromStrength(float strength) noexcept;
    static ShadowSpec fromElevation(const ElevationV1& elevation) noexcept;
};

// Width of the elevation outline in whole pixels, 0 when it is off or the body is too small.
int elevationOutlinePx(const ElevationV1& elevation, float scale, float bodyW, float bodyH) noexcept;

struct ShadowLayerState {
    comp::ContainerVisual layer{nullptr};
    comp::CompositionPathGeometry ringGeo{nullptr};
    comp::CompositionGeometricClip ringClip{nullptr};
    comp::SpriteVisual visual{nullptr};
    comp::DropShadow dropShadow{nullptr};

    void initialize(comp::Compositor const& compositor, comp::ContainerVisual const& root);
    // insetPx: the glass starts this far inside the body. The shadow reaches up to the
    // glass, so it also lies under the translucent outline.
    void updateLayout(float hostW, float hostH, float padF, float w, float h, float insetPx,
                      float radius, float beakPx, int beakDir, float scale, const ShadowSpec& spec);
    void apply(float scale, const ShadowSpec& spec);
    void reset() noexcept;
};

// Sets a bool for the lifetime of the scope (re-entrancy guard).
// Glass edge geometry, in physical pixels. Stroke 0 is the outer rim; the others are
// stacked inwards. Each stroke is centred `centerInset` inside the glass contour.
struct GlassEdgeStroke {
    float width = 0.f;
    float centerInset = 0.f;
    float cornerRadius = 0.f;
    float alphaScale = 1.f;   // fade of this stroke (stroke 0 and 1 = 1)
    bool outer = false;       // uses the outer (Fresnel) gradient
};

// Lays out edge.layers strokes across edge.thicknessDip. The widths keep the 1.1
// two-stroke ratio (outer 1.25 : inner 1.4), so the mode 6 default reproduces the 1.1
// rim exactly. Returns the number of strokes written (0 when the edge is off).
std::size_t computeGlassEdgeStrokes(
    const GlassEdgeV1& edge, float scale, float radiusPx, float bodyW, float bodyH,
    GlassEdgeStroke (&out)[kMaxGlassEdgeLayers]) noexcept;

// Relative gradient start / end for light coming from `lightAngleDeg` (0 = top,
// clockwise). 315 gives (0,0) -> (1,1), the 1.1 diagonal.
void glassEdgeGradientPoints(float lightAngleDeg, float& sx, float& sy, float& ex, float& ey) noexcept;

struct GlassEdgeStop {
    float offset;
    std::uint8_t a, r, g, b;
};

// Colour stops of the outer (4 stops) or inner (3 stops) edge gradient for a theme,
// with alpha scaled by intensity/100 and alphaScale. intensity 100 / alphaScale 1
// gives the 1.1 mode 6 rim colours.
std::size_t glassEdgeStops(bool outer, bool dark, float intensity, float alphaScale,
                           GlassEdgeStop (&out)[4]) noexcept;

// The glass tone curve, run on R, G and B alike: out = offset + amplitude * x ^ exponent,
// where x is the channel (light) or 1 - channel (dark: offset = ceiling, amplitude =
// -ceiling, so white maps to the ceiling). saturation (1..4) then scales the colour
// differences back by what the curve compressed them, around the unchanged luminance.
// tintAlpha / tintLuma describe a tint layer drawn over the toned brush (mode 8): the
// curve's end moves so the finished glass still reaches the floor / ceiling. tintAlpha
// 0 = nothing on top (mode 3). active is false when the theme's curve is off.
struct GlassToneCurve {
    bool active = false;
    bool dark = false;
    float amplitude = 1.f;
    float exponent = 1.f;
    float offset = 0.f;
    float saturation = 1.f;
};
GlassToneCurve glassToneCurve(const GlassToneV1& tone, bool dark, float tintLuma, float tintAlpha) noexcept;

// [ColorMatrix 1 - x when dark] -> GammaTransfer "Tone" -> ColorMatrix saturation.
// Animatable: Tone.{Red,Green,Blue}{Amplitude,Exponent,Offset}. The direction and the
// saturation are fixed when built (a 5x4 matrix is not animatable).
winrt::Windows::Graphics::Effects::IGraphicsEffect makeGlassToneEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, const GlassToneCurve& curve);
// Writes `curve` into the "Tone" properties of a brush built with makeGlassToneEffect.
void applyGlassToneCurve(comp::CompositionPropertySet const& props, const GlassToneCurve& curve);
// Property names to list as animatable for a brush with makeGlassToneEffect.
void appendGlassToneAnimatable(std::vector<winrt::hstring>& names);
// Diagnostics for tests: why the compositor refused the last tone graph on this thread
// (empty when it was accepted), with which partial graphs it does accept.
std::wstring lastGlassToneError();
void recordGlassToneError(comp::Compositor const& compositor, HRESULT hr) noexcept;

// Glass style (1.3 preview): everything the style graph needs, from GlassStyleV1 + theme.
// The lightness band is [lo, lo + span]. Light: out = lo + span * x^exponent (flat near
// black, so black and dark grey both land near lo). Dark: out = lo + span * (1 - (1-x)^exponent)
// (flat near white). linearTarget / amount: the one-sample fallback, a WinUI luminosity
// blend of a grey linearTarget at opacity amount.
struct GlassStyleRecipe {
    bool dark = false;
    float blur = 30.f;
    float saturation = 1.4f;
    float amount = 0.75f;
    float lo = 0.78f;
    float span = 0.2f;
    float exponent = 1.6f;
    float linearTarget = 1.f;
    bool forceLinear = false;
    winrt::Windows::UI::Color fill{0, 0, 0, 0}; // A = opacity; laid over the glass
    float calm = 1.f; // saturation after the lightness blend (< 1 with an accent)
    winrt::Windows::UI::Color fallback{255, 232, 232, 232};
    winrt::Windows::UI::Color accent{0, 0, 0, 0}; // A = strength
};
GlassStyleRecipe glassStyleRecipe(const GlassStyleV1& style, bool dark) noexcept;
// GammaTransfer "StyleCurve" (light) or ColorMatrix 1-x -> GammaTransfer "StyleCurve" (dark:
// lo + span - span * (1-x)^e, so the band needs no matrix after it). Everything that moves
// with GlassStyleV1 is a scalar of "StyleCurve": see applyGlassStyleRecipe().
winrt::Windows::Graphics::Effects::IGraphicsEffect makeGlassStyleCurveEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, const GlassStyleRecipe& recipe);
// Writes a recipe into a live style brush (path 1 soft curve, 2 linear) without building a
// new effect graph; blurScale is the refraction layers' share of the blur. Only the theme
// and kGlassStyleFlagLinear change the graph itself.
void applyGlassStyleRecipe(comp::CompositionPropertySet const& props, const GlassStyleRecipe& recipe,
                           std::uint32_t path, float blurScale);
// Property names to list as animatable for a style brush of that path.
void appendGlassStyleAnimatable(std::vector<winrt::hstring>& names, std::uint32_t path);
winrt::Windows::UI::Color glassStyleLinearColor(const GlassStyleRecipe& recipe) noexcept;
// Style graphs handed to the compositor on this thread (each one compiles shaders).
std::uint32_t glassStyleGraphBuilds() noexcept;
void recordGlassStyleGraphBuild() noexcept;
// Bevel edge ("thickness", 1.3 preview). The outline is a bevel band bevelPx wide. Its
// lighting is drawn per pixel as a glass rim, not an emboss: a bright rim that hugs the
// outline (Fresnel: strongest where the bevel is steepest), strongest on the side facing
// lightAngleDeg (0 top, 90 right) with a weaker internal reflection on the opposite side,
// a soft glow inside the lit side and a faint dark line on the far outline.
// kind 1 instead returns the band as an alpha mask (1 at the outline fading to 0 bevelPx
// in) for the refraction layer; side 0..3 (left, top, right, bottom) limits it to that
// side's band rectangle, the corners shared by direction. kind 2 is the body's share:
// opaque except the band, where it is 1 - the band mask. kind 3 is a side's share of the
// band without the fade (for layers drawn under the body).
// Null when no graphics device is available.
struct BevelShading {
    float rim = 0.75f;
    float glow = 0.18f;
    float darkLine = 0.10f;
};
BevelShading bevelShading(bool dark, float intensity) noexcept;
// How far a side layer of the refracting edge reaches inwards. On a rounded corner the band
// bends away from both sides, so a strip only as deep as the band leaves a hole at 45 degrees.
float bevelSideDepthPx(float radiusPx, float bevelPx) noexcept;
comp::CompositionSurfaceBrush makeBevelShadeBrush(comp::Compositor const& compositor, UINT widthPx, UINT heightPx,
                                                  float radiusPx, float bevelPx, float lightAngleDeg,
                                                  const BevelShading& shading, int kind = 0, int side = -1) noexcept;
// Refraction layer state of the last style build on this thread (probe / tests):
// 0 none, 10 x mode (2 lens after the fallback composite, 4 lens after the blur, 3 band
// only) + 1 when the matrix is animatable, -1 refused.
int lastRefractionState() noexcept;
void recordRefractionState(int state) noexcept;
std::wstring lastRefractionLog();
void recordRefractionLog(const std::wstring& log) noexcept;
// Keeps `destination` where `mask` has alpha (D2D composite, destination in).
winrt::Windows::Graphics::Effects::IGraphicsEffect makeDestinationInEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& destination,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& mask);
// D2D 2D affine transform of `source` (matrix: m11 m12 m21 m22 dx dy).
winrt::Windows::Graphics::Effects::IGraphicsEffect makeTransform2DEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source,
    const std::array<float, 6>& matrix);
// Saturation with its own effect name.
winrt::Windows::Graphics::Effects::IGraphicsEffect makeNamedSaturationEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float saturation);
// Blur with its own effect name (two blurs in one graph need different names).
winrt::Windows::Graphics::Effects::IGraphicsEffect makeNamedBlurEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float amount);

struct ScopedFlag {
    bool& flag;
    explicit ScopedFlag(bool& f) noexcept : flag(f) { flag = true; }
    ~ScopedFlag() { flag = false; }
    ScopedFlag(const ScopedFlag&) = delete;
    ScopedFlag& operator=(const ScopedFlag&) = delete;
};

inline bool isPopupRole(SurfaceRole role) noexcept {
    return role == SurfaceRole::Menu || role == SurfaceRole::Dialog || role == SurfaceRole::Tooltip;
}

// DWM attribute and value IDs used by DKMaterial. Spelled out here so the build does
// not depend on which Windows SDK happens to define them.
namespace dwm {
constexpr DWORD kTransitionsForceDisabled = 3;  // DWMWA_TRANSITIONS_FORCEDISABLED
constexpr DWORD kUseImmersiveDarkMode = 20;     // DWMWA_USE_IMMERSIVE_DARK_MODE
constexpr DWORD kWindowCornerPreference = 33;   // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;              // DWMWA_BORDER_COLOR
constexpr DWORD kSystemBackdropType = 38;       // DWMWA_SYSTEMBACKDROP_TYPE
constexpr DWORD kUseHostBackdropBrush = 17;     // DWMWA_USE_HOSTBACKDROPBRUSH (Win11 22000+)
constexpr DWORD kMicaEffect = 1029;             // undocumented DWMWA_MICA_EFFECT (Win11 22000..22620)

constexpr DWORD kCornerDefault = 0;     // DWMWCP_DEFAULT
constexpr DWORD kCornerDoNotRound = 1;  // DWMWCP_DONOTROUND
constexpr DWORD kCornerRound = 2;       // DWMWCP_ROUND
constexpr DWORD kCornerRoundSmall = 3;  // DWMWCP_ROUNDSMALL

constexpr DWORD kColorNone = 0xFFFFFFFEu;     // DWMWA_COLOR_NONE
constexpr DWORD kColorDefault = 0xFFFFFFFFu;  // DWMWA_COLOR_DEFAULT

constexpr DWORD kBackdropAuto = 0;       // DWMSBT_AUTO
constexpr DWORD kBackdropNone = 1;       // DWMSBT_NONE
constexpr DWORD kBackdropMainWindow = 2; // DWMSBT_MAINWINDOW (Mica)
constexpr DWORD kBackdropTransient = 3;  // DWMSBT_TRANSIENTWINDOW (Acrylic)
constexpr DWORD kBackdropTabbed = 4;     // DWMSBT_TABBEDWINDOW (Mica Alt)
} // namespace dwm

// Companion click-through host window + subclass tracking
class BackdropHost {
public:
    using SyncCallback = void(*)(void* context) noexcept;

    BackdropHost() noexcept = default;
    ~BackdropHost() noexcept;

    BackdropHost(const BackdropHost&) = delete;
    BackdropHost& operator=(const BackdropHost&) = delete;

    // createWindow=false only subclasses the owner for tracking (in-window HostBackdrop
    // glass draws into the owner itself and needs no companion window).
    HRESULT attach(HWND ownerHwnd, const RECT& initialRect, void* callbackCtx, SyncCallback onSync,
                   bool createWindow = true) noexcept;

    // Applies DWM corner/border overrides once. allowOwnerOverride=false leaves the
    // owner's own frame untouched (used when the glass only covers the client area).
    void configureChromeIfNeeded(
        bool manageDwmChrome, bool isPopup, bool isMainPanel,
        bool disableOwnerChrome, bool allowOwnerOverride) noexcept;
    void setVisible(bool visible) noexcept;
    // Places the host behind the owner covering bodyRect (screen pixels) plus padding.
    void updatePosition(const RECT& bodyRect, int paddingPx, bool allowShow) noexcept;
    void hide() noexcept;
    void detach() noexcept;

    HWND owner() const noexcept { return owner_; }
    HWND host() const noexcept { return host_; }
    bool isVisibleFlag() const noexcept { return visibleFlag_; }

private:
    static LRESULT CALLBACK subclassProc(
        HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref);
    void syncDisplayAffinity() noexcept;

    HWND owner_ = nullptr;
    HWND host_ = nullptr;
    bool tracking_ = false;
    bool visibleFlag_ = false;
    bool shown_ = false;
    bool syncing_ = false;
    bool chromeConfigured_ = false;
    bool ownerChromeOverridden_ = false;
    bool ownerPopupPolicy_ = false;
    bool ownerTransitionsDisabled_ = false;
    DWORD hostAffinity_ = 0;
    void* ctx_ = nullptr;
    SyncCallback onSync_ = nullptr;
};

// Abstract backend interface managed by MaterialSession
class IBackendDriver {
public:
    virtual ~IBackendDriver() = default;
    virtual Backend backendKind() const noexcept = 0;
    virtual bool refracting() const noexcept = 0;
    virtual bool update(const GlassParamsV1& params) noexcept = 0;
    virtual void setVisible(bool visible) noexcept = 0;
    virtual void setOpacity(float opacity) noexcept = 0;
    virtual bool setBubbleBeak(float beakHeightDip, std::int32_t direction) noexcept = 0;
    virtual void resize(std::uint32_t widthPx, std::uint32_t heightPx, float dpi) noexcept = 0;
    virtual void sync() noexcept = 0;
    virtual bool paintControl(HWND child, const ControlShapeV1* shapes, std::size_t count) noexcept = 0;
    virtual void removeControl(HWND child) noexcept = 0;
    virtual HWND hostHwnd() const noexcept = 0;
    virtual std::uintptr_t generation() const noexcept = 0;
    virtual HRESULT lastHResult() const noexcept = 0;
    virtual int lastStage() const noexcept = 0;
    // Glass edge; false when this backend draws none.
    virtual bool setGlassEdge(const GlassEdgeV1&) noexcept { return false; }
    virtual bool setGlassTone(const GlassToneV1&) noexcept { return false; }
    // Outline and shadow; nullptr = the default for the material, role and theme.
    virtual bool setElevation(const ElevationV1*) noexcept { return false; }
    // Glass style (1.3 preview); nullptr turns it off. glassStylePath(): 0 not drawn,
    // 1 soft curve (two backdrop samples), 2 linear fallback.
    virtual bool setGlassStyle(const GlassStyleV1*) noexcept { return false; }
    virtual std::uint32_t glassStylePath() const noexcept { return 0u; }
    // False while the compositor still compiles an effect this backend draws with.
    virtual bool ready() noexcept { return true; }
};

// What the session already knows when it attaches. The backend starts with it, so nothing
// is built for a look that is replaced a moment later.
struct InitialLook {
    const GlassEdgeV1* edge = nullptr;   // null = the backend's default edge
    const GlassStyleV1* style = nullptr; // null = no glass style
    GlassToneV1 tone{};
    MaterialKind kind = MaterialKind::Solid; // picks the default elevation
    const ElevationV1* elevation = nullptr;  // null = that default
};

// inWindow=true draws into the owner itself with a HostBackdropBrush (Win11 22000+)
// instead of a companion window; reported as Backend::HostBackdrop.
std::unique_ptr<IBackendDriver> createCompositionGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, const InitialLook& look, HRESULT& outHr, int& outStage,
    bool inWindow = false) noexcept;

// Opaque fill in params.rgb (or the high-contrast window colour) behind the owner, used
// when kGlassFlagSolidFallback is set and transparency is unavailable or mode 0 is asked.
std::unique_ptr<IBackendDriver> createSolidFillDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, bool highContrast, HRESULT& outHr) noexcept;

std::unique_ptr<IBackendDriver> createOpticalGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, const InitialLook& look, HRESULT& outHr, int& outStage) noexcept;

std::unique_ptr<IBackendDriver> createSystemBackdropDriver(
    HWND hwnd, SurfaceRole role, MaterialKind kind, const GlassParamsV1& params,
    const EngineOptions& options, Backend& outActualBackend,
    FallbackReason& outFallback, HRESULT& outHr) noexcept;

// Win32 host registry preventing duplicate engines on the same HWND
bool registerActiveHost(HWND hwnd, void* token) noexcept;
void unregisterActiveHost(HWND hwnd, void* token) noexcept;

} // namespace dk::material::detail
