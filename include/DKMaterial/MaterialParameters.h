#pragma once
#include <algorithm>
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
    float shadowStrength = 0.f;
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
    kParamOpacity = 1u << 12        // setOpacity()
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
