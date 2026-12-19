#include "CompanionDriver.h"
#include <algorithm>
#include <map>
#include <vector>

namespace dk::material::detail {

namespace {

// Mode 3 (calibrated Desktop Acrylic) and mode 8 (Persistent Acrylic):
// BackdropBrush -> blur -> saturation, then a brightness overlay and a tint layer,
// clipped to a rounded rectangle or bubble shape, plus optional child-control shapes.
class CompositionGlassDriver final : public CompanionDriverBase {
public:
    CompositionGlassDriver(
        HWND hwnd, SurfaceRole role, const GlassParamsV1& params, const EngineOptions& options)
        : CompanionDriverBase(hwnd, role, params, options) {}

    ~CompositionGlassDriver() noexcept override {
        cleanup();
    }

    Backend backendKind() const noexcept override { return Backend::CompositionGlass; }

    bool paintControl(HWND child, const ControlShapeV1* shapes, std::size_t count) noexcept override {
        if (!mask_ || !child || !shapes || !count) return false;
        if (role() == SurfaceRole::MainPanel) return false;
        try {
            RECT body{}, cr{};
            POINT origin{};
            if (!bodyRect(body) || !GetClientRect(child, &cr) || !ClientToScreen(child, &origin)) {
                return false;
            }
            const float w = static_cast<float>(cr.right - cr.left);
            const float h = static_cast<float>(cr.bottom - cr.top);
            if (w <= 0.f || h <= 0.f) return false;

            auto& control = controls_[child];
            if (!control.visual) {
                control.visual = compositor().CreateShapeVisual();
                mask_.Children().InsertAtTop(control.visual);
            }
            control.visual.Offset({static_cast<float>(origin.x - body.left), static_cast<float>(origin.y - body.top), 0.f});
            control.visual.Size({w, h});

            if (control.pieces.size() != count) {
                control.visual.Shapes().Clear();
                control.pieces.clear();
                for (std::size_t i = 0; i < count; ++i) {
                    auto geometry = compositor().CreateRoundedRectangleGeometry();
                    auto brush = compositor().CreateColorBrush();
                    auto shape = compositor().CreateSpriteShape(geometry);
                    shape.FillBrush(brush);
                    control.visual.Shapes().Append(shape);
                    control.pieces.push_back({geometry, brush});
                }
            }
            for (std::size_t i = 0; i < count; ++i) {
                const auto& p = shapes[i];
                auto& v = control.pieces[i];
                const float width = static_cast<float>((std::max)(0L, static_cast<long>(p.right) - static_cast<long>(p.left)));
                const float height = static_cast<float>((std::max)(0L, static_cast<long>(p.bottom) - static_cast<long>(p.top)));
                const float radius = (std::min)({p.radius, width * 0.5f, height * 0.5f});
                v.geometry.Offset({static_cast<float>(p.left), static_cast<float>(p.top)});
                v.geometry.Size({width, height});
                v.geometry.CornerRadius({radius, radius});
                const COLORREF cref = static_cast<COLORREF>(p.colorRef);
                v.brush.Color({
                    static_cast<BYTE>(width > 0.f && height > 0.f ? 255 : 0),
                    GetRValue(cref),
                    GetGValue(cref),
                    GetBValue(cref),
                });
            }
            return true;
        } catch (...) {
            removeControl(child);
            return false;
        }
    }

    void removeControl(HWND child) noexcept override {
        auto it = controls_.find(child);
        if (it == controls_.end()) return;
        try {
            if (it->second.visual && mask_) {
                mask_.Children().Remove(it->second.visual);
            }
        } catch (...) {
        }
        controls_.erase(it);
    }

protected:
    bool supportsBubbleBeak() const noexcept override { return true; }

    void buildScene() override {
        const auto& c = compositor();
        sampleBrush_ = c.CreateBackdropBrush();
        blurBrush_ = createBlurSaturationBrush(sampleBrush_, params().blur, params().saturation / 100.f);
        blurVisual_ = c.CreateSpriteVisual();
        blurVisual_.Brush(blurBrush_);

        mask_ = c.CreateContainerVisual();
        contour_ = c.CreateRoundedRectangleGeometry();
        maskPathGeo_ = c.CreatePathGeometry();
        clip_ = c.CreateGeometricClip(contour_);
        mask_.Clip(clip_);
        mask_.Children().InsertAtTop(blurVisual_);

        lightVisual_ = c.CreateSpriteVisual();
        lightBrush_ = c.CreateColorBrush();
        lightVisual_.Brush(lightBrush_);
        mask_.Children().InsertAtTop(lightVisual_);

        tintVisual_ = c.CreateSpriteVisual();
        tintBrush_ = c.CreateColorBrush();
        tintVisual_.Brush(tintBrush_);
        mask_.Children().InsertAtTop(tintVisual_);

        root().Children().InsertAtTop(mask_);
    }

    void applyScene() override {
        if (!blurBrush_ || !tintBrush_ || !lightBrush_) return;
        blurBrush_.Properties().InsertScalar(L"Blur.BlurAmount", params().blur);
        blurBrush_.Properties().InsertScalar(L"Saturation.Saturation", params().saturation / 100.f);
        applyBrightnessOverlay(lightVisual_, lightBrush_, params().brightness, 1.f);
        tintBrush_.Color(tintColor(1.f));
    }

    void layoutScene(const LayoutInfo& info) override {
        const float w = info.width;
        const float h = info.height;
        mask_.Offset({info.pad, info.pad, 0.f});
        mask_.Size({w, h});
        blurVisual_.Size({w, h});
        lightVisual_.Size({w, h});
        tintVisual_.Size({w, h});

        if (info.beakPx > 0.5f && info.beakDir != 0) {
            auto bubbleSrc = makeBubbleGeometrySource(w, h, info.radius, info.beakPx, info.beakDir, info.scale);
            maskPathGeo_.Path(comp::CompositionPath(bubbleSrc));
            clip_.Geometry(maskPathGeo_);
        } else {
            contour_.Offset({0.f, 0.f});
            contour_.Size({w, h});
            contour_.CornerRadius({info.radius, info.radius});
            clip_.Geometry(contour_);
        }
    }

    void releaseScene() noexcept override {
        controls_.clear();
        tintVisual_ = nullptr;
        lightVisual_ = nullptr;
        blurVisual_ = nullptr;
        mask_ = nullptr;
        contour_ = nullptr;
        maskPathGeo_ = nullptr;
        clip_ = nullptr;
        sampleBrush_ = nullptr;
        blurBrush_ = nullptr;
        lightBrush_ = nullptr;
        tintBrush_ = nullptr;
    }

private:
    struct ControlDrawing {
        comp::ShapeVisual visual{nullptr};
        struct Piece {
            comp::CompositionRoundedRectangleGeometry geometry{nullptr};
            comp::CompositionColorBrush brush{nullptr};
        };
        std::vector<Piece> pieces;
    };

    comp::ContainerVisual mask_{nullptr};
    comp::SpriteVisual blurVisual_{nullptr};
    comp::SpriteVisual lightVisual_{nullptr};
    comp::SpriteVisual tintVisual_{nullptr};
    comp::CompositionRoundedRectangleGeometry contour_{nullptr};
    comp::CompositionPathGeometry maskPathGeo_{nullptr};
    comp::CompositionGeometricClip clip_{nullptr};
    comp::CompositionBackdropBrush sampleBrush_{nullptr};
    comp::CompositionEffectBrush blurBrush_{nullptr};
    comp::CompositionColorBrush lightBrush_{nullptr};
    comp::CompositionColorBrush tintBrush_{nullptr};
    std::map<HWND, ControlDrawing> controls_;
};

} // namespace

std::unique_ptr<IBackendDriver> createCompositionGlassDriver(
    HWND hwnd, SurfaceRole role, const GlassParamsV1& params,
    const EngineOptions& options, HRESULT& outHr, int& outStage) noexcept {
    try {
        auto driver = std::make_unique<CompositionGlassDriver>(hwnd, role, params, options);
        outHr = driver->initialize();
        outStage = driver->lastStage();
        if (FAILED(outHr)) {
            return nullptr;
        }
        return driver;
    } catch (...) {
        outHr = winrt::to_hresult();
        outStage = 0;
        return nullptr;
    }
}

} // namespace dk::material::detail
