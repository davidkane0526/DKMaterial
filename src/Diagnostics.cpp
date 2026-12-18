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
