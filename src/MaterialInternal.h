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

// Companion click-through host window + subclass tracking
class BackdropHost {
public:
    using SyncCallback = void(*)(void* context) noexcept;
    using VisibleCallback = void(*)(void* context, bool visible) noexcept;

    BackdropHost() noexcept = default;
    ~BackdropHost() noexcept;

    BackdropHost(const BackdropHost&) = delete;
    BackdropHost& operator=(const BackdropHost&) = delete;

    HRESULT attach(HWND ownerHwnd,
                   bool manageDwmChrome,
                   bool isPopup,
                   bool isMainPanel,
                   void* callbackCtx,
                   SyncCallback onSync,
                   VisibleCallback onVisible) noexcept;

    void configureChromeIfNeeded(
        bool manageDwmChrome, bool isPopup, bool isMainPanel, bool disableOwnerChrome = false) noexcept;
    void setVisible(bool visible) noexcept;
    void updatePosition(int paddingPx, bool allowShow) noexcept;
    void detach() noexcept;

    HWND owner() const noexcept { return owner_; }
    HWND host() const noexcept { return host_; }
    bool isVisibleFlag() const noexcept { return visibleFlag_; }

private:
    static LRESULT CALLBACK subclassProc(
        HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref);

    HWND owner_ = nullptr;
    HWND host_ = nullptr;
    bool tracking_ = false;
    bool visibleFlag_ = false;
    bool shown_ = false;
    bool syncing_ = false;
    bool chromeConfigured_ = false;
    bool manageChrome_ = false;
    bool isPopup_ = false;
    bool isMainPanel_ = false;
    bool disableOwnerChrome_ = false;
    void* ctx_ = nullptr;
    SyncCallback onSync_ = nullptr;
    VisibleCallback onVisible_ = nullptr;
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
bool hasActiveHost(HWND hwnd) noexcept;

} // namespace dk::material::detail
