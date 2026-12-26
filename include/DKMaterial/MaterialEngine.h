#pragma once
#include "MaterialParameters.h"
#include "MaterialCapabilities.h"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace dk::material {

enum class DesktopAcrylicStrategy : std::uint32_t {
    DwmTransient = 0,
    CalibratedComposition = 1
};

struct EngineOptions {
    DesktopAcrylicStrategy acrylicStrategy = DesktopAcrylicStrategy::CalibratedComposition;
    bool manageDwmFrame = true;
};

// Parameters `kind` uses on its primary backend (before any fallback). Use it to build
// a settings UI before attaching; MaterialSession::paramSpec() reports the backend that
// actually attached (a Mica fallback to accent blur, for example, uses colour and tint).
MaterialParamSpecV1 materialParamSpec(
    MaterialKind kind,
    DesktopAcrylicStrategy acrylicStrategy = DesktopAcrylicStrategy::CalibratedComposition) noexcept;

// Edge parameters `kind` reads on its primary backend (before any fallback).
GlassEdgeSpecV1 glassEdgeSpec(
    MaterialKind kind,
    DesktopAcrylicStrategy acrylicStrategy = DesktopAcrylicStrategy::CalibratedComposition) noexcept;

class MaterialSession {
public:
    MaterialSession() noexcept;
    ~MaterialSession() noexcept;

    MaterialSession(const MaterialSession&) = delete;
    MaterialSession& operator=(const MaterialSession&) = delete;
    MaterialSession(MaterialSession&&) noexcept;
    MaterialSession& operator=(MaterialSession&&) noexcept;

    bool attach(std::uintptr_t hwnd,
                SurfaceRole role,
                MaterialKind kind,
                const GlassParamsV1& params,
                const EngineOptions& options = {}) noexcept;

    bool update(const GlassParamsV1& params) noexcept;
    void setVisible(bool visible) noexcept;
    void setOpacity(float opacity) noexcept;
    bool setBubbleBeak(float beakHeightDip, std::int32_t direction) noexcept;
    // Requests a relayout. The engine always measures the owner window itself
    // (window or client rectangle plus GetDpiForWindow); the arguments are kept
    // for compatibility and only an all-zero size is ignored.
    void resize(std::uint32_t widthPx, std::uint32_t heightPx, float dpi) noexcept;
    void sync() noexcept;
    // False while the compositor is still compiling effects for this glass: until then it
    // draws nothing, so a window shown now appears without its material first. Compiling
    // happens asynchronously after attach() / setGlassStyle() / setGlassEdge() and its result
    // arrives through the thread's message loop, so keep pumping messages while waiting, and
    // give up after a short time. Always true for backends without effects (DWM, solid).
    bool ready() const noexcept;
    void detach() noexcept;

    bool paintControl(std::uintptr_t childHwnd,
                      const ControlShapeV1* shapes,
                      std::size_t count) noexcept;
    void removeControl(std::uintptr_t childHwnd) noexcept;

    // Glass edge ("thickness", 1.2.0+). The value belongs to the session: it is kept
    // across attach() / detach() and re-applied to every backend this session attaches.
    // Returns false (lastHResult E_NOTIMPL) when the attached backend draws no edge;
    // the value is still kept. A light-angle-only change just moves the gradients, so it
    // is cheap enough to animate.
    bool setGlassEdge(const GlassEdgeV1& edge) noexcept;
    // Back to defaultGlassEdge(kind()).
    void resetGlassEdge() noexcept;
    // Edge in use (normalised): the value from setGlassEdge(), else the default for kind().
    GlassEdgeV1 glassEdge() const noexcept;
    bool hasCustomGlassEdge() const noexcept;
    // Edge parameters the attached backend reads (supported == 0 when it draws none).
    GlassEdgeSpecV1 glassEdgeSpec() const noexcept;

    // Elevation (1.4.0+): outline and shadow, see ElevationV1. Kept across attach() /
    // detach() like the edge. An elevation set here replaces shadowStrength; without one,
    // shadowStrength > 0 replaces only the shadow of the default elevation. ElevationV1{}
    // turns both off. Returns false (lastHResult E_NOTIMPL) when the attached backend has
    // none (paramSpec() without kParamElevation); the value is still kept.
    bool setElevation(const ElevationV1& elevation) noexcept;
    // Back to defaultElevation(kind(), role(), theme).
    void resetElevation() noexcept;
    ElevationV1 elevation() const noexcept;
    bool hasCustomElevation() const noexcept;

    // Glass tone (1.2.0+): light floor / dark ceiling of modes 3 and 8. Kept by the session
    // like the edge. Returns false (lastHResult E_NOTIMPL) when the attached backend has no
    // tone (paramSpec() without kParamGlassTone); the value is still kept. GlassToneV1{}
    // turns it off. Changing the values while the theme's curve is on only updates effect
    // properties; turning it on or off (also by a theme change) rebuilds the glass brush.
    bool setGlassTone(const GlassToneV1& tone) noexcept;
    GlassToneV1 glassTone() const noexcept;

    // Glass style (1.3 preview, C++ only for now): see GlassStyleV1. Kept across
    // attach() / detach() like the edge and tone. clearGlassStyle() goes back to the
    // GlassParamsV1 look. glassStylePath(): 0 = not drawn, 1 = soft curve on a second
    // backdrop sample, 2 = linear fallback (one sample, the WinUI luminosity blend).
    bool setGlassStyle(const GlassStyleV1& style) noexcept;
    bool clearGlassStyle() noexcept;
    bool hasGlassStyle() const noexcept;
    GlassStyleV1 glassStyle() const noexcept;
    std::uint32_t glassStylePath() const noexcept;

    bool active() const noexcept;
    SurfaceRole role() const noexcept;
    MaterialKind kind() const noexcept;
    // Companion backends (CompositionGlass / OpticalGlass) are bound to the thread that
    // attached them, which must also own the window. Calls from any other thread are
    // ignored and record RPC_E_WRONG_THREAD. Other backends can be driven from any thread.
    bool callableFromCurrentThread() const noexcept;
    bool refracting() const noexcept;
    MaterialResult queryResult() const noexcept;
    // Parameters the attached backend reads; supported == 0 when nothing is attached.
    MaterialParamSpecV1 paramSpec() const noexcept;
    std::uintptr_t hostHwnd() const noexcept;
    std::uintptr_t generation() const noexcept;
    int32_t lastHResult() const noexcept;
    int lastStage() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Optional policy helpers aligned with popup material contrast rules.
constexpr MaterialKind resolvePopupMaterialKind(bool enabled, std::uint32_t mode) noexcept {
    if (!enabled || mode == 0u || mode == 5u || mode > 8u) {
        return MaterialKind::Solid;
    }
    return MaterialKind::PersistentAcrylic;
}

constexpr unsigned resolvePopupOverlayAlpha(int opacityPercent, bool darkTheme) noexcept {
    const int floorVal = darkTheme ? 30 : 76;
    const int clamped = opacityPercent < floorVal ? floorVal : (opacityPercent > 85 ? 85 : opacityPercent);
    return static_cast<unsigned>(clamped * 255 + 50) / 100u;
}

} // namespace dk::material
