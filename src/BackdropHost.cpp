#include "MaterialInternal.h"
#include <commctrl.h>
#include <algorithm>

namespace dk::material::detail {

namespace {
constexpr wchar_t kBackdropHostClass[] = L"DKMaterial.BackdropHost";
constexpr UINT_PTR kTrackingSubclassId = 0xD4582;

LRESULT CALLBACK backdropHostWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

HRESULT registerBackdropHostClass() noexcept {
    static bool registered = false;
    if (registered) return S_OK;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = backdropHostWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kBackdropHostClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    registered = true;
    return S_OK;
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
        } else if (msg == WM_WINDOWPOSCHANGED || msg == WM_SIZE ||
                   msg == WM_ACTIVATE || msg == WM_ACTIVATEAPP) {
            if (self->onSync_) {
                self->onSync_(self->ctx_);
            }
        }
    }
    return DefSubclassProc(window, msg, wp, lp);
}

HRESULT BackdropHost::attach(
    HWND ownerHwnd,
    bool manageDwmChrome,
    bool isPopup,
    bool isMainPanel,
    void* callbackCtx,
    SyncCallback onSync,
    VisibleCallback onVisible) noexcept {
    detach();
    if (!ownerHwnd || !IsWindow(ownerHwnd)) {
        return E_INVALIDARG;
    }

    HRESULT hr = registerBackdropHostClass();
    if (FAILED(hr)) return hr;

    RECT wr{};
    if (!getVisibleWindowRect(ownerHwnd, wr)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    const DWORD exStyle =
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
        WS_EX_LAYERED | WS_EX_TRANSPARENT |
        ((GetWindowLongPtrW(ownerHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) ? WS_EX_TOPMOST : 0);

    HWND host = CreateWindowExW(
        exStyle,
        kBackdropHostClass,
        L"DKMaterial Backdrop",
        WS_POPUP,
        wr.left,
        wr.top,
        (std::max)(1L, wr.right - wr.left),
        (std::max)(1L, wr.bottom - wr.top),
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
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
    manageChrome_ = manageDwmChrome;
    isPopup_ = isPopup;
    isMainPanel_ = isMainPanel;
    ctx_ = callbackCtx;
    onSync_ = onSync;
    onVisible_ = onVisible;
    visibleFlag_ = false;
    shown_ = false;
    chromeConfigured_ = false;

    if (!SetWindowSubclass(owner_, subclassProc, kTrackingSubclassId, reinterpret_cast<DWORD_PTR>(this))) {
        detach();
        return E_FAIL;
    }
    tracking_ = true;
    return S_OK;
}

void BackdropHost::configureChromeIfNeeded(
    bool manageDwmChrome, bool isPopup, bool isMainPanel, bool disableOwnerChrome) noexcept {
    if (chromeConfigured_ || !manageDwmChrome || !owner_ || !host_) return;
    if (!isPopup && !isMainPanel && !disableOwnerChrome) return;

    const bool hasNativeCaption = (GetWindowLongPtrW(owner_, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
    const bool overrideOwnerFrame = isPopup || disableOwnerChrome || !hasNativeCaption;

    DWORD noCorner = 1;
    DWORD border = 0xFFFFFFFEu;
    DwmSetWindowAttribute(host_, 33, &noCorner, sizeof(noCorner));
    DwmSetWindowAttribute(host_, 34, &border, sizeof(border));
    if (overrideOwnerFrame) {
        DwmSetWindowAttribute(owner_, 33, &noCorner, sizeof(noCorner));
        DwmSetWindowAttribute(owner_, 34, &border, sizeof(border));
    }

    DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
    if (isPopup || disableOwnerChrome) {
        DwmSetWindowAttribute(owner_, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    }
    DwmSetWindowAttribute(host_, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    disableOwnerChrome_ = overrideOwnerFrame;
    chromeConfigured_ = true;
}

void BackdropHost::setVisible(bool visible) noexcept {
    visibleFlag_ = visible;
    if (!host_ || !IsWindow(host_)) return;
    if (!visible) {
        if (shown_ || IsWindowVisible(host_)) {
            ShowWindow(host_, SW_HIDE);
        }
        shown_ = false;
        if (onVisible_) {
            onVisible_(ctx_, false);
        }
        return;
    }
    if (onVisible_) {
        onVisible_(ctx_, true);
    }
    if (onSync_) {
        onSync_(ctx_);
    }
}

void BackdropHost::updatePosition(int paddingPx, bool allowShow) noexcept {
    if (syncing_ || !host_ || !owner_ || !IsWindow(owner_) || !IsWindow(host_)) return;
    if (!visibleFlag_ || !allowShow || !IsWindowVisible(owner_) || IsIconic(owner_)) {
        if (shown_) {
            ShowWindow(host_, SW_HIDE);
            shown_ = false;
        }
        return;
    }

    struct Guard {
        bool& f;
        explicit Guard(bool& v) : f(v) { f = true; }
        ~Guard() { f = false; }
    } guard(syncing_);

    RECT wr{};
    if (!getVisibleWindowRect(owner_, wr) || wr.right <= wr.left || wr.bottom <= wr.top) return;

    const int pad = paddingPx > 0 ? paddingPx : 0;
    const RECT targetRect{
        wr.left - pad,
        wr.top - pad,
        wr.right + pad,
        wr.bottom + pad,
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
    if (tracking_ && owner_ && IsWindow(owner_)) {
        RemoveWindowSubclass(owner_, subclassProc, kTrackingSubclassId);
    }
    tracking_ = false;
    visibleFlag_ = false;
    shown_ = false;
    if (host_ && IsWindow(host_)) {
        ShowWindow(host_, SW_HIDE);
    }
    if (chromeConfigured_ && owner_ && IsWindow(owner_)) {
        if (disableOwnerChrome_) {
            if (isPopup_ || !((GetWindowLongPtrW(owner_, GWL_STYLE) & WS_CAPTION) == WS_CAPTION)) {
                DWMNCRENDERINGPOLICY policy = DWMNCRP_USEWINDOWSTYLE;
                DwmSetWindowAttribute(owner_, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
            }
            DWORD corner = 2;
            DWORD border = 0xFFFFFFFFu;
            DwmSetWindowAttribute(owner_, 33, &corner, sizeof(corner));
            DwmSetWindowAttribute(owner_, 34, &border, sizeof(border));
        }
    }
    chromeConfigured_ = false;
    disableOwnerChrome_ = false;
    if (host_ && IsWindow(host_)) {
        DestroyWindow(host_);
    }
    host_ = nullptr;
    owner_ = nullptr;
    ctx_ = nullptr;
    onSync_ = nullptr;
    onVisible_ = nullptr;
}

} // namespace dk::material::detail
