#include "MaterialInternal.h"
#include <array>
#include <cstddef>
#include <initializer_list>
#include <new>

namespace dk::material::detail {

namespace fx = ABI::Windows::Graphics::Effects;
namespace foundation = ABI::Windows::Foundation;

namespace {

// One property of a D2D built-in effect. Properties are listed in D2D index order.
struct EffectProperty {
    const wchar_t* name;  // name used in animatable paths, e.g. "BlurAmount"
    bool isUInt;          // false = float
    float floatValue;
    UINT uintValue;
};

// Generic single-source IGraphicsEffect wrapping a D2D built-in effect, the same way
// Win2D's effect classes do. Replaces two near-identical hand-written classes and lets
// new effects (colour matrix, exposure, ...) be added with one factory function.
class D2DEffect final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::WinRtClassicComMix>,
          fx::IGraphicsEffect,
          fx::IGraphicsEffectSource,
          fx::IGraphicsEffectD2D1Interop> {
    InspectableClass(L"DKMaterial.D2DEffect", BaseTrust);
    static constexpr std::size_t kMaxProperties = 4;

    winrt::hstring name_;
    GUID effectId_{};
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource source_{nullptr};
    std::array<EffectProperty, kMaxProperties> properties_{};
    UINT propertyCount_ = 0;

public:
    void configure(const wchar_t* name,
                   const GUID& effectId,
                   winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source,
                   std::initializer_list<EffectProperty> properties) {
        name_ = name;
        effectId_ = effectId;
        source_ = source;
        propertyCount_ = 0;
        for (const auto& p : properties) {
            if (propertyCount_ == kMaxProperties) break;
            properties_[propertyCount_++] = p;
        }
    }

    IFACEMETHODIMP get_Name(HSTRING* value) override {
        if (!value) return E_POINTER;
        return WindowsDuplicateString(reinterpret_cast<HSTRING>(winrt::get_abi(name_)), value);
    }

    IFACEMETHODIMP put_Name(HSTRING value) override {
        try {
            winrt::copy_from_abi(name_, value);
            return S_OK;
        } catch (...) {
            return winrt::to_hresult();
        }
    }

    IFACEMETHODIMP GetEffectId(GUID* value) override {
        if (!value) return E_POINTER;
        *value = effectId_;
        return S_OK;
    }

    IFACEMETHODIMP GetNamedPropertyMapping(
        LPCWSTR name, UINT* index, fx::GRAPHICS_EFFECT_PROPERTY_MAPPING* mapping) override {
        if (!name || !index || !mapping) return E_POINTER;
        for (UINT i = 0; i < propertyCount_; ++i) {
            if (lstrcmpW(name, properties_[i].name) == 0) {
                *index = i;
                *mapping = fx::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
                return S_OK;
            }
        }
        return E_INVALIDARG;
    }

    IFACEMETHODIMP GetPropertyCount(UINT* count) override {
        if (!count) return E_POINTER;
        *count = propertyCount_;
        return S_OK;
    }

    IFACEMETHODIMP GetProperty(UINT index, foundation::IPropertyValue** value) override {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (index >= propertyCount_) return E_INVALIDARG;
        try {
            using P = winrt::Windows::Foundation::PropertyValue;
            const auto& prop = properties_[index];
            winrt::Windows::Foundation::IInspectable v =
                prop.isUInt ? P::CreateUInt32(prop.uintValue) : P::CreateSingle(prop.floatValue);
            auto p = v.as<winrt::Windows::Foundation::IPropertyValue>();
            *value = reinterpret_cast<foundation::IPropertyValue*>(winrt::detach_abi(p));
            return S_OK;
        } catch (...) {
            return winrt::to_hresult();
        }
    }

    IFACEMETHODIMP GetSourceCount(UINT* count) override {
        if (!count) return E_POINTER;
        *count = 1;
        return S_OK;
    }

    IFACEMETHODIMP GetSource(UINT index, fx::IGraphicsEffectSource** value) override {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (index || !source_) return E_INVALIDARG;
        *value = reinterpret_cast<fx::IGraphicsEffectSource*>(winrt::get_abi(source_));
        (*value)->AddRef();
        return S_OK;
    }
};

winrt::Windows::Graphics::Effects::IGraphicsEffect makeEffect(
    const wchar_t* name,
    const GUID& effectId,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source,
    std::initializer_list<EffectProperty> properties) {
    auto effect = Microsoft::WRL::Make<D2DEffect>();
    if (!effect) throw std::bad_alloc();
    effect->configure(name, effectId, source, properties);
    winrt::Windows::Graphics::Effects::IGraphicsEffect result{nullptr};
    winrt::copy_from_abi(result, static_cast<fx::IGraphicsEffect*>(effect.Get()));
    return result;
}

static_assert(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION == 0 &&
              D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION == 1 &&
              D2D1_GAUSSIANBLUR_PROP_BORDER_MODE == 2,
              "Gaussian blur properties must be listed in D2D index order");
static_assert(D2D1_SATURATION_PROP_SATURATION == 0,
              "Saturation property must be listed in D2D index order");
static_assert(D2D1_EXPOSURE_PROP_EXPOSURE_VALUE == 0,
              "Exposure property must be listed in D2D index order");

} // namespace

winrt::Windows::Graphics::Effects::IGraphicsEffect makeGaussianBlurEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float amount) {
    return makeEffect(L"Blur", CLSID_D2D1GaussianBlur, source, {
        {L"BlurAmount", false, amount, 0u},
        {L"Optimization", true, 0.f, static_cast<UINT>(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED)},
        {L"BorderMode", true, 0.f, static_cast<UINT>(D2D1_BORDER_MODE_HARD)},
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeSaturationEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float saturation) {
    return makeEffect(L"Saturation", CLSID_D2D1Saturation, source, {
        {L"Saturation", false, saturation, 0u},
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeExposureEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float exposure) {
    return makeEffect(L"Exposure", CLSID_D2D1Exposure, source, {
        {L"ExposureValue", false, exposure, 0u},
    });
}

} // namespace dk::material::detail
