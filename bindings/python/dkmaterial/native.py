"""ctypes wrapper around DKMaterial.dll."""

from __future__ import annotations

import ctypes
import os
from pathlib import Path
from typing import Iterable, Optional

from .types import (
    ABI_VERSION_1,
    CapabilitiesSnapshot,
    ControlShapeV1,
    DkmCapabilitiesV1,
    ElevationV1,
    GlassEdgeSpecV1,
    GlassEdgeV1,
    GlassToneV1,
    GlassParamsV1,
    MaterialKind,
    MaterialParamSpecV1,
    MaterialResult,
    SurfaceRole,
)


class MaterialError(RuntimeError):
    """Raised when a DKMaterial C ABI call returns a failing HRESULT."""

    def __init__(self, op: str, hresult: int) -> None:
        self.op = op
        self.hresult = hresult
        super().__init__(f"DKMaterial {op} failed with HRESULT=0x{hresult & 0xFFFFFFFF:08X}")


_UINTPTR_TYPE = ctypes.c_uint64 if ctypes.sizeof(ctypes.c_void_p) == 8 else ctypes.c_uint32
_CACHED_LIB: Optional[ctypes.WinDLL] = None


def _candidate_dll_paths() -> list[Path]:
    env_path = os.environ.get("DKMATERIAL_DLL")
    candidates: list[Path] = []
    if env_path:
        candidates.append(Path(env_path))
    here = Path(__file__).resolve()
    pkg_dir = here.parent
    repo_root = here.parents[3] if len(here.parents) > 3 else pkg_dir
    candidates.extend(
        [
            pkg_dir / "DKMaterial.dll",
            repo_root / "build" / "Release" / "DKMaterial.dll",
            repo_root / "build" / "Debug" / "DKMaterial.dll",
            repo_root / "build" / "bin" / "DKMaterial.dll",
            Path("DKMaterial.dll"),
        ]
    )
    return candidates


def _configure_signatures(lib: ctypes.WinDLL) -> None:
    lib.dkm_abi_version.argtypes = []
    lib.dkm_abi_version.restype = ctypes.c_uint32

    lib.dkm_query_capabilities_v1.argtypes = [ctypes.POINTER(DkmCapabilitiesV1)]
    lib.dkm_query_capabilities_v1.restype = ctypes.c_int32

    lib.dkm_attach_v1.argtypes = [
        _UINTPTR_TYPE,
        ctypes.c_uint32,
        ctypes.c_uint32,
        ctypes.POINTER(GlassParamsV1),
    ]
    lib.dkm_attach_v1.restype = ctypes.c_int32

    lib.dkm_update_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(GlassParamsV1)]
    lib.dkm_update_v1.restype = ctypes.c_int32

    lib.dkm_set_visible.argtypes = [_UINTPTR_TYPE, ctypes.c_int32]
    lib.dkm_set_visible.restype = ctypes.c_int32

    lib.dkm_set_opacity.argtypes = [_UINTPTR_TYPE, ctypes.c_float]
    lib.dkm_set_opacity.restype = ctypes.c_int32

    lib.dkm_set_bubble_beak.argtypes = [_UINTPTR_TYPE, ctypes.c_float, ctypes.c_int32]
    lib.dkm_set_bubble_beak.restype = ctypes.c_int32

    lib.dkm_resize.argtypes = [_UINTPTR_TYPE, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_float]
    lib.dkm_resize.restype = ctypes.c_int32

    lib.dkm_sync.argtypes = [_UINTPTR_TYPE]
    lib.dkm_sync.restype = ctypes.c_int32

    lib.dkm_paint_control_v1.argtypes = [
        _UINTPTR_TYPE,
        _UINTPTR_TYPE,
        ctypes.POINTER(ControlShapeV1),
        ctypes.c_size_t,
    ]
    lib.dkm_paint_control_v1.restype = ctypes.c_int32

    lib.dkm_remove_control.argtypes = [_UINTPTR_TYPE, _UINTPTR_TYPE]
    lib.dkm_remove_control.restype = ctypes.c_int32

    lib.dkm_detach.argtypes = [_UINTPTR_TYPE]
    lib.dkm_detach.restype = None

    lib.dkm_query_result_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(MaterialResult)]
    lib.dkm_query_result_v1.restype = ctypes.c_int32

    lib.dkm_last_error.argtypes = []
    lib.dkm_last_error.restype = ctypes.c_int32

    # Added in DKMaterial 1.1.0; older DLLs simply lack them.
    if hasattr(lib, "dkm_query_host_hwnd"):
        lib.dkm_query_host_hwnd.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(_UINTPTR_TYPE)]
        lib.dkm_query_host_hwnd.restype = ctypes.c_int32
    if hasattr(lib, "dkm_query_param_spec_v1"):
        lib.dkm_query_param_spec_v1.argtypes = [ctypes.c_uint32, ctypes.POINTER(MaterialParamSpecV1)]
        lib.dkm_query_param_spec_v1.restype = ctypes.c_int32
        lib.dkm_query_session_param_spec_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(MaterialParamSpecV1)]
        lib.dkm_query_session_param_spec_v1.restype = ctypes.c_int32
    if hasattr(lib, "dkm_set_glass_edge_v1"):
        lib.dkm_set_glass_edge_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(GlassEdgeV1)]
        lib.dkm_set_glass_edge_v1.restype = ctypes.c_int32
        lib.dkm_query_glass_edge_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(GlassEdgeV1)]
        lib.dkm_query_glass_edge_v1.restype = ctypes.c_int32
        lib.dkm_query_glass_edge_spec_v1.argtypes = [ctypes.c_uint32, ctypes.POINTER(GlassEdgeSpecV1)]
        lib.dkm_query_glass_edge_spec_v1.restype = ctypes.c_int32
    if hasattr(lib, "dkm_set_glass_tone_v1"):
        lib.dkm_set_glass_tone_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(GlassToneV1)]
        lib.dkm_set_glass_tone_v1.restype = ctypes.c_int32
        lib.dkm_query_glass_tone_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(GlassToneV1)]
        lib.dkm_query_glass_tone_v1.restype = ctypes.c_int32
    if hasattr(lib, "dkm_set_elevation_v1"):
        lib.dkm_set_elevation_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(ElevationV1)]
        lib.dkm_set_elevation_v1.restype = ctypes.c_int32
        lib.dkm_query_elevation_v1.argtypes = [_UINTPTR_TYPE, ctypes.POINTER(ElevationV1)]
        lib.dkm_query_elevation_v1.restype = ctypes.c_int32


def load_library(dll_path: Optional[os.PathLike[str] | str] = None) -> ctypes.WinDLL:
    global _CACHED_LIB
    if dll_path is None and _CACHED_LIB is not None:
        return _CACHED_LIB

    if dll_path is not None:
        lib = ctypes.WinDLL(str(dll_path))
        _configure_signatures(lib)
        return lib

    last_err: Optional[Exception] = None
    for candidate in _candidate_dll_paths():
        if candidate.is_file() or str(candidate) == "DKMaterial.dll":
            try:
                lib = ctypes.WinDLL(str(candidate))
                _configure_signatures(lib)
                _CACHED_LIB = lib
                return lib
            except OSError as exc:
                last_err = exc
    raise FileNotFoundError(f"Could not locate DKMaterial.dll (set DKMATERIAL_DLL): {last_err}")


def _check(op: str, hr: int) -> None:
    if hr < 0:
        raise MaterialError(op, hr)


def query_capabilities(dll_path: Optional[os.PathLike[str] | str] = None) -> CapabilitiesSnapshot:
    lib = load_library(dll_path)
    caps = DkmCapabilitiesV1()
    caps.structSize = ctypes.sizeof(DkmCapabilitiesV1)
    caps.abiVersion = ABI_VERSION_1
    _check("dkm_query_capabilities_v1", lib.dkm_query_capabilities_v1(ctypes.byref(caps)))
    return CapabilitiesSnapshot(
        os_major=caps.osMajor,
        os_minor=caps.osMinor,
        os_build=caps.osBuild,
        dwm_composition_enabled=bool(caps.dwmCompositionEnabled),
        transparency_enabled=bool(caps.transparencyEnabled),
        high_contrast_enabled=bool(caps.highContrastEnabled),
        screen_reader_active=bool(caps.screenReaderActive),
        remote_session=bool(caps.remoteSession),
        system_backdrop_supported=bool(caps.systemBackdropSupported),
        backdrop_allowed=bool(caps.backdropAllowed),
    )


def _new_spec() -> MaterialParamSpecV1:
    spec = MaterialParamSpecV1()
    spec.structSize = ctypes.sizeof(MaterialParamSpecV1)
    spec.abiVersion = ABI_VERSION_1
    return spec


def material_param_spec(kind: MaterialKind, dll_path: Optional[os.PathLike[str] | str] = None) -> MaterialParamSpecV1:
    """Parameters `kind` reads on its primary backend (requires DKMaterial 1.1.0+)."""
    lib = load_library(dll_path)
    spec = _new_spec()
    _check("dkm_query_param_spec_v1", lib.dkm_query_param_spec_v1(int(kind), ctypes.byref(spec)))
    return spec


def glass_edge_spec(kind: MaterialKind, dll_path: Optional[os.PathLike[str] | str] = None) -> GlassEdgeSpecV1:
    """Glass edge ranges and defaults for `kind` (requires DKMaterial 1.2.0+)."""
    lib = load_library(dll_path)
    spec = GlassEdgeSpecV1()
    spec.structSize = ctypes.sizeof(GlassEdgeSpecV1)
    spec.abiVersion = ABI_VERSION_1
    _check("dkm_query_glass_edge_spec_v1", lib.dkm_query_glass_edge_spec_v1(int(kind), ctypes.byref(spec)))
    return spec


class MaterialSession:
    """Managed Win32 HWND session backed by DKMaterial.dll."""

    def __init__(self, dll_path: Optional[os.PathLike[str] | str] = None) -> None:
        self._lib = load_library(dll_path)
        self._hwnd: int = 0

    def __enter__(self) -> "MaterialSession":
        return self

    def __exit__(self, *_: object) -> None:
        self.detach()

    @property
    def hwnd(self) -> int:
        return self._hwnd

    @property
    def active(self) -> bool:
        return self._hwnd != 0

    def attach(
        self,
        hwnd: int,
        role: SurfaceRole,
        kind: MaterialKind,
        params: GlassParamsV1,
    ) -> MaterialResult:
        hwnd_val = int(hwnd)
        if self._hwnd and self._hwnd != hwnd_val:
            # One session object tracks one window; release the previous one first.
            self.detach()
        _check(
            "dkm_attach_v1",
            self._lib.dkm_attach_v1(hwnd_val, int(role), int(kind), ctypes.byref(params)),
        )
        self._hwnd = hwnd_val
        return self.query_result()

    def update(self, params: GlassParamsV1) -> None:
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        _check("dkm_update_v1", self._lib.dkm_update_v1(self._hwnd, ctypes.byref(params)))

    def set_visible(self, visible: bool) -> None:
        if self._hwnd:
            _check("dkm_set_visible", self._lib.dkm_set_visible(self._hwnd, 1 if visible else 0))

    def set_opacity(self, opacity: float) -> None:
        if self._hwnd:
            _check("dkm_set_opacity", self._lib.dkm_set_opacity(self._hwnd, float(opacity)))

    def set_bubble_beak(self, beak_height_dip: float, direction: int) -> None:
        if self._hwnd:
            _check(
                "dkm_set_bubble_beak",
                self._lib.dkm_set_bubble_beak(self._hwnd, float(beak_height_dip), int(direction)),
            )

    def resize(self, width_px: int, height_px: int, dpi: float = 96.0) -> None:
        if self._hwnd:
            _check(
                "dkm_resize",
                self._lib.dkm_resize(self._hwnd, int(width_px), int(height_px), float(dpi)),
            )

    def sync(self) -> None:
        if self._hwnd:
            _check("dkm_sync", self._lib.dkm_sync(self._hwnd))

    def paint_control(self, child_hwnd: int, shapes: Iterable[ControlShapeV1]) -> None:
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        shape_list = list(shapes)
        if shape_list:
            arr = (ControlShapeV1 * len(shape_list))(*shape_list)
            ptr = ctypes.cast(arr, ctypes.POINTER(ControlShapeV1))
        else:
            ptr = ctypes.POINTER(ControlShapeV1)()
        _check(
            "dkm_paint_control_v1",
            self._lib.dkm_paint_control_v1(self._hwnd, int(child_hwnd), ptr, len(shape_list)),
        )

    def remove_control(self, child_hwnd: int) -> None:
        if self._hwnd:
            _check("dkm_remove_control", self._lib.dkm_remove_control(self._hwnd, int(child_hwnd)))

    def query_result(self) -> MaterialResult:
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        res = MaterialResult()
        _check("dkm_query_result_v1", self._lib.dkm_query_result_v1(self._hwnd, ctypes.byref(res)))
        return res

    def param_spec(self) -> MaterialParamSpecV1:
        """Parameters the backend this window actually got reads."""
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        spec = _new_spec()
        _check(
            "dkm_query_session_param_spec_v1",
            self._lib.dkm_query_session_param_spec_v1(self._hwnd, ctypes.byref(spec)),
        )
        return spec

    def host_hwnd(self) -> int:
        """Companion backdrop window behind the owner (0 for DWM / solid backends)."""
        if not self._hwnd or not hasattr(self._lib, "dkm_query_host_hwnd"):
            return 0
        out = _UINTPTR_TYPE(0)
        _check("dkm_query_host_hwnd", self._lib.dkm_query_host_hwnd(self._hwnd, ctypes.byref(out)))
        return int(out.value)

    def set_glass_edge(self, edge: Optional[GlassEdgeV1]) -> None:
        """Glass edge for this window; None goes back to the material's default (1.2.0+)."""
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        ptr = ctypes.byref(edge) if edge is not None else ctypes.POINTER(GlassEdgeV1)()
        _check("dkm_set_glass_edge_v1", self._lib.dkm_set_glass_edge_v1(self._hwnd, ptr))

    def glass_edge(self) -> GlassEdgeV1:
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        out = GlassEdgeV1()
        out.structSize = ctypes.sizeof(GlassEdgeV1)
        _check("dkm_query_glass_edge_v1", self._lib.dkm_query_glass_edge_v1(self._hwnd, ctypes.byref(out)))
        return out

    def set_glass_tone(self, tone: Optional[GlassToneV1]) -> None:
        """Glass tone (light floor / dark ceiling) for this window; None turns it off (1.2.0+)."""
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        ptr = ctypes.byref(tone) if tone is not None else ctypes.POINTER(GlassToneV1)()
        _check("dkm_set_glass_tone_v1", self._lib.dkm_set_glass_tone_v1(self._hwnd, ptr))

    def glass_tone(self) -> GlassToneV1:
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        out = GlassToneV1()
        out.structSize = ctypes.sizeof(GlassToneV1)
        _check("dkm_query_glass_tone_v1", self._lib.dkm_query_glass_tone_v1(self._hwnd, ctypes.byref(out)))
        return out

    def set_elevation(self, elevation: Optional[ElevationV1]) -> None:
        """Outline and shadow for this window; None goes back to the default (1.4.0+)."""
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        ptr = ctypes.byref(elevation) if elevation is not None else ctypes.POINTER(ElevationV1)()
        _check("dkm_set_elevation_v1", self._lib.dkm_set_elevation_v1(self._hwnd, ptr))

    def elevation(self) -> ElevationV1:
        if not self._hwnd:
            raise RuntimeError("MaterialSession is not attached")
        out = ElevationV1()
        out.structSize = ctypes.sizeof(ElevationV1)
        _check("dkm_query_elevation_v1", self._lib.dkm_query_elevation_v1(self._hwnd, ctypes.byref(out)))
        return out

    def detach(self) -> None:
        if self._hwnd:
            self._lib.dkm_detach(self._hwnd)
            self._hwnd = 0
