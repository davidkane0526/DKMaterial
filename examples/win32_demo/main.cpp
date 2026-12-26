#include <DKMaterial/MaterialEngine.h>

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwrite.lib")

namespace {

using Microsoft::WRL::ComPtr;
using namespace dk::material;

constexpr std::size_t kModeCount = 9;
constexpr std::size_t kSliderCount = 18;
constexpr std::size_t kSwatchCount = 7;
// Mode 3 light-theme luminosity default: 65 let a black window read as mid grey
// through white acrylic; 80 keeps it a light grey-white.
constexpr float kLightLuminosity = 80.f;

enum class SliderId : int {
    Blur = 0,
    Tint = 1,
    Overlay = 2,
    Saturation = 3,
    Brightness = 4,
    Luminosity = 5,
    Corner = 6,
    Shadow = 7,
    Opacity = 8,
    EdgeThickness = 9,
    EdgeLayers = 10,
    EdgeLight = 11,
    EdgeIntensity = 12,
    ToneFloor = 13,
    ToneCurve = 14,
    StyleThickness = 15,
    StyleAccent = 16,
    StyleFill = 17,
};

enum class ActionId : int {
    None = -1,
    ToggleTheme = 0,
    ToggleAcrylicStrategy = 1,
    ResetParams = 2,
    ToggleUi = 3,
    BlendSingle = 4,
    BlendMulti = 5,
    ToggleStyle = 6,
};
constexpr int kActionCount = 7;

enum class HitKind : int {
    None = 0,
    ModeButton,
    ActionButton,
    Slider,
    Swatch,
};

struct HitTarget {
    HitKind kind = HitKind::None;
    int id = -1;

    bool operator==(const HitTarget& other) const noexcept {
        return kind == other.kind && id == other.id;
    }
    bool operator!=(const HitTarget& other) const noexcept {
        return !(*this == other);
    }
};

struct SwatchSpec {
    const wchar_t* name;
    bool isAuto;
    std::uint32_t rgb;
};

constexpr std::array<SwatchSpec, kSwatchCount> kSwatches{{
    {L"Auto", true, 0x000000u},
    {L"Slate", false, 0x1E293Bu},
    {L"Indigo", false, 0x2B3A67u},
    {L"Teal", false, 0x1A4A4Fu},
    {L"Amber", false, 0x6B4E1Bu},
    {L"Rose", false, 0x5B2638u},
    {L"White", false, 0xF8FAFCu},
}};

struct SliderSpec {
    SliderId id;
    const wchar_t* label;
    float minVal;
    float maxVal;
    float step;
    const wchar_t* fmt;
};

constexpr std::array<SliderSpec, kSliderCount> kSliders{{
    {SliderId::Blur, L"Blur", 0.f, 100.f, 1.f, L"%.0f"},
    {SliderId::Tint, L"Tint", 0.f, 100.f, 1.f, L"%.0f%%"},
    {SliderId::Overlay, L"Overlay", 0.f, 100.f, 1.f, L"%.0f%%"},
    {SliderId::Saturation, L"Saturation", 0.f, 200.f, 1.f, L"%.0f%%"},
    {SliderId::Brightness, L"Brightness", 0.f, 200.f, 1.f, L"%.0f%%"},
    {SliderId::Luminosity, L"Luminosity", 0.f, 100.f, 1.f, L"%.0f%%"},
    {SliderId::Corner, L"Corner Radius", 0.f, 32.f, 1.f, L"%.0f dip"},
    {SliderId::Shadow, L"Shadow", 0.f, 100.f, 1.f, L"%.0f%%"},
    {SliderId::Opacity, L"Opacity", 0.10f, 1.00f, 0.01f, L"%.2f"},
    {SliderId::EdgeThickness, L"Glass Thickness", 0.f, 16.f, 0.25f, L"%.2f dip"},
    {SliderId::EdgeLayers, L"Edge Layers", 1.f, 8.f, 1.f, L"%.0f"},
    {SliderId::EdgeLight, L"Light Angle", 0.f, 345.f, 15.f, L"%.0f\u00b0"},
    {SliderId::EdgeIntensity, L"Edge Intensity", 0.f, 200.f, 5.f, L"%.0f%%"},
    {SliderId::ToneFloor, L"Floor / Ceiling", 0.f, 100.f, 1.f, L"%.0f%%"},
    {SliderId::ToneCurve, L"Tone Curve", 0.5f, 1.f, 0.05f, L"%.2f"},
    {SliderId::StyleThickness, L"Style Thickness", 0.f, 100.f, 1.f, L"%.0f%%"},
    {SliderId::StyleAccent, L"Style Accent (swatch)", 0.f, 100.f, 1.f, L"%.0f%%"},
    {SliderId::StyleFill, L"Style Fill (C = card)", 0.f, 100.f, 1.f, L"%.0f%%"},
}};

struct SliderGeom {
    D2D1_RECT_F cell{};
    D2D1_RECT_F track{};
};

struct Layout {
    float dipW = 0.f;
    float dipH = 0.f;
    bool uiVisible = true;

    D2D1_RECT_F showUiPill{};

    D2D1_RECT_F headerCard{};
    D2D1_RECT_F statusTitleRect{};
    D2D1_RECT_F statusMetaRect{};
    D2D1_RECT_F actionRects[kActionCount]{}; // indexed by ActionId

    D2D1_RECT_F modesCard{};
    D2D1_RECT_F modeLabelRect{};
    D2D1_RECT_F modeRects[kModeCount]{};

    D2D1_RECT_F paramsCard{};
    D2D1_RECT_F paramsLabelRect{};
    D2D1_RECT_F paramsHintRect{};
    SliderGeom sliders[kSliderCount]{};
    D2D1_RECT_F blendLabelRect{};
    D2D1_RECT_F swatchLabelRect{};
    D2D1_RECT_F swatchRects[kSwatchCount]{};
    D2D1_RECT_F swatchHexRect{};

    D2D1_RECT_F previewArea{};
};

struct DemoState {
    MaterialSession session;
    MaterialKind kind = MaterialKind::DesktopAcrylic;
    DesktopAcrylicStrategy acrylicStrategy = DesktopAcrylicStrategy::CalibratedComposition;
    BlendPolicy blendPolicy = BlendPolicy::SingleLayerHost;
    bool dark = true;
    bool uiVisible = true;
    int swatchIndex = 0; // 0 = Auto

    float blur = 26.f;
    float tint = 16.f;
    float overlay = 24.f;
    float saturation = 115.f;
    float brightness = 100.f;
    float systemLuminosity = 65.f; // dark default; light uses kLightLuminosity
    float cornerRadius = 12.f;
    float shadowStrength = 0.f;
    float opacity = 1.0f;
    // Glass edge: follows the material default until an edge slider is moved.
    bool edgeCustom = false;
    GlassEdgeV1 edge{};
    // Glass tone: the Floor / Ceiling slider edits the floor in the light theme (black stays
    // light) and the ceiling in the dark theme (white stays dark); 0 = off.
    GlassToneV1 tone{};
    // Glass style (1.3 preview, G): thickness 0 ultra thin .. 100 thick, accent = the
    // selected swatch at this strength. While on, the 1.2 look sliders do nothing.
    bool styleOn = false;
    float styleThickness = 67.f;
    float styleAccent = 30.f;
    float styleFill = 0.f; // 100 = the card colour of this demo, over the whole glass

    bool lastAttachOk = true;
    std::int32_t lastErrorHr = 0;

    HitTarget hover{};
    HitTarget pressed{};
    int draggingSlider = -1;
    bool trackingMouseLeave = false;

    UINT swapW = 0;
    UINT swapH = 0;
    Layout layout{};

    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2dDevice;
    ComPtr<ID2D1DeviceContext> d2dContext;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID2D1Bitmap1> targetBitmap;
    ComPtr<IDCompositionDevice> dcompDevice;
    ComPtr<IDCompositionTarget> dcompTarget;
    ComPtr<IDCompositionVisual> dcompVisual;
    ComPtr<IDWriteFactory> dwriteFactory;
    ComPtr<IDWriteTextFormat> fmtTitle;
    ComPtr<IDWriteTextFormat> fmtSection;
    ComPtr<IDWriteTextFormat> fmtBody;
    ComPtr<IDWriteTextFormat> fmtSmall;
    ComPtr<IDWriteTextFormat> fmtValue;
    ComPtr<IDWriteTextFormat> fmtCenter;
    ComPtr<IDWriteTextFormat> fmtBadge;
};

struct Palette {
    D2D1_COLOR_F cardBg;
    D2D1_COLOR_F cardBorder;
    D2D1_COLOR_F controlBg;
    D2D1_COLOR_F controlHover;
    D2D1_COLOR_F controlActive;
    D2D1_COLOR_F controlBorder;
    D2D1_COLOR_F controlActiveBorder;
    D2D1_COLOR_F textPrimary;
    D2D1_COLOR_F textSecondary;
    D2D1_COLOR_F textMuted;
    D2D1_COLOR_F accent;
    D2D1_COLOR_F accentSoft;
    D2D1_COLOR_F trackBg;
    D2D1_COLOR_F thumbBg;
    D2D1_COLOR_F thumbBorder;
    D2D1_COLOR_F statusOk;
    D2D1_COLOR_F statusWarn;
    D2D1_COLOR_F statusOff;
    D2D1_COLOR_F previewBorder;
};

Palette makePalette(bool dark) noexcept {
    if (dark) {
        return Palette{
            D2D1::ColorF(0.075f, 0.090f, 0.122f, 0.62f), // cardBg
            D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.13f),    // cardBorder
            D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.055f),   // controlBg
            D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.11f),    // controlHover
            D2D1::ColorF(0.24f, 0.56f, 0.96f, 0.24f),    // controlActive
            D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.09f),    // controlBorder
            D2D1::ColorF(0.38f, 0.68f, 1.00f, 0.65f),    // controlActiveBorder
            D2D1::ColorF(0.95f, 0.96f, 0.98f, 0.98f),    // textPrimary
            D2D1::ColorF(0.75f, 0.79f, 0.85f, 0.88f),    // textSecondary
            D2D1::ColorF(0.60f, 0.66f, 0.74f, 0.62f),    // textMuted
            D2D1::ColorF(0.36f, 0.68f, 1.00f, 1.00f),    // accent
            D2D1::ColorF(0.36f, 0.68f, 1.00f, 0.20f),    // accentSoft
            D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.16f),    // trackBg
            D2D1::ColorF(0.97f, 0.98f, 1.00f, 1.00f),    // thumbBg
            D2D1::ColorF(0.18f, 0.22f, 0.28f, 0.65f),    // thumbBorder
            D2D1::ColorF(0.24f, 0.78f, 0.52f, 1.00f),    // statusOk
            D2D1::ColorF(0.95f, 0.68f, 0.24f, 1.00f),    // statusWarn
            D2D1::ColorF(0.62f, 0.66f, 0.72f, 0.85f),    // statusOff
            D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.14f),    // previewBorder
        };
    }
    return Palette{
        D2D1::ColorF(0.965f, 0.973f, 0.988f, 0.68f), // cardBg
        D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.11f),    // cardBorder
        D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.045f),   // controlBg
        D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.09f),    // controlHover
        D2D1::ColorF(0.08f, 0.44f, 0.88f, 0.14f),    // controlActive
        D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.09f),    // controlBorder
        D2D1::ColorF(0.08f, 0.44f, 0.88f, 0.55f),    // controlActiveBorder
        D2D1::ColorF(0.08f, 0.10f, 0.15f, 0.96f),    // textPrimary
        D2D1::ColorF(0.26f, 0.31f, 0.39f, 0.88f),    // textSecondary
        D2D1::ColorF(0.38f, 0.43f, 0.50f, 0.68f),    // textMuted
        D2D1::ColorF(0.07f, 0.45f, 0.90f, 1.00f),    // accent
        D2D1::ColorF(0.07f, 0.45f, 0.90f, 0.14f),    // accentSoft
        D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.15f),    // trackBg
        D2D1::ColorF(1.00f, 1.00f, 1.00f, 1.00f),    // thumbBg
        D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.28f),    // thumbBorder
        D2D1::ColorF(0.10f, 0.60f, 0.36f, 1.00f),    // statusOk
        D2D1::ColorF(0.80f, 0.50f, 0.06f, 1.00f),    // statusWarn
        D2D1::ColorF(0.45f, 0.50f, 0.56f, 0.85f),    // statusOff
        D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.14f),    // previewBorder
    };
}

D2D1_COLOR_F withAlpha(D2D1_COLOR_F c, float a) noexcept {
    c.a *= a;
    return c;
}

D2D1_COLOR_F rgbToColorF(std::uint32_t rgb, float a = 1.f) noexcept {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFFu) / 255.f,
        static_cast<float>((rgb >> 8) & 0xFFu) / 255.f,
        static_cast<float>(rgb & 0xFFu) / 255.f,
        a);
}

bool ptInRect(const D2D1_RECT_F& r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

const wchar_t* shortKindName(MaterialKind k) noexcept {
    switch (k) {
    case MaterialKind::Solid: return L"Solid";
    case MaterialKind::Mica: return L"Mica";
    case MaterialKind::MicaAlt: return L"Mica Alt";
    case MaterialKind::DesktopAcrylic: return L"Desktop Acrylic";
    case MaterialKind::Aero: return L"Aero";
    case MaterialKind::GaussianBlur: return L"Gaussian Blur";
    case MaterialKind::LiquidGlass: return L"Liquid Glass";
    case MaterialKind::AlphaTransparency: return L"Alpha Surface";
    case MaterialKind::PersistentAcrylic: return L"Persistent Acrylic";
    default: return L"Unknown";
    }
}

const wchar_t* fullKindName(MaterialKind k) noexcept {
    switch (k) {
    case MaterialKind::Solid: return L"0 · Solid";
    case MaterialKind::Mica: return L"1 · Mica (MainWindow)";
    case MaterialKind::MicaAlt: return L"2 · Mica Alt (TabbedWindow)";
    case MaterialKind::DesktopAcrylic: return L"3 · Desktop Acrylic";
    case MaterialKind::Aero: return L"4 · Aero (Legacy Accent)";
    case MaterialKind::GaussianBlur: return L"5 · Gaussian Blur (Disabled)";
    case MaterialKind::LiquidGlass: return L"6 · Liquid Glass (Optical)";
    case MaterialKind::AlphaTransparency: return L"7 · Alpha Transparency";
    case MaterialKind::PersistentAcrylic: return L"8 · Persistent Acrylic";
    default: return L"Unknown";
    }
}

const wchar_t* backendName(Backend b) noexcept {
    switch (b) {
    case Backend::Solid: return L"Solid";
    case Backend::DwmSystem: return L"DwmSystem";
    case Backend::CompositionGlass: return L"CompositionGlass";
    case Backend::OpticalGlass: return L"OpticalGlass";
    case Backend::AlphaSurface: return L"AlphaSurface";
    case Backend::LegacyAccent: return L"LegacyAccent";
    case Backend::LegacyAppSdk: return L"LegacyAppSdk";
    case Backend::HostBackdrop: return L"HostBackdrop";
    case Backend::SolidColor: return L"SolidColor";
    default: return L"Unknown";
    }
}

std::uint32_t effectiveRgb(const DemoState& st) noexcept {
    if (st.swatchIndex > 0 && static_cast<std::size_t>(st.swatchIndex) < kSwatchCount) {
        return kSwatches[static_cast<std::size_t>(st.swatchIndex)].rgb;
    }
    return st.dark ? 0x20242Cu : 0xF4F7FAu;
}

GlassParamsV1 buildParams(const DemoState& st) noexcept {
    GlassParamsV1 gp{};
    gp.rgb = effectiveRgb(st);
    gp.blur = st.blur;
    gp.tint = st.tint;
    gp.overlay = st.overlay;
    gp.saturation = st.saturation;
    gp.brightness = st.brightness;
    gp.systemLuminosity = st.systemLuminosity;
    gp.cornerRadiusDip = st.cornerRadius;
    gp.shadowStrength = st.shadowStrength;
    gp.blendPolicy = st.blendPolicy;
    gp.flags = st.dark ? kGlassFlagDark : kGlassFlagNone;
    if (st.kind == MaterialKind::PersistentAcrylic) {
        gp.flags |= kGlassFlagPersistent;
    }
    return gp;
}

float getSliderValue(const DemoState& st, SliderId id) noexcept {
    switch (id) {
    case SliderId::Blur: return st.blur;
    case SliderId::Tint: return st.tint;
    case SliderId::Overlay: return st.overlay;
    case SliderId::Saturation: return st.saturation;
    case SliderId::Brightness: return st.brightness;
    case SliderId::Luminosity: return st.systemLuminosity;
    case SliderId::Corner: return st.cornerRadius;
    case SliderId::Shadow: return st.shadowStrength;
    case SliderId::Opacity: return st.opacity;
    case SliderId::EdgeThickness: return st.session.glassEdge().thicknessDip;
    case SliderId::EdgeLayers: return static_cast<float>(st.session.glassEdge().layers);
    case SliderId::EdgeLight: return st.session.glassEdge().lightAngleDeg;
    case SliderId::EdgeIntensity: return st.session.glassEdge().intensity;
    case SliderId::ToneFloor: return (st.dark ? st.tone.ceiling : st.tone.floor) * 100.f;
    case SliderId::ToneCurve: return st.tone.exponent;
    case SliderId::StyleThickness: return st.styleThickness;
    case SliderId::StyleAccent: return st.styleAccent;
    case SliderId::StyleFill: return st.styleFill;
    default: return 0.f;
    }
}

bool isEdgeSlider(SliderId id) noexcept {
    return id == SliderId::EdgeThickness || id == SliderId::EdgeLayers ||
           id == SliderId::EdgeLight || id == SliderId::EdgeIntensity;
}

void applyStyle(DemoState& st) noexcept {
    if (!st.styleOn) {
        st.session.clearGlassStyle();
        return;
    }
    GlassStyleV1 s{};
    s.thickness = st.styleThickness / 100.f;
    s.fill = st.styleFill / 100.f;
    if (st.swatchIndex > 0 && static_cast<std::size_t>(st.swatchIndex) < kSwatchCount) {
        s.accentRgb = kSwatches[static_cast<std::size_t>(st.swatchIndex)].rgb;
        s.accent = st.styleAccent / 100.f;
    }
    st.session.setGlassStyle(s);
}

bool isStyleSlider(SliderId id) noexcept {
    return id == SliderId::StyleThickness || id == SliderId::StyleAccent || id == SliderId::StyleFill;
}

// Sliders the glass style replaces (its two inputs set all of these).
bool isLookSlider(SliderId id) noexcept {
    return id == SliderId::Blur || id == SliderId::Tint || id == SliderId::Overlay ||
           id == SliderId::Saturation || id == SliderId::Brightness || id == SliderId::Luminosity ||
           id == SliderId::ToneFloor || id == SliderId::ToneCurve;
}

void setSliderValue(DemoState& st, SliderId id, float raw) noexcept {
    const auto& spec = kSliders[static_cast<std::size_t>(id)];
    float v = clampRange(raw, spec.minVal, spec.maxVal);
    if (spec.step > 0.f) {
        v = std::round((v - spec.minVal) / spec.step) * spec.step + spec.minVal;
        v = clampRange(v, spec.minVal, spec.maxVal);
    }
    switch (id) {
    case SliderId::Blur: st.blur = v; break;
    case SliderId::Tint: st.tint = v; break;
    case SliderId::Overlay: st.overlay = v; break;
    case SliderId::Saturation: st.saturation = v; break;
    case SliderId::Brightness: st.brightness = v; break;
    case SliderId::Luminosity: st.systemLuminosity = v; break;
    case SliderId::Corner: st.cornerRadius = v; break;
    case SliderId::Shadow: st.shadowStrength = v; break;
    case SliderId::Opacity: st.opacity = v; break;
    default: break;
    }
    if (isEdgeSlider(id)) {
        if (!st.edgeCustom) {
            st.edge = st.session.glassEdge();
            st.edgeCustom = true;
        }
        switch (id) {
        case SliderId::EdgeThickness: st.edge.thicknessDip = v; break;
        case SliderId::EdgeLayers: st.edge.layers = static_cast<std::uint32_t>(std::lround(v)); break;
        case SliderId::EdgeLight: st.edge.lightAngleDeg = v; break;
        case SliderId::EdgeIntensity: st.edge.intensity = v; break;
        default: break;
        }
        st.session.setGlassEdge(st.edge);
    }
    if (isStyleSlider(id)) {
        if (id == SliderId::StyleThickness) st.styleThickness = v;
        else if (id == SliderId::StyleAccent) st.styleAccent = v;
        else st.styleFill = v;
        applyStyle(st);
        return;
    }
    if (id == SliderId::ToneFloor || id == SliderId::ToneCurve) {
        if (id == SliderId::ToneFloor) (st.dark ? st.tone.ceiling : st.tone.floor) = v / 100.f;
        else st.tone.exponent = v;
        normalizeGlassTone(st.tone); // floor stops at 85 %, a ceiling starts at 15 %
        st.session.setGlassTone(st.tone);
    }
}

bool isSliderActive(const DemoState& st, SliderId id) noexcept {
    const auto res = st.session.queryResult();
    if (isStyleSlider(id)) {
        if (!st.styleOn || (st.session.paramSpec().supported & kParamGlassStyle) == 0u) return false;
        return id != SliderId::StyleAccent || st.swatchIndex > 0;
    }
    if (st.styleOn && st.session.glassStylePath() != 0u && isLookSlider(id)) {
        return false;
    }
    if (isEdgeSlider(id)) {
        // A set thickness draws the bevel (rim light + refraction): layers no longer apply.
        if (id == SliderId::EdgeLayers && st.edgeCustom && st.edge.thicknessDip > 0.f) return false;
        return st.session.glassEdgeSpec().supported != 0u;
    }
    if (id == SliderId::ToneFloor || id == SliderId::ToneCurve) {
        // The curve matters once the theme's floor / ceiling is set.
        if ((st.session.paramSpec().supported & kParamGlassTone) == 0u) return false;
        return id == SliderId::ToneFloor || (st.dark ? st.tone.ceiling : st.tone.floor) > 0.f;
    }
    if (st.kind == MaterialKind::GaussianBlur) return false;
    if (st.kind == MaterialKind::Solid) return false;
    if (st.kind == MaterialKind::AlphaTransparency) {
        return id == SliderId::Opacity;
    }
    if (res.actual == Backend::DwmSystem) {
        return id == SliderId::Corner;
    }
    if (res.actual == Backend::LegacyAccent) {
        return id == SliderId::Tint || id == SliderId::Overlay || id == SliderId::Corner;
    }
    if (st.kind == MaterialKind::DesktopAcrylic &&
        st.acrylicStrategy == DesktopAcrylicStrategy::CalibratedComposition &&
        res.actual == Backend::CompositionGlass) {
        // calibrateDesktopAcrylicParams() overrides blur, saturation, brightness, shadow, and MainPanel blend policy.
        return id == SliderId::Tint || id == SliderId::Luminosity ||
               id == SliderId::Corner || id == SliderId::Opacity;
    }
    if (res.actual == Backend::OpticalGlass) {
        return id != SliderId::Luminosity;
    }
    if (res.actual == Backend::CompositionGlass) {
        return id != SliderId::Luminosity;
    }
    return false;
}

bool isBlendPolicyActive(const DemoState& st) noexcept {
    const auto res = st.session.queryResult();
    if (st.styleOn && st.session.glassStylePath() != 0u) return false;
    if (res.actual == Backend::OpticalGlass) return true;
    if (res.actual == Backend::LegacyAccent) return true;
    if (res.actual == Backend::CompositionGlass && st.kind == MaterialKind::PersistentAcrylic) return true;
    return false;
}

bool isSwatchActive(const DemoState& st) noexcept {
    const auto res = st.session.queryResult();
    return st.kind == MaterialKind::Solid ||
           res.actual == Backend::CompositionGlass ||
           res.actual == Backend::OpticalGlass ||
           res.actual == Backend::LegacyAccent;
}

Layout buildLayout(float dipW, float dipH, bool uiVisible) noexcept {
    Layout L{};
    L.dipW = (std::max)(1.f, dipW);
    L.dipH = (std::max)(1.f, dipH);
    L.uiVisible = uiVisible;

    const float pad = 16.f;
    const float gap = 12.f;

    L.showUiPill = D2D1::RectF(L.dipW - pad - 96.f, 14.f, L.dipW - pad, 42.f);
    if (!uiVisible) {
        return L;
    }

    // Header card
    const float headerH = 62.f;
    L.headerCard = D2D1::RectF(pad, 14.f, L.dipW - pad, 14.f + headerH);

    // Quick action pills on right side of header
    const float pillH = 28.f;
    const float pillY = L.headerCard.top + (headerH - pillH) * 0.5f;
    const float pillGap = 6.f;
    float rightX = L.headerCard.right - 14.f;

    auto placePill = [&](ActionId id, float width) {
        L.actionRects[static_cast<int>(id)] = D2D1::RectF(rightX - width, pillY, rightX, pillY + pillH);
        rightX -= width + pillGap;
    };
    placePill(ActionId::ToggleUi, 66.f);
    placePill(ActionId::ResetParams, 54.f);
    placePill(ActionId::ToggleAcrylicStrategy, 92.f);
    placePill(ActionId::ToggleTheme, 64.f);
    placePill(ActionId::ToggleStyle, 92.f);

    L.statusTitleRect = D2D1::RectF(L.headerCard.left + 16.f, L.headerCard.top + 10.f, rightX - 10.f, L.headerCard.top + 32.f);
    L.statusMetaRect = D2D1::RectF(L.headerCard.left + 16.f, L.headerCard.top + 34.f, rightX - 10.f, L.headerCard.top + 52.f);

    const float contentTop = L.headerCard.bottom + gap;
    const float contentBottom = (std::max)(contentTop + 180.f, L.dipH - pad);

    // Left sidebar: Materials (0..8)
    const float sideW = (std::min)(218.f, (std::max)(184.f, L.dipW * 0.255f));
    L.modesCard = D2D1::RectF(pad, contentTop, pad + sideW, contentBottom);
    L.modeLabelRect = D2D1::RectF(L.modesCard.left + 14.f, L.modesCard.top + 10.f, L.modesCard.right - 14.f, L.modesCard.top + 26.f);

    const float modeTop = L.modesCard.top + 30.f;
    const float modeBottom = L.modesCard.bottom - 12.f;
    const float modeGap = 5.f;
    const float rawBtnH = (modeBottom - modeTop - modeGap * static_cast<float>(kModeCount - 1)) / static_cast<float>(kModeCount);
    const float btnH = clampRange(rawBtnH, 24.f, 36.f);
    for (std::size_t i = 0; i < kModeCount; ++i) {
        const float y = modeTop + static_cast<float>(i) * (btnH + modeGap);
        L.modeRects[i] = D2D1::RectF(L.modesCard.left + 10.f, y, L.modesCard.right - 10.f, y + btnH);
    }

    // Right column: Parameters card + open unobstructed preview strip below
    const float rightLeft = L.modesCard.right + gap;
    const float rightRight = L.dipW - pad;
    const float maxParamsH = 428.f;
    const float availRightH = contentBottom - contentTop;
    const float paramsH = (std::min)(maxParamsH, (std::max)(300.f, availRightH - 58.f));
    L.paramsCard = D2D1::RectF(rightLeft, contentTop, rightRight, contentTop + paramsH);
    L.paramsLabelRect = D2D1::RectF(L.paramsCard.left + 16.f, L.paramsCard.top + 10.f, L.paramsCard.left + 140.f, L.paramsCard.top + 26.f);
    L.paramsHintRect = D2D1::RectF(L.paramsCard.left + 140.f, L.paramsCard.top + 10.f, L.paramsCard.right - 16.f, L.paramsCard.top + 26.f);

    const float innerLeft = L.paramsCard.left + 16.f;
    const float innerRight = L.paramsCard.right - 16.f;
    const float colGap = 24.f;
    const float colW = (std::max)(80.f, (innerRight - innerLeft - colGap) * 0.5f);
    const float rowStartY = L.paramsCard.top + 32.f;
    const float swatchRowH = 34.f;
    const float gridBottom = L.paramsCard.bottom - swatchRowH - 12.f;
    const float rowH = clampRange((gridBottom - rowStartY) / 10.f, 30.f, 44.f);

    auto makeSliderGeom = [&](int col, int row) -> SliderGeom {
        const float x0 = innerLeft + static_cast<float>(col) * (colW + colGap);
        const float y0 = rowStartY + static_cast<float>(row) * rowH;
        SliderGeom g{};
        g.cell = D2D1::RectF(x0, y0, x0 + colW, y0 + rowH - 2.f);
        const float trackY = y0 + rowH - 13.f;
        g.track = D2D1::RectF(x0 + 6.f, trackY - 2.f, x0 + colW - 6.f, trackY + 2.f);
        return g;
    };

    L.sliders[static_cast<int>(SliderId::Blur)] = makeSliderGeom(0, 0);
    L.sliders[static_cast<int>(SliderId::Tint)] = makeSliderGeom(1, 0);
    L.sliders[static_cast<int>(SliderId::Overlay)] = makeSliderGeom(0, 1);
    L.sliders[static_cast<int>(SliderId::Saturation)] = makeSliderGeom(1, 1);
    L.sliders[static_cast<int>(SliderId::Brightness)] = makeSliderGeom(0, 2);
    L.sliders[static_cast<int>(SliderId::Luminosity)] = makeSliderGeom(1, 2);
    L.sliders[static_cast<int>(SliderId::Corner)] = makeSliderGeom(0, 3);
    L.sliders[static_cast<int>(SliderId::Shadow)] = makeSliderGeom(1, 3);
    L.sliders[static_cast<int>(SliderId::Opacity)] = makeSliderGeom(0, 4);
    L.sliders[static_cast<int>(SliderId::EdgeThickness)] = makeSliderGeom(0, 5);
    L.sliders[static_cast<int>(SliderId::EdgeLayers)] = makeSliderGeom(1, 5);
    L.sliders[static_cast<int>(SliderId::EdgeLight)] = makeSliderGeom(0, 6);
    L.sliders[static_cast<int>(SliderId::EdgeIntensity)] = makeSliderGeom(1, 6);
    L.sliders[static_cast<int>(SliderId::ToneFloor)] = makeSliderGeom(0, 7);
    L.sliders[static_cast<int>(SliderId::ToneCurve)] = makeSliderGeom(1, 7);
    L.sliders[static_cast<int>(SliderId::StyleThickness)] = makeSliderGeom(0, 8);
    L.sliders[static_cast<int>(SliderId::StyleAccent)] = makeSliderGeom(1, 8);
    L.sliders[static_cast<int>(SliderId::StyleFill)] = makeSliderGeom(0, 9);

    // Blend policy toggle in cell (1, 4)
    {
        const float x0 = innerLeft + colW + colGap;
        const float y0 = rowStartY + 4.f * rowH;
        L.blendLabelRect = D2D1::RectF(x0, y0 + 2.f, x0 + colW, y0 + 17.f);
        const float segTop = y0 + 19.f;
        const float segH = (std::min)(22.f, rowH - 20.f);
        const float midGap = 4.f;
        const float segW = (colW - midGap) * 0.5f;
        L.actionRects[static_cast<int>(ActionId::BlendSingle)] = D2D1::RectF(x0, segTop, x0 + segW, segTop + segH);
        L.actionRects[static_cast<int>(ActionId::BlendMulti)] = D2D1::RectF(x0 + segW + midGap, segTop, x0 + colW, segTop + segH);
    }

    // Swatch row at bottom of Parameters card
    const float swY = L.paramsCard.bottom - swatchRowH - 6.f;
    L.swatchLabelRect = D2D1::RectF(innerLeft, swY, innerLeft + 74.f, swY + swatchRowH);
    float sx = innerLeft + 80.f;
    const float swSize = 22.f;
    const float swTop = swY + (swatchRowH - swSize) * 0.5f;
    for (std::size_t i = 0; i < kSwatchCount; ++i) {
        const float w = (i == 0) ? 44.f : swSize;
        L.swatchRects[i] = D2D1::RectF(sx, swTop, sx + w, swTop + swSize);
        sx += w + 8.f;
    }
    L.swatchHexRect = D2D1::RectF(sx + 4.f, swY, innerRight, swY + swatchRowH);

    // Open unobstructed preview strip
    L.previewArea = D2D1::RectF(rightLeft, L.paramsCard.bottom + gap, rightRight, contentBottom);
    return L;
}

HitTarget hitTest(const Layout& L, float dipX, float dipY) noexcept {
    if (!L.uiVisible) {
        if (ptInRect(L.showUiPill, dipX, dipY)) {
            return {HitKind::ActionButton, static_cast<int>(ActionId::ToggleUi)};
        }
        return {};
    }

    for (std::size_t i = 0; i < kModeCount; ++i) {
        if (ptInRect(L.modeRects[i], dipX, dipY)) {
            return {HitKind::ModeButton, static_cast<int>(i)};
        }
    }
    for (int i = 0; i < kActionCount; ++i) {
        if (ptInRect(L.actionRects[i], dipX, dipY)) {
            return {HitKind::ActionButton, i};
        }
    }
    for (std::size_t i = 0; i < kSliderCount; ++i) {
        if (ptInRect(L.sliders[i].cell, dipX, dipY)) {
            return {HitKind::Slider, static_cast<int>(i)};
        }
    }
    for (std::size_t i = 0; i < kSwatchCount; ++i) {
        if (ptInRect(L.swatchRects[i], dipX, dipY)) {
            return {HitKind::Swatch, static_cast<int>(i)};
        }
    }
    return {};
}

bool createSwapChainTarget(DemoState& st, UINT w, UINT h, float dpi) {
    if (!st.swapChain || !st.d2dContext) return false;
    st.d2dContext->SetTarget(nullptr);
    st.targetBitmap.Reset();

    if (st.swapW != w || st.swapH != h) {
        if (FAILED(st.swapChain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0))) {
            return false;
        }
        st.swapW = w;
        st.swapH = h;
    }

    ComPtr<IDXGISurface> surface;
    if (FAILED(st.swapChain->GetBuffer(0, IID_PPV_ARGS(&surface)))) {
        return false;
    }
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi,
        dpi);
    if (FAILED(st.d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &st.targetBitmap))) {
        return false;
    }
    st.d2dContext->SetTarget(st.targetBitmap.Get());
    st.d2dContext->SetDpi(dpi, dpi);
    return true;
}

bool initTextFormats(DemoState& st) {
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(st.dwriteFactory.GetAddressOf())))) {
        return false;
    }

    auto makeFmt = [&](ComPtr<IDWriteTextFormat>& out,
                       const wchar_t* family,
                       DWRITE_FONT_WEIGHT weight,
                       float size,
                       DWRITE_TEXT_ALIGNMENT hAlign,
                       DWRITE_PARAGRAPH_ALIGNMENT vAlign) -> bool {
        if (FAILED(st.dwriteFactory->CreateTextFormat(
                family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, size, L"", &out))) {
            return false;
        }
        out->SetTextAlignment(hAlign);
        out->SetParagraphAlignment(vAlign);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(st.dwriteFactory->CreateEllipsisTrimmingSign(out.Get(), &ellipsis))) {
            out->SetTrimming(&trim, ellipsis.Get());
        }
        return true;
    };

    return makeFmt(st.fmtTitle, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.f,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
           makeFmt(st.fmtSection, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.5f,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
           makeFmt(st.fmtBody, L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 12.f,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
           makeFmt(st.fmtSmall, L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 10.5f,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
           makeFmt(st.fmtValue, L"Consolas", DWRITE_FONT_WEIGHT_NORMAL, 11.f,
                   DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
           makeFmt(st.fmtCenter, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.5f,
                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
           makeFmt(st.fmtBadge, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.f,
                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

bool initGraphics(HWND hwnd, DemoState& st) {
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        nullptr, 0, D3D11_SDK_VERSION, &st.d3dDevice, nullptr, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            nullptr, 0, D3D11_SDK_VERSION, &st.d3dDevice, nullptr, nullptr);
        if (FAILED(hr)) return false;
    }
    if (FAILED(st.d3dDevice.As(&st.dxgiDevice))) return false;

    D2D1_FACTORY_OPTIONS d2dOpts{};
    if (FAILED(D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            __uuidof(ID2D1Factory1),
            &d2dOpts,
            reinterpret_cast<void**>(st.d2dFactory.GetAddressOf())))) {
        return false;
    }
    if (FAILED(st.d2dFactory->CreateDevice(st.dxgiDevice.Get(), &st.d2dDevice))) return false;
    if (FAILED(st.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &st.d2dContext))) return false;

    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> dxgiFactory;
    if (FAILED(st.dxgiDevice->GetAdapter(&adapter))) return false;
    if (FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) return false;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const UINT w = static_cast<UINT>(rc.right > rc.left ? rc.right - rc.left : 1);
    const UINT h = static_cast<UINT>(rc.bottom > rc.top ? rc.bottom - rc.top : 1);

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = w;
    scDesc.Height = h;
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(dxgiFactory->CreateSwapChainForComposition(
            st.dxgiDevice.Get(), &scDesc, nullptr, &st.swapChain))) {
        return false;
    }
    st.swapW = w;
    st.swapH = h;

    if (FAILED(DCompositionCreateDevice(
            st.dxgiDevice.Get(),
            __uuidof(IDCompositionDevice),
            reinterpret_cast<void**>(st.dcompDevice.GetAddressOf())))) {
        return false;
    }
    if (FAILED(st.dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &st.dcompTarget))) return false;
    if (FAILED(st.dcompDevice->CreateVisual(&st.dcompVisual))) return false;
    if (FAILED(st.dcompVisual->SetContent(st.swapChain.Get()))) return false;
    if (FAILED(st.dcompTarget->SetRoot(st.dcompVisual.Get()))) return false;
    if (FAILED(st.dcompDevice->Commit())) return false;

    const UINT dpiU = GetDpiForWindow(hwnd);
    const float dpi = static_cast<float>(dpiU ? dpiU : 96u);
    return createSwapChainTarget(st, w, h, dpi);
}

void syncTitleBarTheme(HWND hwnd, bool dark) noexcept {
    const BOOL darkMode = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
}

void applyMaterial(HWND hwnd, DemoState& st) {
    syncTitleBarTheme(hwnd, st.dark);
    const auto gp = buildParams(st);
    EngineOptions opts{};
    opts.acrylicStrategy = st.acrylicStrategy;
    opts.manageDwmFrame = true;

    st.session.detach();
    applyStyle(st); // kept by the session for this attach
    st.lastAttachOk = st.session.attach(
        reinterpret_cast<std::uintptr_t>(hwnd),
        SurfaceRole::MainPanel,
        st.kind,
        gp,
        opts);
    st.lastErrorHr = st.session.lastHResult();
    st.session.setOpacity(st.opacity);
    st.session.setVisible(true);
    st.session.sync();
    SetWindowPos(
        hwnd,
        nullptr,
        0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void updateParamsLive(HWND hwnd, DemoState& st) {
    const auto gp = buildParams(st);
    applyStyle(st); // the swatch is the style's accent
    if (st.lastAttachOk) {
        st.session.update(gp);
        st.session.setOpacity(st.opacity);
        st.lastErrorHr = st.session.lastHResult();
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void resetParameters(HWND hwnd, DemoState& st) {
    st.blur = 26.f;
    st.tint = 16.f;
    st.overlay = st.dark ? 24.f : 42.f;
    st.saturation = 115.f;
    st.brightness = 100.f;
    st.systemLuminosity = st.dark ? 65.f : kLightLuminosity;
    st.cornerRadius = 12.f;
    st.shadowStrength = 0.f;
    st.opacity = 1.0f;
    st.swatchIndex = 0;
    st.blendPolicy = BlendPolicy::SingleLayerHost;
    st.edgeCustom = false;
    st.session.resetGlassEdge();
    st.tone = GlassToneV1{};
    st.session.setGlassTone(st.tone);
    st.styleThickness = 67.f;
    st.styleAccent = 30.f;
    st.styleFill = 0.f;
    updateParamsLive(hwnd, st);
}

void toggleTheme(HWND hwnd, DemoState& st) {
    const float oldDefaultOverlay = st.dark ? 24.f : 42.f;
    const float oldDefaultLuminosity = st.dark ? 65.f : kLightLuminosity;
    st.dark = !st.dark;
    if (std::fabs(st.overlay - oldDefaultOverlay) < 0.5f) {
        st.overlay = st.dark ? 24.f : 42.f;
    }
    if (std::fabs(st.systemLuminosity - oldDefaultLuminosity) < 0.5f) {
        st.systemLuminosity = st.dark ? 65.f : kLightLuminosity;
    }
    applyMaterial(hwnd, st);
}

void triggerAction(HWND hwnd, DemoState& st, ActionId action) {
    switch (action) {
    case ActionId::ToggleTheme:
        toggleTheme(hwnd, st);
        break;
    case ActionId::ToggleAcrylicStrategy:
        st.acrylicStrategy = (st.acrylicStrategy == DesktopAcrylicStrategy::CalibratedComposition)
            ? DesktopAcrylicStrategy::DwmTransient
            : DesktopAcrylicStrategy::CalibratedComposition;
        if (st.kind == MaterialKind::DesktopAcrylic) {
            applyMaterial(hwnd, st);
        } else {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case ActionId::ResetParams:
        resetParameters(hwnd, st);
        break;
    case ActionId::ToggleStyle:
        st.styleOn = !st.styleOn;
        applyStyle(st);
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case ActionId::ToggleUi:
        st.uiVisible = !st.uiVisible;
        st.hover = {};
        st.pressed = {};
        st.draggingSlider = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case ActionId::BlendSingle:
        if (st.blendPolicy != BlendPolicy::SingleLayerHost) {
            st.blendPolicy = BlendPolicy::SingleLayerHost;
            updateParamsLive(hwnd, st);
        }
        break;
    case ActionId::BlendMulti:
        if (st.blendPolicy != BlendPolicy::MultiLayerHost) {
            st.blendPolicy = BlendPolicy::MultiLayerHost;
            updateParamsLive(hwnd, st);
        }
        break;
    default:
        break;
    }
}

void drawText(
    ID2D1DeviceContext* ctx,
    ID2D1SolidColorBrush* brush,
    IDWriteTextFormat* fmt,
    const D2D1_RECT_F& rect,
    const wchar_t* text,
    D2D1_COLOR_F color) {
    if (!fmt || !text) return;
    brush->SetColor(color);
    ctx->DrawTextW(text, static_cast<UINT32>(wcslen(text)), fmt, rect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void drawButton(
    ID2D1DeviceContext* ctx,
    ID2D1SolidColorBrush* brush,
    IDWriteTextFormat* fmt,
    const Palette& p,
    const D2D1_RECT_F& rect,
    const wchar_t* label,
    bool active,
    bool hovered,
    bool pressed,
    bool enabled = true,
    float radius = 6.f) {
    D2D1_COLOR_F fill = active ? p.controlActive : p.controlBg;
    if (pressed && enabled) {
        fill = active ? withAlpha(p.accent, 0.34f) : withAlpha(p.controlHover, 1.35f);
    } else if (hovered && enabled) {
        fill = active ? withAlpha(p.accent, 0.28f) : p.controlHover;
    }
    if (!enabled) fill = withAlpha(fill, 0.45f);

    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    brush->SetColor(fill);
    ctx->FillRoundedRectangle(rr, brush);

    D2D1_COLOR_F border = active ? p.controlActiveBorder : p.controlBorder;
    if (hovered && enabled && !active) border = withAlpha(border, 1.8f);
    if (!enabled) border = withAlpha(border, 0.5f);
    brush->SetColor(border);
    ctx->DrawRoundedRectangle(rr, brush, 1.f);

    D2D1_COLOR_F txt = active ? p.textPrimary : p.textSecondary;
    if (hovered && enabled) txt = p.textPrimary;
    if (!enabled) txt = p.textMuted;
    drawText(ctx, brush, fmt, rect, label, txt);
}

void render(HWND hwnd, DemoState& st) {
    if (!st.d2dContext || !st.swapChain) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const UINT w = static_cast<UINT>(rc.right - rc.left);
    const UINT h = static_cast<UINT>(rc.bottom - rc.top);
    if (w == 0 || h == 0) return;

    const UINT dpiU = GetDpiForWindow(hwnd);
    const float dpi = static_cast<float>(dpiU ? dpiU : 96u);
    const float scale = dpi / 96.f;

    if (!st.targetBitmap || st.swapW != w || st.swapH != h) {
        if (!createSwapChainTarget(st, w, h, dpi)) {
            return;
        }
    }

    const float dipW = static_cast<float>(w) / scale;
    const float dipH = static_cast<float>(h) / scale;
    st.layout = buildLayout(dipW, dipH, st.uiVisible);
    const Layout& L = st.layout;
    const Palette p = makePalette(st.dark);
    const auto res = st.session.queryResult();

    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(st.d2dContext->CreateSolidColorBrush(p.textPrimary, &brush))) {
        return;
    }

    st.d2dContext->BeginDraw();

    if (st.kind == MaterialKind::Solid) {
        st.d2dContext->Clear(rgbToColorF(effectiveRgb(st), 1.0f));
    } else if (st.kind == MaterialKind::AlphaTransparency) {
        const float baseA = st.dark ? 0.35f : 0.40f;
        st.d2dContext->Clear(rgbToColorF(effectiveRgb(st), clampRange(baseA * st.opacity, 0.05f, 0.95f)));
    } else {
        st.d2dContext->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
    }

    if (!st.uiVisible) {
        const bool hov = (st.hover.kind == HitKind::ActionButton &&
                          st.hover.id == static_cast<int>(ActionId::ToggleUi));
        const bool prs = (st.pressed.kind == HitKind::ActionButton &&
                          st.pressed.id == static_cast<int>(ActionId::ToggleUi));
        const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(L.showUiPill, 7.f, 7.f);
        brush->SetColor(hov ? withAlpha(p.cardBg, 1.25f) : p.cardBg);
        st.d2dContext->FillRoundedRectangle(pill, brush.Get());
        brush->SetColor(prs ? p.controlActiveBorder : p.cardBorder);
        st.d2dContext->DrawRoundedRectangle(pill, brush.Get(), 1.f);
        drawText(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), L.showUiPill, L"Show UI (H)", p.textPrimary);
    } else {
        auto drawCard = [&](const D2D1_RECT_F& r, float radius = 8.f) {
            const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, radius, radius);
            brush->SetColor(p.cardBg);
            st.d2dContext->FillRoundedRectangle(rr, brush.Get());
            brush->SetColor(p.cardBorder);
            st.d2dContext->DrawRoundedRectangle(rr, brush.Get(), 1.f);
        };

        // 1. Header Status Card + Action Pills
        drawCard(L.headerCard);
        {
            const wchar_t* title = fullKindName(st.kind);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtTitle.Get(), L.statusTitleRect, title, p.textPrimary);

            // Status dot + metadata line
            const bool isDisabled = (st.kind == MaterialKind::GaussianBlur);
            const bool isFallback = (res.state == 2u) || (!st.lastAttachOk && !isDisabled);
            D2D1_COLOR_F dotColor = p.statusOk;
            const wchar_t* stateLabel = L"Active";
            if (isDisabled) {
                dotColor = p.statusOff;
                stateLabel = L"Disabled";
            } else if (st.kind == MaterialKind::Solid) {
                dotColor = p.statusOff;
                stateLabel = L"Solid";
            } else if (isFallback) {
                dotColor = p.statusWarn;
                stateLabel = L"Fallback";
            }

            const float dotCx = L.statusMetaRect.left + 4.f;
            const float dotCy = (L.statusMetaRect.top + L.statusMetaRect.bottom) * 0.5f;
            brush->SetColor(dotColor);
            st.d2dContext->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotCx, dotCy), 3.5f, 3.5f), brush.Get());

            const std::uint32_t shownHr = static_cast<std::uint32_t>(
                st.lastAttachOk ? res.hresult : st.lastErrorHr);
            wchar_t meta[256]{};
            std::swprintf(
                meta,
                256,
                L"%ls · Backend: %ls · fallback=%u · hr=0x%08X",
                stateLabel,
                backendName(res.actual),
                res.fallbackReason,
                shownHr);
            if (st.styleOn) {
                // Shorter line: the header has one more pill while the style is shown.
                const std::uint32_t path = st.session.glassStylePath();
                std::swprintf(meta, 256, L"%ls · %ls · Style: %ls", stateLabel, backendName(res.actual),
                              path == 1u ? L"soft curve" : path == 2u ? L"linear" : L"not drawn");
            }
            D2D1_RECT_F metaRect = L.statusMetaRect;
            metaRect.left += 13.f;
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtSmall.Get(), metaRect, meta, p.textSecondary);

            auto btnHit = [&](ActionId id, bool& hov, bool& prs) {
                hov = (st.hover.kind == HitKind::ActionButton && st.hover.id == static_cast<int>(id));
                prs = (st.pressed.kind == HitKind::ActionButton && st.pressed.id == static_cast<int>(id));
            };
            bool hov = false, prs = false;

            btnHit(ActionId::ToggleTheme, hov, prs);
            drawButton(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), p,
                       L.actionRects[static_cast<int>(ActionId::ToggleTheme)],
                       st.dark ? L"Dark" : L"Light", false, hov, prs);

            btnHit(ActionId::ToggleAcrylicStrategy, hov, prs);
            const bool isAcrylicMode = (st.kind == MaterialKind::DesktopAcrylic);
            const wchar_t* stratLabel = (st.acrylicStrategy == DesktopAcrylicStrategy::CalibratedComposition)
                ? L"Acrylic: Comp"
                : L"Acrylic: DWM";
            drawButton(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), p,
                       L.actionRects[static_cast<int>(ActionId::ToggleAcrylicStrategy)],
                       stratLabel, isAcrylicMode, hov, prs);

            btnHit(ActionId::ToggleStyle, hov, prs);
            drawButton(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), p,
                       L.actionRects[static_cast<int>(ActionId::ToggleStyle)],
                       st.styleOn ? L"Style: On (G)" : L"Style: Off (G)", st.styleOn, hov, prs);

            btnHit(ActionId::ResetParams, hov, prs);
            drawButton(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), p,
                       L.actionRects[static_cast<int>(ActionId::ResetParams)],
                       L"Reset", false, hov, prs);

            btnHit(ActionId::ToggleUi, hov, prs);
            drawButton(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), p,
                       L.actionRects[static_cast<int>(ActionId::ToggleUi)],
                       L"Hide UI", false, hov, prs);
        }

        // 2. Left Material Selector Card
        drawCard(L.modesCard);
        drawText(st.d2dContext.Get(), brush.Get(), st.fmtSection.Get(), L.modeLabelRect, L"MATERIALS", p.textMuted);

        for (std::size_t i = 0; i < kModeCount; ++i) {
            const auto mode = static_cast<MaterialKind>(i);
            const D2D1_RECT_F& r = L.modeRects[i];
            const bool active = (st.kind == mode);
            const bool hov = (st.hover.kind == HitKind::ModeButton && st.hover.id == static_cast<int>(i));
            const bool prs = (st.pressed.kind == HitKind::ModeButton && st.pressed.id == static_cast<int>(i));
            const bool disabledMode = (mode == MaterialKind::GaussianBlur);

            D2D1_COLOR_F fill = active ? p.controlActive : D2D1::ColorF(0, 0, 0, 0);
            if (prs) {
                fill = active ? withAlpha(p.accent, 0.34f) : p.controlHover;
            } else if (hov) {
                fill = active ? withAlpha(p.accent, 0.28f) : p.controlHover;
            }
            const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 6.f, 6.f);
            if (fill.a > 0.001f) {
                brush->SetColor(fill);
                st.d2dContext->FillRoundedRectangle(rr, brush.Get());
            }
            if (active) {
                brush->SetColor(p.controlActiveBorder);
                st.d2dContext->DrawRoundedRectangle(rr, brush.Get(), 1.f);
                const D2D1_RECT_F bar = D2D1::RectF(r.left + 1.f, r.top + 6.f, r.left + 4.f, r.bottom - 6.f);
                brush->SetColor(p.accent);
                st.d2dContext->FillRoundedRectangle(D2D1::RoundedRect(bar, 1.5f, 1.5f), brush.Get());
            }

            // Index badge
            const float cy = (r.top + r.bottom) * 0.5f;
            const D2D1_RECT_F badge = D2D1::RectF(r.left + 10.f, cy - 9.f, r.left + 28.f, cy + 9.f);
            brush->SetColor(active ? p.accentSoft : p.controlBg);
            st.d2dContext->FillRoundedRectangle(D2D1::RoundedRect(badge, 4.f, 4.f), brush.Get());
            wchar_t idxBuf[4]{};
            std::swprintf(idxBuf, 4, L"%zu", i);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtBadge.Get(), badge, idxBuf,
                     active ? p.accent : (disabledMode ? p.textMuted : p.textSecondary));

            D2D1_RECT_F lblRect = D2D1::RectF(r.left + 36.f, r.top, r.right - (disabledMode ? 36.f : 10.f), r.bottom);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtBody.Get(), lblRect, shortKindName(mode),
                     active ? p.textPrimary : (disabledMode ? p.textMuted : p.textSecondary));

            if (disabledMode) {
                D2D1_RECT_F offRect = D2D1::RectF(r.right - 34.f, r.top, r.right - 8.f, r.bottom);
                drawText(st.d2dContext.Get(), brush.Get(), st.fmtBadge.Get(), offRect, L"OFF", p.textMuted);
            }
        }

        // 3. Parameters Card
        drawCard(L.paramsCard);
        drawText(st.d2dContext.Get(), brush.Get(), st.fmtSection.Get(), L.paramsLabelRect, L"PARAMETERS", p.textMuted);
        {
            const wchar_t* hint = st.styleOn
                ? L"Style on: Thickness + Accent drive modes 3 and 8 · G toggles"
                : L"Drag or scroll · Dimmed = unused by backend · G: new style";
            st.fmtSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtSmall.Get(), L.paramsHintRect, hint, p.textMuted);
            st.fmtSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }

        for (std::size_t i = 0; i < kSliderCount; ++i) {
            const auto& spec = kSliders[i];
            const auto& g = L.sliders[i];
            const bool activeParam = isSliderActive(st, spec.id);
            const bool hov = (st.hover.kind == HitKind::Slider && st.hover.id == static_cast<int>(i));
            const bool dragging = (st.draggingSlider == static_cast<int>(i));
            const float alphaMul = (activeParam || hov || dragging) ? 1.0f : 0.44f;

            const D2D1_RECT_F labelRect = D2D1::RectF(g.cell.left + 2.f, g.cell.top + 2.f, g.cell.right - 68.f, g.cell.top + 19.f);
            const D2D1_RECT_F valueRect = D2D1::RectF(g.cell.right - 72.f, g.cell.top + 2.f, g.cell.right - 2.f, g.cell.top + 19.f);

            drawText(st.d2dContext.Get(), brush.Get(), st.fmtBody.Get(), labelRect, spec.label,
                     withAlpha((hov || dragging) ? p.textPrimary : p.textSecondary, alphaMul));

            const float val = getSliderValue(st, spec.id);
            wchar_t valBuf[32]{};
            std::swprintf(valBuf, 32, spec.fmt, val);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtValue.Get(), valueRect, valBuf,
                     withAlpha(p.textPrimary, alphaMul));

            const float t = clampRange((val - spec.minVal) / (spec.maxVal - spec.minVal), 0.f, 1.f);
            const float trackW = g.track.right - g.track.left;
            const float thumbX = g.track.left + t * trackW;
            const float trackCy = (g.track.top + g.track.bottom) * 0.5f;

            // Track background
            brush->SetColor(withAlpha(p.trackBg, alphaMul));
            st.d2dContext->FillRoundedRectangle(D2D1::RoundedRect(g.track, 2.f, 2.f), brush.Get());

            // Active segment
            if (thumbX > g.track.left + 1.f) {
                D2D1_RECT_F fillRect = g.track;
                fillRect.right = thumbX;
                brush->SetColor(withAlpha(p.accent, alphaMul));
                st.d2dContext->FillRoundedRectangle(D2D1::RoundedRect(fillRect, 2.f, 2.f), brush.Get());
            }

            // Thumb
            const float thumbR = dragging ? 6.5f : (hov ? 6.f : 5.2f);
            if (hov || dragging) {
                brush->SetColor(withAlpha(p.accent, dragging ? 0.30f : 0.18f));
                st.d2dContext->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, trackCy), thumbR + 4.f, thumbR + 4.f), brush.Get());
            }
            brush->SetColor(withAlpha(p.thumbBg, alphaMul));
            st.d2dContext->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, trackCy), thumbR, thumbR), brush.Get());
            brush->SetColor(withAlpha((dragging || hov) ? p.accent : p.thumbBorder, alphaMul));
            st.d2dContext->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, trackCy), thumbR, thumbR), brush.Get(), 1.2f);
        }

        // Blend policy segmented toggle
        {
            const bool bpActive = isBlendPolicyActive(st);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtBody.Get(), L.blendLabelRect, L"Blend Policy",
                     withAlpha(p.textSecondary, bpActive ? 1.0f : 0.44f));

            const bool singleSel = (st.blendPolicy == BlendPolicy::SingleLayerHost);
            const bool hovS = (st.hover.kind == HitKind::ActionButton &&
                               st.hover.id == static_cast<int>(ActionId::BlendSingle));
            const bool prsS = (st.pressed.kind == HitKind::ActionButton &&
                               st.pressed.id == static_cast<int>(ActionId::BlendSingle));
            drawButton(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), p,
                       L.actionRects[static_cast<int>(ActionId::BlendSingle)],
                       L"Single Layer", singleSel, hovS, prsS, bpActive, 5.f);

            const bool hovM = (st.hover.kind == HitKind::ActionButton &&
                               st.hover.id == static_cast<int>(ActionId::BlendMulti));
            const bool prsM = (st.pressed.kind == HitKind::ActionButton &&
                               st.pressed.id == static_cast<int>(ActionId::BlendMulti));
            drawButton(st.d2dContext.Get(), brush.Get(), st.fmtCenter.Get(), p,
                       L.actionRects[static_cast<int>(ActionId::BlendMulti)],
                       L"Multi Layer", !singleSel, hovM, prsM, bpActive, 5.f);
        }

        // Tint color swatches
        {
            const bool swActive = isSwatchActive(st);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtSection.Get(), L.swatchLabelRect, L"TINT COLOR",
                     withAlpha(p.textMuted, swActive ? 1.0f : 0.45f));

            for (std::size_t i = 0; i < kSwatchCount; ++i) {
                const auto& sw = kSwatches[i];
                const D2D1_RECT_F& r = L.swatchRects[i];
                const bool sel = (st.swatchIndex == static_cast<int>(i));
                const bool hov = (st.hover.kind == HitKind::Swatch && st.hover.id == static_cast<int>(i));

                if (sw.isAuto) {
                    drawButton(st.d2dContext.Get(), brush.Get(), st.fmtBadge.Get(), p,
                               r, L"Auto", sel, hov, false, true, 5.f);
                } else {
                    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 5.f, 5.f);
                    brush->SetColor(withAlpha(rgbToColorF(sw.rgb), swActive ? 1.f : 0.55f));
                    st.d2dContext->FillRoundedRectangle(rr, brush.Get());
                    brush->SetColor(sel ? p.accent : (hov ? p.textPrimary : p.controlBorder));
                    st.d2dContext->DrawRoundedRectangle(rr, brush.Get(), sel ? 2.f : 1.f);
                }
            }

            wchar_t hexBuf[48]{};
            const std::uint32_t rgb = effectiveRgb(st);
            std::swprintf(hexBuf, 48, L"#%06X (%ls)", rgb, kSwatches[static_cast<std::size_t>(st.swatchIndex)].name);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtSmall.Get(), L.swatchHexRect, hexBuf,
                     withAlpha(p.textSecondary, swActive ? 1.0f : 0.5f));
        }

        // 4. Open unobstructed preview area indicator
        if (L.previewArea.bottom - L.previewArea.top >= 32.f) {
            const D2D1_ROUNDED_RECT pr = D2D1::RoundedRect(L.previewArea, 8.f, 8.f);
            brush->SetColor(p.previewBorder);
            st.d2dContext->DrawRoundedRectangle(pr, brush.Get(), 1.f);

            const D2D1_RECT_F pvLbl = D2D1::RectF(
                L.previewArea.left + 14.f,
                L.previewArea.top + 8.f,
                L.previewArea.right - 14.f,
                L.previewArea.bottom - 8.f);
            drawText(st.d2dContext.Get(), brush.Get(), st.fmtSmall.Get(), pvLbl,
                     L"Unobstructed Material Preview · Keys: [0-8] Mode · [D] Theme · [H] Hide UI · [R] Reset · [ ] Blur · -/= Corner",
                     p.textMuted);
        }
    }

    const HRESULT endHr = st.d2dContext->EndDraw();
    if (endHr == D2DERR_RECREATE_TARGET) {
        st.targetBitmap.Reset();
        return;
    }
    if (SUCCEEDED(endHr)) {
        st.swapChain->Present(1, 0);
        if (st.dcompDevice) {
            st.dcompDevice->Commit();
        }
    }
}

void updateSliderFromDipX(HWND hwnd, DemoState& st, int sliderIdx, float dipX) {
    if (sliderIdx < 0 || static_cast<std::size_t>(sliderIdx) >= kSliderCount) return;
    const auto& spec = kSliders[static_cast<std::size_t>(sliderIdx)];
    const auto& g = st.layout.sliders[sliderIdx];
    const float trackW = (std::max)(1.f, g.track.right - g.track.left);
    const float t = clampRange((dipX - g.track.left) / trackW, 0.f, 1.f);
    const float newVal = spec.minVal + t * (spec.maxVal - spec.minVal);
    const float prevVal = getSliderValue(st, spec.id);
    setSliderValue(st, spec.id, newVal);
    if (std::fabs(getSliderValue(st, spec.id) - prevVal) > 1e-4f) {
        if (spec.id == SliderId::Opacity) {
            st.session.setOpacity(st.opacity);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else {
            updateParamsLive(hwnd, st);
        }
    }
}

float getScale(HWND hwnd) noexcept {
    const UINT dpi = GetDpiForWindow(hwnd);
    return static_cast<float>(dpi ? dpi : 96u) / 96.f;
}

HWND showPopupSample(HWND owner, const RECT& rc, bool dark);

LRESULT CALLBACK demoWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<DemoState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        const UINT dpi = GetDpiForWindow(hwnd);
        const float scale = static_cast<float>(dpi ? dpi : 96u) / 96.f;
        RECT r{0, 0, static_cast<LONG>(std::lround(760.f * scale)), static_cast<LONG>(std::lround(470.f * scale))};
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_NOREDIRECTIONBITMAP, dpi ? dpi : 96u);
        mmi->ptMinTrackSize.x = r.right - r.left;
        mmi->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        if (st) render(hwnd, *st);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        if (st) {
            const UINT w = LOWORD(lp);
            const UINT h = HIWORD(lp);
            const UINT dpi = GetDpiForWindow(hwnd);
            st->session.resize(w, h, static_cast<float>(dpi ? dpi : 96u));
            st->session.sync();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_DPICHANGED:
        if (st) {
            const auto* suggested = reinterpret_cast<const RECT*>(lp);
            const UINT newDpi = HIWORD(wp);
            st->targetBitmap.Reset();
            SetWindowPos(
                hwnd,
                nullptr,
                suggested->left,
                suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            st->session.resize(
                static_cast<UINT>((std::max)(1L, rc.right - rc.left)),
                static_cast<UINT>((std::max)(1L, rc.bottom - rc.top)),
                static_cast<float>(newDpi ? newDpi : 96u));
            st->session.sync();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_SETCURSOR:
        if (st && LOWORD(lp) == HTCLIENT) {
            if (st->draggingSlider >= 0 || st->hover.kind == HitKind::Slider) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
            if (st->hover.kind != HitKind::None) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        if (st) {
            if (!st->trackingMouseLeave) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                if (TrackMouseEvent(&tme)) {
                    st->trackingMouseLeave = true;
                }
            }
            const float scale = getScale(hwnd);
            const float dipX = static_cast<float>(GET_X_LPARAM(lp)) / scale;
            const float dipY = static_cast<float>(GET_Y_LPARAM(lp)) / scale;
            if (st->draggingSlider >= 0) {
                updateSliderFromDipX(hwnd, *st, st->draggingSlider, dipX);
                return 0;
            }
            const HitTarget nextHover = hitTest(st->layout, dipX, dipY);
            if (nextHover != st->hover) {
                st->hover = nextHover;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case WM_MOUSELEAVE:
        if (st) {
            st->trackingMouseLeave = false;
            if (st->hover.kind != HitKind::None) {
                st->hover = {};
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (st) {
            SetFocus(hwnd);
            const float scale = getScale(hwnd);
            const float dipX = static_cast<float>(GET_X_LPARAM(lp)) / scale;
            const float dipY = static_cast<float>(GET_Y_LPARAM(lp)) / scale;
            const HitTarget hit = hitTest(st->layout, dipX, dipY);
            st->pressed = hit;
            if (hit.kind == HitKind::Slider) {
                st->draggingSlider = hit.id;
                SetCapture(hwnd);
                updateSliderFromDipX(hwnd, *st, hit.id, dipX);
            } else if (hit.kind != HitKind::None) {
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (st) {
            const float scale = getScale(hwnd);
            const float dipX = static_cast<float>(GET_X_LPARAM(lp)) / scale;
            const float dipY = static_cast<float>(GET_Y_LPARAM(lp)) / scale;
            const HitTarget hit = hitTest(st->layout, dipX, dipY);
            const HitTarget wasPressed = st->pressed;
            st->pressed = {};
            const bool wasDragging = (st->draggingSlider >= 0);
            st->draggingSlider = -1;
            if (GetCapture() == hwnd) {
                ReleaseCapture();
            }

            if (!wasDragging && wasPressed.kind != HitKind::None && wasPressed == hit) {
                if (hit.kind == HitKind::ModeButton && hit.id >= 0 && static_cast<std::size_t>(hit.id) < kModeCount) {
                    st->kind = static_cast<MaterialKind>(hit.id);
                    applyMaterial(hwnd, *st);
                    return 0;
                }
                if (hit.kind == HitKind::ActionButton) {
                    triggerAction(hwnd, *st, static_cast<ActionId>(hit.id));
                    return 0;
                }
                if (hit.kind == HitKind::Swatch && hit.id >= 0 && static_cast<std::size_t>(hit.id) < kSwatchCount) {
                    st->swatchIndex = hit.id;
                    updateParamsLive(hwnd, *st);
                    return 0;
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_RBUTTONUP:
        if (st) {
            // The size of a small context menu, at the cursor.
            const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.f;
            POINT at{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd, &at);
            showPopupSample(hwnd, RECT{at.x, at.y, at.x + std::lround(196.f * scale), at.y + std::lround(264.f * scale)}, st->dark);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (st) {
            st->draggingSlider = -1;
            st->pressed = {};
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (st && st->uiVisible) {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            const float scale = getScale(hwnd);
            const HitTarget hit = hitTest(st->layout, static_cast<float>(pt.x) / scale, static_cast<float>(pt.y) / scale);
            if (hit.kind == HitKind::Slider && hit.id >= 0 && static_cast<std::size_t>(hit.id) < kSliderCount) {
                const auto& spec = kSliders[static_cast<std::size_t>(hit.id)];
                const float notches = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / static_cast<float>(WHEEL_DELTA);
                const float mul = (GetKeyState(VK_SHIFT) < 0) ? 1.f : (spec.id == SliderId::Opacity ? 5.f : 4.f);
                const float nextVal = getSliderValue(*st, spec.id) + notches * spec.step * mul;
                setSliderValue(*st, spec.id, nextVal);
                if (spec.id == SliderId::Opacity) {
                    st->session.setOpacity(st->opacity);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    updateParamsLive(hwnd, *st);
                }
                return 0;
            }
        }
        break;
    case WM_KEYDOWN:
        if (!st) break;
        if (wp == VK_ESCAPE) {
            DestroyWindow(hwnd);
            return 0;
        }
        if (wp >= '0' && wp <= '8') {
            st->kind = static_cast<MaterialKind>(wp - '0');
            applyMaterial(hwnd, *st);
            return 0;
        }
        if (wp == 'D') {
            toggleTheme(hwnd, *st);
            return 0;
        }
        if (wp == 'C') {
            // Card preset: the demo's own card colour over the whole glass (style on).
            st->styleFill = st->styleFill > 0.f ? 0.f : 100.f;
            if (!st->styleOn) st->styleOn = true;
            applyStyle(*st);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == 'G') {
            triggerAction(hwnd, *st, ActionId::ToggleStyle);
            return 0;
        }
        if (wp == 'T') {
            // Glass thickness preset: 0 <-> 12 dip.
            if (!st->edgeCustom) {
                st->edge = st->session.glassEdge();
                st->edgeCustom = true;
            }
            st->edge.thicknessDip = st->edge.thicknessDip > 0.f ? 0.f : 12.f;
            st->session.setGlassEdge(st->edge);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == 'H') {
            triggerAction(hwnd, *st, ActionId::ToggleUi);
            return 0;
        }
        if (wp == 'R') {
            resetParameters(hwnd, *st);
            return 0;
        }
        if (wp == VK_OEM_4) {
            st->blur = clampRange(st->blur - 4.f, 0.f, 100.f);
            updateParamsLive(hwnd, *st);
            return 0;
        }
        if (wp == VK_OEM_6) {
            st->blur = clampRange(st->blur + 4.f, 0.f, 100.f);
            updateParamsLive(hwnd, *st);
            return 0;
        }
        if (wp == VK_OEM_MINUS) {
            st->cornerRadius = clampRange(st->cornerRadius - 2.f, 0.f, 32.f);
            updateParamsLive(hwnd, *st);
            return 0;
        }
        if (wp == VK_OEM_PLUS) {
            st->cornerRadius = clampRange(st->cornerRadius + 2.f, 0.f, 32.f);
            updateParamsLive(hwnd, *st);
            return 0;
        }
        break;
    case WM_DESTROY:
        if (st) st->session.detach();
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

namespace {

// An empty popup in mode 8 with the Menu role: shows the default elevation (outline and
// shadow of a Windows 11 menu). A click or Esc closes it.
struct PopupSample {
    MaterialSession session;
};

LRESULT CALLBACK popupSampleProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* sample = reinterpret_cast<PopupSample*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        DestroyWindow(hwnd);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) DestroyWindow(hwnd);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && GetWindow(hwnd, GW_OWNER)) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return 0;
    case WM_DESTROY:
        if (sample) sample->session.detach();
        if (!GetWindow(hwnd, GW_OWNER)) PostQuitMessage(0);
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        delete sample;
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND showPopupSample(HWND owner, const RECT& rc, bool dark) {
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = popupSampleProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"DKMaterialPopupSample";
    RegisterClassExW(&wc); // fails harmlessly the second time
    HWND hwnd = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"DKMaterial popup sample",
        WS_POPUP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, owner, nullptr, inst, nullptr);
    if (!hwnd) return nullptr;
    auto* sample = new PopupSample{};
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(sample));
    GlassParamsV1 p{};
    p.flags = dark ? kGlassFlagDark : kGlassFlagNone;
    (void)sample->session.setGlassStyle(GlassStyleV1{});
    if (!sample->session.attach(reinterpret_cast<std::uintptr_t>(hwnd), SurfaceRole::Menu,
                                MaterialKind::PersistentAcrylic, p)) {
        DestroyWindow(hwnd);
        return nullptr;
    }
    ShowWindow(hwnd, SW_SHOW);
    sample->session.setVisible(true);
    sample->session.sync();
    return hwnd;
}

// --popup-sample x y width height dark|light (screen pixels): only the popup, to compare
// it with a real menu.
bool popupSampleArgs(RECT& rc, bool& dark) {
    if (__argc != 7 || wcscmp(__wargv[1], L"--popup-sample") != 0) return false;
    rc.left = _wtoi(__wargv[2]);
    rc.top = _wtoi(__wargv[3]);
    rc.right = rc.left + _wtoi(__wargv[4]);
    rc.bottom = rc.top + _wtoi(__wargv[5]);
    dark = wcscmp(__wargv[6], L"light") != 0;
    return rc.right > rc.left && rc.bottom > rc.top;
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int showCmd) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    RECT sampleRect{};
    bool sampleDark = true;
    if (popupSampleArgs(sampleRect, sampleDark)) {
        if (!showPopupSample(nullptr, sampleRect, sampleDark)) return 1;
        MSG m{};
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        return 0;
    }

    DemoState st;
    if (!initTextFormats(st)) {
        return 1;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = demoWndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"DKMaterialWin32DemoWindow";
    if (!RegisterClassExW(&wc)) return 1;

    const UINT sysDpi = GetDpiForSystem() ? GetDpiForSystem() : 96u;
    const float sysScale = static_cast<float>(sysDpi) / 96.f;
    RECT winRect{
        0,
        0,
        static_cast<LONG>(std::lround(860.f * sysScale)),
        static_cast<LONG>(std::lround(644.f * sysScale)),
    };
    AdjustWindowRectExForDpi(&winRect, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_NOREDIRECTIONBITMAP, sysDpi);

    HWND hwnd = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP,
        wc.lpszClassName,
        L"DKMaterial Demo",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        winRect.right - winRect.left,
        winRect.bottom - winRect.top,
        nullptr,
        nullptr,
        inst,
        nullptr);
    if (!hwnd) return 1;

    if (!initGraphics(hwnd, st)) {
        DestroyWindow(hwnd);
        return 1;
    }

    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);
    applyMaterial(hwnd, st);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
