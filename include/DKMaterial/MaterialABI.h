#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#include "MaterialParameters.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#  define DKM_CALL __stdcall
#  if defined(DKMATERIAL_EXPORTS)
#    define DKM_API __declspec(dllexport)
#  elif defined(DKMATERIAL_SHARED)
#    define DKM_API __declspec(dllimport)
#  else
#    define DKM_API
#  endif
#else
#  define DKM_CALL
#  define DKM_API
#endif

#ifdef __cplusplus
#  define DKM_NOEXCEPT noexcept
#else
#  define DKM_NOEXCEPT
#endif

enum DkmConstants {
    DKM_ABI_VERSION_1 = 1
};

enum DkmMaterialKind {
    DKM_MATERIAL_SOLID = 0,
    DKM_MATERIAL_MICA = 1,
    DKM_MATERIAL_MICA_ALT = 2,
    DKM_MATERIAL_DESKTOP_ACRYLIC = 3,
    DKM_MATERIAL_AERO = 4,
    DKM_MATERIAL_GAUSSIAN_BLUR = 5,
    DKM_MATERIAL_LIQUID_GLASS = 6,
    DKM_MATERIAL_ALPHA_TRANSPARENCY = 7,
    DKM_MATERIAL_PERSISTENT_ACRYLIC = 8
};

enum DkmBackend {
    DKM_BACKEND_SOLID = 0,
    DKM_BACKEND_DWM_SYSTEM = 1,
    DKM_BACKEND_COMPOSITION_GLASS = 2,
    DKM_BACKEND_OPTICAL_GLASS = 3,
    DKM_BACKEND_ALPHA_SURFACE = 4,
    DKM_BACKEND_LEGACY_ACCENT = 5,
    DKM_BACKEND_LEGACY_APP_SDK = 6,
    DKM_BACKEND_HOST_BACKDROP = 7,
    DKM_BACKEND_SOLID_COLOR = 8
};

enum DkmSurfaceRole {
    DKM_ROLE_MAIN_PANEL = 0,
    DKM_ROLE_MENU = 1,
    DKM_ROLE_DIALOG = 2,
    DKM_ROLE_TOOLTIP = 3,
    DKM_ROLE_PREVIEW = 4,
    DKM_ROLE_OTHER = 5
};

enum DkmBlendPolicy {
    DKM_BLEND_MULTI_LAYER_HOST = 0,
    DKM_BLEND_SINGLE_LAYER_HOST = 1,
    DKM_BLEND_CALIBRATED_SYSTEM_ACRYLIC = 2
};

enum DkmGlassFlags {
    DKM_GLASS_FLAG_NONE = 0u,
    DKM_GLASS_FLAG_DARK = 1u << 0,
    DKM_GLASS_FLAG_PERSISTENT = 1u << 1,
    DKM_GLASS_FLAG_DISABLE_DWM_CHROME = 1u << 2,
    DKM_GLASS_FLAG_NO_PANEL_RIM_OVERRIDE = 1u << 3,
    DKM_GLASS_FLAG_DISABLE_OWNER_CHROME = 1u << 4,
    DKM_GLASS_FLAG_INITIALLY_VISIBLE = 1u << 5,
    DKM_GLASS_FLAG_CLIENT_AREA_ONLY = 1u << 6,
    DKM_GLASS_FLAG_PREFER_HOST_BACKDROP = 1u << 7,
    DKM_GLASS_FLAG_SOLID_FALLBACK = 1u << 8
};

enum DkmFallbackReason {
    DKM_FALLBACK_NONE = 0,
    DKM_FALLBACK_INVALID_WINDOW = 1,
    DKM_FALLBACK_MATERIAL_DISABLED = 2,
    DKM_FALLBACK_UNSUPPORTED_MODE = 3,
    DKM_FALLBACK_POLICY_DISALLOWED = 4,
    DKM_FALLBACK_OS_UNSUPPORTED = 5,
    DKM_FALLBACK_DWM_FAILED = 6,
    DKM_FALLBACK_ACCENT_FAILED = 7,
    DKM_FALLBACK_COMPOSITION_FAILED = 8
};

enum DkmMaterialParam {
    DKM_PARAM_NONE = 0u,
    DKM_PARAM_COLOR = 1u << 0,
    DKM_PARAM_TINT = 1u << 1,
    DKM_PARAM_OVERLAY = 1u << 2,
    DKM_PARAM_BLUR = 1u << 3,
    DKM_PARAM_SATURATION = 1u << 4,
    DKM_PARAM_BRIGHTNESS = 1u << 5,
    DKM_PARAM_LUMINOSITY = 1u << 6,
    DKM_PARAM_CORNER_RADIUS = 1u << 7,
    DKM_PARAM_SHADOW = 1u << 8,
    DKM_PARAM_DARK_THEME = 1u << 9,
    DKM_PARAM_BUBBLE_BEAK = 1u << 10,
    DKM_PARAM_CONTROL_SHAPES = 1u << 11,
    DKM_PARAM_OPACITY = 1u << 12,
    DKM_PARAM_GLASS_EDGE = 1u << 13,
    DKM_PARAM_GLASS_TONE = 1u << 14,
    DKM_PARAM_ELEVATION = 1u << 16   /* outline and shadow, dkm_set_elevation_v1 (1.4.0+) */
};

#ifdef __cplusplus
typedef dk::material::GlassParamsV1 DkmGlassParamsV1;
typedef dk::material::ParamRangeV1 DkmParamRangeV1;
typedef dk::material::MaterialParamSpecV1 DkmMaterialParamSpecV1;
typedef dk::material::ControlShapeV1 DkmControlShapeV1;
typedef dk::material::MaterialResult DkmMaterialResult;
typedef dk::material::GlassEdgeV1 DkmGlassEdgeV1;
typedef dk::material::GlassEdgeSpecV1 DkmGlassEdgeSpecV1;
typedef dk::material::GlassToneV1 DkmGlassToneV1;
typedef dk::material::ElevationV1 DkmElevationV1;
#else
typedef struct DkmGlassParamsV1 {
    uint32_t structSize;
    uint32_t abiVersion;
    uint32_t rgb;
    float blur;
    float tint;
    float overlay;
    float saturation;
    float brightness;
    float systemLuminosity;
    float cornerRadiusDip;
    float shadowStrength;
    uint32_t flags;
    uint32_t blendPolicy;
} DkmGlassParamsV1;

typedef struct DkmControlShapeV1 {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
    float radius;
    uint32_t colorRef;
} DkmControlShapeV1;

typedef struct DkmMaterialResult {
    uint32_t requested;
    uint32_t actual;
    uint32_t fallbackReason;
    int32_t hresult;
    uint32_t state;
} DkmMaterialResult;

typedef struct DkmParamRangeV1 {
    float minValue;
    float maxValue;
    float defaultValue;
} DkmParamRangeV1;

typedef struct DkmMaterialParamSpecV1 {
    uint32_t structSize;
    uint32_t abiVersion;
    uint32_t kind;
    uint32_t backend;
    uint32_t supported; /* DkmMaterialParam bits */
    DkmParamRangeV1 blur;
    DkmParamRangeV1 tint;
    DkmParamRangeV1 overlay;
    DkmParamRangeV1 saturation;
    DkmParamRangeV1 brightness;
    DkmParamRangeV1 luminosity;
    DkmParamRangeV1 cornerRadius;
    DkmParamRangeV1 shadow;
} DkmMaterialParamSpecV1;

/* Glass edge ("thickness", 1.2.0+). See GlassEdgeV1 in MaterialParameters.h. */
typedef struct DkmGlassEdgeV1 {
    uint32_t structSize;    /* sizeof(DkmGlassEdgeV1) */
    uint32_t abiVersion;    /* DKM_ABI_VERSION_1 */
    float thicknessDip;     /* band width, 0..16 dip; 0 = no edge */
    uint32_t layers;        /* stacked strokes, 1..8 */
    float lightAngleDeg;    /* light comes from: 0 top, 90 right, 180 bottom, 270 left */
    float intensity;        /* 0..200 %, 100 = standard */
} DkmGlassEdgeV1;

typedef struct DkmGlassEdgeSpecV1 {
    uint32_t structSize;
    uint32_t abiVersion;
    uint32_t kind;
    uint32_t backend;
    uint32_t supported;     /* 1 when the backend draws the edge */
    DkmParamRangeV1 thickness;
    DkmParamRangeV1 layers;
    DkmParamRangeV1 lightAngle;
    DkmParamRangeV1 intensity;
} DkmGlassEdgeSpecV1;

/* Glass tone (1.2.0+). See GlassToneV1 in MaterialParameters.h. */
typedef struct DkmGlassToneV1 {
    uint32_t structSize;    /* sizeof(DkmGlassToneV1) */
    uint32_t abiVersion;    /* DKM_ABI_VERSION_1 */
    float floor;            /* light theme: 0..0.85, darkest the glass shows; 0 = off */
    float ceiling;          /* dark theme: 0 = off, else 0.15..1, brightest the glass shows */
    float exponent;         /* 0.5..1.0, mid-tone curve; 0.75 recommended */
} DkmGlassToneV1;

/* Elevation (1.4.0+): outline and shadow. See ElevationV1 in MaterialParameters.h. */
typedef struct DkmElevationV1 {
    uint32_t structSize;    /* sizeof(DkmElevationV1) */
    uint32_t abiVersion;    /* DKM_ABI_VERSION_1 */
    float outlineDip;       /* 0..4 dip; 0 = no outline */
    float outlineOpacity;   /* black, 0..100 % */
    float shadowOpacity;    /* black, 0..100 %; 0 = no shadow */
    float shadowBlurDip;    /* 0..64 dip */
    float shadowOffsetDip;  /* downwards, 0..32 dip */
    uint32_t flags;         /* 1 = outline on the rim of the glass, not outside it */
} DkmElevationV1;
#endif

typedef struct DkmCapabilitiesV1 {
    uint32_t structSize;
    uint32_t abiVersion;
    uint32_t osMajor;
    uint32_t osMinor;
    uint32_t osBuild;
    uint8_t dwmCompositionEnabled;
    uint8_t transparencyEnabled;
    uint8_t highContrastEnabled;
    uint8_t screenReaderActive;
    uint8_t remoteSession;
    uint8_t systemBackdropSupported;
    uint8_t backdropAllowed;
    uint8_t reserved;
} DkmCapabilitiesV1;

// All functions are noexcept internally and return HRESULT (0 = S_OK); every call
// also records its result for dkm_last_error().
// A window may only hold one active DKMaterial session at a time. Calling
// dkm_attach_v1 again with the same kind and role updates the parameters in place;
// a different kind or role re-creates the session.
// Companion backends (modes 3/6/8) must be attached and driven from the thread that
// owns the window; calls from other threads return RPC_E_WRONG_THREAD.
DKM_API uint32_t DKM_CALL dkm_abi_version(void) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_query_capabilities_v1(
    DkmCapabilitiesV1* outCaps) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_attach_v1(
    uintptr_t hwnd,
    uint32_t role,
    uint32_t kind,
    const DkmGlassParamsV1* params) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_update_v1(
    uintptr_t hwnd,
    const DkmGlassParamsV1* params) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_set_visible(uintptr_t hwnd, int32_t visible) DKM_NOEXCEPT;
DKM_API int32_t DKM_CALL dkm_set_opacity(uintptr_t hwnd, float opacity) DKM_NOEXCEPT;
DKM_API int32_t DKM_CALL dkm_set_bubble_beak(uintptr_t hwnd, float beakHeightDip, int32_t direction) DKM_NOEXCEPT;
DKM_API int32_t DKM_CALL dkm_resize(uintptr_t hwnd, uint32_t widthPx, uint32_t heightPx, float dpi) DKM_NOEXCEPT;
DKM_API int32_t DKM_CALL dkm_sync(uintptr_t hwnd) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_paint_control_v1(
    uintptr_t hwnd,
    uintptr_t childHwnd,
    const DkmControlShapeV1* shapes,
    size_t count) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_remove_control(
    uintptr_t hwnd,
    uintptr_t childHwnd) DKM_NOEXCEPT;

DKM_API void DKM_CALL dkm_detach(uintptr_t hwnd) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_query_result_v1(
    uintptr_t hwnd,
    DkmMaterialResult* outResult) DKM_NOEXCEPT;

// Returns the companion backdrop window (0 when the backend draws on the owner itself).
// Added in DKMaterial 1.1.0; check with GetProcAddress when you also support 1.0.x DLLs.
DKM_API int32_t DKM_CALL dkm_query_host_hwnd(
    uintptr_t hwnd,
    uintptr_t* outHostHwnd) DKM_NOEXCEPT;

// Parameters each material reads (1.1.0+). The first describes `kind` on its primary
// backend (Desktop Acrylic: calibrated CompositionGlass), for building a settings UI
// before attach; the second describes the backend a window actually got. Set
// outSpec->structSize = sizeof(DkmMaterialParamSpecV1) before calling. A parameter
// outside `supported` has no effect on that material.
DKM_API int32_t DKM_CALL dkm_query_param_spec_v1(
    uint32_t kind,
    DkmMaterialParamSpecV1* outSpec) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_query_session_param_spec_v1(
    uintptr_t hwnd,
    DkmMaterialParamSpecV1* outSpec) DKM_NOEXCEPT;

// Glass edge ("thickness", 1.2.0+; check with GetProcAddress when you also support
// older DLLs). The edge is a band of stacked highlight strokes inside the glass contour,
// drawn by modes 3, 6 and 8 (companion / HostBackdrop backends) under the owner's
// content. A window that never calls dkm_set_glass_edge_v1 keeps the 1.1 look
// (mode 6: thickness 2.65 dip, 2 layers; modes 3/8: none).
// dkm_set_glass_edge_v1: edge == NULL goes back to that default. The value is kept for
// the window across dkm_attach_v1 calls (also when the kind changes) until dkm_detach.
// Returns E_NOTIMPL when the window's current backend draws no edge (the value is still
// kept), RPC_E_WRONG_THREAD off the window's thread.
DKM_API int32_t DKM_CALL dkm_set_glass_edge_v1(
    uintptr_t hwnd,
    const DkmGlassEdgeV1* edge) DKM_NOEXCEPT;

// Edge the window uses now (normalised). Set outEdge->structSize first.
DKM_API int32_t DKM_CALL dkm_query_glass_edge_v1(
    uintptr_t hwnd,
    DkmGlassEdgeV1* outEdge) DKM_NOEXCEPT;

// Ranges and defaults of the edge parameters for `kind` on its primary backend, before
// attach. Set outSpec->structSize = sizeof(DkmGlassEdgeSpecV1) first.
DKM_API int32_t DKM_CALL dkm_query_glass_edge_spec_v1(
    uint32_t kind,
    DkmGlassEdgeSpecV1* outSpec) DKM_NOEXCEPT;

// Glass tone (1.2.0+; check with GetProcAddress when you also support older DLLs):
// remaps only the brightness of the blurred backdrop of modes 3 and 8, so a light glass
// keeps black from reading grey (floor) and a dark glass keeps white from reading grey
// (ceiling); hue and saturation stay. DKM_PARAM_GLASS_TONE in the parameter spec says
// whether the backend reads it. tone == NULL (or floor and ceiling 0) turns it off.
// The value is kept for the window across dkm_attach_v1 calls until dkm_detach.
// Returns E_NOTIMPL when the window's current backend has no tone (the value is still
// kept), RPC_E_WRONG_THREAD off the window's thread.
DKM_API int32_t DKM_CALL dkm_set_glass_tone_v1(
    uintptr_t hwnd,
    const DkmGlassToneV1* tone) DKM_NOEXCEPT;

// Tone the window uses now (normalised). Set outTone->structSize first.
DKM_API int32_t DKM_CALL dkm_query_glass_tone_v1(
    uintptr_t hwnd,
    DkmGlassToneV1* outTone) DKM_NOEXCEPT;

// Elevation (1.4.0+; check with GetProcAddress when you also support older DLLs): a
// translucent black outline around the glass and a shadow below it. Popup roles (menu,
// dialog, tooltip) in modes 3 and 8 look like a Windows 11 menu by default; elevation ==
// NULL goes back to that default, all zero turns it off. A value set here replaces
// shadowStrength. It is kept for the window across dkm_attach_v1 calls until dkm_detach.
// Returns E_NOTIMPL when the window's current backend has no elevation (the value is
// still kept), RPC_E_WRONG_THREAD off the window's thread.
DKM_API int32_t DKM_CALL dkm_set_elevation_v1(
    uintptr_t hwnd,
    const DkmElevationV1* elevation) DKM_NOEXCEPT;

// Elevation the window uses now (normalised). Set outElevation->structSize first.
DKM_API int32_t DKM_CALL dkm_query_elevation_v1(
    uintptr_t hwnd,
    DkmElevationV1* outElevation) DKM_NOEXCEPT;

DKM_API int32_t DKM_CALL dkm_last_error(void) DKM_NOEXCEPT;

#ifdef __cplusplus
}
#endif
