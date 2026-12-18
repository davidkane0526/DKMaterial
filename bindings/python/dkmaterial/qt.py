"""Lightweight PySide6 / PyQt6 integration helper (no hard Qt dependency)."""

from __future__ import annotations

from typing import Any, Optional

from .native import MaterialSession
from .types import BlendPolicy, GlassFlags, GlassParamsV1, MaterialKind, MaterialResult, SurfaceRole


def _load_qt_core() -> Any:
    try:
        from PySide6 import QtCore  # type: ignore
        return QtCore
    except ImportError:
        from PyQt6 import QtCore  # type: ignore
        return QtCore


class QtMaterialHost:
    """Attaches a DKMaterial session to a top-level QWidget and syncs Win32 events."""

    def __init__(
        self,
        widget: Any,
        *,
        role: SurfaceRole = SurfaceRole.MAIN_PANEL,
        kind: MaterialKind = MaterialKind.PERSISTENT_ACRYLIC,
        params: Optional[GlassParamsV1] = None,
        dll_path: Optional[str] = None,
    ) -> None:
        self._widget = widget
        self._role = role
        self._kind = kind
        self._params = params or GlassParamsV1(
            flags=GlassFlags.DARK | GlassFlags.PERSISTENT,
            blend_policy=BlendPolicy.SINGLE_LAYER_HOST,
        )
        self._session = MaterialSession(dll_path=dll_path)
        self._qt_core = _load_qt_core()
        self._filter = self._create_event_filter()
        self._prepare_widget()

    def _prepare_widget(self) -> None:
        Qt = self._qt_core.Qt
        self._widget.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self._widget.installEventFilter(self._filter)
        if self._widget.testAttribute(Qt.WidgetAttribute.WA_WState_Created):
            self._attach_now()

    def _create_event_filter(self) -> Any:
        QtCore = self._qt_core
        host = self

        class _Filter(QtCore.QObject):
            def eventFilter(self, watched: Any, event: Any) -> bool:
                if watched is host._widget:
                    et = event.type()
                    if et == QtCore.QEvent.Type.WinIdChange:
                        host.detach()
                    elif et == QtCore.QEvent.Type.Show:
                        host._ensure_attached()
                        host._session.set_visible(True)
                        host._sync_geometry()
                    elif et == QtCore.QEvent.Type.Hide:
                        host._session.set_visible(False)
                    elif et in (
                        QtCore.QEvent.Type.Resize,
                        QtCore.QEvent.Type.Move,
                        QtCore.QEvent.Type.WindowStateChange,
                    ):
                        if host._session.active:
                            host._sync_geometry()
                    elif et == QtCore.QEvent.Type.Destroy:
                        host.detach()
                return False

        return _Filter(self._widget)

    def _attach_now(self) -> MaterialResult:
        hwnd = int(self._widget.winId())
        res = self._session.attach(hwnd, self._role, self._kind, self._params)
        self._session.set_visible(bool(self._widget.isVisible()))
        self._sync_geometry()
        return res

    def _ensure_attached(self) -> None:
        if not self._session.active:
            self._attach_now()

    def _sync_geometry(self) -> None:
        if not self._session.active:
            return
        dpr = float(getattr(self._widget, "devicePixelRatioF", lambda: 1.0)())
        width_px = max(1, int(round(self._widget.width() * dpr)))
        height_px = max(1, int(round(self._widget.height() * dpr)))
        self._session.resize(width_px, height_px, 96.0 * dpr)
        self._session.sync()

    def update(self, params: GlassParamsV1) -> None:
        self._params = params
        if self._session.active:
            self._session.update(params)

    def set_opacity(self, opacity: float) -> None:
        self._session.set_opacity(opacity)

    def set_bubble_beak(self, beak_height_dip: float, direction: int) -> None:
        self._session.set_bubble_beak(beak_height_dip, direction)

    def detach(self) -> None:
        self._session.detach()


def attach_qt_widget(
    widget: Any,
    *,
    role: SurfaceRole = SurfaceRole.MAIN_PANEL,
    kind: MaterialKind = MaterialKind.PERSISTENT_ACRYLIC,
    params: Optional[GlassParamsV1] = None,
    dll_path: Optional[str] = None,
) -> QtMaterialHost:
    """Attach DKMaterial to a PySide6/PyQt6 QWidget and keep a reference on it."""
    host = QtMaterialHost(widget, role=role, kind=kind, params=params, dll_path=dll_path)
    setattr(widget, "_dkmaterial_host", host)
    return host
