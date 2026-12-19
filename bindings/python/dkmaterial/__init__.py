"""DKMaterial Python & Qt bindings."""

from .native import MaterialError, MaterialSession, load_library, query_capabilities
from .qt import QtMaterialHost, attach_qt_widget
from .types import (
    ABI_VERSION_1,
    Backend,
    BlendPolicy,
    CapabilitiesSnapshot,
    ControlShapeV1,
    FallbackReason,
    GlassFlags,
    GlassParamsV1,
    MaterialKind,
    MaterialResult,
    SurfaceRole,
)

__all__ = [
    "ABI_VERSION_1",
    "Backend",
    "BlendPolicy",
    "CapabilitiesSnapshot",
    "ControlShapeV1",
    "FallbackReason",
    "GlassFlags",
    "GlassParamsV1",
    "MaterialError",
    "MaterialKind",
    "MaterialResult",
    "MaterialSession",
    "QtMaterialHost",
    "SurfaceRole",
    "attach_qt_widget",
    "load_library",
    "query_capabilities",
]

__version__ = "1.1.0"
