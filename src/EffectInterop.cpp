#include "MaterialInternal.h"
#include <new>

namespace dk::material::detail {

namespace fx = ABI::Windows::Graphics::Effects;
namespace foundation = ABI::Windows::Foundation;

namespace {

class GaussianBlurEffect final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::WinRtClassicComMix>,
          fx::IGraphicsEffect,
          fx::IGraphicsEffectSource,
          fx::IGraphicsEffectD2D1Interop> {
    InspectableClass(L"DKMaterial.LiveGaussianBlur", BaseTrust);
    winrt::hstring name_{L"Blur"};
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource source_{nullptr};
    float amount_ = 24.f;

public:
    void configure(winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float amount) {
        source_ = source;
        amount_ = amount;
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
        *value = CLSID_D2D1GaussianBlur;
        return S_OK;
    }

    IFACEMETHODIMP GetNamedPropertyMapping(
        LPCWSTR name, UINT* index, fx::GRAPHICS_EFFECT_PROPERTY_MAPPING* mapping) override {
        if (!name || !index || !mapping) return E_POINTER;
        if (lstrcmpW(name, L"BlurAmount") == 0) *index = D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION;
        else if (lstrcmpW(name, L"Optimization") == 0) *index = D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION;
        else if (lstrcmpW(name, L"BorderMode") == 0) *index = D2D1_GAUSSIANBLUR_PROP_BORDER_MODE;
        else return E_INVALIDARG;
        *mapping = fx::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
        return S_OK;
    }

    IFACEMETHODIMP GetPropertyCount(UINT* count) override {
        if (!count) return E_POINTER;
        *count = 3;
        return S_OK;
    }

    IFACEMETHODIMP GetProperty(UINT index, foundation::IPropertyValue** value) override {
        if (!value) return E_POINTER;
        *value = nullptr;
        try {
            using P = winrt::Windows::Foundation::PropertyValue;
            winrt::Windows::Foundation::IInspectable v{nullptr};
            switch (index) {
            case D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION:
                v = P::CreateSingle(amount_);
                break;
            case D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION:
                v = P::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED);
                break;
            case D2D1_GAUSSIANBLUR_PROP_BORDER_MODE:
                v = P::CreateUInt32(D2D1_BORDER_MODE_HARD);
                break;
            default:
                return E_INVALIDARG;
            }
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

class SaturationEffect final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::WinRtClassicComMix>,
          fx::IGraphicsEffect,
          fx::IGraphicsEffectSource,
          fx::IGraphicsEffectD2D1Interop> {
    InspectableClass(L"DKMaterial.LiveSaturation", BaseTrust);
    winrt::hstring name_{L"Saturation"};
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource source_{nullptr};
    float amount_ = 1.f;

public:
    void configure(winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float amount) {
        source_ = source;
        amount_ = amount;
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
        *value = CLSID_D2D1Saturation;
        return S_OK;
    }

    IFACEMETHODIMP GetNamedPropertyMapping(
        LPCWSTR name, UINT* index, fx::GRAPHICS_EFFECT_PROPERTY_MAPPING* mapping) override {
        if (!name || !index || !mapping) return E_POINTER;
        if (lstrcmpW(name, L"Saturation") == 0) *index = D2D1_SATURATION_PROP_SATURATION;
        else return E_INVALIDARG;
        *mapping = fx::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
        return S_OK;
    }

    IFACEMETHODIMP GetPropertyCount(UINT* count) override {
        if (!count) return E_POINTER;
        *count = 1;
        return S_OK;
    }

    IFACEMETHODIMP GetProperty(UINT index, foundation::IPropertyValue** value) override {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (index != D2D1_SATURATION_PROP_SATURATION) return E_INVALIDARG;
        try {
            auto p = winrt::Windows::Foundation::PropertyValue::CreateSingle(amount_)
                         .as<winrt::Windows::Foundation::IPropertyValue>();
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

} // namespace

winrt::Windows::Graphics::Effects::IGraphicsEffect makeGaussianBlurEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float amount) {
    auto effect = Microsoft::WRL::Make<GaussianBlurEffect>();
    if (!effect) throw std::bad_alloc();
    effect->configure(source, amount);
    winrt::Windows::Graphics::Effects::IGraphicsEffect result{nullptr};
    winrt::copy_from_abi(result, static_cast<fx::IGraphicsEffect*>(effect.Get()));
    return result;
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeSaturationEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float saturation) {
    auto effect = Microsoft::WRL::Make<SaturationEffect>();
    if (!effect) throw std::bad_alloc();
    effect->configure(source, saturation);
    winrt::Windows::Graphics::Effects::IGraphicsEffect result{nullptr};
    winrt::copy_from_abi(result, static_cast<fx::IGraphicsEffect*>(effect.Get()));
    return result;
}

} // namespace dk::material::detail
