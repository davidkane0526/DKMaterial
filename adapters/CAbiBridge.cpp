#include "../include/DKMaterial/MaterialABI.h"
#include "../src/MaterialInternal.h"
#include <cstddef>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace {

using namespace dk::material;

// Verify binary layout stability across C11 and C++20 ABI consumers.
static_assert(sizeof(GlassParamsV1) == 52, "Unexpected GlassParamsV1 size");
static_assert(offsetof(GlassParamsV1, blendPolicy) == 48, "Unexpected GlassParamsV1 alignment");
static_assert(sizeof(ControlShapeV1) == 24, "Unexpected ControlShapeV1 size");
static_assert(sizeof(MaterialResult) == 20, "Unexpected MaterialResult size");
static_assert(sizeof(DkmCapabilitiesV1) == 28, "Unexpected DkmCapabilitiesV1 size");
static_assert(sizeof(ParamRangeV1) == 12, "Unexpected ParamRangeV1 size");
static_assert(sizeof(MaterialParamSpecV1) == 116, "Unexpected MaterialParamSpecV1 size");
static_assert(offsetof(MaterialParamSpecV1, blur) == 20, "Unexpected MaterialParamSpecV1 layout");
static_assert(static_cast<uint32_t>(kParamOpacity) == DKM_PARAM_OPACITY &&
              static_cast<uint32_t>(kParamGlassEdge) == DKM_PARAM_GLASS_EDGE,
              "MaterialParam / DkmMaterialParam mismatch");
static_assert(sizeof(GlassEdgeV1) == 24, "Unexpected GlassEdgeV1 size");
static_assert(offsetof(GlassEdgeV1, intensity) == 20, "Unexpected GlassEdgeV1 layout");
static_assert(sizeof(GlassEdgeSpecV1) == 68, "Unexpected GlassEdgeSpecV1 size");
static_assert(sizeof(GlassToneV1) == 20, "Unexpected GlassToneV1 size");
static_assert(offsetof(GlassToneV1, ceiling) == 12 && offsetof(GlassToneV1, exponent) == 16, "Unexpected GlassToneV1 layout");
static_assert(static_cast<uint32_t>(kParamGlassTone) == DKM_PARAM_GLASS_TONE, "Param bit mismatch");
static_assert(sizeof(ElevationV1) == 32 && offsetof(ElevationV1, flags) == 28, "Unexpected ElevationV1 layout");
static_assert(static_cast<uint32_t>(kParamElevation) == DKM_PARAM_ELEVATION, "Param bit mismatch");
static_assert(offsetof(GlassEdgeSpecV1, thickness) == 20, "Unexpected GlassEdgeSpecV1 layout");
static_assert(static_cast<uint32_t>(Backend::HostBackdrop) == DKM_BACKEND_HOST_BACKDROP &&
              static_cast<uint32_t>(Backend::SolidColor) == DKM_BACKEND_SOLID_COLOR,
              "Backend / DkmBackend mismatch");
static_assert(static_cast<uint32_t>(kGlassFlagPreferHostBackdrop) == DKM_GLASS_FLAG_PREFER_HOST_BACKDROP &&
              static_cast<uint32_t>(kGlassFlagSolidFallback) == DKM_GLASS_FLAG_SOLID_FALLBACK,
              "GlassFlags / DkmGlassFlags mismatch");

using SessionPtr = std::shared_ptr<MaterialSession>;

// The lock only guards the map. It is never held while DKMaterial talks to a window:
// attach/detach send messages synchronously (SetWindowPos, DestroyWindow, ...) and a
// host that calls dkm_* from WM_SIZE / WM_WINDOWPOSCHANGED would otherwise re-enter
// a locked std::mutex on the same thread.
std::mutex g_abiMutex;
std::unordered_map<std::uintptr_t, SessionPtr> g_abiSessions;

int32_t record(HRESULT hr) noexcept {
    detail::setLastError(hr);
    return static_cast<int32_t>(hr);
}

HRESULT failureOf(const MaterialSession& session) noexcept {
    const HRESULT hr = session.lastHResult();
    return FAILED(hr) ? hr : E_FAIL;
}

bool validParams(const DkmGlassParamsV1* params) noexcept {
    return params &&
           params->structSize == sizeof(DkmGlassParamsV1) &&
           params->abiVersion == DKM_ABI_VERSION_1;
}

bool validTone(const DkmGlassToneV1* tone) noexcept {
    return tone->structSize == sizeof(DkmGlassToneV1) && tone->abiVersion == DKM_ABI_VERSION_1;
}

bool validEdge(const DkmGlassEdgeV1* edge) noexcept {
    return edge->structSize == sizeof(DkmGlassEdgeV1) && edge->abiVersion == DKM_ABI_VERSION_1;
}

bool validRole(uint32_t role) noexcept {
    return role <= static_cast<uint32_t>(SurfaceRole::Other);
}

bool validKind(uint32_t kind) noexcept {
    return kind <= static_cast<uint32_t>(MaterialKind::PersistentAcrylic);
}

// Moves sessions whose window is gone into `out`. The caller holds the lock and
// detaches them after releasing it.
void collectDeadSessionsLocked(std::vector<SessionPtr>& out) {
    for (auto it = g_abiSessions.begin(); it != g_abiSessions.end(); ) {
        if (!IsWindow(reinterpret_cast<HWND>(it->first))) {
            out.push_back(std::move(it->second));
            it = g_abiSessions.erase(it);
        } else {
            ++it;
        }
    }
}

void detachAll(std::vector<SessionPtr>& sessions) noexcept {
    for (auto& session : sessions) {
        if (session) session->detach();
    }
    sessions.clear();
}

SessionPtr findSession(std::uintptr_t hwnd) {
    std::lock_guard<std::mutex> lock(g_abiMutex);
    auto it = g_abiSessions.find(hwnd);
    return it == g_abiSessions.end() ? nullptr : it->second;
}

// Looks the session up under the lock, then runs `fn` with the lock released.
// `fn` returns the HRESULT to report; every path records it for dkm_last_error().
template <class Fn>
int32_t withSession(std::uintptr_t hwnd, bool requireBoundThread, Fn&& fn) noexcept {
    try {
        const SessionPtr session = findSession(hwnd);
        if (!session) return record(E_HANDLE);
        if (requireBoundThread && !session->callableFromCurrentThread()) {
            return record(RPC_E_WRONG_THREAD);
        }
        return record(fn(*session));
    } catch (...) {
        return record(E_UNEXPECTED);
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
            return record(E_INVALIDARG);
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
        return record(S_OK);
    } catch (...) {
        return record(E_UNEXPECTED);
    }
}

DKM_API int32_t DKM_CALL dkm_attach_v1(
    uintptr_t hwnd,
    uint32_t role,
    uint32_t kind,
    const DkmGlassParamsV1* params) noexcept {
    try {
        if (!hwnd || !IsWindow(reinterpret_cast<HWND>(hwnd)) || !validRole(role) || !validKind(kind) || !validParams(params)) {
            return record(E_INVALIDARG);
        }
        const auto wantRole = static_cast<SurfaceRole>(role);
        const auto wantKind = static_cast<MaterialKind>(kind);

        std::vector<SessionPtr> dead;
        SessionPtr existing;
        {
            std::lock_guard<std::mutex> lock(g_abiMutex);
            collectDeadSessionsLocked(dead);
            auto it = g_abiSessions.find(hwnd);
            if (it != g_abiSessions.end()) existing = it->second;
        }
        detachAll(dead);

        if (existing) {
            if (!existing->callableFromCurrentThread()) {
                return record(RPC_E_WRONG_THREAD);
            }
            // Same kind and role: update in place. A different role used to be ignored
            // here, so a window switched from MainPanel to Dialog kept its old blend.
            if (existing->kind() == wantKind && existing->role() == wantRole) {
                if (!existing->update(*params)) {
                    return record(failureOf(*existing));
                }
                existing->sync();
                return record(S_OK);
            }
            {
                std::lock_guard<std::mutex> lock(g_abiMutex);
                auto it = g_abiSessions.find(hwnd);
                if (it != g_abiSessions.end() && it->second == existing) {
                    g_abiSessions.erase(it);
                }
            }
            existing->detach();
        }

        auto session = std::make_shared<MaterialSession>();
        // A glass edge set for this window outlives a kind or role change.
        if (existing && existing->hasCustomGlassEdge()) {
            session->setGlassEdge(existing->glassEdge());
        }
        if (existing && glassToneOn(existing->glassTone())) {
            session->setGlassTone(existing->glassTone());
        }
        if (existing && existing->hasCustomElevation()) {
            session->setElevation(existing->elevation());
        }
        EngineOptions opts{};
        opts.acrylicStrategy = DesktopAcrylicStrategy::CalibratedComposition;
        if (!session->attach(hwnd, wantRole, wantKind, *params, opts)) {
            return record(failureOf(*session));
        }

        SessionPtr replaced;
        {
            std::lock_guard<std::mutex> lock(g_abiMutex);
            auto& slot = g_abiSessions[hwnd];
            replaced = std::move(slot);
            slot = session;
        }
        if (replaced && replaced != session) {
            replaced->detach();
        }
        return record(S_OK);
    } catch (...) {
        return record(E_UNEXPECTED);
    }
}

DKM_API int32_t DKM_CALL dkm_update_v1(uintptr_t hwnd, const DkmGlassParamsV1* params) noexcept {
    if (!hwnd || !validParams(params)) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, true, [&](MaterialSession& s) {
        return s.update(*params) ? S_OK : failureOf(s);
    });
}

DKM_API int32_t DKM_CALL dkm_set_visible(uintptr_t hwnd, int32_t visible) noexcept {
    return withSession(hwnd, true, [&](MaterialSession& s) {
        s.setVisible(visible != 0);
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_set_opacity(uintptr_t hwnd, float opacity) noexcept {
    return withSession(hwnd, true, [&](MaterialSession& s) {
        s.setOpacity(opacity);
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_set_bubble_beak(uintptr_t hwnd, float beakHeightDip, int32_t direction) noexcept {
    return withSession(hwnd, true, [&](MaterialSession& s) {
        if ((s.paramSpec().supported & kParamBubbleBeak) == 0u) return E_NOTIMPL;
        return s.setBubbleBeak(beakHeightDip, direction) ? S_OK : E_FAIL;
    });
}

DKM_API int32_t DKM_CALL dkm_resize(uintptr_t hwnd, uint32_t widthPx, uint32_t heightPx, float dpi) noexcept {
    return withSession(hwnd, true, [&](MaterialSession& s) {
        s.resize(widthPx, heightPx, dpi);
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_sync(uintptr_t hwnd) noexcept {
    return withSession(hwnd, true, [&](MaterialSession& s) {
        s.sync();
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_paint_control_v1(
    uintptr_t hwnd,
    uintptr_t childHwnd,
    const DkmControlShapeV1* shapes,
    size_t count) noexcept {
    if (!hwnd || !childHwnd) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, true, [&](MaterialSession& s) {
        return s.paintControl(childHwnd, shapes, count) ? S_OK : E_FAIL;
    });
}

DKM_API int32_t DKM_CALL dkm_remove_control(uintptr_t hwnd, uintptr_t childHwnd) noexcept {
    if (!hwnd || !childHwnd) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, true, [&](MaterialSession& s) {
        s.removeControl(childHwnd);
        return S_OK;
    });
}

DKM_API void DKM_CALL dkm_detach(uintptr_t hwnd) noexcept {
    try {
        std::vector<SessionPtr> victims;
        {
            std::lock_guard<std::mutex> lock(g_abiMutex);
            auto it = g_abiSessions.find(hwnd);
            if (it != g_abiSessions.end()) {
                victims.push_back(std::move(it->second));
                g_abiSessions.erase(it);
            }
            collectDeadSessionsLocked(victims);
        }
        detachAll(victims);
        detail::setLastError(S_OK);
    } catch (...) {
        detail::setLastError(E_UNEXPECTED);
    }
}

DKM_API int32_t DKM_CALL dkm_query_result_v1(uintptr_t hwnd, DkmMaterialResult* outResult) noexcept {
    if (!outResult) return record(E_POINTER);
    return withSession(hwnd, false, [&](MaterialSession& s) {
        *outResult = s.queryResult();
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_query_host_hwnd(uintptr_t hwnd, uintptr_t* outHostHwnd) noexcept {
    if (!outHostHwnd) return record(E_POINTER);
    *outHostHwnd = 0;
    return withSession(hwnd, false, [&](MaterialSession& s) {
        *outHostHwnd = s.hostHwnd();
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_query_param_spec_v1(uint32_t kind, DkmMaterialParamSpecV1* outSpec) noexcept {
    if (!outSpec || outSpec->structSize != sizeof(DkmMaterialParamSpecV1) || !validKind(kind)) {
        return record(E_INVALIDARG);
    }
    *outSpec = materialParamSpec(static_cast<MaterialKind>(kind), DesktopAcrylicStrategy::CalibratedComposition);
    return record(S_OK);
}

DKM_API int32_t DKM_CALL dkm_query_session_param_spec_v1(uintptr_t hwnd, DkmMaterialParamSpecV1* outSpec) noexcept {
    if (!outSpec || outSpec->structSize != sizeof(DkmMaterialParamSpecV1)) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, false, [&](MaterialSession& s) {
        *outSpec = s.paramSpec();
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_set_glass_edge_v1(uintptr_t hwnd, const DkmGlassEdgeV1* edge) noexcept {
    if (!hwnd || (edge && !validEdge(edge))) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, true, [&](MaterialSession& s) -> HRESULT {
        if (!edge) {
            s.resetGlassEdge();
            return s.glassEdgeSpec().supported ? S_OK : E_NOTIMPL;
        }
        if (s.setGlassEdge(*edge)) return S_OK;
        const HRESULT hr = detail::getLastError();
        return FAILED(hr) ? hr : E_FAIL;
    });
}

DKM_API int32_t DKM_CALL dkm_query_glass_edge_v1(uintptr_t hwnd, DkmGlassEdgeV1* outEdge) noexcept {
    if (!outEdge || outEdge->structSize != sizeof(DkmGlassEdgeV1)) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, false, [&](MaterialSession& s) {
        *outEdge = s.glassEdge();
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_query_glass_edge_spec_v1(uint32_t kind, DkmGlassEdgeSpecV1* outSpec) noexcept {
    if (!outSpec || outSpec->structSize != sizeof(DkmGlassEdgeSpecV1) || !validKind(kind)) {
        return record(E_INVALIDARG);
    }
    *outSpec = glassEdgeSpec(static_cast<MaterialKind>(kind), DesktopAcrylicStrategy::CalibratedComposition);
    return record(S_OK);
}

DKM_API int32_t DKM_CALL dkm_set_glass_tone_v1(uintptr_t hwnd, const DkmGlassToneV1* tone) noexcept {
    if (!hwnd || (tone && !validTone(tone))) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, true, [&](MaterialSession& s) -> HRESULT {
        if (s.setGlassTone(tone ? *tone : GlassToneV1{})) return S_OK;
        const HRESULT hr = detail::getLastError();
        return FAILED(hr) ? hr : E_FAIL;
    });
}

DKM_API int32_t DKM_CALL dkm_query_glass_tone_v1(uintptr_t hwnd, DkmGlassToneV1* outTone) noexcept {
    if (!outTone || outTone->structSize != sizeof(DkmGlassToneV1)) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, false, [&](MaterialSession& s) {
        *outTone = s.glassTone();
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_set_elevation_v1(uintptr_t hwnd, const DkmElevationV1* elevation) noexcept {
    if (!hwnd || (elevation && (elevation->structSize != sizeof(DkmElevationV1) ||
                                elevation->abiVersion != DKM_ABI_VERSION_1))) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, true, [&](MaterialSession& s) -> HRESULT {
        if (!elevation) {
            s.resetElevation();
            return (s.paramSpec().supported & kParamElevation) != 0u ? S_OK : E_NOTIMPL;
        }
        if (s.setElevation(*elevation)) return S_OK;
        const HRESULT hr = detail::getLastError();
        return FAILED(hr) ? hr : E_FAIL;
    });
}

DKM_API int32_t DKM_CALL dkm_query_elevation_v1(uintptr_t hwnd, DkmElevationV1* outElevation) noexcept {
    if (!outElevation || outElevation->structSize != sizeof(DkmElevationV1)) {
        return record(E_INVALIDARG);
    }
    return withSession(hwnd, false, [&](MaterialSession& s) {
        *outElevation = s.elevation();
        return S_OK;
    });
}

DKM_API int32_t DKM_CALL dkm_last_error(void) noexcept {
    return static_cast<int32_t>(detail::getLastError());
}

} // extern "C"
