#include <DKMaterial/MaterialABI.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The C declarations in MaterialABI.h are written separately from the C++ ones;
   keep their layout pinned to what CAbiBridge.cpp asserts on the C++ side. */
_Static_assert(sizeof(DkmGlassParamsV1) == 52, "DkmGlassParamsV1 layout changed");
_Static_assert(offsetof(DkmGlassParamsV1, blendPolicy) == 48, "DkmGlassParamsV1 layout changed");
_Static_assert(sizeof(DkmControlShapeV1) == 24, "DkmControlShapeV1 layout changed");
_Static_assert(sizeof(DkmMaterialResult) == 20, "DkmMaterialResult layout changed");
_Static_assert(sizeof(DkmCapabilitiesV1) == 28, "DkmCapabilitiesV1 layout changed");
_Static_assert(sizeof(DkmMaterialParamSpecV1) == 116, "DkmMaterialParamSpecV1 layout changed");
_Static_assert(offsetof(DkmMaterialParamSpecV1, blur) == 20, "DkmMaterialParamSpecV1 layout changed");
_Static_assert(DKM_BACKEND_SOLID_COLOR == 8 && DKM_GLASS_FLAG_SOLID_FALLBACK == (1u << 8), "enum values changed");

int main(void) {
    assert(dkm_abi_version() == DKM_ABI_VERSION_1);

    DkmCapabilitiesV1 caps;
    memset(&caps, 0, sizeof(caps));
    caps.structSize = sizeof(caps);
    assert(dkm_query_capabilities_v1(&caps) == 0);
    assert(caps.abiVersion == DKM_ABI_VERSION_1);
    assert(caps.osMajor >= 10u);

    DkmGlassParamsV1 gp;
    memset(&gp, 0, sizeof(gp));
    gp.structSize = sizeof(gp);
    gp.abiVersion = DKM_ABI_VERSION_1;
    gp.rgb = 0x20242Cu;
    gp.blur = 26.f;
    gp.tint = 12.f;
    gp.overlay = 12.f;
    gp.saturation = 100.f;
    gp.brightness = 100.f;
    gp.systemLuminosity = 65.f;
    gp.cornerRadiusDip = 8.f;
    gp.flags = DKM_GLASS_FLAG_DARK | DKM_GLASS_FLAG_PERSISTENT;
    gp.blendPolicy = DKM_BLEND_MULTI_LAYER_HOST;

    /* Invalid HWND must fail gracefully without crashing. */
    assert(dkm_attach_v1(0, DKM_ROLE_MAIN_PANEL, DKM_MATERIAL_PERSISTENT_ACRYLIC, &gp) != 0);
    assert(dkm_paint_control_v1(0, 0, NULL, 0) != 0);
    {
        uintptr_t host = 1;
        assert(dkm_query_host_hwnd(0, &host) != 0);
        assert(host == 0);
        assert(dkm_query_host_hwnd(0, NULL) != 0);
    }
    {
        DkmMaterialParamSpecV1 spec;
        memset(&spec, 0, sizeof(spec));
        spec.structSize = sizeof(spec);
        assert(dkm_query_param_spec_v1(DKM_MATERIAL_LIQUID_GLASS, &spec) == 0);
        assert(spec.backend == DKM_BACKEND_OPTICAL_GLASS);
        assert((spec.supported & DKM_PARAM_BLUR) != 0);
        assert((spec.supported & DKM_PARAM_BUBBLE_BEAK) == 0);
        assert((spec.supported & DKM_PARAM_LUMINOSITY) == 0);
        assert(dkm_query_param_spec_v1(DKM_MATERIAL_MICA, &spec) == 0);
        assert(spec.supported == (DKM_PARAM_DARK_THEME | DKM_PARAM_CORNER_RADIUS));
        assert(dkm_query_param_spec_v1(99u, &spec) != 0);
        spec.structSize = 4;
        assert(dkm_query_param_spec_v1(DKM_MATERIAL_MICA, &spec) != 0);
    }

    {
        /* Glass edge (1.2.0): C layout matches the C++ struct (24 / 68 bytes). */
        DkmGlassEdgeSpecV1 espec;
        DkmGlassEdgeV1 edge;
        memset(&espec, 0, sizeof(espec));
        espec.structSize = sizeof(espec);
        assert(dkm_query_glass_edge_spec_v1(DKM_MATERIAL_LIQUID_GLASS, &espec) == 0);
        assert(espec.supported == 1u && espec.backend == DKM_BACKEND_OPTICAL_GLASS);
        assert(espec.thickness.defaultValue > 2.6f && espec.thickness.defaultValue < 2.7f);
        assert(espec.layers.minValue == 1.f && espec.layers.maxValue == 8.f);
        assert(dkm_query_glass_edge_spec_v1(DKM_MATERIAL_MICA, &espec) == 0 && espec.supported == 0u);
        memset(&edge, 0, sizeof(edge));
        edge.structSize = sizeof(edge);
        edge.abiVersion = DKM_ABI_VERSION_1;
        edge.thicknessDip = 4.f;
        edge.layers = 4u;
        edge.lightAngleDeg = 315.f;
        edge.intensity = 100.f;
        assert(dkm_set_glass_edge_v1(0, &edge) != 0);
        assert(dkm_query_glass_edge_v1(0, &edge) != 0);
    }
    _Static_assert(sizeof(DkmGlassEdgeV1) == 24 && sizeof(DkmGlassEdgeSpecV1) == 68, "edge layout changed");
    _Static_assert(DKM_PARAM_GLASS_EDGE == (1u << 13), "enum values changed");
    {
        /* Glass tone (1.2.0): 20 bytes; modes 3 and 8 read it, mode 6 does not. */
        DkmMaterialParamSpecV1 tspec;
        DkmGlassToneV1 tone;
        memset(&tspec, 0, sizeof(tspec));
        tspec.structSize = sizeof(tspec);
        assert(dkm_query_param_spec_v1(DKM_MATERIAL_DESKTOP_ACRYLIC, &tspec) == 0 &&
               (tspec.supported & DKM_PARAM_GLASS_TONE) != 0u);
        assert(dkm_query_param_spec_v1(DKM_MATERIAL_LIQUID_GLASS, &tspec) == 0 &&
               (tspec.supported & DKM_PARAM_GLASS_TONE) == 0u);
        memset(&tone, 0, sizeof(tone));
        tone.structSize = sizeof(tone);
        tone.abiVersion = DKM_ABI_VERSION_1;
        tone.floor = 0.78f;
        tone.ceiling = 0.3f;
        tone.exponent = 0.75f;
        assert(dkm_set_glass_tone_v1(0, &tone) != 0);
        assert(dkm_query_glass_tone_v1(0, &tone) != 0);
    }
    _Static_assert(sizeof(DkmGlassToneV1) == 20 && DKM_PARAM_GLASS_TONE == (1u << 14), "tone layout changed");

    printf("C11 ABI consumer check passed | OS %u.%u.%u | backdropAllowed=%u | dwmSystem=%u\n",
           caps.osMajor,
           caps.osMinor,
           caps.osBuild,
           (unsigned)caps.backdropAllowed,
           (unsigned)caps.systemBackdropSupported);
    return 0;
}
