#include "MaterialInternal.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace dk::material::detail {

namespace {
// 1.1 mode 6 rim: outer stroke 1.25 dip, inner stroke 1.4 dip.
constexpr float kOuterUnit = 1.25f;
constexpr float kInnerUnit = 1.4f;
constexpr float kMinStrokePx = 0.5f;

// Glass style: opacity of the accent's hue at accent = 1, and the share of the backdrop's
// colour that stays in the glass (less on dark glass, where the lightness step leaves a
// darkened colour at full saturation).
constexpr float kStyleAccentMax = 0.18f;
// Dark glass always carries some of the card surface's blue (#242D39). A plain grey pane
// under blue-grey cards of the same lightness reads brown, and over a white window every
// bit of warmth (a warm accent, an off-white page) shows, because the band squeezes the
// lightness but not the colour.
// A warm accent may take back at most kStyleDarkWarmLimit of that blue.
constexpr float kStyleDarkCoolShare = 0.50f;
constexpr float kStyleDarkWarmLimit = 0.60f;
constexpr std::uint32_t kStyleDarkCoolRgb = 0x242D39u;
constexpr float kStyleBackdropColorDark = 0.45f;
constexpr float kStyleBackdropColorLight = 0.55f;

// Fade of stroke i out of n. The two strokes of the 1.1 rim are both full strength;
// further strokes fade linearly towards the inside of the band, so a thick edge reads
// as a lit slab of glass instead of one bright line.
float layerAlpha(std::size_t i, std::size_t n) noexcept {
    if (i <= 1u || n <= 2u) return 1.f;
    return static_cast<float>(n - i) / static_cast<float>(n - 1u);
}

float roundTo(float v, float step) noexcept {
    return std::round(v / step) * step;
}

std::uint8_t scaleAlpha(std::uint8_t a, float factor) noexcept {
    if (factor == 1.f) return a;
    const float v = std::floor(static_cast<float>(a) * factor + 0.5f);
    return static_cast<std::uint8_t>(clampRange(v, 0.f, 255.f));
}
} // namespace

std::size_t computeGlassEdgeStrokes(
    const GlassEdgeV1& rawEdge, float scale, float radiusPx, float bodyW, float bodyH,
    GlassEdgeStroke (&out)[kMaxGlassEdgeLayers]) noexcept {
    GlassEdgeV1 edge = rawEdge;
    normalizeGlassEdge(edge);
    if (edge.thicknessDip <= 0.f || edge.intensity <= 0.f || !(scale > 0.f)) return 0u;
    const std::size_t n = edge.layers;
    const float unit = edge.thicknessDip / (kOuterUnit + kInnerUnit * static_cast<float>(n - 1u));
    // The band never reaches past the middle of the body, so strokes never cross.
    const float limit = (std::max)(0.f, (std::min)(bodyW, bodyH) * 0.5f);
    float cursor = 0.f;
    std::size_t count = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const float width = (std::max)(kMinStrokePx, (i == 0u ? kOuterUnit : kInnerUnit) * unit * scale);
        if (cursor + width > limit) break;
        GlassEdgeStroke& s = out[count++];
        s.width = width;
        s.centerInset = cursor + width * 0.5f;
        s.cornerRadius = (std::max)(0.f, radiusPx - s.centerInset);
        s.alphaScale = layerAlpha(i, n);
        s.outer = (i == 0u);
        cursor += width;
    }
    return count;
}

void glassEdgeGradientPoints(float lightAngleDeg, float& sx, float& sy, float& ex, float& ey) noexcept {
    GlassEdgeV1 e{};
    e.lightAngleDeg = lightAngleDeg;
    normalizeGlassEdge(e);
    constexpr float kPi = 3.14159265358979f;
    constexpr float kHalfDiagonal = 0.70710678f;
    const float rad = e.lightAngleDeg * kPi / 180.f;
    // Unit vector from the centre towards the light (screen y grows downwards).
    const float lx = std::sin(rad);
    const float ly = -std::cos(rad);
    // Offset 0 of the gradient (its brightest stop) sits on the lit side.
    sx = roundTo(0.5f + kHalfDiagonal * lx, 1e-5f);
    sy = roundTo(0.5f + kHalfDiagonal * ly, 1e-5f);
    ex = roundTo(0.5f - kHalfDiagonal * lx, 1e-5f);
    ey = roundTo(0.5f - kHalfDiagonal * ly, 1e-5f);
}

std::size_t glassEdgeStops(bool outer, bool dark, float intensity, float alphaScale,
                           GlassEdgeStop (&out)[4]) noexcept {
    const float factor = clampRange(intensity, 0.f, 200.f) / 100.f * clampRange(alphaScale, 0.f, 1.f);
    // Colours of the 1.1 mode 6 "Fresnel prism" rim (luminous icy highlights).
    static constexpr GlassEdgeStop kOuterLight[4] = {
        {0.00f, 235, 255, 255, 255}, {0.28f, 112, 244, 252, 255},
        {0.55f, 64, 236, 246, 255}, {1.00f, 188, 255, 255, 255}};
    static constexpr GlassEdgeStop kOuterDark[4] = {
        {0.00f, 176, 255, 255, 255}, {0.28f, 54, 224, 238, 255},
        {0.55f, 24, 200, 222, 255}, {1.00f, 116, 236, 248, 255}};
    static constexpr GlassEdgeStop kInnerLight[3] = {
        {0.00f, 96, 255, 255, 255}, {0.45f, 24, 240, 248, 255}, {1.00f, 54, 246, 252, 255}};
    static constexpr GlassEdgeStop kInnerDark[3] = {
        {0.00f, 48, 255, 255, 255}, {0.45f, 10, 220, 236, 255}, {1.00f, 30, 224, 240, 255}};
    const GlassEdgeStop* src = outer ? (dark ? kOuterDark : kOuterLight) : (dark ? kInnerDark : kInnerLight);
    const std::size_t n = outer ? 4u : 3u;
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = src[i];
        out[i].a = scaleAlpha(src[i].a, factor);
    }
    return n;
}

GlassToneCurve glassToneCurve(const GlassToneV1& tone, bool dark, float tintLuma, float tintAlpha) noexcept {
    GlassToneV1 t = tone;
    normalizeGlassTone(t);
    GlassToneCurve c{};
    c.dark = dark;
    if (!glassToneActive(t, dark)) return c; // identity
    c.active = true;
    c.exponent = t.exponent;
    const float a = clampRange(tintAlpha, 0.f, 0.999f);
    const float tl = clampRange(tintLuma, 0.f, 1.f);
    // A layer of alpha a and luminance T over the brush gives (1 - a) * L + a * T, so the
    // brush's end point is (target - a T) / (1 - a).
    if (!dark) {
        float f = (t.floor - a * tl) / (1.f - a);
        f = clampRange(f, 0.f, t.floor);    // a dark tint cannot be lifted further
        c.offset = f;                       // L' = f + (1 - f) * L ^ e
        c.amplitude = 1.f - f;
    } else {
        float k = (t.ceiling - a * tl) / (1.f - a);
        k = clampRange(k, t.ceiling, 1.f);  // a light tint cannot be pulled down further
        c.offset = k;                       // L' = k - k * (1 - L) ^ e
        c.amplitude = -k;
    }
    // The curve scales colour differences by about |amplitude|; give them back, capped
    // so a near-solid floor does not turn every hue into a primary.
    c.saturation = clampRange(1.f / (std::max)(0.05f, std::fabs(c.amplitude)), 1.f, 4.f);
    return c;
}

// Glass style (1.3 preview). Four stops on one axis, after Apple's system materials
// (ultra thin, thin, regular, thick: blur 22.5 / 29.5 / 29.5 / 45, saturation 1.1 / 1.35 /
// 1.5 / 1.5, luminance curve amount 0.5 / 0.6 / 0.75 / 0.88).
namespace {
using Rgb = std::array<float, 3>;

Rgb rgbOf(std::uint32_t rgb) noexcept {
    return {static_cast<float>((rgb >> 16) & 0xFFu) / 255.f, static_cast<float>((rgb >> 8) & 0xFFu) / 255.f,
            static_cast<float>(rgb & 0xFFu) / 255.f};
}

// The luminosity blend's SetLum: the colour's hue at lightness l, clipped into the gamut.
Rgb withLuminosity(Rgb c, float l) noexcept {
    const float d = l - (0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]);
    for (float& v : c) v += d;
    const float lo = (std::min)({c[0], c[1], c[2]}), hi = (std::max)({c[0], c[1], c[2]});
    if (lo < 0.f) for (float& v : c) v = l + (v - l) * l / (l - lo);
    if (hi > 1.f) for (float& v : c) v = l + (v - l) * (1.f - l) / (hi - l);
    return c;
}

} // namespace

GlassStyleRecipe glassStyleRecipe(const GlassStyleV1& style, bool dark) noexcept {
    GlassStyleV1 s = style;
    normalizeGlassStyle(s);
    struct Stop { float blur, sat, amount; };
    // Light glass gets less extra saturation than Apple's: lifted to a light band, a
    // saturated mix of two colours (red + green) shows as a bright yellow seam.
    constexpr Stop stops[4] = {{22.f, 1.10f, 0.50f}, {28.f, 1.30f, 0.60f}, {30.f, 1.45f, 0.75f}, {40.f, 1.50f, 0.88f}};
    constexpr float lightSat[4] = {1.00f, 1.08f, 1.15f, 1.20f};
    const float pos = s.thickness * 3.f;
    const int i = (std::min)(2, static_cast<int>(pos));
    const float f = pos - static_cast<float>(i);
    auto lerp = [f](float a, float b) { return a + (b - a) * f; };
    GlassStyleRecipe r{};
    r.dark = dark;
    r.blur = lerp(stops[i].blur, stops[i + 1].blur);
    r.saturation = dark ? lerp(stops[i].sat, stops[i + 1].sat) : lerp(lightSat[i], lightSat[i + 1]);
    r.amount = lerp(stops[i].amount, stops[i + 1].amount);
    r.exponent = 1.6f;
    r.forceLinear = (s.flags & kGlassStyleFlagLinear) != 0u;
    if (!dark) {
        constexpr float hi = 0.98f;
        r.span = (1.f - r.amount) * 0.8f;
        r.lo = hi - r.span;
        // One-sample fallback: black lands on lo.
        r.linearTarget = (std::min)(1.f, r.lo / (std::max)(r.amount, 0.01f));
        r.fallback = {255, 232, 232, 232};
    } else {
        r.lo = 0.07f;
        r.span = (1.f - r.amount) * 0.8f;
        // White lands on lo + span.
        r.linearTarget = clampRange((r.lo + r.span - (1.f - r.amount)) / (std::max)(r.amount, 0.01f), 0.f, 1.f);
        r.fallback = {255, 40, 40, 40};
    }
    // The backdrop keeps a fixed share of its own colour whatever the accent is, so the
    // accent slider only adds accent: no loud wallpaper at 0 that fades as it moves up.
    // The accent itself stays a hint. At the 1.3.0 strength (0.6) it replaced most of the
    // hue, and a warm accent on dark glass is brown: orange at 47 % over a white window
    // gave (86, 73, 53).
    // On dark glass the cool base goes through the graph's one accent step as well: a mix of
    // the two colours at the lightness of the band's white end, with their weights added up.
    Rgb mix = rgbOf(s.accentRgb);
    float accentMax = kStyleAccentMax;
    Rgb base{};
    if (dark) {
        const float l = r.lo + r.span;
        mix = withLuminosity(mix, l);
        base = withLuminosity(rgbOf(kStyleDarkCoolRgb), l);
        const float warmth = mix[0] - mix[2];
        const float room = kStyleDarkWarmLimit * kStyleDarkCoolShare * (base[2] - base[0]);
        if (warmth > 0.f) accentMax = (std::min)(accentMax, room / (warmth + room));
    }
    const float a = s.accent * accentMax;
    const float cool = dark ? kStyleDarkCoolShare * (1.f - a) : 0.f;
    const float total = a + cool;
    r.calm = (dark ? kStyleBackdropColorDark : kStyleBackdropColorLight) / (1.f - total);
    if (total > 0.f) {
        if (dark) {
            for (int k = 0; k < 3; ++k) mix[k] = (mix[k] * a + base[k] * cool) / total;
        }
        auto byte = [](float v) { return static_cast<BYTE>(clampRange(v, 0.f, 1.f) * 255.f + 0.5f); };
        r.accent = {byte(total), byte(mix[0]), byte(mix[1]), byte(mix[2])};
    }
    if (s.fill > 0.f) {
        // The Win32 demo's card colours (examples/win32_demo makePalette).
        r.fill = dark ? winrt::Windows::UI::Color{static_cast<BYTE>(s.fill * 0.62f * 255.f + 0.5f), 0x13, 0x17, 0x20}
                      : winrt::Windows::UI::Color{static_cast<BYTE>(s.fill * 0.68f * 255.f + 0.5f), 0xF6, 0xF8, 0xFC};
    }
    return r;
}

} // namespace dk::material::detail
