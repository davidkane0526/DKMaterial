"""C ABI constants and ctypes structures matching DKMaterial/MaterialABI.h."""

from __future__ import annotations

import ctypes
from dataclasses import dataclass
from enum import IntEnum, IntFlag

ABI_VERSION_1 = 1


class MaterialKind(IntEnum):
    SOLID = 0
    MICA = 1
    MICA_ALT = 2
    DESKTOP_ACRYLIC = 3
    AERO = 4
    GAUSSIAN_BLUR = 5
    LIQUID_GLASS = 6
    ALPHA_TRANSPARENCY = 7
    PERSISTENT_ACRYLIC = 8


class Backend(IntEnum):
    SOLID = 0
    DWM_SYSTEM = 1
    COMPOSITION_GLASS = 2
    OPTICAL_GLASS = 3
    ALPHA_SURFACE = 4
    LEGACY_ACCENT = 5
    LEGACY_APP_SDK = 6
    HOST_BACKDROP = 7
    SOLID_COLOR = 8


class SurfaceRole(IntEnum):
    MAIN_PANEL = 0
    MENU = 1
    DIALOG = 2
    TOOLTIP = 3
    PREVIEW = 4
    OTHER = 5


class BlendPolicy(IntEnum):
    MULTI_LAYER_HOST = 0
    SINGLE_LAYER_HOST = 1
    CALIBRATED_SYSTEM_ACRYLIC = 2


class GlassFlags(IntEnum):
    NONE = 0
    DARK = 1 << 0
    PERSISTENT = 1 << 1
    DISABLE_DWM_CHROME = 1 << 2
    NO_PANEL_RIM_OVERRIDE = 1 << 3
    DISABLE_OWNER_CHROME = 1 << 4
    INITIALLY_VISIBLE = 1 << 5
    CLIENT_AREA_ONLY = 1 << 6
    PREFER_HOST_BACKDROP = 1 << 7
    SOLID_FALLBACK = 1 << 8


class FallbackReason(IntEnum):
    NONE = 0
    INVALID_WINDOW = 1
    MATERIAL_DISABLED = 2
    UNSUPPORTED_MODE = 3
    POLICY_DISALLOWED = 4
    OS_UNSUPPORTED = 5
    DWM_FAILED = 6
    ACCENT_FAILED = 7
    COMPOSITION_FAILED = 8


class GlassParamsV1(ctypes.Structure):
    _fields_ = [
        ("structSize", ctypes.c_uint32),
        ("abiVersion", ctypes.c_uint32),
        ("rgb", ctypes.c_uint32),
        ("blur", ctypes.c_float),
        ("tint", ctypes.c_float),
        ("overlay", ctypes.c_float),
        ("saturation", ctypes.c_float),
        ("brightness", ctypes.c_float),
        ("systemLuminosity", ctypes.c_float),
        ("cornerRadiusDip", ctypes.c_float),
        ("shadowStrength", ctypes.c_float),
        ("flags", ctypes.c_uint32),
        ("blendPolicy", ctypes.c_uint32),
    ]

    def __init__(
        self,
        rgb: int = 0xF4F7FA,
        blur: float = 26.0,
        tint: float = 12.0,
        overlay: float = 12.0,
        saturation: float = 100.0,
        brightness: float = 100.0,
        system_luminosity: float = 65.0,
        corner_radius_dip: float = 8.0,
        shadow_strength: float = 0.0,
        flags: int = GlassFlags.NONE,
        blend_policy: BlendPolicy = BlendPolicy.MULTI_LAYER_HOST,
    ) -> None:
        super().__init__(
            structSize=ctypes.sizeof(GlassParamsV1),
            abiVersion=ABI_VERSION_1,
            rgb=rgb & 0xFFFFFF,
            blur=float(blur),
            tint=float(tint),
            overlay=float(overlay),
            saturation=float(saturation),
            brightness=float(brightness),
            systemLuminosity=float(system_luminosity),
            cornerRadiusDip=float(corner_radius_dip),
            shadowStrength=float(shadow_strength),
            flags=int(flags),
            blendPolicy=int(blend_policy),
        )


class MaterialParam(IntFlag):
    """Which inputs a material reads (DkmMaterialParam)."""

    NONE = 0
    COLOR = 1 << 0
    TINT = 1 << 1
    OVERLAY = 1 << 2
    BLUR = 1 << 3
    SATURATION = 1 << 4
    BRIGHTNESS = 1 << 5
    LUMINOSITY = 1 << 6
    CORNER_RADIUS = 1 << 7
    SHADOW = 1 << 8
    DARK_THEME = 1 << 9
    BUBBLE_BEAK = 1 << 10
    CONTROL_SHAPES = 1 << 11
    OPACITY = 1 << 12
    GLASS_EDGE = 1 << 13
    GLASS_TONE = 1 << 14
    ELEVATION = 1 << 16


class ParamRangeV1(ctypes.Structure):
    _fields_ = [
        ("minValue", ctypes.c_float),
        ("maxValue", ctypes.c_float),
        ("defaultValue", ctypes.c_float),
    ]


class MaterialParamSpecV1(ctypes.Structure):
    _fields_ = [
        ("structSize", ctypes.c_uint32),
        ("abiVersion", ctypes.c_uint32),
        ("kind", ctypes.c_uint32),
        ("backend", ctypes.c_uint32),
        ("supported", ctypes.c_uint32),
        ("blur", ParamRangeV1),
        ("tint", ParamRangeV1),
        ("overlay", ParamRangeV1),
        ("saturation", ParamRangeV1),
        ("brightness", ParamRangeV1),
        ("luminosity", ParamRangeV1),
        ("cornerRadius", ParamRangeV1),
        ("shadow", ParamRangeV1),
    ]

    @property
    def params(self) -> "MaterialParam":
        return MaterialParam(self.supported)

    def supports(self, param: "MaterialParam") -> bool:
        return (self.supported & int(param)) == int(param)


class GlassEdgeV1(ctypes.Structure):
    """Glass edge ("thickness", DKMaterial 1.2.0+): stacked highlight strokes inside the contour."""

    _fields_ = [
        ("structSize", ctypes.c_uint32),
        ("abiVersion", ctypes.c_uint32),
        ("thicknessDip", ctypes.c_float),
        ("layers", ctypes.c_uint32),
        ("lightAngleDeg", ctypes.c_float),
        ("intensity", ctypes.c_float),
    ]

    @classmethod
    def make(
        cls,
        thickness_dip: float,
        layers: int = 2,
        light_angle_deg: float = 315.0,
        intensity: float = 100.0,
    ) -> "GlassEdgeV1":
        return cls(ctypes.sizeof(cls), ABI_VERSION_1, float(thickness_dip), int(layers),
                   float(light_angle_deg), float(intensity))


class GlassEdgeSpecV1(ctypes.Structure):
    _fields_ = [
        ("structSize", ctypes.c_uint32),
        ("abiVersion", ctypes.c_uint32),
        ("kind", ctypes.c_uint32),
        ("backend", ctypes.c_uint32),
        ("supported", ctypes.c_uint32),
        ("thickness", ParamRangeV1),
        ("layers", ParamRangeV1),
        ("lightAngle", ParamRangeV1),
        ("intensity", ParamRangeV1),
    ]


class GlassToneV1(ctypes.Structure):
    """Glass tone (DKMaterial 1.2.0+): remaps only the backdrop's brightness in modes 3 and 8.
    Light theme: black -> floor; dark theme: white -> ceiling. 0 = off for each."""

    _fields_ = [
        ("structSize", ctypes.c_uint32),
        ("abiVersion", ctypes.c_uint32),
        ("floor", ctypes.c_float),
        ("ceiling", ctypes.c_float),
        ("exponent", ctypes.c_float),
    ]

    @classmethod
    def make(cls, floor: float = 0.0, ceiling: float = 0.0, exponent: float = 0.75) -> "GlassToneV1":
        return cls(ctypes.sizeof(cls), ABI_VERSION_1, float(floor), float(ceiling), float(exponent))


class ElevationV1(ctypes.Structure):
    """Elevation (DKMaterial 1.4.0+): translucent black outline around the glass and a shadow
    below it, as Windows 11 menus have. Opacities in percent; 0 = off for each. The outline
    lies just outside the glass, or on its rim with OUTLINE_ON_GLASS."""

    OUTLINE_ON_GLASS = 1

    _fields_ = [
        ("structSize", ctypes.c_uint32),
        ("abiVersion", ctypes.c_uint32),
        ("outlineDip", ctypes.c_float),
        ("outlineOpacity", ctypes.c_float),
        ("shadowOpacity", ctypes.c_float),
        ("shadowBlurDip", ctypes.c_float),
        ("shadowOffsetDip", ctypes.c_float),
        ("flags", ctypes.c_uint32),
    ]

    @classmethod
    def make(
        cls,
        outline_dip: float = 0.0,
        outline_opacity: float = 0.0,
        shadow_opacity: float = 0.0,
        shadow_blur_dip: float = 0.0,
        shadow_offset_dip: float = 0.0,
        outline_on_glass: bool = False,
    ) -> "ElevationV1":
        return cls(ctypes.sizeof(cls), ABI_VERSION_1, float(outline_dip), float(outline_opacity),
                   float(shadow_opacity), float(shadow_blur_dip), float(shadow_offset_dip),
                   cls.OUTLINE_ON_GLASS if outline_on_glass else 0)

    @classmethod
    def menu(cls, dark: bool) -> "ElevationV1":
        """The Windows 11 menu preset (menuElevation() in C++)."""
        if dark:
            return cls.make(1.0, 20.0, 18.0, 22.0, 8.0)
        return cls.make(1.0, 8.0, 10.0, 13.0, 10.0, outline_on_glass=True)


class ControlShapeV1(ctypes.Structure):
    _fields_ = [
        ("left", ctypes.c_int32),
        ("top", ctypes.c_int32),
        ("right", ctypes.c_int32),
        ("bottom", ctypes.c_int32),
        ("radius", ctypes.c_float),
        ("colorRef", ctypes.c_uint32),
    ]


class MaterialResult(ctypes.Structure):
    _fields_ = [
        ("requested", ctypes.c_uint32),
        ("actual", ctypes.c_uint32),
        ("fallbackReason", ctypes.c_uint32),
        ("hresult", ctypes.c_int32),
        ("state", ctypes.c_uint32),
    ]

    @property
    def requested_kind(self) -> MaterialKind:
        return MaterialKind(self.requested)

    @property
    def actual_backend(self) -> Backend:
        return Backend(self.actual)

    @property
    def fallback(self) -> FallbackReason:
        return FallbackReason(self.fallbackReason)


class DkmCapabilitiesV1(ctypes.Structure):
    _fields_ = [
        ("structSize", ctypes.c_uint32),
        ("abiVersion", ctypes.c_uint32),
        ("osMajor", ctypes.c_uint32),
        ("osMinor", ctypes.c_uint32),
        ("osBuild", ctypes.c_uint32),
        ("dwmCompositionEnabled", ctypes.c_uint8),
        ("transparencyEnabled", ctypes.c_uint8),
        ("highContrastEnabled", ctypes.c_uint8),
        ("screenReaderActive", ctypes.c_uint8),
        ("remoteSession", ctypes.c_uint8),
        ("systemBackdropSupported", ctypes.c_uint8),
        ("backdropAllowed", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8),
    ]


@dataclass(frozen=True)
class CapabilitiesSnapshot:
    os_major: int
    os_minor: int
    os_build: int
    dwm_composition_enabled: bool
    transparency_enabled: bool
    high_contrast_enabled: bool
    screen_reader_active: bool
    remote_session: bool
    system_backdrop_supported: bool
    backdrop_allowed: bool
