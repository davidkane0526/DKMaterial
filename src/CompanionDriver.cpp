#include "CompanionDriver.h"
#include <algorithm>
#include <atomic>
#include <iterator>
#include <cmath>

namespace dk::material::detail {

namespace abiDesktop = ABI::Windows::UI::Composition::Desktop;

CompanionDriverBase::CompanionDriverBase(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params, const EngineOptions& options, bool inWindow)
    : hwnd_(hwnd), role_(role), params_(params), options_(options), inWindow_(inWindow) {
    normalizeParams(params_);
}

comp::CompositionBackdropBrush CompanionDriverBase::createBackdropBrush() const {
    return inWindow_ ? compositor_.CreateHostBackdropBrush() : compositor_.CreateBackdropBrush();
}

CompanionDriverBase::~CompanionDriverBase() noexcept {
    // Derived classes call cleanup() in their own destructor; this only covers the
    // host window in case a derived constructor threw before that could happen.
    host_.detach();
}

HRESULT CompanionDriverBase::initialize(const InitialLook& look) noexcept {
    try {
        edge_ = look.edge ? *look.edge : defaultEdge();
        normalizeGlassEdge(edge_);
        tone_ = look.tone;
        normalizeGlassTone(tone_);
        kind_ = look.kind;
        customElevation_ = look.elevation != nullptr;
        if (look.elevation) {
            elevation_ = *look.elevation;
            normalizeElevation(elevation_);
        }
        styleOn_ = look.style != nullptr;
        if (look.style) {
            style_ = *look.style;
            normalizeGlassStyle(style_);
        }
        stage_ = 1;
        const HRESULT dqHr = ensureDispatcherQueue();
        if (FAILED(dqHr)) {
            lastHr_ = dqHr;
            return dqHr;
        }

        stage_ = 2;
        RECT body{};
        if (!bodyRect(body)) {
            lastHr_ = E_INVALIDARG;
            return lastHr_;
        }
        const HRESULT hostHr = host_.attach(hwnd_, body, this, &CompanionDriverBase::onHostSync, !inWindow_);
        if (FAILED(hostHr)) {
            lastHr_ = hostHr;
            return hostHr;
        }

        stage_ = 3;
        compositor_ = sharedThreadCompositor();
        if (inWindow_) {
            // Let the owner sample the desktop behind itself (HostBackdropBrush) and put the
            // glass under the owner's own content (isTopmost = FALSE).
            const BOOL useHostBackdrop = TRUE;
            winrt::check_hresult(DwmSetWindowAttribute(
                hwnd_, dwm::kUseHostBackdropBrush, &useHostBackdrop, sizeof(useHostBackdrop)));
            hostBackdropAttrSet_ = true;
        }
        winrt::check_hresult(
            compositor_.as<abiDesktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(
                inWindow_ ? hwnd_ : host_.host(),
                inWindow_ ? FALSE : TRUE,
                reinterpret_cast<abiDesktop::IDesktopWindowTarget**>(winrt::put_abi(target_))));

        stage_ = 4;
        root_ = compositor_.CreateContainerVisual();
        if (inWindow_) {
            // Shown by setVisible(true), like the companion window.
            root_.IsVisible(false);
        }

        stage_ = 5;
        buildScene();
        buildEdge();
        if (!inWindow_) {
            shadow_.initialize(compositor_, root_);
        }
        buildOutline();

        stage_ = 7;
        target_.Root(root_);

        static std::atomic<std::uintptr_t> nextGen{0};
        generation_ = ++nextGen;

        applyParameters();
        layoutDirty_ = true;
        layout();

        // A window that is already on screen shows its glass straight away; before,
        // the host also had to call setVisible(true) or nothing appeared.
        if ((params_.flags & kGlassFlagInitiallyVisible) != 0u || IsWindowVisible(hwnd_)) {
            host_.setVisible(true);
        }
        lastHr_ = S_OK;
        return S_OK;
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        cleanup();
        return lastHr_;
    }
}

bool CompanionDriverBase::update(const GlassParamsV1& params) noexcept {
    try {
        const GlassParamsV1 previous = params_;
        const ElevationV1 previousElevation = effectiveElevation();
        params_ = params;
        normalizeParams(params_);
        applyParameters();
        const bool geometryChanged =
            (previous.shadowStrength > 0.f) != (params_.shadowStrength > 0.f) ||
            previous.cornerRadiusDip != params_.cornerRadiusDip ||
            ((previous.flags ^ params_.flags) & kGlassFlagClientAreaOnly) != 0u ||
            !sameElevation(previousElevation, effectiveElevation()); // a theme change
        if (geometryChanged) {
            layoutDirty_ = true;
            sync();
        }
        lastHr_ = S_OK;
        return true;
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        return false;
    }
}

void CompanionDriverBase::setVisible(bool visible) noexcept {
    host_.setVisible(visible);
}

bool CompanionDriverBase::ready() noexcept {
    try {
        // A factory that failed to load never draws, so waiting for it is pointless too.
        while (!pendingEffects_.empty() &&
               pendingEffects_.back().LoadStatus() != comp::CompositionEffectFactoryLoadStatus::Pending) {
            pendingEffects_.pop_back();
        }
        return pendingEffects_.empty();
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        pendingEffects_.clear();
        return true;
    }
}

void CompanionDriverBase::setOpacity(float opacity) noexcept {
    try {
        if (root_) {
            root_.Opacity(clampRange(opacity, 0.f, 1.f));
        }
    } catch (...) {
        lastHr_ = winrt::to_hresult();
    }
}

bool CompanionDriverBase::setBubbleBeak(float beakHeightDip, std::int32_t direction) noexcept {
    if (!supportsBubbleBeak()) return false;
    const float bh = (direction != 0 && beakHeightDip > 0.f) ? beakHeightDip : 0.f;
    const int bd = bh > 0.f ? (direction > 0 ? 1 : -1) : 0;
    if (beakHeightDip_ != bh || beakDirection_ != bd) {
        beakHeightDip_ = bh;
        beakDirection_ = bd;
        layoutDirty_ = true;
        sync();
    }
    lastHr_ = S_OK;
    return true;
}

void CompanionDriverBase::resize(std::uint32_t widthPx, std::uint32_t heightPx, float) noexcept {
    if (!widthPx || !heightPx) return;
    try {
        layoutDirty_ = true;
        layout();
        sync();
    } catch (...) {
        lastHr_ = winrt::to_hresult();
    }
}

void CompanionDriverBase::sync() noexcept {
    if (inWindow_) {
        if (syncing_ || layingOut_ || !IsWindow(hwnd_) || !root_) return;
        ScopedFlag guard(syncing_);
        try {
            const bool show = host_.isVisibleFlag();
            root_.IsVisible(show);
            if (show) layout();
        } catch (...) {
            lastHr_ = winrt::to_hresult();
        }
        return;
    }
    if (syncing_ || layingOut_ || !host_.isVisibleFlag() || !host_.host() || !IsWindow(hwnd_)) {
        return;
    }
    if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) {
        host_.hide();
        return;
    }
    ScopedFlag guard(syncing_);
    try {
        layout();
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        return;
    }
    RECT body{};
    if (!bodyRect(body)) return;
    host_.updatePosition(body, layoutPad_ > 0 ? layoutPad_ : 0, true);
}

void CompanionDriverBase::cleanup() noexcept {
    if (cleaned_) return;
    cleaned_ = true;
    shadow_.reset();
    outlineVisual_ = nullptr;
    outlineShape_ = nullptr;
    outlineBrush_ = nullptr;
    outlineRect_ = nullptr;
    outlinePath_ = nullptr;
    try {
        if (target_) {
            target_.Root(nullptr);
            target_.Close();
        }
    } catch (...) {
    }
    pendingEffects_.clear();
    releaseEdge();
    releaseScene();
    root_ = nullptr;
    target_ = nullptr;
    compositor_ = nullptr;
    if (hostBackdropAttrSet_ && hwnd_ && IsWindow(hwnd_)) {
        const BOOL off = FALSE;
        DwmSetWindowAttribute(hwnd_, dwm::kUseHostBackdropBrush, &off, sizeof(off));
    }
    hostBackdropAttrSet_ = false;
    host_.detach();
}

bool CompanionDriverBase::bodyRect(RECT& out) const noexcept {
    out = RECT{};
    if (!hwnd_ || !IsWindow(hwnd_)) return false;
    // In-window glass lives in the owner's own client-area target.
    if (inWindow_ || (params_.flags & kGlassFlagClientAreaOnly) != 0u) {
        RECT rc{};
        if (!GetClientRect(hwnd_, &rc)) return false;
        // MapWindowPoints (unlike ClientToScreen) handles right-to-left mirrored windows.
        SetLastError(ERROR_SUCCESS);
        if (!MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&rc), 2) &&
            GetLastError() != ERROR_SUCCESS) {
            return false;
        }
        out.left = (std::min)(rc.left, rc.right);
        out.right = (std::max)(rc.left, rc.right);
        out.top = rc.top;
        out.bottom = rc.bottom;
    } else if (!getVisibleWindowRect(hwnd_, out)) {
        return false;
    }
    return out.right > out.left && out.bottom > out.top;
}

comp::CompositionEffectBrush CompanionDriverBase::createGlassBrush(
    comp::CompositionBackdropBrush const& backdrop, float blur, float saturation, bool withTone) {
    using winrt::Windows::Graphics::Effects::IGraphicsEffect;
    using winrt::Windows::Graphics::Effects::IGraphicsEffectSource;
    auto blurFx = makeGaussianBlurEffect(comp::CompositionEffectSourceParameter(L"Backdrop"), blur);
    auto satFx = makeSaturationEffect(blurFx.as<IGraphicsEffectSource>(), saturation);

    comp::CompositionEffectFactory factory{nullptr};
    glassBrushTone_ = false;
    for (const bool tone : {withTone, false}) {
        if (factory) break;
        try {
            // Real brightness: scales the blurred backdrop by 2^Exposure, so detail and
            // colour stay instead of being washed over by a white or black layer.
            IGraphicsEffect out = makeExposureEffect(
                satFx.as<IGraphicsEffectSource>(), exposureForBrightness(params_.brightness));
            std::vector<winrt::hstring> animated{L"Blur.BlurAmount", L"Saturation.Saturation", L"Exposure.ExposureValue"};
            if (tone) {
                // Last, so the floor holds whatever blur, saturation and brightness do.
                out = makeGlassToneEffect(out.as<IGraphicsEffectSource>(), toneCurve(true));
                appendGlassToneAnimatable(animated);
            }
            factory = compositor_.CreateEffectFactory(
                out, winrt::single_threaded_vector<winrt::hstring>(std::move(animated)));
            exposureAvailable_ = true;
            glassBrushTone_ = tone;
        } catch (...) {
            if (tone) recordGlassToneError(compositor_, winrt::to_hresult());
            exposureAvailable_ = false;
        }
        if (!tone) break; // a refused tone retries once without it
    }
    if (!factory) {
        factory = compositor_.CreateEffectFactory(
            satFx,
            winrt::single_threaded_vector<winrt::hstring>({L"Blur.BlurAmount", L"Saturation.Saturation"}));
    }
    trackEffect(factory);
    auto brush = factory.CreateBrush();
    brush.SetSourceParameter(L"Backdrop", backdrop);
    return brush;
}

void CompanionDriverBase::applyGlassBrush(
    comp::CompositionEffectBrush const& brush, float blur, float saturation) const {
    auto props = brush.Properties();
    props.InsertScalar(L"Blur.BlurAmount", blur);
    props.InsertScalar(L"Saturation.Saturation", saturation);
    if (exposureAvailable_) {
        props.InsertScalar(L"Exposure.ExposureValue", exposureForBrightness(params_.brightness));
    }
    if (glassBrushTone_) {
        applyGlassToneCurve(props, toneCurve(true));
    }
}

GlassToneCurve CompanionDriverBase::toneCurve(bool tintOnTop) const noexcept {
    const bool dark = isDark(params_);
    if (!tintOnTop) return glassToneCurve(tone_, dark, 0.f, 0.f);
    const auto t = tintColor(1.f);
    const float luma = (0.299f * t.R + 0.587f * t.G + 0.114f * t.B) / 255.f;
    return glassToneCurve(tone_, dark, luma, t.A / 255.f);
}

bool CompanionDriverBase::setGlassTone(const GlassToneV1& tone) noexcept {
    try {
        GlassToneV1 next = tone;
        normalizeGlassTone(next);
        if (!supportsGlassTone()) {
            tone_ = next;
            lastHr_ = E_NOTIMPL;
            return false;
        }
        if (sameGlassTone(next, tone_)) {
            lastHr_ = S_OK;
            return true;
        }
        tone_ = next;
        if (root_) {
            applyParameters();
        }
        lastHr_ = S_OK;
        return true;
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        return false;
    }
}

bool CompanionDriverBase::setGlassStyle(const GlassStyleV1* style) noexcept {
    try {
        GlassStyleV1 next{};
        if (style) {
            next = *style;
            normalizeGlassStyle(next);
        }
        const bool on = style != nullptr;
        if (!supportsGlassTone()) {
            style_ = next;
            styleOn_ = on;
            lastHr_ = on ? E_NOTIMPL : S_OK;
            return !on;
        }
        if (on == styleOn_ && (!on || sameGlassStyle(next, style_))) {
            lastHr_ = S_OK;
            return true;
        }
        style_ = next;
        styleOn_ = on;
        if (root_) {
            applyParameters();
        }
        lastHr_ = S_OK;
        return true;
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        return false;
    }
}

void CompanionDriverBase::applyLightLayer(
    comp::SpriteVisual const& visual, comp::CompositionColorBrush const& brush,
    float lightStrength) const {
    float signedOpacity = 0.f;
    if ((params_.flags & kGlassFlagInternalLuminosityLayer) != 0u) {
        signedOpacity += calibratedLuminosityOverlay(params_);
    }
    if (!exposureAvailable_) {
        signedOpacity += (params_.brightness - 100.f) / 100.f * lightStrength;
    }
    signedOpacity = clampRange(signedOpacity, -1.f, 1.f);
    const BYTE lval = signedOpacity >= 0.f ? 255 : 0;
    brush.Color({255, lval, lval, lval});
    visual.Opacity(std::abs(signedOpacity));
}

winrt::Windows::UI::Color CompanionDriverBase::tintColor(float alphaScale) const noexcept {
    const int tintPct = static_cast<int>(std::floor(params_.tint + 0.5f));
    const int overlayPct = static_cast<int>(std::floor(params_.overlay + 0.5f));
    const int effOverlay = computeEffectiveOverlayPercent(role_, params_.blendPolicy, overlayPct);
    const BYTE rawAlpha = computeTintAlphaByte(tintPct, effOverlay);
    const BYTE alpha = alphaScale >= 1.f
        ? rawAlpha
        : static_cast<BYTE>(std::floor(static_cast<float>(rawAlpha) * alphaScale + 0.5f));
    const std::uint32_t rgb = params_.rgb;
    return {
        alpha,
        static_cast<BYTE>((rgb >> 16) & 0xFFu),
        static_cast<BYTE>((rgb >> 8) & 0xFFu),
        static_cast<BYTE>(rgb & 0xFFu),
    };
}

void CompanionDriverBase::onHostSync(void* ctx) noexcept {
    if (auto* self = static_cast<CompanionDriverBase*>(ctx)) {
        self->sync();
    }
}

void CompanionDriverBase::applyParameters() {
    if (!root_) return;
    applyScene();
    applyEdgeStyle();
    if (!inWindow_) {
        shadow_.apply(layoutScale_ > 0.f ? layoutScale_ : 1.f, shadowSpec());
    }
    applyOutline();
}

int CompanionDriverBase::shadowPadPx(float scale) const noexcept {
    // In-window glass cannot draw outside the owner, so it has no outer shadow.
    if (inWindow_) return 0;
    const ShadowSpec shadow = shadowSpec();
    return shadow.on() ? static_cast<int>(std::floor(shadow.padDip * scale + 0.5f)) : 0;
}

ElevationV1 CompanionDriverBase::effectiveElevation() const noexcept {
    ElevationV1 e = customElevation_ ? elevation_ : defaultElevation(kind_, role_, isDark(params_));
    normalizeElevation(e);
    return e;
}

ShadowSpec CompanionDriverBase::shadowSpec() const noexcept {
    if (!customElevation_ && params_.shadowStrength > 0.f) {
        return ShadowSpec::fromStrength(params_.shadowStrength);
    }
    return ShadowSpec::fromElevation(effectiveElevation());
}

float CompanionDriverBase::outlinePx(const LayoutInfo& body) const noexcept {
    return static_cast<float>(elevationOutlinePx(effectiveElevation(), body.scale, body.width, body.height));
}

CompanionDriverBase::LayoutInfo CompanionDriverBase::glassLayout(const LayoutInfo& body) const noexcept {
    LayoutInfo glass = body;
    glass.inset = (effectiveElevation().flags & kElevationOutlineOnGlass) != 0u ? 0.f : outlinePx(body);
    glass.originX += glass.inset;
    glass.originY += glass.inset;
    glass.width -= 2.f * glass.inset;
    glass.height -= 2.f * glass.inset;
    glass.radius = (std::max)(0.f, body.radius - glass.inset);
    return glass;
}

bool CompanionDriverBase::measureGlassLayout(LayoutInfo& info) const noexcept {
    LayoutInfo body;
    if (!measureLayout(body)) return false;
    info = glassLayout(body);
    return true;
}

bool CompanionDriverBase::setElevation(const ElevationV1* elevation) noexcept {
    try {
        const ElevationV1 previous = effectiveElevation();
        const bool previousCustom = customElevation_;
        customElevation_ = elevation != nullptr;
        elevation_ = elevation ? *elevation : ElevationV1{};
        normalizeElevation(elevation_);
        if (root_ && (previousCustom != customElevation_ || !sameElevation(previous, effectiveElevation()))) {
            applyOutline();
            layoutDirty_ = true;
            sync();
        }
        lastHr_ = S_OK;
        return true;
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        return false;
    }
}

// The outline is one translucent stroke on the outermost pixels of the body. It darkens
// what lies there: the desktop and the shadow on the ring the glass leaves free
// (glassLayout()), or the glass itself with kElevationOutlineOnGlass.
void CompanionDriverBase::buildOutline() {
    outlineVisual_ = compositor_.CreateShapeVisual();
    outlineBrush_ = compositor_.CreateColorBrush();
    outlineRect_ = compositor_.CreateRoundedRectangleGeometry();
    outlineShape_ = compositor_.CreateSpriteShape(outlineRect_);
    outlineShape_.StrokeBrush(outlineBrush_);
    outlineVisual_.Shapes().Append(outlineShape_);
    outlineVisual_.IsVisible(false);
    root_.Children().InsertAtTop(outlineVisual_);
}

void CompanionDriverBase::applyOutline() {
    if (!outlineBrush_) return;
    const float opacity = effectiveElevation().outlineOpacity;
    outlineBrush_.Color({static_cast<BYTE>(std::floor(opacity * 2.55f + 0.5f)), 0, 0, 0});
}

void CompanionDriverBase::layoutOutline(const LayoutInfo& body, float widthPx) {
    if (!outlineVisual_) return;
    outlineVisual_.IsVisible(widthPx > 0.f);
    if (widthPx <= 0.f) return;
    const float half = widthPx * 0.5f;
    const float w = body.width - widthPx;
    const float h = body.height - widthPx;
    const float radius = (std::max)(0.f, body.radius - half);
    outlineVisual_.Offset({body.originX, body.originY, 0.f});
    outlineVisual_.Size({body.width, body.height});
    if (body.beakPx > 0.5f && body.beakDir != 0) {
        if (!outlinePath_) outlinePath_ = compositor_.CreatePathGeometry();
        outlinePath_.Path(comp::CompositionPath(
            makeBubbleGeometrySource(w, h, radius, body.beakPx, body.beakDir, body.scale)));
        outlineShape_.Geometry(outlinePath_);
    } else {
        outlineRect_.Size({w, h});
        outlineRect_.CornerRadius({radius, radius});
        outlineShape_.Geometry(outlineRect_);
    }
    outlineShape_.Offset({half, half});
    outlineShape_.StrokeThickness(widthPx);
}

bool CompanionDriverBase::measureLayout(LayoutInfo& info) const noexcept {
    RECT body{};
    if (!bodyRect(body)) return false;
    info = LayoutInfo{};
    info.width = static_cast<float>((std::max)(1L, body.right - body.left));
    info.height = static_cast<float>((std::max)(1L, body.bottom - body.top));
    const UINT dpi = GetDpiForWindow(hwnd_);
    info.scale = static_cast<float>(dpi ? dpi : 96u) / 96.f;
    info.pad = static_cast<float>(shadowPadPx(info.scale));
    // In-window glass covers the owner's client area from its origin (pad is 0 there).
    info.originX = info.pad;
    info.originY = info.pad;
    if (supportsBubbleBeak() && beakDirection_ != 0 && beakHeightDip_ > 0.f) {
        info.beakPx = (std::min)(std::floor(beakHeightDip_ * info.scale + 0.5f), info.height * 0.4f);
        info.beakDir = beakDirection_;
    }
    const float bodyH = (std::max)(1.f, info.height - info.beakPx);
    // cornerRadiusDip == 0 now means square corners, matching the DWM backends.
    const float rawRadius = std::floor(params_.cornerRadiusDip * info.scale + 0.5f);
    info.radius = (std::min)({rawRadius, info.width * 0.5f, bodyH * 0.5f});
    return true;
}

float CompanionDriverBase::bevelBandPx(const LayoutInfo& info) const noexcept {
    const bool bubbleShape = info.beakPx > 0.5f && info.beakDir != 0;
    return (wantsBevel() && !bubbleShape) ? edge_.thicknessDip * info.scale : 0.f;
}

void CompanionDriverBase::layout() {
    if (layingOut_ || !root_) return;
    LayoutInfo info;
    if (!measureLayout(info)) return;
    const float w = info.width;
    const float h = info.height;
    const float scale = info.scale;
    const int pad = static_cast<int>(info.pad);
    const LayoutInfo glass = glassLayout(info);
    if (!layoutDirty_ && w == layoutW_ && h == layoutH_ && scale == layoutScale_ && pad == layoutPad_) {
        return;
    }
    ScopedFlag guard(layingOut_);

    stage_ = 8;
    const bool clientOnly = (params_.flags & kGlassFlagClientAreaOnly) != 0u;
    host_.configureChromeIfNeeded(
        options_.manageDwmFrame && (params_.flags & kGlassFlagDisableDwmChrome) == 0u,
        isPopupRole(role_),
        role_ == SurfaceRole::MainPanel,
        (params_.flags & kGlassFlagDisableOwnerChrome) != 0u,
        !clientOnly);

    if (!inWindow_) shadow_.updateLayout(
        w + 2.f * info.pad, h + 2.f * info.pad, info.pad, w, h, glass.inset,
        info.radius, info.beakPx, info.beakDir, scale, shadowSpec());
    layoutInset_ = glass.inset;
    layoutOutline(info, outlinePx(info));
    layoutScene(glass);
    layoutEdge(glass);

    layoutW_ = w;
    layoutH_ = h;
    layoutScale_ = scale;
    layoutPad_ = pad;
    layoutDirty_ = false;
}

bool CompanionDriverBase::setGlassEdge(const GlassEdgeV1& edge) noexcept {
    try {
        GlassEdgeV1 next = edge;
        normalizeGlassEdge(next);
        if (sameGlassEdge(next, edge_)) {
            lastHr_ = S_OK;
            return true;
        }
        const bool geometryChanged = next.thicknessDip != edge_.thicknessDip || next.layers != edge_.layers ||
                                     (next.intensity > 0.f) != (edge_.intensity > 0.f);
        edge_ = next;
        if (root_) {
            applyEdgeStyle();
            if (geometryChanged && edgeLayoutValid_) {
                layoutEdge(edgeLayout_);
            }
        }
        lastHr_ = S_OK;
        return true;
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        return false;
    }
}

void CompanionDriverBase::buildEdge() {
    auto parent = edgeParent();
    if (!parent) return;
    edgeVisual_ = compositor_.CreateShapeVisual();
    edgeVisual_.IsVisible(false);
    parent.Children().InsertAtTop(edgeVisual_);
}

void CompanionDriverBase::applyEdgeStyle() {
    if (!edgeVisual_) return;
    const std::size_t n = edge_.layers;
    bool rebuilt = false;
    while (edgeShapes_.size() > n) {
        edgeVisual_.Shapes().RemoveAtEnd();
        edgeShapes_.pop_back();
        rebuilt = true;
    }
    while (edgeShapes_.size() < n) {
        EdgeShape e;
        e.geometry = compositor_.CreateRoundedRectangleGeometry();
        e.brush = compositor_.CreateLinearGradientBrush();
        e.brush.MappingMode(comp::CompositionMappingMode::Relative);
        e.shape = compositor_.CreateSpriteShape(e.geometry);
        e.shape.StrokeBrush(e.brush);
        edgeVisual_.Shapes().Append(e.shape);
        edgeShapes_.push_back(std::move(e));
        rebuilt = true;
    }

    // Colour stops depend on theme, intensity and layer count only. Rebuilding them on
    // every update allocated a dozen composition objects per slider tick.
    const int theme = isDark(params_) ? 1 : 0;
    if (rebuilt || theme != edgeStopsTheme_ || edge_.intensity != edgeStopsIntensity_) {
        GlassEdgeStroke strokes[kMaxGlassEdgeLayers]{};
        GlassEdgeV1 full = edge_;
        full.thicknessDip = kMaxGlassEdgeDip; // only the per-layer fade is needed here
        computeGlassEdgeStrokes(full, 1.f, 0.f, 1e6f, 1e6f, strokes);
        for (std::size_t i = 0; i < edgeShapes_.size(); ++i) {
            GlassEdgeStop stops[4]{};
            const std::size_t count = glassEdgeStops(i == 0u, theme == 1, edge_.intensity, strokes[i].alphaScale, stops);
            auto collection = edgeShapes_[i].brush.ColorStops();
            collection.Clear();
            for (std::size_t k = 0; k < count; ++k) {
                collection.Append(compositor_.CreateColorGradientStop(
                    stops[k].offset, winrt::Windows::UI::Color{stops[k].a, stops[k].r, stops[k].g, stops[k].b}));
            }
        }
        edgeStopsTheme_ = theme;
        edgeStopsIntensity_ = edge_.intensity;
        edgeLightAngle_ = -1.f;
    }

    // A light-angle change only moves the gradients (cheap enough to animate).
    if (edge_.lightAngleDeg != edgeLightAngle_) {
        float sx = 0.f, sy = 0.f, ex = 1.f, ey = 1.f;
        glassEdgeGradientPoints(edge_.lightAngleDeg, sx, sy, ex, ey);
        for (auto& e : edgeShapes_) {
            e.brush.StartPoint({sx, sy});
            e.brush.EndPoint({ex, ey});
        }
        edgeLightAngle_ = edge_.lightAngleDeg;
    }
    // The bevel's lighting and height map are built in layoutEdge().
    if (edgeLayoutValid_ && (wantsBevel() || bevelVisual_)) {
        layoutEdge(edgeLayout_);
    }
}

bool CompanionDriverBase::wantsBevel() const noexcept {
    return !bevelFailed_ && edge_.thicknessDip > 0.f && edge_.intensity > 0.f && !sameGlassEdge(edge_, defaultEdge());
}

void CompanionDriverBase::dropBevel() noexcept {
    try {
        if (bevelVisual_) {
            if (auto parent = edgeParent()) parent.Children().Remove(bevelVisual_);
        }
    } catch (...) {
    }
    bevelVisual_ = nullptr;
    bevelHeight_ = nullptr;
    for (float& k : bevelKey_) k = -1.f;
    for (float& k : bevelLightKey_) k = -1.f;
}

bool CompanionDriverBase::layoutBevel(const LayoutInfo& info, float bevelPx) {
    try {
        auto parent = edgeParent();
        if (!parent) return false;
        if (!bevelVisual_) {
            bevelVisual_ = compositor_.CreateSpriteVisual();
            parent.Children().InsertAtTop(bevelVisual_);
        }
        const bool dark = isDark(params_);
        const float key[4] = {info.width, info.height, info.radius, bevelPx};
        const float lightKey[4] = {edge_.lightAngleDeg, edge_.intensity, dark ? 1.f : 0.f, 0.f};
        if (!bevelHeight_ || !std::equal(std::begin(key), std::end(key), std::begin(bevelKey_)) ||
            !std::equal(std::begin(lightKey), std::end(lightKey), std::begin(bevelLightKey_))) {
            auto brush = makeBevelShadeBrush(compositor_, static_cast<UINT>(std::lround(info.width)),
                                             static_cast<UINT>(std::lround(info.height)), info.radius, bevelPx,
                                             edge_.lightAngleDeg, bevelShading(dark, edge_.intensity));
            if (!brush) return false;
            bevelHeight_ = brush;
            bevelVisual_.Brush(bevelHeight_);
            std::copy(std::begin(key), std::end(key), std::begin(bevelKey_));
            std::copy(std::begin(lightKey), std::end(lightKey), std::begin(bevelLightKey_));
        }
        bevelVisual_.Size({info.width, info.height});
        bevelVisual_.IsVisible(true);
        return true;
    } catch (...) {
        lastHr_ = winrt::to_hresult();
        return false;
    }
}

void CompanionDriverBase::layoutEdge(const LayoutInfo& info) {
    edgeLayout_ = info;
    edgeLayoutValid_ = true;
    try {
        layoutRefraction(info, bevelBandPx(info));
    } catch (...) {
    }
    if (!edgeVisual_) return;
    {
        const bool bubbleShape = info.beakPx > 0.5f && info.beakDir != 0;
        if (wantsBevel() && !bubbleShape) {
            if (layoutBevel(info, edge_.thicknessDip * info.scale)) {
                edgeVisual_.IsVisible(false);
                return;
            }
            bevelFailed_ = true; // refused: the strokes from now on
        }
        if (bevelVisual_) {
            if (bubbleShape || !wantsBevel()) bevelVisual_.IsVisible(false);
            if (bevelFailed_) dropBevel();
        }
    }
    const float w = info.width;
    const float h = info.height;
    GlassEdgeStroke strokes[kMaxGlassEdgeLayers]{};
    // Bubble shapes are clipped by a path, not a rounded rectangle: no edge there.
    const bool bubble = info.beakPx > 0.5f && info.beakDir != 0;
    const std::size_t count = bubble ? 0u : computeGlassEdgeStrokes(edge_, info.scale, info.radius, w, h, strokes);
    edgeVisual_.Size({w, h});
    for (std::size_t i = 0; i < edgeShapes_.size(); ++i) {
        auto& e = edgeShapes_[i];
        if (i >= count) {
            e.shape.StrokeThickness(0.f);
            continue;
        }
        const auto& s = strokes[i];
        e.geometry.Offset({s.centerInset, s.centerInset});
        e.geometry.Size({(std::max)(1.f, w - 2.f * s.centerInset), (std::max)(1.f, h - 2.f * s.centerInset)});
        e.geometry.CornerRadius({s.cornerRadius, s.cornerRadius});
        e.shape.StrokeThickness(s.width);
    }
    edgeVisual_.IsVisible(count > 0u);
}

void CompanionDriverBase::releaseEdge() noexcept {
    bevelVisual_ = nullptr;
    bevelHeight_ = nullptr;
    for (float& k : bevelKey_) k = -1.f;
    for (float& k : bevelLightKey_) k = -1.f;
    edgeShapes_.clear();
    edgeVisual_ = nullptr;
    edgeStopsTheme_ = -1;
    edgeStopsIntensity_ = -1.f;
    edgeLightAngle_ = -1.f;
    edgeLayoutValid_ = false;
}

} // namespace dk::material::detail
