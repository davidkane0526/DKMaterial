#include "MaterialInternal.h"

namespace dk::material {

namespace {
using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);

void queryOsVersion(std::uint32_t& major, std::uint32_t& minor, std::uint32_t& build) noexcept {
    major = 0;
    minor = 0;
    build = 0;
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0) {
                major = info.dwMajorVersion;
                minor = info.dwMinorVersion;
                build = info.dwBuildNumber;
                return;
            }
        }
    }
}
} // namespace

CapabilitiesSnapshot queryCapabilities() noexcept {
    CapabilitiesSnapshot snap{};
    queryOsVersion(snap.osMajor, snap.osMinor, snap.osBuild);

    BOOL dwmComp = FALSE;
    snap.dwmCompositionEnabled = SUCCEEDED(DwmIsCompositionEnabled(&dwmComp)) && dwmComp != FALSE;

    DWORD value = 1;
    DWORD size = sizeof(value);
    const LONG regStatus = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"EnableTransparency",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size);
    snap.transparencyEnabled = (regStatus == ERROR_SUCCESS)
        ? (value != 0)
        : (regStatus == ERROR_FILE_NOT_FOUND || regStatus == ERROR_PATH_NOT_FOUND);

    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    snap.highContrastEnabled =
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) != FALSE &&
        (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;

    BOOL reader = FALSE;
    snap.screenReaderActive =
        SystemParametersInfoW(SPI_GETSCREENREADER, 0, &reader, 0) != FALSE && reader != FALSE;

    snap.remoteSession = GetSystemMetrics(SM_REMOTESESSION) != 0;

    snap.backdropAllowed =
        snap.dwmCompositionEnabled &&
        snap.transparencyEnabled &&
        !snap.highContrastEnabled;

    snap.systemBackdropSupported =
        snap.backdropAllowed &&
        (snap.osMajor > 10 || (snap.osMajor == 10 && snap.osBuild >= 22621));

    return snap;
}

bool isMaterialAllowed() noexcept {
    return queryCapabilities().backdropAllowed;
}

bool supportsDwmSystemBackdrop() noexcept {
    return queryCapabilities().systemBackdropSupported;
}

GlassParamsV1 calibrateDesktopAcrylicParams(const GlassParamsV1& requested, SurfaceRole role) noexcept {
    GlassParamsV1 out = requested;
    normalizeParams(out);
    const bool dark = isDark(out);
    // Initial M2 starting calibration mapping (to be tuned against SDK baseline screenshots):
    // Windows 11 DesktopAcrylicController uses ~30px Gaussian blur, boosted color saturation
    // (~1.25x-1.5x), and a Luminosity layer + Tint layer.
    // Daste mode 3 stores:
    //   tint -> DasteSystemAcrylicTint (0..100, default 12)
    //   systemLuminosity -> DasteSystemAcrylicLuminosity (0..100, default 65)
    //   overlay -> DasteAcrylicTint (0..100, default 12, drawn by D2DRenderer on foreground)
    const float lumNorm = out.systemLuminosity / 100.f;
    out.blur = 34.f;
    out.saturation = dark ? 116.f : 112.f;
    // Calibrated against Windows 11 DesktopAcrylicController (Round 2):
    // Fine-tunes dark/light luminosity ramps across tint/luminosity sweeps (low/default/mid/high).
    const float darkShift = clampRange(lumNorm * 68.f, 0.f, 80.f);
    const float lightShift = clampRange(4.f + lumNorm * 71.f, 0.f, 82.f);
    out.brightness = dark ? clampRange(100.f - darkShift, 18.f, 100.f)
                          : clampRange(100.f + lightShift, 100.f, 182.f);
    // Keep foreground D2DRenderer drawing panel overlay without double-tinting main panel
    out.blendPolicy = (role == SurfaceRole::MainPanel)
        ? BlendPolicy::DasteMultiLayer
        : BlendPolicy::SingleLayerHost;
    out.shadowStrength = 0.f;
    out.flags |= kGlassFlagPersistent;
    return out;
}

} // namespace dk::material
