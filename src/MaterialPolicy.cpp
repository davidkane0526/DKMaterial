#include "MaterialInternal.h"
#include <cmath>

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
    // Calibrated against Windows 11 DesktopAcrylicController: ~34px blur at the default
    // blur of 26, boosted saturation, plus a luminosity layer (see
    // calibratedLuminosityOverlay) driven by systemLuminosity.
    //
    // Up to 1.0 this replaced blur, saturation, brightness and shadow with fixed values,
    // so the caller's settings had no effect in mode 3. They now scale the calibration:
    // default parameters (blur 26, saturation 100, brightness 100) give the same result
    // as before, and moving a slider moves mode 3 as well.
    constexpr float kDefaultBlur = 26.f;
    constexpr float kCalibratedBlur = 34.f;
    out.blur = clampRange(out.blur * (kCalibratedBlur / kDefaultBlur), 0.f, 100.f);
    out.saturation = clampRange(out.saturation * (dark ? 1.16f : 1.12f), 0.f, 200.f);
    // brightness and shadowStrength pass through unchanged.
    // Keep the foreground D2DRenderer drawing the panel overlay without double-tinting
    // the main panel.
    out.blendPolicy = (role == SurfaceRole::MainPanel)
        ? BlendPolicy::DasteMultiLayer
        : BlendPolicy::SingleLayerHost;
    out.flags |= kGlassFlagPersistent | detail::kGlassFlagInternalLuminosityLayer;
    return out;
}

namespace detail {

float calibratedLuminosityOverlay(const GlassParamsV1& params) noexcept {
    // Same ramps as the 1.0 calibration, which expressed them as brightness:
    // dark: 100 - clamp(lum * 68, 0, 80); light: 100 + clamp(4 + lum * 71, 0, 82).
    const float lumNorm = clampRange(params.systemLuminosity, 0.f, 100.f) / 100.f;
    if (isDark(params)) {
        return -clampRange(lumNorm * 68.f, 0.f, 80.f) / 100.f;
    }
    return clampRange(4.f + lumNorm * 71.f, 0.f, 82.f) / 100.f;
}

float exposureForBrightness(float brightness) noexcept {
    const float gain = clampRange(brightness, 25.f, 200.f) / 100.f;
    return clampRange(std::log2(gain), -2.f, 2.f);
}

} // namespace detail

} // namespace dk::material
