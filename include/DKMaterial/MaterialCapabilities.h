#pragma once
#include <cstdint>

namespace dk::material {

struct CapabilitiesSnapshot {
    std::uint32_t osMajor = 0;
    std::uint32_t osMinor = 0;
    std::uint32_t osBuild = 0;
    bool dwmCompositionEnabled = false;
    bool transparencyEnabled = true;
    bool highContrastEnabled = false;
    bool screenReaderActive = false;
    bool remoteSession = false;
    bool systemBackdropSupported = false; // Win11 22621+ with transparency & non-HC
    bool backdropAllowed = false;
};

CapabilitiesSnapshot queryCapabilities() noexcept;
bool isMaterialAllowed() noexcept;
bool supportsDwmSystemBackdrop() noexcept;

} // namespace dk::material
