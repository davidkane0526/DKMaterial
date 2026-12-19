#include "MaterialInternal.h"
#include <commctrl.h>
#include <algorithm>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace dk::material::detail {

namespace {
constexpr wchar_t kBackdropHostClass[] = L"DKMaterial.BackdropHost";
constexpr UINT_PTR kTrackingSubclassId = 0xD4582;

// The class is registered with this module's own HINSTANCE (not the exe's), so a
// process that loads DKMaterial twice (static lib + DLL, or two plugins) gets one
// class per module and never runs another module's window procedure.
HINSTANCE moduleInstance() noexcept {
    return reinterpret_cast<HINSTANCE>(&__ImageBase);
}

LRESULT CALLBACK backdropHostWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

HRESULT registerBackdropHostClass() noexcept {
    // Function-local static initialisation is thread-safe.
    static const HRESULT result = []() noexcept -> HRESULT {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = backdropHostWndProc;
        wc.hInstance = moduleInstance();
        wc.lpszClassName = kBackdropHostClass;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return HRESULT_FROM_WIN32(GetLastError());
        }
        return S_OK;
    }();
    return result;
}

void setDwordAttribute(HWND hwnd, DWORD attribute, DWORD value) noexcept {
    DwmSetWindowAttribute(hwnd, attribute, &value, sizeof(value));
}
} // namespace

BackdropHost::~BackdropHost() noexcept {
    detach();
}

LRESULT CALLBACK BackdropHost::subclassProc(
    HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    auto* self = reinterpret_cast<BackdropHost*>(ref);
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(window, subclassProc, id);
        if (self) {
            self->tracking_ = false;
            self->setVisible(false);
        }
    } else if (self) {
        if (msg == WM_SHOWWINDOW) {
            self->setVisible(wp != 0);
        } else if (msg == WM_WINDOWPOSCHANGED || msg == WM_ACTIVATE || msg == WM_ACTIVATEAPP) {
            // WM_SIZE is not tracked: DefWindowProc derives it from WM_WINDOWPOSCHANGED,
            // which already carries the new rectangle, so tracking both synced twice.
            if (self->onSync_) {
                self->onSync_(self->ctx_);
            }
        }
    }
    return DefSubclassProc(window, msg, wp, lp);
}

HRESULT BackdropHost::attach(
    HWND ownerHwnd, const RECT& initialRect, void* callbackCtx, SyncCallback onSync,
    bool createWindow) noexcept {
    detach();
    if (!ownerHwnd || !IsWindow(ownerHwnd)) {
        return E_INVALIDARG;
    }
    if (!createWindow) {
        owner_ = ownerHwnd;
        ctx_ = callbackCtx;
        onSync_ = onSync;
        visibleFlag_ = false;
        if (!SetWindowSubclass(owner_, subclassProc, kTrackingSubclassId, reinterpret_cast<DWORD_PTR>(this))) {
            detach();
            return E_FAIL;
        }
        tracking_ = true;
        return S_OK;
    }

    HRESULT hr = registerBackdropHostClass();
    if (FAILED(hr)) return hr;

    const DWORD exStyle =
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
        WS_EX_LAYERED | WS_EX_TRANSPARENT |
        ((GetWindowLongPtrW(ownerHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) ? WS_EX_TOPMOST : 0);

    HWND host = CreateWindowExW(
        exStyle,
        kBackdropHostClass,
        L"DKMaterial Backdrop",
        WS_POPUP,
        initialRect.left,
        initialRect.top,
        (std::max)(1L, initialRect.right - initialRect.left),
        (std::max)(1L, initialRect.bottom - initialRect.top),
        nullptr,
        nullptr,
        moduleInstance(),
        nullptr);
    if (!host) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    if (!SetLayeredWindowAttributes(host, 0, 255, LWA_ALPHA)) {
        const HRESULT err = HRESULT_FROM_WIN32(GetLastError());
        DestroyWindow(host);
        return err;
    }

    owner_ = ownerHwnd;
    host_ = host;
    ctx_ = callbackCtx;
    onSync_ = onSync;
    visibleFlag_ = false;
    shown_ = false;
    chromeConfigured_ = false;
    hostAffinity_ = WDA_NONE;

    if (!SetWindowSubclass(owner_, subclassProc, kTrackingSubclassId, reinterpret_cast<DWORD_PTR>(this))) {
        detach();
        return E_FAIL;
    }
    tracking_ = true;

    // The open / restore / minimise animations only scale the owner, while the glass
    // behind it is already full size, so the two read as separate layers. Turn the
    // owner's DWM transitions off while it carries companion glass.
    const BOOL disable = TRUE;
    ownerTransitionsDisabled_ = SUCCEEDED(DwmSetWindowAttribute(
        owner_, dwm::kTransitionsForceDisabled, &disable, sizeof(disable)));
    syncDisplayAffinity();
    return S_OK;
}

void BackdropHost::configureChromeIfNeeded(
    bool manageDwmChrome, bool isPopup, bool isMainPanel,
    bool disableOwnerChrome, bool allowOwnerOverride) noexcept {
    if (chromeConfigured_ || !manageDwmChrome || !owner_ || !host_) return;
    if (!isPopup && !isMainPanel && !disableOwnerChrome) return;

    const bool hasNativeCaption = (GetWindowLongPtrW(owner_, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
    const bool overrideOwnerFrame =
        allowOwnerOverride && (isPopup || disableOwnerChrome || !hasNativeCaption);

    setDwordAttribute(host_, dwm::kWindowCornerPreference, dwm::kCornerDoNotRound);
    setDwordAttribute(host_, dwm::kBorderColor, dwm::kColorNone);
    if (overrideOwnerFrame) {
        setDwordAttribute(owner_, dwm::kWindowCornerPreference, dwm::kCornerDoNotRound);
        setDwordAttribute(owner_, dwm::kBorderColor, dwm::kColorNone);
    }

    DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
    ownerPopupPolicy_ = overrideOwnerFrame && (isPopup || disableOwnerChrome);
    if (ownerPopupPolicy_) {
        DwmSetWindowAttribute(owner_, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    }
    DwmSetWindowAttribute(host_, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    ownerChromeOverridden_ = overrideOwnerFrame;
    chromeConfigured_ = true;
}

void BackdropHost::setVisible(bool visible) noexcept {
    visibleFlag_ = visible;
    if (!owner_) return;
    if (!visible) {
        hide();
        // Without a companion window the driver hides its own visuals in sync().
        if (!host_ && onSync_) onSync_(ctx_);
        return;
    }
    if (onSync_) {
        onSync_(ctx_);
    }
}

void BackdropHost::hide() noexcept {
    if (!host_ || !IsWindow(host_)) return;
    if (shown_ || IsWindowVisible(host_)) {
        ShowWindow(host_, SW_HIDE);
    }
    shown_ = false;
}

void BackdropHost::syncDisplayAffinity() noexcept {
    // Mirror SetWindowDisplayAffinity (e.g. WDA_EXCLUDEFROMCAPTURE) from the owner so
    // the glass disappears from screenshots together with the window it belongs to.
    DWORD affinity = WDA_NONE;
    if (!owner_ || !host_ || !GetWindowDisplayAffinity(owner_, &affinity)) return;
    if (affinity != hostAffinity_ && SetWindowDisplayAffinity(host_, affinity)) {
        hostAffinity_ = affinity;
    }
}

void BackdropHost::updatePosition(const RECT& bodyRect, int paddingPx, bool allowShow) noexcept {
    if (syncing_ || !host_ || !owner_ || !IsWindow(owner_) || !IsWindow(host_)) return;
    if (!visibleFlag_ || !allowShow || !IsWindowVisible(owner_) || IsIconic(owner_)) {
        hide();
        return;
    }
    if (bodyRect.right <= bodyRect.left || bodyRect.bottom <= bodyRect.top) return;

    ScopedFlag guard(syncing_);
    syncDisplayAffinity();

    const int pad = paddingPx > 0 ? paddingPx : 0;
    const RECT targetRect{
        bodyRect.left - pad,
        bodyRect.top - pad,
        bodyRect.right + pad,
        bodyRect.bottom + pad,
    };

    const bool topmost = (GetWindowLongPtrW(owner_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    const bool hostTopmost = (GetWindowLongPtrW(host_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (topmost != hostTopmost) {
        SetWindowPos(
            host_,
            topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
            0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    RECT actual{};
    if (!shown_ || !IsWindowVisible(host_) || !GetWindowRect(host_, &actual) ||
        !EqualRect(&targetRect, &actual) || GetWindow(owner_, GW_HWNDNEXT) != host_) {
        if (SetWindowPos(
                host_,
                owner_,
                targetRect.left,
                targetRect.top,
                targetRect.right - targetRect.left,
                targetRect.bottom - targetRect.top,
                SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW)) {
            shown_ = true;
        }
    }
}

void BackdropHost::detach() noexcept {
    const bool ownerAlive = owner_ && IsWindow(owner_);
    if (tracking_ && ownerAlive) {
        RemoveWindowSubclass(owner_, subclassProc, kTrackingSubclassId);
    }
    tracking_ = false;
    visibleFlag_ = false;
    hide();
    if (ownerAlive) {
        if (chromeConfigured_ && ownerChromeOverridden_) {
            if (ownerPopupPolicy_ || (GetWindowLongPtrW(owner_, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) {
                DWMNCRENDERINGPOLICY policy = DWMNCRP_USEWINDOWSTYLE;
                DwmSetWindowAttribute(owner_, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
            }
            // Hand the corner choice back to the system (as SystemBackdrop does),
            // instead of forcing round corners on windows that never had them.
            setDwordAttribute(owner_, dwm::kWindowCornerPreference, dwm::kCornerDefault);
            setDwordAttribute(owner_, dwm::kBorderColor, dwm::kColorDefault);
        }
        if (ownerTransitionsDisabled_) {
            const BOOL enable = FALSE;
            DwmSetWindowAttribute(owner_, dwm::kTransitionsForceDisabled, &enable, sizeof(enable));
        }
    }
    chromeConfigured_ = false;
    ownerChromeOverridden_ = false;
    ownerPopupPolicy_ = false;
    ownerTransitionsDisabled_ = false;
    if (host_ && IsWindow(host_)) {
        DestroyWindow(host_);
    }
    host_ = nullptr;
    owner_ = nullptr;
    ctx_ = nullptr;
    onSync_ = nullptr;
    hostAffinity_ = WDA_NONE;
}

} // namespace dk::material::detail
