#include "CompanionDriver.h"
#include <algorithm>

namespace dk::material::detail {

namespace {

// Opaque fallback for kGlassFlagSolidFallback: when Windows turns transparency off (or
// high contrast is on) a see-through host would otherwise show nothing behind its
// content. This draws params.rgb, or the high-contrast window colour, in the same
// companion window and shape the glass would have used, so the host keeps a background.
class SolidFillDriver final : public CompanionDriverBase {
public:
    SolidFillDriver(HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
                    const EngineOptions& options, bool highContrast)
        : CompanionDriverBase(hwnd, role, params, options), highContrast_(highContrast) {}

    ~SolidFillDriver() noexcept override { cleanup(); }

    Backend backendKind() const noexcept override { return Backend::SolidColor; }
    bool refracting() const noexcept override { return false; }

protected:
    void buildScene() override {
        const auto& c = compositor();
        fill_ = c.CreateSpriteVisual();
        brush_ = c.CreateColorBrush();
        fill_.Brush(brush_);
        contour_ = c.CreateRoundedRectangleGeometry();
        fill_.Clip(c.CreateGeometricClip(contour_));
        root().Children().InsertAtTop(fill_);
    }

    void applyScene() override {
        if (!brush_) return;
        brush_.Color(fillColor());
    }

    void layoutScene(const LayoutInfo& info) override {
        fill_.Offset({info.originX, info.originY, 0.f});
        fill_.Size({info.width, info.height});
        contour_.Offset({0.f, 0.f});
        contour_.Size({info.width, info.height});
        contour_.CornerRadius({info.radius, info.radius});
    }

    void releaseScene() noexcept override {
        fill_ = nullptr;
        brush_ = nullptr;
        contour_ = nullptr;
    }

private:
    winrt::Windows::UI::Color fillColor() const noexcept {
        const DWORD rgb = highContrast_
            ? static_cast<DWORD>(GetSysColor(COLOR_WINDOW))  // COLORREF 0x00BBGGRR
            : 0u;
        if (highContrast_) {
            return {255, GetRValue(rgb), GetGValue(rgb), GetBValue(rgb)};
        }
        const std::uint32_t c = params().rgb;
        return {255, static_cast<BYTE>((c >> 16) & 0xFFu), static_cast<BYTE>((c >> 8) & 0xFFu),
                static_cast<BYTE>(c & 0xFFu)};
    }

    bool highContrast_ = false;
    comp::SpriteVisual fill_{nullptr};
    comp::CompositionColorBrush brush_{nullptr};
    comp::CompositionRoundedRectangleGeometry contour_{nullptr};
};

} // namespace

std::unique_ptr<IBackendDriver> createSolidFillDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, bool highContrast, HRESULT& outHr) noexcept {
    try {
        auto driver = std::make_unique<SolidFillDriver>(hwnd, role, params, options, highContrast);
        outHr = driver->initialize();
        if (FAILED(outHr)) return nullptr;
        return driver;
    } catch (...) {
        outHr = winrt::to_hresult();
        return nullptr;
    }
}

} // namespace dk::material::detail
