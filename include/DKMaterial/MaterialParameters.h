#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace dk::material {

enum class MaterialKind : std::uint32_t {
    Solid = 0,
    Mica = 1,
    MicaAlt = 2,
    DesktopAcrylic = 3,
    Aero = 4,
    GaussianBlur = 5,
    LiquidGlass = 6,
    AlphaTransparency = 7,
    PersistentAcrylic = 8
};

enum class Backend : std::uint32_t {
    Solid = 0,
    DwmSystem = 1,
    CompositionGlass = 2,
    OpticalGlass = 3,
    AlphaSurface = 4,
    LegacyAccent = 5,
    LegacyAppSdk = 6, // Reserved; never selected (DKMaterial has no Windows App SDK backend).
    // Modes 3/8 drawn inside the owner with a HostBackdropBrush, no companion window
    // (Windows 11 22000+, opt-in with kGlassFlagPreferHostBackdrop).
    HostBackdrop = 7,
    // Opaque colour drawn behind the owner (kGlassFlagSolidFallback).
    SolidColor = 8
};

enum class SurfaceRole : std::uint32_t {
    MainPanel = 0,
    Menu = 1,
    Dialog = 2,
    Tooltip = 3,
    Preview = 4,
    Other = 5
};

enum class BlendPolicy : std::uint32_t {
    MultiLayerHost = 0,
    DasteMultiLayer = MultiLayerHost,
    SingleLayerHost = 1,
    // Reserved; currently blends exactly like SingleLayerHost.
    CalibratedSystemAcrylic = 2
};

enum GlassFlags : std::uint32_t {
    kGlassFlagNone = 0u,
    kGlassFlagDark = 1u << 0,
    // Reserved for source compatibility. Companion glass never falls back to a
    // flat colour when the owner loses focus, so this flag changes nothing.
    kGlassFlagPersistent = 1u << 1,
    kGlassFlagDisableDwmChrome = 1u << 2,
    // Reserved for source compatibility; currently has no effect.
    kGlassFlagNoPanelRimOverride = 1u << 3,
    kGlassFlagDisableOwnerChrome = 1u << 4,
    // Show the companion glass right after attach even if the owner is hidden.
    // A window that is already visible at attach time shows its glass anyway.
    kGlassFlagInitiallyVisible = 1u << 5,
    // Companion backends (modes 3/6/8) cover only the owner's client area instead of
    // the whole window rectangle, so a standard captioned window can keep its native
    // frame and only needs a see-through client area. The owner's DWM frame is left alone.
    kGlassFlagClientAreaOnly = 1u << 6,
    // Modes 3/8 on Windows 11 22000+: draw the glass inside the owner window with a
    // HostBackdropBrush instead of a companion window behind it. Changing it re-attaches.
    // No outer shadow in this mode. Falls back to the companion window when the OS or
    // the window cannot do it (result.fallbackReason says why, state = 2).
    kGlassFlagPreferHostBackdrop = 1u << 7,
    // When Windows does not allow transparency (transparency effects off, high
    // contrast, ...) draw an opaque params.rgb background behind the owner instead of
    // nothing (Backend::SolidColor, fallbackReason PolicyDisallowed). With mode 0 the
    // same opaque background is drawn on purpose. Changing it re-attaches.
    kGlassFlagSolidFallback = 1u << 8
};

struct GlassParamsV1 {
    std::uint32_t structSize = sizeof(GlassParamsV1);
    std::uint32_t abiVersion = 1u;
    std::uint32_t rgb = 0xF4F7FAu;
    float blur = 26.f;
    float tint = 12.f;
    float overlay = 12.f;
    float saturation = 100.f;
    float brightness = 100.f;        // 100 = unchanged; scales backdrop light (effective 25..200)
    float systemLuminosity = 65.f;   // mode 3 only: strength of the calibrated luminosity layer
    float cornerRadiusDip = 8.f; // 0 = square corners
    float shadowStrength = 0.f;  // one-knob shadow; above 0 it replaces the default elevation's shadow
    std::uint32_t flags = kGlassFlagNone;
    BlendPolicy blendPolicy = BlendPolicy::MultiLayerHost;
};

struct BubbleBeakParams {
    float heightDip = 0.f;
    std::int32_t direction = 0; // -1 top, 0 none, +1 bottom
};

struct ControlShapeV1 {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
    float radius = 0.f;
    std::uint32_t colorRef = 0; // Win32 COLORREF (0x00BBGGRR)
};

enum class FallbackReason : std::uint32_t {
    None = 0,
    InvalidWindow = 1,
    MaterialDisabled = 2,
    UnsupportedMode = 3,
    PolicyDisallowed = 4,
    OsUnsupported = 5,
    DwmFailed = 6,
    AccentFailed = 7,
    CompositionFailed = 8
};

struct MaterialResult {
    MaterialKind requested = MaterialKind::Solid;
    Backend actual = Backend::Solid;
    std::uint32_t fallbackReason = 0;
    std::int32_t hresult = 0;
    std::uint32_t state = 0; // 0=inactive/solid, 1=active, 2=fallback
};

// Which inputs a material actually uses. Each backend reads only the parameters in its
// spec and ignores the rest, so a settings UI can show exactly these controls.
enum MaterialParam : std::uint32_t {
    kParamNone = 0u,
    kParamColor = 1u << 0,          // GlassParamsV1::rgb
    kParamTint = 1u << 1,           // GlassParamsV1::tint
    kParamOverlay = 1u << 2,        // GlassParamsV1::overlay (blended per BlendPolicy)
    kParamBlur = 1u << 3,           // GlassParamsV1::blur
    kParamSaturation = 1u << 4,     // GlassParamsV1::saturation
    kParamBrightness = 1u << 5,     // GlassParamsV1::brightness
    kParamLuminosity = 1u << 6,     // GlassParamsV1::systemLuminosity
    kParamCornerRadius = 1u << 7,   // GlassParamsV1::cornerRadiusDip (DWM: 0 / small / round only)
    kParamShadow = 1u << 8,         // GlassParamsV1::shadowStrength
    kParamDarkTheme = 1u << 9,      // kGlassFlagDark changes the result
    kParamBubbleBeak = 1u << 10,    // setBubbleBeak()
    kParamControlShapes = 1u << 11, // paintControl() (popup roles only)
    kParamOpacity = 1u << 12,       // setOpacity()
    kParamGlassEdge = 1u << 13,     // setGlassEdge() (1.2.0+)
    kParamGlassTone = 1u << 14,     // setGlassTone() (1.2.0+)
    kParamGlassStyle = 1u << 15,    // setGlassStyle() (1.3 preview)
    kParamElevation = 1u << 16      // setElevation() (1.4.0+; HostBackdrop: the outline only)
};

struct ParamRangeV1 {
    float minValue = 0.f;
    float maxValue = 0.f;
    float defaultValue = 0.f;
};

// Fixed per material / backend. Ranges are meaningful only for bits set in `supported`.
struct MaterialParamSpecV1 {
    std::uint32_t structSize = sizeof(MaterialParamSpecV1);
    std::uint32_t abiVersion = 1u;
    MaterialKind kind = MaterialKind::Solid;
    Backend backend = Backend::Solid;
    std::uint32_t supported = kParamNone; // MaterialParam bits
    ParamRangeV1 blur{};
    ParamRangeV1 tint{};
    ParamRangeV1 overlay{};
    ParamRangeV1 saturation{};
    ParamRangeV1 brightness{};
    ParamRangeV1 luminosity{};
    ParamRangeV1 cornerRadius{};
    ParamRangeV1 shadow{};
};

// Spec of the parameters `backend` reads when it renders `kind`.
MaterialParamSpecV1 backendParamSpec(MaterialKind kind, Backend backend) noexcept;

inline float clampRange(float value, float lo, float hi) noexcept {
    return (std::max)(lo, (std::min)(hi, value));
}

// Glass edge ("thickness", 1.2.0+): a bevel band along the inside of the glass contour.
// Since 1.3 any edge other than the backend's default is drawn as a glass rim: a
// Fresnel highlight that hugs the outline, strongest on the side facing the light, a
// weak reflection on the far side and a soft inner glow; with a glass style on (modes
// 3 and 8) the band also refracts the backdrop (stretched outwards, less blur). The
// default edge of mode 6 keeps its 1.1 strokes. Drawn by the companion backends
// (CompositionGlass, OpticalGlass, HostBackdrop; modes 3, 6 and 8) inside the glass
// visual tree, under the owner's own content. Not drawn on bubble (beak) shapes.
// Set it with MaterialSession::setGlassEdge() / dkm_set_glass_edge_v1(); a session
// that never sets it uses defaultGlassEdge(kind), which keeps the 1.1 look.
struct GlassEdgeV1 {
    std::uint32_t structSize = sizeof(GlassEdgeV1);
    std::uint32_t abiVersion = 1u;
    float thicknessDip = 0.f;     // width of the whole band (0..16 dip); 0 = no edge
    std::uint32_t layers = 2u;    // strokes stacked inside the band (1..8); only the stroke edge uses it
    float lightAngleDeg = 315.f;  // where the light comes from: 0 top, 90 right, 180 bottom, 270 left
    float intensity = 100.f;      // highlight strength (0..200 %); 100 = standard, 0 = invisible
};

// Mode 6 (Liquid Glass) in 1.1 drew two rim strokes, 1.25 and 1.4 dip wide.
constexpr float kLegacyLiquidGlassEdgeDip = 2.65f;
constexpr std::uint32_t kMaxGlassEdgeLayers = 8u;
constexpr float kMaxGlassEdgeDip = 16.f;

// Edge a session uses until setGlassEdge() is called: mode 6 gets the 1.1 two-stroke
// rim (thickness 2.65 dip, 2 layers, light from the top left), every other kind none.
constexpr GlassEdgeV1 defaultGlassEdge(MaterialKind kind) noexcept {
    GlassEdgeV1 e{};
    if (kind == MaterialKind::LiquidGlass) {
        e.thicknessDip = kLegacyLiquidGlassEdgeDip;
    }
    return e;
}

inline void normalizeGlassEdge(GlassEdgeV1& e) noexcept {
    e.structSize = sizeof(GlassEdgeV1);
    e.abiVersion = 1u;
    e.thicknessDip = (e.thicknessDip == e.thicknessDip) ? clampRange(e.thicknessDip, 0.f, kMaxGlassEdgeDip) : 0.f;
    e.layers = (std::max)(1u, (std::min)(kMaxGlassEdgeLayers, e.layers));
    float a = (e.lightAngleDeg == e.lightAngleDeg) ? std::fmod(e.lightAngleDeg, 360.f) : 315.f;
    if (a < 0.f) a += 360.f;
    e.lightAngleDeg = a;
    e.intensity = (e.intensity == e.intensity) ? clampRange(e.intensity, 0.f, 200.f) : 100.f;
}

inline bool sameGlassEdge(const GlassEdgeV1& a, const GlassEdgeV1& b) noexcept {
    return a.thicknessDip == b.thicknessDip && a.layers == b.layers &&
           a.lightAngleDeg == b.lightAngleDeg && a.intensity == b.intensity;
}

// Ranges and defaults of the edge parameters for `kind` on `backend`. supported == 0
// means that backend draws no edge (setGlassEdge() then keeps the value for a later
// attach and reports E_NOTIMPL).
struct GlassEdgeSpecV1 {
    std::uint32_t structSize = sizeof(GlassEdgeSpecV1);
    std::uint32_t abiVersion = 1u;
    MaterialKind kind = MaterialKind::Solid;
    Backend backend = Backend::Solid;
    std::uint32_t supported = 0u;
    ParamRangeV1 thickness{};
    ParamRangeV1 layers{};
    ParamRangeV1 lightAngle{};
    ParamRangeV1 intensity{};
};

GlassEdgeSpecV1 backendGlassEdgeSpec(MaterialKind kind, Backend backend) noexcept;

// Elevation (1.4.0+): how a surface stands off the desktop, the way Windows 11 menus do it.
// Windows draws no highlight inside the glass. It draws a thin translucent black outline
// and a soft shadow that falls downwards. The outline lies in one of two places; the outer
// size stays the window's either way:
//   default:                    over the sharp, unblurred desktop and the shadow, just
//                               outside the glass, which is inset by it (dark menus)
//   kElevationOutlineOnGlass:   on the rim of the glass itself. Neither the desktop nor the
//                               shadow shows through, so a light surface keeps an even,
//                               clean rim on a white page (light menus)
// Drawn by the companion backends (modes 3, 6 and 8); HostBackdrop draws the outline only,
// because it cannot paint outside the owner.
// Set it with MaterialSession::setElevation() / dkm_set_elevation_v1(). A session that
// never does uses defaultElevation(kind, role, dark), which follows the theme.
struct ElevationV1 {
    std::uint32_t structSize = sizeof(ElevationV1);
    std::uint32_t abiVersion = 1u;
    float outlineDip = 0.f;       // width of the outline (0..4 dip); 0 = none
    float outlineOpacity = 0.f;   // black, 0..100 %
    float shadowOpacity = 0.f;    // black, 0..100 %; 0 = no shadow from here
    float shadowBlurDip = 0.f;    // blur radius (0..64 dip)
    float shadowOffsetDip = 0.f;  // how far the shadow falls (0..32 dip)
    std::uint32_t flags = 0u;     // kElevation* bits
};

constexpr std::uint32_t kElevationOutlineOnGlass = 1u;

constexpr float kMaxElevationOutlineDip = 4.f;
constexpr float kMaxElevationBlurDip = 64.f;
constexpr float kMaxElevationOffsetDip = 32.f;

// A Windows 11 menu, measured over white at 150 %. Dark: the Start menu's context menu
// (outline = WinUI's SurfaceStrokeColorFlyout, #33000000), but with a softer shadow on purpose:
// the measured one (26 %, 16 dip blur) looks hard around large popups over a white page.
// Light: a standard Win32 menu.
constexpr ElevationV1 menuElevation(bool dark) noexcept {
    ElevationV1 e{};
    e.outlineDip = 1.f;
    e.outlineOpacity = dark ? 20.f : 8.f;
    e.shadowOpacity = dark ? 18.f : 10.f;
    e.shadowBlurDip = dark ? 22.f : 13.f;
    e.shadowOffsetDip = dark ? 8.f : 10.f;
    e.flags = dark ? 0u : kElevationOutlineOnGlass;
    return e;
}

// Menus, dialogs and tooltips in modes 3 and 8 stand off like a Windows menu; other
// roles and materials have no elevation of their own.
constexpr ElevationV1 defaultElevation(MaterialKind kind, SurfaceRole role, bool dark) noexcept {
    const bool acrylic = kind == MaterialKind::DesktopAcrylic || kind == MaterialKind::PersistentAcrylic;
    const bool popup = role == SurfaceRole::Menu || role == SurfaceRole::Dialog || role == SurfaceRole::Tooltip;
    return acrylic && popup ? menuElevation(dark) : ElevationV1{};
}

inline void normalizeElevation(ElevationV1& e) noexcept {
    const auto range = [](float v, float hi) { return v == v ? clampRange(v, 0.f, hi) : 0.f; };
    e.structSize = sizeof(ElevationV1);
    e.abiVersion = 1u;
    e.outlineDip = range(e.outlineDip, kMaxElevationOutlineDip);
    e.outlineOpacity = range(e.outlineOpacity, 100.f);
    e.shadowOpacity = range(e.shadowOpacity, 100.f);
    e.shadowBlurDip = range(e.shadowBlurDip, kMaxElevationBlurDip);
    e.shadowOffsetDip = range(e.shadowOffsetDip, kMaxElevationOffsetDip);
    e.flags &= kElevationOutlineOnGlass;
}

inline bool sameElevation(const ElevationV1& a, const ElevationV1& b) noexcept {
    return a.outlineDip == b.outlineDip && a.outlineOpacity == b.outlineOpacity &&
           a.shadowOpacity == b.shadowOpacity && a.shadowBlurDip == b.shadowBlurDip &&
           a.shadowOffsetDip == b.shadowOffsetDip && a.flags == b.flags;
}

// Glass tone (1.2.0+): keeps a light glass from reading grey over a dark backdrop, and a
// dark glass from reading grey over a light one. One curve is applied to R, G and B alike
// (D2D GammaTransfer), so it changes brightness and not hue; the contrast it takes away
// is given back as saturation (a ColorMatrix around Rec. 601 luma, at most 4x), so the
// colours behind the glass keep most of their strength.
//   light theme, floor > 0:   out = floor + (1 - floor) * in ^ exponent     (black -> floor)
//   dark theme,  ceiling > 0: out = ceiling - ceiling * (1 - in) ^ exponent (white -> ceiling)
// Mode 8 puts it at the end of the glass and moves the curve's end for its tint layer, so
// the finished glass reaches the floor / ceiling. Mode 3 puts it on the blurred backdrop
// before the luminosity and tint blends, so there the finished glass ends past the floor
// (see docs/backend-matrix.md for measured values). Drawn by the CompositionGlass and
// HostBackdrop backends (modes 3 and 8); mode 6 and the other backends ignore it.
// Set it with MaterialSession::setGlassTone() / dkm_set_glass_tone_v1().
struct GlassToneV1 {
    std::uint32_t structSize = sizeof(GlassToneV1);
    std::uint32_t abiVersion = 1u;
    float floor = 0.f;        // light theme: 0..0.85, the darkest the glass shows; 0 = off
    float ceiling = 0.f;      // dark theme: 0 = off, else 0.15..1, the brightest the glass shows
    float exponent = 0.75f;   // 0.5..1.0; below 1 moves the mid tones too (unused while off)
};

constexpr float kMaxGlassToneFloor = 0.85f;
constexpr float kMinGlassToneCeiling = 0.15f;
constexpr float kDefaultGlassToneExponent = 0.75f;

inline void normalizeGlassTone(GlassToneV1& t) noexcept {
    t.structSize = sizeof(GlassToneV1);
    t.abiVersion = 1u;
    t.floor = (t.floor == t.floor) ? clampRange(t.floor, 0.f, kMaxGlassToneFloor) : 0.f;
    t.ceiling = (t.ceiling == t.ceiling && t.ceiling > 0.f) ? clampRange(t.ceiling, kMinGlassToneCeiling, 1.f) : 0.f;
    t.exponent = (t.exponent == t.exponent) ? clampRange(t.exponent, 0.5f, 1.f) : kDefaultGlassToneExponent;
}

// Any curve set (light or dark).
inline bool glassToneOn(const GlassToneV1& t) noexcept { return t.floor > 0.f || t.ceiling > 0.f; }

// The curve the given theme draws.
inline bool glassToneActive(const GlassToneV1& t, bool dark) noexcept {
    return dark ? t.ceiling > 0.f : t.floor > 0.f;
}

inline bool sameGlassTone(const GlassToneV1& a, const GlassToneV1& b) noexcept {
    return a.floor == b.floor && a.ceiling == b.ceiling && (!glassToneOn(a) || a.exponent == b.exponent);
}

// Glass style (1.3 preview): the whole look of modes 3 and 8 from two inputs, the way
// system materials do it (Apple's ultra thin .. thick, WinUI's acrylic recipe).
//   thickness: 0 = ultra thin, 1/3 = thin, 2/3 = regular, 1 = thick. It sets blur,
//              saturation and how hard the backdrop's lightness is pulled into a band
//              near the glass's own lightness, all together.
//   accent:    optional colour cast (accentRgb), 0 = none .. 1 = a light tint.
//   fill:      a flat surface colour laid over the finished glass (the theme's card
//              colour), 0 = none .. 1 = a card: #131720 at 62 % dark, #F6F8FC at 68 % light.
// Only the lightness is remapped: the glass takes its hue and saturation from the
// backdrop and its lightness from a curved copy of it (a luminosity blend), so colours
// behind the glass keep their strength while black / white backdrops no longer turn a
// light glass grey or a dark glass grey. The curve is soft at the far end: a light glass
// over black and over dark grey land close together, a dark glass over white and light
// grey too. kGlassFlagDark picks the dark band.
// While a style is set, modes 3 and 8 ignore rgb, tint, overlay, blur, saturation,
// brightness, systemLuminosity and the glass tone. Corner, shadow, edge, opacity, bubble
// beak and control shapes work as before. Drawn by CompositionGlass / HostBackdrop.
struct GlassStyleV1 {
    std::uint32_t structSize = sizeof(GlassStyleV1);
    std::uint32_t abiVersion = 1u;
    float thickness = 2.f / 3.f;   // 0..1; presets 0, 1/3, 2/3 (regular), 1
    std::uint32_t accentRgb = 0u;  // 0xRRGGBB
    float accent = 0.f;            // 0..1; 0 = no colour cast
    std::uint32_t flags = 0u;      // kGlassStyleFlag* bits
    float fill = 0.f;              // 0..1; 1 = card surface
};

// Diagnostics: draw the one-sample linear fallback even where the soft curve works.
constexpr std::uint32_t kGlassStyleFlagLinear = 1u;

inline void normalizeGlassStyle(GlassStyleV1& s) noexcept {
    s.structSize = sizeof(GlassStyleV1);
    s.abiVersion = 1u;
    s.thickness = (s.thickness == s.thickness) ? clampRange(s.thickness, 0.f, 1.f) : 2.f / 3.f;
    s.accentRgb &= 0x00FFFFFFu;
    s.accent = (s.accent == s.accent) ? clampRange(s.accent, 0.f, 1.f) : 0.f;
    s.flags &= kGlassStyleFlagLinear;
    s.fill = (s.fill == s.fill) ? clampRange(s.fill, 0.f, 1.f) : 0.f;
}

inline bool sameGlassStyle(const GlassStyleV1& a, const GlassStyleV1& b) noexcept {
    return a.thickness == b.thickness && a.accentRgb == b.accentRgb && a.accent == b.accent &&
           a.flags == b.flags && a.fill == b.fill;
}

inline void normalizeParams(GlassParamsV1& p) noexcept {
    p.structSize = sizeof(GlassParamsV1);
    p.abiVersion = 1u;
    p.rgb &= 0x00FFFFFFu;
    p.blur = clampRange(p.blur, 0.f, 100.f);
    p.tint = clampRange(p.tint, 0.f, 100.f);
    p.overlay = clampRange(p.overlay, 0.f, 100.f);
    p.saturation = clampRange(p.saturation, 0.f, 200.f);
    p.brightness = clampRange(p.brightness, 0.f, 200.f);
    p.systemLuminosity = clampRange(p.systemLuminosity, 0.f, 100.f);
    p.cornerRadiusDip = (std::max)(0.f, p.cornerRadiusDip);
    p.shadowStrength = clampRange(p.shadowStrength, 0.f, 100.f);
}

inline bool isDark(const GlassParamsV1& p) noexcept {
    return (p.flags & kGlassFlagDark) != 0u;
}

inline int computeEffectiveOverlayPercent(SurfaceRole role, BlendPolicy policy, int overlayPercent) noexcept {
    const int clamped = (std::max)(0, (std::min)(100, overlayPercent));
    if (policy == BlendPolicy::MultiLayerHost) {
        if (role == SurfaceRole::MainPanel) {
            return 0; // Foreground D2D layer draws panel overlay separately.
        }
        return (std::max)(30, clamped);
    }
    return clamped;
}

inline int computeEffectiveTintPercent(int tintPercent, int effectiveOverlayPercent) noexcept {
    const int t = (std::max)(0, (std::min)(100, tintPercent));
    const int o = (std::max)(0, (std::min)(100, effectiveOverlayPercent));
    return 100 - (100 - t) * (100 - o) / 100;
}

inline std::uint8_t computeTintAlphaByte(int tintPercent, int effectiveOverlayPercent) noexcept {
    const int effective = computeEffectiveTintPercent(tintPercent, effectiveOverlayPercent);
    return static_cast<std::uint8_t>((effective * 255 + 50) / 100);
}

// Calibrated mapping from Desktop Acrylic (mode 3) parameters to
// CompositionGlass layer parameters.
GlassParamsV1 calibrateDesktopAcrylicParams(const GlassParamsV1& requested, SurfaceRole role) noexcept;

} // namespace dk::material
