"""DKMaterial Python & Qt bindings."""

from .native import (
    MaterialError,
    MaterialSession,
    glass_edge_spec,
    load_library,
    material_param_spec,
    query_capabilities,
)
from .qt import QtMaterialHost, attach_qt_widget
from .types import (
    ABI_VERSION_1,
    Backend,
    BlendPolicy,
    CapabilitiesSnapshot,
    ControlShapeV1,
    ElevationV1,
    FallbackReason,
    GlassEdgeSpecV1,
    GlassEdgeV1,
    GlassFlags,
    GlassToneV1,
    GlassParamsV1,
    MaterialKind,
    MaterialParam,
    MaterialParamSpecV1,
    MaterialResult,
    ParamRangeV1,
    SurfaceRole,
)

__all__ = [
    "ABI_VERSION_1",
    "Backend",
    "BlendPolicy",
    "CapabilitiesSnapshot",
    "ControlShapeV1",
    "ElevationV1",
    "FallbackReason",
    "GlassEdgeSpecV1",
    "GlassEdgeV1",
    "GlassFlags",
    "GlassToneV1",
    "GlassParamsV1",
    "MaterialError",
    "MaterialKind",
    "MaterialParam",
    "MaterialParamSpecV1",
    "MaterialResult",
    "ParamRangeV1",
    "MaterialSession",
    "QtMaterialHost",
    "SurfaceRole",
    "attach_qt_widget",
    "glass_edge_spec",
    "load_library",
    "material_param_spec",
    "query_capabilities",
]

__version__ = "1.4.0"
