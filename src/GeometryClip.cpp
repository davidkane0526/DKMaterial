#include "MaterialInternal.h"
#include <windows.graphics.interop.h>
#include <algorithm>
#include <new>

namespace dk::material::detail {

namespace {

HRESULT buildBubbleGeometry(
    ID2D1Factory* factory,
    float ox,
    float oy,
    float w,
    float h,
    float radius,
    float beakH,
    int beakDir,
    float scale,
    ID2D1Geometry** out) noexcept {
    if (!factory || !out) return E_INVALIDARG;
    *out = nullptr;

    if (beakDir == 0 || beakH <= 0.5f || h <= beakH + 2.f) {
        const D2D1_ROUNDED_RECT rr{
            D2D1_RECT_F{ox, oy, ox + w, oy + h},
            radius,
            radius,
        };
        Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> rrGeo;
        const HRESULT hr = factory->CreateRoundedRectangleGeometry(rr, &rrGeo);
        if (FAILED(hr)) return hr;
        *out = rrGeo.Detach();
        return S_OK;
    }

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    HRESULT hr = factory->CreatePathGeometry(&path);
    if (FAILED(hr)) return hr;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    hr = path->Open(&sink);
    if (FAILED(hr)) return hr;

    const float bodyH = (std::max)(2.f, h - beakH);
    const float r = (std::min)({radius, w * 0.5f, bodyH * 0.5f});
    const float cx = ox + w * 0.5f;
    const float halfBase = (std::min)(13.0f * scale, (std::max)(4.0f * scale, (w - 2.0f * r) * 0.45f));
    const float shoulderX = 5.5f * scale;
    const float tipX = 2.2f * scale;

    if (beakDir > 0) {
        const float y0 = oy;
        const float yBot = oy + bodyH;
        const float yTip = oy + h;
        sink->BeginFigure(D2D1_POINT_2F{ox + r, y0}, D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1_POINT_2F{ox + w - r, y0});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox + w, y0}, D2D1_POINT_2F{ox + w, y0 + r}});
        sink->AddLine(D2D1_POINT_2F{ox + w, yBot - r});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox + w, yBot}, D2D1_POINT_2F{ox + w - r, yBot}});
        sink->AddLine(D2D1_POINT_2F{cx + halfBase, yBot});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{cx + shoulderX, yBot + 1.2f * scale},
            D2D1_POINT_2F{cx + tipX, yTip - 1.4f * scale}});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{cx, yTip + 0.3f * scale},
            D2D1_POINT_2F{cx - tipX, yTip - 1.4f * scale}});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{cx - shoulderX, yBot + 1.2f * scale},
            D2D1_POINT_2F{cx - halfBase, yBot}});
        sink->AddLine(D2D1_POINT_2F{ox + r, yBot});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox, yBot}, D2D1_POINT_2F{ox, yBot - r}});
        sink->AddLine(D2D1_POINT_2F{ox, y0 + r});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox, y0}, D2D1_POINT_2F{ox + r, y0}});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    } else {
        const float yTip = oy;
        const float yTop = oy + beakH;
        const float y1 = oy + h;
        sink->BeginFigure(D2D1_POINT_2F{ox + r, yTop}, D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1_POINT_2F{cx - halfBase, yTop});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{cx - shoulderX, yTop - 1.2f * scale},
            D2D1_POINT_2F{cx - tipX, yTip + 1.4f * scale}});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{cx, yTip - 0.3f * scale},
            D2D1_POINT_2F{cx + tipX, yTip + 1.4f * scale}});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{cx + shoulderX, yTop - 1.2f * scale},
            D2D1_POINT_2F{cx + halfBase, yTop}});
        sink->AddLine(D2D1_POINT_2F{ox + w - r, yTop});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox + w, yTop}, D2D1_POINT_2F{ox + w, yTop + r}});
        sink->AddLine(D2D1_POINT_2F{ox + w, y1 - r});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox + w, y1}, D2D1_POINT_2F{ox + w - r, y1}});
        sink->AddLine(D2D1_POINT_2F{ox + r, y1});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox, y1}, D2D1_POINT_2F{ox, y1 - r}});
        sink->AddLine(D2D1_POINT_2F{ox, yTop + r});
        sink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{
            D2D1_POINT_2F{ox, yTop}, D2D1_POINT_2F{ox + r, yTop}});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }

    hr = sink->Close();
    if (FAILED(hr)) return hr;
    *out = path.Detach();
    return S_OK;
}

class BubbleGeometrySource final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::WinRtClassicComMix>,
          ABI::Windows::Graphics::IGeometrySource2D,
          ABI::Windows::Graphics::IGeometrySource2DInterop> {
    InspectableClass(L"DKMaterial.BubbleGeometrySource", BaseTrust);
    float w_ = 1.f;
    float h_ = 1.f;
    float radius_ = 8.f;
    float beakH_ = 0.f;
    int beakDir_ = 0;
    float scale_ = 1.f;
    Microsoft::WRL::ComPtr<ID2D1Geometry> geometry_;

    HRESULT buildWithFactory(ID2D1Factory* factory, ID2D1Geometry** out) const noexcept {
        return buildBubbleGeometry(factory, 0.f, 0.f, w_, h_, radius_, beakH_, beakDir_, scale_, out);
    }

public:
    HRESULT init(
        ID2D1Factory* factory, float w, float h, float radius, float beakH, int beakDir, float scale) {
        w_ = w;
        h_ = h;
        radius_ = radius;
        beakH_ = beakH;
        beakDir_ = beakDir;
        scale_ = scale;
        return buildWithFactory(factory, &geometry_);
    }

    IFACEMETHODIMP GetGeometry(ID2D1Geometry** value) override {
        if (!value) return E_POINTER;
        *value = geometry_.Get();
        if (*value) (*value)->AddRef();
        return *value ? S_OK : E_FAIL;
    }

    IFACEMETHODIMP TryGetGeometryUsingFactory(ID2D1Factory* factory, ID2D1Geometry** value) override {
        if (!value) return E_POINTER;
        return buildWithFactory(factory, value);
    }
};

class HollowRingGeometrySource final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::WinRtClassicComMix>,
          ABI::Windows::Graphics::IGeometrySource2D,
          ABI::Windows::Graphics::IGeometrySource2DInterop> {
    InspectableClass(L"DKMaterial.HollowRingGeometrySource", BaseTrust);
    float hostW_ = 1.f;
    float hostH_ = 1.f;
    float pad_ = 0.f;
    float innerW_ = 1.f;
    float innerH_ = 1.f;
    float radius_ = 8.f;
    float beakH_ = 0.f;
    int beakDir_ = 0;
    float scale_ = 1.f;
    Microsoft::WRL::ComPtr<ID2D1Geometry> geometry_;

    HRESULT buildWithFactory(ID2D1Factory* factory, ID2D1Geometry** out) const noexcept {
        if (!factory || !out) return E_INVALIDARG;
        *out = nullptr;
        Microsoft::WRL::ComPtr<ID2D1RectangleGeometry> outer;
        HRESULT hr = factory->CreateRectangleGeometry(D2D1_RECT_F{0.f, 0.f, hostW_, hostH_}, &outer);
        if (FAILED(hr)) return hr;

        Microsoft::WRL::ComPtr<ID2D1Geometry> inner;
        hr = buildBubbleGeometry(
            factory, pad_, pad_, innerW_, innerH_, radius_, beakH_, beakDir_, scale_, &inner);
        if (FAILED(hr)) return hr;

        ID2D1Geometry* geoms[2] = {outer.Get(), inner.Get()};
        Microsoft::WRL::ComPtr<ID2D1GeometryGroup> group;
        hr = factory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE, geoms, 2, &group);
        if (FAILED(hr)) return hr;

        *out = group.Detach();
        return S_OK;
    }

public:
    HRESULT init(
        ID2D1Factory* factory,
        float hostW,
        float hostH,
        float pad,
        float w,
        float h,
        float radius,
        float beakH,
        int beakDir,
        float scale) {
        hostW_ = hostW;
        hostH_ = hostH;
        pad_ = pad;
        innerW_ = w;
        innerH_ = h;
        radius_ = radius;
        beakH_ = beakH;
        beakDir_ = beakDir;
        scale_ = scale;
        return buildWithFactory(factory, &geometry_);
    }

    IFACEMETHODIMP GetGeometry(ID2D1Geometry** value) override {
        if (!value) return E_POINTER;
        *value = geometry_.Get();
        if (*value) (*value)->AddRef();
        return *value ? S_OK : E_FAIL;
    }

    IFACEMETHODIMP TryGetGeometryUsingFactory(ID2D1Factory* factory, ID2D1Geometry** value) override {
        if (!value) return E_POINTER;
        return buildWithFactory(factory, value);
    }
};

} // namespace

ID2D1Factory* sharedD2DFactory() {
    static thread_local Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    if (!factory) {
        winrt::check_hresult(D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            __uuidof(ID2D1Factory),
            nullptr,
            reinterpret_cast<void**>(factory.GetAddressOf())));
    }
    return factory.Get();
}

winrt::Windows::Graphics::IGeometrySource2D makeBubbleGeometrySource(
    float w, float h, float radius, float beakH, int beakDir, float scale) {
    auto src = Microsoft::WRL::Make<BubbleGeometrySource>();
    if (!src) throw std::bad_alloc();
    winrt::check_hresult(src->init(sharedD2DFactory(), w, h, radius, beakH, beakDir, scale));
    winrt::Windows::Graphics::IGeometrySource2D result{nullptr};
    winrt::copy_from_abi(result, static_cast<ABI::Windows::Graphics::IGeometrySource2D*>(src.Get()));
    return result;
}

winrt::Windows::Graphics::IGeometrySource2D makeHollowRingGeometrySource(
    float hostW, float hostH, float pad, float w, float h,
    float radius, float beakH, int beakDir, float scale) {
    auto src = Microsoft::WRL::Make<HollowRingGeometrySource>();
    if (!src) throw std::bad_alloc();
    winrt::check_hresult(
        src->init(sharedD2DFactory(), hostW, hostH, pad, w, h, radius, beakH, beakDir, scale));
    winrt::Windows::Graphics::IGeometrySource2D result{nullptr};
    winrt::copy_from_abi(result, static_cast<ABI::Windows::Graphics::IGeometrySource2D*>(src.Get()));
    return result;
}

} // namespace dk::material::detail
