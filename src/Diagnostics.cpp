#include "MaterialInternal.h"

namespace dk::material::detail {

namespace {
thread_local HRESULT g_lastHr = S_OK;
}

void setLastError(HRESULT hr) noexcept {
    g_lastHr = hr;
}

HRESULT getLastError() noexcept {
    return g_lastHr;
}

bool getVisibleWindowRect(HWND hwnd, RECT& outRect) noexcept {
    outRect = RECT{};
    if (!hwnd || !IsWindow(hwnd)) {
        return false;
    }
    RECT extended{};
    if (SUCCEEDED(DwmGetWindowAttribute(
            hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &extended, sizeof(extended))) &&
        extended.right > extended.left && extended.bottom > extended.top) {
        outRect = extended;
        return true;
    }
    return GetWindowRect(hwnd, &outRect) != FALSE;
}

HRESULT ensureDispatcherQueue() noexcept {
    try {
        if (sys::DispatcherQueue::GetForCurrentThread()) {
            return S_OK;
        }
        static thread_local sys::DispatcherQueueController controller{nullptr};
        DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
        const HRESULT hr = CreateDispatcherQueueController(
            options,
            reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(controller)));
        return hr;
    } catch (...) {
        return winrt::to_hresult();
    }
}

comp::Compositor sharedThreadCompositor() {
    static thread_local comp::Compositor compositor{nullptr};
    if (!compositor) {
        compositor = comp::Compositor();
    }
    return compositor;
}

} // namespace dk::material::detail
