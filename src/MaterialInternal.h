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
#include <d2d1.h>
#include <d2d1effects.h>
#include <d2d1_1.h>
#include <d2d1effects_2.h>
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

// Bubble / rounded-rect & hollow-ring geometry sources
winrt::Windows::Graphics::IGeometrySource2D makeBubbleGeometrySource(
    float w, float h, float radius, float beakH, int beakDir, float scale);

winrt::Windows::Graphics::IGeometrySource2D makeHollowRingGeometrySource(
    float hostW, float hostH, float pad, float w, float h,
    float radius, float beakH, int beakDir, float scale);

// Shadow helper (zero overhead when shadowStrength <= 0)
struct ShadowLayerState {
    comp::ContainerVisual layer{nullptr};
    comp::CompositionPathGeometry ringGeo{nullptr};
    comp::CompositionGeometricClip ringClip{nullptr};
    comp::SpriteVisual visual{nullptr};
    comp::DropShadow dropShadow{nullptr};

    void initialize(comp::Compositor const& compositor, comp::ContainerVisual const& root);
    void updateLayout(float hostW, float hostH, float padF, float w, float h,
                      float radius, float beakPx, int beakDir, float scale, float strength);
    void applyStrength(float scale, float strength);
    void reset() noexcept;
};

// Sets a bool for the lifetime of the scope (re-entrancy guard).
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

    HRESULT attach(HWND ownerHwnd, const RECT& initialRect, void* callbackCtx, SyncCallback onSync) noexcept;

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
};

std::unique_ptr<IBackendDriver> createCompositionGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, HRESULT& outHr, int& outStage) noexcept;

std::unique_ptr<IBackendDriver> createOpticalGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, HRESULT& outHr, int& outStage) noexcept;

std::unique_ptr<IBackendDriver> createSystemBackdropDriver(
    HWND hwnd, SurfaceRole role, MaterialKind kind, const GlassParamsV1& params,
    const EngineOptions& options, Backend& outActualBackend,
    FallbackReason& outFallback, HRESULT& outHr) noexcept;

// Win32 host registry preventing duplicate engines on the same HWND
bool registerActiveHost(HWND hwnd, void* token) noexcept;
void unregisterActiveHost(HWND hwnd, void* token) noexcept;

} // namespace dk::material::detail
