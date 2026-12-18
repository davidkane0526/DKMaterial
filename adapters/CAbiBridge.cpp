#include "../include/DKMaterial/MaterialABI.h"
#include "../src/MaterialInternal.h"
#include <cstddef>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace {

using namespace dk::material;

// Verify binary layout stability across C11 and C++20 ABI consumers.
static_assert(sizeof(GlassParamsV1) == 52, "Unexpected GlassParamsV1 size");
static_assert(offsetof(GlassParamsV1, blendPolicy) == 48, "Unexpected GlassParamsV1 alignment");
static_assert(sizeof(ControlShapeV1) == 24, "Unexpected ControlShapeV1 size");
static_assert(sizeof(MaterialResult) == 20, "Unexpected MaterialResult size");
static_assert(sizeof(DkmCapabilitiesV1) == 28, "Unexpected DkmCapabilitiesV1 size");

std::mutex g_abiMutex;
std::unordered_map<std::uintptr_t, std::unique_ptr<MaterialSession>> g_abiSessions;

bool validParams(const DkmGlassParamsV1* params) noexcept {
    return params &&
           params->structSize == sizeof(DkmGlassParamsV1) &&
           params->abiVersion == DKM_ABI_VERSION_1;
}

bool validRole(uint32_t role) noexcept {
    return role <= static_cast<uint32_t>(SurfaceRole::Other);
}

bool validKind(uint32_t kind) noexcept {
    return kind <= static_cast<uint32_t>(MaterialKind::PersistentAcrylic);
}

void pruneDeadSessionsLocked() noexcept {
    for (auto it = g_abiSessions.begin(); it != g_abiSessions.end(); ) {
        if (!IsWindow(reinterpret_cast<HWND>(it->first))) {
            it->second->detach();
            it = g_abiSessions.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace

extern "C" {

DKM_API uint32_t DKM_CALL dkm_abi_version(void) noexcept {
    return DKM_ABI_VERSION_1;
}

DKM_API int32_t DKM_CALL dkm_query_capabilities_v1(DkmCapabilitiesV1* outCaps) noexcept {
    try {
        if (!outCaps || outCaps->structSize != sizeof(DkmCapabilitiesV1)) {
            detail::setLastError(E_INVALIDARG);
            return E_INVALIDARG;
        }
        const CapabilitiesSnapshot snap = queryCapabilities();
        outCaps->structSize = sizeof(DkmCapabilitiesV1);
        outCaps->abiVersion = DKM_ABI_VERSION_1;
        outCaps->osMajor = snap.osMajor;
        outCaps->osMinor = snap.osMinor;
        outCaps->osBuild = snap.osBuild;
        outCaps->dwmCompositionEnabled = snap.dwmCompositionEnabled ? 1u : 0u;
        outCaps->transparencyEnabled = snap.transparencyEnabled ? 1u : 0u;
        outCaps->highContrastEnabled = snap.highContrastEnabled ? 1u : 0u;
        outCaps->screenReaderActive = snap.screenReaderActive ? 1u : 0u;
        outCaps->remoteSession = snap.remoteSession ? 1u : 0u;
        outCaps->systemBackdropSupported = snap.systemBackdropSupported ? 1u : 0u;
        outCaps->backdropAllowed = snap.backdropAllowed ? 1u : 0u;
        outCaps->reserved = 0u;
        return S_OK;
    } catch (...) {
        detail::setLastError(E_UNEXPECTED);
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_attach_v1(
    uintptr_t hwnd,
    uint32_t role,
    uint32_t kind,
    const DkmGlassParamsV1* params) noexcept {
    try {
        if (!hwnd || !IsWindow(reinterpret_cast<HWND>(hwnd)) || !validRole(role) || !validKind(kind) || !validParams(params)) {
            detail::setLastError(E_INVALIDARG);
            return E_INVALIDARG;
        }
        std::lock_guard<std::mutex> lock(g_abiMutex);
        pruneDeadSessionsLocked();
        auto it = g_abiSessions.find(hwnd);
        if (it != g_abiSessions.end()) {
            const MaterialResult cur = it->second->queryResult();
            if (cur.requested == static_cast<MaterialKind>(kind)) {
                if (it->second->update(*params)) {
                    it->second->sync();
                    return S_OK;
                }
                return it->second->lastHResult();
            }
            it->second->detach();
            g_abiSessions.erase(it);
        }

        auto session = std::make_unique<MaterialSession>();
        EngineOptions opts{};
        opts.acrylicStrategy = DesktopAcrylicStrategy::CalibratedComposition;
        if (!session->attach(hwnd, static_cast<SurfaceRole>(role), static_cast<MaterialKind>(kind), *params, opts)) {
            return session->lastHResult() ? session->lastHResult() : E_FAIL;
        }
        g_abiSessions.emplace(hwnd, std::move(session));
        return S_OK;
    } catch (...) {
        const HRESULT hr = E_UNEXPECTED;
        detail::setLastError(hr);
        return hr;
    }
}

DKM_API int32_t DKM_CALL dkm_update_v1(uintptr_t hwnd, const DkmGlassParamsV1* params) noexcept {
    try {
        if (!hwnd || !validParams(params)) {
            detail::setLastError(E_INVALIDARG);
            return E_INVALIDARG;
        }
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) {
            detail::setLastError(E_HANDLE);
            return E_HANDLE;
        }
        return it->second->update(*params) ? S_OK : it->second->lastHResult();
    } catch (...) {
        detail::setLastError(E_UNEXPECTED);
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_set_visible(uintptr_t hwnd, int32_t visible) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) return E_HANDLE;
        it->second->setVisible(visible != 0);
        return S_OK;
    } catch (...) {
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_set_opacity(uintptr_t hwnd, float opacity) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) return E_HANDLE;
        it->second->setOpacity(opacity);
        return S_OK;
    } catch (...) {
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_set_bubble_beak(uintptr_t hwnd, float beakHeightDip, int32_t direction) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) return E_HANDLE;
        return it->second->setBubbleBeak(beakHeightDip, direction) ? S_OK : E_FAIL;
    } catch (...) {
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_resize(uintptr_t hwnd, uint32_t widthPx, uint32_t heightPx, float dpi) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) return E_HANDLE;
        it->second->resize(widthPx, heightPx, dpi);
        return S_OK;
    } catch (...) {
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_sync(uintptr_t hwnd) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) return E_HANDLE;
        it->second->sync();
        return S_OK;
    } catch (...) {
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_paint_control_v1(
    uintptr_t hwnd,
    uintptr_t childHwnd,
    const DkmControlShapeV1* shapes,
    size_t count) noexcept {
    try {
        if (!hwnd || !childHwnd) {
            detail::setLastError(E_INVALIDARG);
            return E_INVALIDARG;
        }
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) {
            detail::setLastError(E_HANDLE);
            return E_HANDLE;
        }
        return it->second->paintControl(childHwnd, shapes, count) ? S_OK : E_FAIL;
    } catch (...) {
        detail::setLastError(E_UNEXPECTED);
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_remove_control(uintptr_t hwnd, uintptr_t childHwnd) noexcept {
    try {
        if (!hwnd || !childHwnd) return E_INVALIDARG;
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) return E_HANDLE;
        it->second->removeControl(childHwnd);
        return S_OK;
    } catch (...) {
        return E_UNEXPECTED;
    }
}

DKM_API void DKM_CALL dkm_detach(uintptr_t hwnd) noexcept {
    try {
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it != g_abiSessions.end()) {
            it->second->detach();
            g_abiSessions.erase(it);
        }
        pruneDeadSessionsLocked();
    } catch (...) {
    }
}

DKM_API int32_t DKM_CALL dkm_query_result_v1(uintptr_t hwnd, DkmMaterialResult* outResult) noexcept {
    try {
        if (!outResult) return E_POINTER;
        std::lock_guard<std::mutex> lock(g_abiMutex);
        auto it = g_abiSessions.find(hwnd);
        if (it == g_abiSessions.end()) return E_HANDLE;
        *outResult = it->second->queryResult();
        return S_OK;
    } catch (...) {
        return E_UNEXPECTED;
    }
}

DKM_API int32_t DKM_CALL dkm_last_error(void) noexcept {
    return static_cast<int32_t>(detail::getLastError());
}

} // extern "C"
