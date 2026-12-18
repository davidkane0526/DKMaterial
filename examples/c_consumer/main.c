#include <DKMaterial/MaterialABI.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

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

    printf("C11 ABI consumer check passed | OS %u.%u.%u | backdropAllowed=%u | dwmSystem=%u\n",
           caps.osMajor,
           caps.osMinor,
           caps.osBuild,
           (unsigned)caps.backdropAllowed,
           (unsigned)caps.systemBackdropSupported);
    return 0;
}
