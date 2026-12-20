#include "MaterialInternal.h"
#include <array>
#include <cstddef>
#include <initializer_list>
#include <new>

namespace dk::material::detail {

namespace fx = ABI::Windows::Graphics::Effects;
namespace foundation = ABI::Windows::Foundation;

namespace {

enum class PropKind { Float, UInt, Color, Bool };

// One property of a D2D built-in effect. Properties are listed in D2D index order.
struct EffectProperty {
    const wchar_t* name;  // name used in animatable paths, e.g. "BlurAmount"
    PropKind kind;
    float floatValue;
    UINT uintValue;
    winrt::Windows::UI::Color color;
};

EffectProperty floatProp(const wchar_t* name, float v) noexcept { return {name, PropKind::Float, v, 0u, {}}; }
EffectProperty uintProp(const wchar_t* name, UINT v) noexcept { return {name, PropKind::UInt, 0.f, v, {}}; }
EffectProperty boolProp(const wchar_t* name, bool v) noexcept { return {name, PropKind::Bool, 0.f, v ? 1u : 0u, {}}; }
EffectProperty colorProp(const wchar_t* name, winrt::Windows::UI::Color c) noexcept { return {name, PropKind::Color, 0.f, 0u, c}; }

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
    static constexpr std::size_t kMaxProperties = 17; // GammaTransfer lists all 17

    static constexpr std::size_t kMaxSources = 2;

    winrt::hstring name_;
    GUID effectId_{};
    std::array<winrt::Windows::Graphics::Effects::IGraphicsEffectSource, kMaxSources> sources_{nullptr, nullptr};
    UINT sourceCount_ = 0;
    std::array<EffectProperty, kMaxProperties> properties_{};
    UINT propertyCount_ = 0;

public:
    void configure(const wchar_t* name,
                   const GUID& effectId,
                   std::initializer_list<winrt::Windows::Graphics::Effects::IGraphicsEffectSource> sources,
                   std::initializer_list<EffectProperty> properties) {
        name_ = name;
        effectId_ = effectId;
        sourceCount_ = 0;
        for (const auto& src : sources) {
            if (sourceCount_ == kMaxSources) break;
            sources_[sourceCount_++] = src;
        }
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
                *mapping = properties_[i].kind == PropKind::Color
                    ? fx::GRAPHICS_EFFECT_PROPERTY_MAPPING_COLOR_TO_VECTOR4
                    : fx::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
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
            winrt::Windows::Foundation::IInspectable v{nullptr};
            switch (prop.kind) {
            case PropKind::UInt:
                v = P::CreateUInt32(prop.uintValue);
                break;
            case PropKind::Bool:
                v = P::CreateBoolean(prop.uintValue != 0u);
                break;
            case PropKind::Color: {
                // D2D takes colours as a premultiplication-free RGBA float4 (as Win2D does).
                const float rgba[4] = {
                    prop.color.R / 255.f, prop.color.G / 255.f, prop.color.B / 255.f, prop.color.A / 255.f};
                v = P::CreateSingleArray(rgba);
                break;
            }
            case PropKind::Float:
            default:
                v = P::CreateSingle(prop.floatValue);
                break;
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
        *count = sourceCount_;
        return S_OK;
    }

    IFACEMETHODIMP GetSource(UINT index, fx::IGraphicsEffectSource** value) override {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (index >= sourceCount_ || !sources_[index]) return E_INVALIDARG;
        *value = reinterpret_cast<fx::IGraphicsEffectSource*>(winrt::get_abi(sources_[index]));
        (*value)->AddRef();
        return S_OK;
    }
};

winrt::Windows::Graphics::Effects::IGraphicsEffect makeEffect(
    const wchar_t* name,
    const GUID& effectId,
    std::initializer_list<winrt::Windows::Graphics::Effects::IGraphicsEffectSource> sources,
    std::initializer_list<EffectProperty> properties) {
    auto effect = Microsoft::WRL::Make<D2DEffect>();
    if (!effect) throw std::bad_alloc();
    effect->configure(name, effectId, sources, properties);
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
static_assert(D2D1_GAMMATRANSFER_PROP_RED_AMPLITUDE == 0 && D2D1_GAMMATRANSFER_PROP_RED_EXPONENT == 1 &&
              D2D1_GAMMATRANSFER_PROP_RED_OFFSET == 2 && D2D1_GAMMATRANSFER_PROP_RED_DISABLE == 3 &&
              D2D1_GAMMATRANSFER_PROP_GREEN_AMPLITUDE == 4 && D2D1_GAMMATRANSFER_PROP_GREEN_DISABLE == 7 &&
              D2D1_GAMMATRANSFER_PROP_BLUE_AMPLITUDE == 8 && D2D1_GAMMATRANSFER_PROP_BLUE_DISABLE == 11 &&
              D2D1_GAMMATRANSFER_PROP_ALPHA_AMPLITUDE == 12 && D2D1_GAMMATRANSFER_PROP_ALPHA_DISABLE == 15 &&
              D2D1_GAMMATRANSFER_PROP_CLAMP_OUTPUT == 16,
              "GammaTransfer properties must be listed in D2D index order");
static_assert(D2D1_FLOOD_PROP_COLOR == 0, "Flood property must be listed in D2D index order");
static_assert(D2D1_BLEND_PROP_MODE == 0, "Blend property must be listed in D2D index order");
static_assert(D2D1_COMPOSITE_PROP_MODE == 0, "Composite property must be listed in D2D index order");
static_assert(D2D1_OPACITY_PROP_OPACITY == 0, "Opacity property must be listed in D2D index order");
static_assert(D2D1_BORDER_PROP_EDGE_MODE_X == 0 && D2D1_BORDER_PROP_EDGE_MODE_Y == 1,
              "Border properties must be listed in D2D index order");


} // namespace

winrt::Windows::Graphics::Effects::IGraphicsEffect makeGaussianBlurEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float amount) {
    return makeEffect(L"Blur", CLSID_D2D1GaussianBlur, {source}, {
        floatProp(L"BlurAmount", amount),
        uintProp(L"Optimization", static_cast<UINT>(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED)),
        uintProp(L"BorderMode", static_cast<UINT>(D2D1_BORDER_MODE_HARD)),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeSaturationEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float saturation) {
    return makeEffect(L"Saturation", CLSID_D2D1Saturation, {source}, {
        floatProp(L"Saturation", saturation),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeExposureEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float exposure) {
    return makeEffect(L"Exposure", CLSID_D2D1Exposure, {source}, {
        floatProp(L"ExposureValue", exposure),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeGlassToneEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, const GlassToneChannels& c) {
    // The compositor wants every property of the effect, so alpha and ClampOutput are
    // listed too, at their identity values.
    return makeEffect(L"Tone", CLSID_D2D1GammaTransfer, {source}, {
        floatProp(L"RedAmplitude", c.amplitude[0]),
        floatProp(L"RedExponent", c.exponent),
        floatProp(L"RedOffset", c.offset[0]),
        boolProp(L"RedDisable", false),
        floatProp(L"GreenAmplitude", c.amplitude[1]),
        floatProp(L"GreenExponent", c.exponent),
        floatProp(L"GreenOffset", c.offset[1]),
        boolProp(L"GreenDisable", false),
        floatProp(L"BlueAmplitude", c.amplitude[2]),
        floatProp(L"BlueExponent", c.exponent),
        floatProp(L"BlueOffset", c.offset[2]),
        boolProp(L"BlueDisable", false),
        floatProp(L"AlphaAmplitude", 1.f),
        floatProp(L"AlphaExponent", 1.f),
        floatProp(L"AlphaOffset", 0.f),
        boolProp(L"AlphaDisable", true),
        boolProp(L"ClampOutput", false),
    });
}

void applyGlassToneChannels(comp::CompositionPropertySet const& props, const GlassToneChannels& c) {
    static constexpr const wchar_t* kAmp[3] = {L"Tone.RedAmplitude", L"Tone.GreenAmplitude", L"Tone.BlueAmplitude"};
    static constexpr const wchar_t* kExp[3] = {L"Tone.RedExponent", L"Tone.GreenExponent", L"Tone.BlueExponent"};
    static constexpr const wchar_t* kOff[3] = {L"Tone.RedOffset", L"Tone.GreenOffset", L"Tone.BlueOffset"};
    for (int i = 0; i < 3; ++i) {
        props.InsertScalar(kAmp[i], c.amplitude[i]);
        props.InsertScalar(kExp[i], c.exponent);
        props.InsertScalar(kOff[i], c.offset[i]);
    }
}

void appendGlassToneAnimatable(std::vector<winrt::hstring>& names) {
    for (const wchar_t* n : {L"Tone.RedAmplitude", L"Tone.RedExponent", L"Tone.RedOffset",
                             L"Tone.GreenAmplitude", L"Tone.GreenExponent", L"Tone.GreenOffset",
                             L"Tone.BlueAmplitude", L"Tone.BlueExponent", L"Tone.BlueOffset"}) {
        names.emplace_back(n);
    }
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeColorSourceEffect(
    const wchar_t* name, winrt::Windows::UI::Color color) {
    return makeEffect(name, CLSID_D2D1Flood, {}, {
        colorProp(L"Color", color),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeBlendEffect(
    const wchar_t* name, UINT d2dBlendMode,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& background,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& foreground) {
    // D2D Blend: input 0 is the destination (background), input 1 the source (foreground).
    return makeEffect(name, CLSID_D2D1Blend, {background, foreground}, {
        uintProp(L"Mode", d2dBlendMode),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeSourceOverEffect(
    const wchar_t* name,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& destination,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source) {
    return makeEffect(name, CLSID_D2D1Composite, {destination, source}, {
        uintProp(L"Mode", static_cast<UINT>(D2D1_COMPOSITE_MODE_SOURCE_OVER)),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeOpacityEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float opacity) {
    return makeEffect(name, CLSID_D2D1Opacity, {source}, {
        floatProp(L"Opacity", opacity),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeWrapEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source) {
    return makeEffect(L"Wrap", CLSID_D2D1Border, {source}, {
        uintProp(L"EdgeModeX", static_cast<UINT>(D2D1_BORDER_EDGE_MODE_WRAP)),
        uintProp(L"EdgeModeY", static_cast<UINT>(D2D1_BORDER_EDGE_MODE_WRAP)),
    });
}

} // namespace dk::material::detail
