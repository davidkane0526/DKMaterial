#include "MaterialInternal.h"
#include <algorithm>
#include <cmath>

namespace dk::material::detail {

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

void ShadowLayerState::applyStrength(float scale, float strength) {
    if (!dropShadow || !visual) return;
    if (strength <= 0.f) {
        dropShadow.Opacity(0.f);
        visual.IsVisible(false);
        if (layer) layer.IsVisible(false);
        return;
    }
    if (layer) layer.IsVisible(true);
    const float k = clampRange(strength, 0.f, 100.f) / 100.f;
    const BYTE alpha = static_cast<BYTE>(std::floor(k * 96.f + 0.5f));
    dropShadow.Color({alpha, 0, 0, 0});
    dropShadow.BlurRadius((10.f + 16.f * k) * scale);
    dropShadow.Offset({0.f, (1.5f + 4.5f * k) * scale, 0.f});
    dropShadow.Opacity(1.f);
    visual.IsVisible(true);
}

void ShadowLayerState::updateLayout(
    float hostW, float hostH, float padF, float w, float h,
    float radius, float beakPx, int beakDir, float scale, float strength) {
    if (!layer || !visual) return;
    if (strength <= 0.f || padF <= 0.f) {
        applyStrength(scale, 0.f);
        return;
    }
    layer.Offset({0.f, 0.f, 0.f});
    layer.Size({hostW, hostH});
    auto ringSrc = makeHollowRingGeometrySource(
        hostW, hostH, padF, w, h, radius, beakPx, beakDir, scale);
    ringGeo.Path(comp::CompositionPath(ringSrc));

    const float bodyH = (std::max)(1.f, h - beakPx);
    const float inset = (std::min)({2.0f * scale, w * 0.25f, bodyH * 0.25f});
    const float shadowTop = (beakPx > 0.5f && beakDir < 0) ? (padF + beakPx + inset) : (padF + inset);
    visual.Offset({padF + inset, shadowTop, 0.f});
    visual.Size({(std::max)(1.f, w - 2.f * inset), (std::max)(1.f, bodyH - 2.f * inset)});
    applyStrength(scale, strength);
}

void ShadowLayerState::reset() noexcept {
    dropShadow = nullptr;
    visual = nullptr;
    ringClip = nullptr;
    ringGeo = nullptr;
    layer = nullptr;
}

} // namespace dk::material::detail
