#include "MaterialInternal.h"
#include <algorithm>
#include <cmath>

namespace dk::material::detail {

ShadowSpec ShadowSpec::fromStrength(float strength) noexcept {
    ShadowSpec s{};
    if (!(strength > 0.f)) return s;
    const float k = clampRange(strength, 0.f, 100.f) / 100.f;
    s.alpha = static_cast<std::uint8_t>(std::floor(k * 96.f + 0.5f));
    s.blurDip = 10.f + 16.f * k;
    s.offsetDip = 1.5f + 4.5f * k;
    s.insetDip = 2.f;
    s.padDip = 32.f;
    return s;
}

ShadowSpec ShadowSpec::fromElevation(const ElevationV1& elevation) noexcept {
    ElevationV1 e = elevation;
    normalizeElevation(e);
    ShadowSpec s{};
    s.alpha = static_cast<std::uint8_t>(std::floor(e.shadowOpacity * 2.55f + 0.5f));
    s.blurDip = e.shadowBlurDip;
    s.offsetDip = e.shadowOffsetDip;
    s.insetDip = 2.f / 3.f; // measured: a Windows menu casts from slightly inside its outline
    // The blur fades out within its radius.
    if (s.on()) s.padDip = e.shadowBlurDip + e.shadowOffsetDip + 1.f;
    return s;
}

int elevationOutlinePx(const ElevationV1& elevation, float scale, float bodyW, float bodyH) noexcept {
    ElevationV1 e = elevation;
    normalizeElevation(e);
    if (e.outlineDip <= 0.f || e.outlineOpacity <= 0.f || !(scale > 0.f)) return 0;
    const int px = (std::max)(1, static_cast<int>(std::floor(e.outlineDip * scale + 0.5f)));
    return (std::min)(bodyW, bodyH) >= 4.f * static_cast<float>(px) ? px : 0;
}

void ShadowLayerState::initialize(comp::Compositor const& compositor, comp::ContainerVisual const& root) {
    layer = compositor.CreateContainerVisual();
    ringGeo = compositor.CreatePathGeometry();
    ringClip = compositor.CreateGeometricClip(ringGeo);
    layer.Clip(ringClip);
    visual = compositor.CreateSpriteVisual();
    dropShadow = compositor.CreateDropShadow();
    visual.Shadow(dropShadow);
    layer.Children().InsertAtTop(visual);
    root.Children().InsertAtTop(layer);
}

void ShadowLayerState::apply(float scale, const ShadowSpec& spec) {
    if (!dropShadow || !visual) return;
    if (!spec.on()) {
        dropShadow.Opacity(0.f);
        visual.IsVisible(false);
        if (layer) layer.IsVisible(false);
        return;
    }
    if (layer) layer.IsVisible(true);
    dropShadow.Color({spec.alpha, 0, 0, 0});
    dropShadow.BlurRadius(spec.blurDip * scale);
    dropShadow.Offset({0.f, spec.offsetDip * scale, 0.f});
    dropShadow.Opacity(1.f);
    visual.IsVisible(true);
}

void ShadowLayerState::updateLayout(
    float hostW, float hostH, float padF, float w, float h, float insetPx,
    float radius, float beakPx, int beakDir, float scale, const ShadowSpec& spec) {
    if (!layer || !visual) return;
    if (!spec.on() || padF <= 0.f) {
        apply(scale, ShadowSpec{});
        return;
    }
    layer.Offset({0.f, 0.f, 0.f});
    layer.Size({hostW, hostH});
    auto ringSrc = makeHollowRingGeometrySource(
        hostW, hostH, padF + insetPx, (std::max)(1.f, w - 2.f * insetPx), (std::max)(1.f, h - 2.f * insetPx),
        (std::max)(0.f, radius - insetPx), beakPx, beakDir, scale);
    ringGeo.Path(comp::CompositionPath(ringSrc));

    const float bodyH = (std::max)(1.f, h - beakPx);
    const float inset = (std::min)({spec.insetDip * scale, w * 0.25f, bodyH * 0.25f});
    const float shadowTop = (beakPx > 0.5f && beakDir < 0) ? (padF + beakPx + inset) : (padF + inset);
    visual.Offset({padF + inset, shadowTop, 0.f});
    visual.Size({(std::max)(1.f, w - 2.f * inset), (std::max)(1.f, bodyH - 2.f * inset)});
    apply(scale, spec);
}

void ShadowLayerState::reset() noexcept {
    dropShadow = nullptr;
    visual = nullptr;
    ringClip = nullptr;
    ringGeo = nullptr;
    layer = nullptr;
}

} // namespace dk::material::detail
