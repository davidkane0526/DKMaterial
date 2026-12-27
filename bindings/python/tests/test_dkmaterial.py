"""End-to-end test for DKMaterial Python ctypes binding and DKMaterial.dll."""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from dkmaterial import (  # noqa: E402
    ABI_VERSION_1,
    Backend,
    BlendPolicy,
    ControlShapeV1,
    ElevationV1,
    GlassEdgeV1,
    GlassToneV1,
    GlassFlags,
    GlassParamsV1,
    MaterialKind,
    MaterialResult,
    MaterialSession,
    SurfaceRole,
    glass_edge_spec,
    load_library,
    query_capabilities,
)


WNDPROC = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)


class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.UINT),
        ("style", wintypes.UINT),
        ("lpfnWndProc", WNDPROC),
        ("cbClsExtra", ctypes.c_int),
        ("cbWndExtra", ctypes.c_int),
        ("hInstance", wintypes.HINSTANCE),
        ("hIcon", wintypes.HICON),
        ("hCursor", wintypes.HANDLE),
        ("hbrBackground", wintypes.HBRUSH),
        ("lpszMenuName", wintypes.LPCWSTR),
        ("lpszClassName", wintypes.LPCWSTR),
        ("hIconSm", wintypes.HICON),
    ]


def create_test_window_pair() -> tuple[int, int]:
    user32 = ctypes.windll.user32
    kernel32 = ctypes.windll.kernel32
    user32.DefWindowProcW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    user32.DefWindowProcW.restype = ctypes.c_ssize_t

    @WNDPROC
    def wnd_proc(hwnd: int, msg: int, wp: int, lp: int) -> int:
        return user32.DefWindowProcW(hwnd, msg, wp, lp)

    hinst = kernel32.GetModuleHandleW(None)
    cls_name = "DKMaterialPythonTestWindow"
    wc = WNDCLASSEXW()
    wc.cbSize = ctypes.sizeof(WNDCLASSEXW)
    wc.lpfnWndProc = wnd_proc
    wc.hInstance = hinst
    wc.lpszClassName = cls_name
    user32.RegisterClassExW(ctypes.byref(wc))

    WS_POPUP = 0x80000000
    WS_CHILD = 0x40000000
    WS_VISIBLE = 0x10000000
    WS_EX_TOOLWINDOW = 0x00000080
    WS_EX_NOACTIVATE = 0x08000000

    parent = user32.CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        cls_name,
        "DKMaterial Python Parent",
        WS_POPUP,
        20,
        20,
        360,
        220,
        None,
        None,
        hinst,
        None,
    )
    assert parent, "Failed to create Win32 test window"

    child = user32.CreateWindowExW(
        0,
        "STATIC",
        "Child",
        WS_CHILD | WS_VISIBLE,
        16,
        16,
        120,
        32,
        parent,
        None,
        hinst,
        None,
    )
    assert child, "Failed to create child control window"
    # Keep callback alive across window lifetime
    create_test_window_pair._wnd_proc = wnd_proc  # type: ignore[attr-defined]
    return int(parent), int(child)


def main() -> int:
    assert ctypes.sizeof(GlassParamsV1) == 52
    assert ctypes.sizeof(ControlShapeV1) == 24
    assert ctypes.sizeof(MaterialResult) == 20
    assert ctypes.sizeof(GlassEdgeV1) == 24
    assert ctypes.sizeof(GlassToneV1) == 20
    assert ctypes.sizeof(ElevationV1) == 32
    edge_spec = glass_edge_spec(MaterialKind.LIQUID_GLASS)
    assert edge_spec.supported == 1 and 2.6 < edge_spec.thickness.defaultValue < 2.7

    lib = load_library()
    assert lib.dkm_abi_version() == ABI_VERSION_1

    caps = query_capabilities()
    assert caps.os_major >= 10

    parent, child = create_test_window_pair()
    user32 = ctypes.windll.user32
    try:
        params = GlassParamsV1(
            rgb=0x20242C,
            blur=24.0,
            tint=14.0,
            overlay=30.0,
            saturation=112.0,
            brightness=100.0,
            corner_radius_dip=8.0,
            shadow_strength=20.0,
            flags=GlassFlags.DARK | GlassFlags.PERSISTENT,
            blend_policy=BlendPolicy.SINGLE_LAYER_HOST,
        )
        with MaterialSession() as session:
            result = session.attach(
                parent,
                SurfaceRole.DIALOG,
                MaterialKind.PERSISTENT_ACRYLIC,
                params,
            )
            if caps.backdrop_allowed:
                assert result.actual_backend == Backend.COMPOSITION_GLASS
                session.set_visible(True)
                session.set_opacity(0.92)
                session.set_bubble_beak(8.0, 1)
                session.resize(360, 220, 96.0)
                session.sync()
                session.paint_control(
                    child,
                    [ControlShapeV1(left=0, top=0, right=120, bottom=32, radius=6.0, colorRef=0x00403020)],
                )
                session.remove_control(child)
                params.blur = 18.0
                session.update(params)
                session.set_glass_edge(GlassEdgeV1.make(4.0, 4, 300.0, 120.0))
                edge = session.glass_edge()
                assert edge.layers == 4 and abs(edge.thicknessDip - 4.0) < 1e-5
                session.set_glass_edge(None)
                assert session.glass_edge().thicknessDip == 0.0
                session.set_glass_tone(GlassToneV1.make(0.78, 0.3, 0.75))
                tone = session.glass_tone()
                assert abs(tone.floor - 0.78) < 1e-5 and abs(tone.ceiling - 0.3) < 1e-5
                assert abs(tone.exponent - 0.75) < 1e-5
                session.set_glass_tone(None)
                assert session.glass_tone().floor == 0.0
                session.set_elevation(ElevationV1.menu(dark=True))
                assert abs(session.elevation().shadowOpacity - 18.0) < 1e-5
                session.set_elevation(None)
                default = session.elevation()  # the presets here match menuElevation() in C++
                if default.outlineDip > 0.0:
                    for dark in (False, True):
                        preset = ElevationV1.menu(dark)
                        if default.flags == preset.flags:
                            assert bytes(default) == bytes(preset)
        print(
            f"Python DKMaterial test passed | OS={caps.os_major}.{caps.os_minor}.{caps.os_build} "
            f"backdrop_allowed={caps.backdrop_allowed}"
        )
    finally:
        user32.DestroyWindow(parent)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
