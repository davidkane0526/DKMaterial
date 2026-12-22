#include "MaterialInternal.h"
#include <array>
#include <cstddef>
#include <initializer_list>
#include <new>
#include <string>

namespace dk::material::detail {

namespace fx = ABI::Windows::Graphics::Effects;
namespace foundation = ABI::Windows::Foundation;

namespace {

enum class PropKind { Float, UInt, Color, Bool, Matrix5x4, Vector };

// One property of a D2D built-in effect. Properties are listed in D2D index order.
struct EffectProperty {
    const wchar_t* name;  // name used in animatable paths, e.g. "BlurAmount"
    PropKind kind;
    float floatValue;
    UINT uintValue;
    winrt::Windows::UI::Color color;
    std::array<float, 20> matrix; // Matrix5x4 only, row-major D2D_MATRIX_5X4_F
};

EffectProperty floatProp(const wchar_t* name, float v) noexcept { return {name, PropKind::Float, v, 0u, {}}; }
EffectProperty uintProp(const wchar_t* name, UINT v) noexcept { return {name, PropKind::UInt, 0.f, v, {}}; }
EffectProperty matrixProp(const wchar_t* name, const std::array<float, 20>& m) noexcept {
    return {name, PropKind::Matrix5x4, 0.f, 0u, {}, m};
}
EffectProperty boolProp(const wchar_t* name, bool v) noexcept { return {name, PropKind::Bool, 0.f, v ? 1u : 0u, {}}; }
EffectProperty colorProp(const wchar_t* name, winrt::Windows::UI::Color c) noexcept { return {name, PropKind::Color, 0.f, 0u, c}; }
// Float vector (2..6 components), e.g. a Vector3 colour or a 3x2 matrix.
EffectProperty vectorProp(const wchar_t* name, std::initializer_list<float> v) noexcept {
    EffectProperty p{name, PropKind::Vector, 0.f, 0u, {}};
    UINT n = 0;
    for (float f : v) {
        if (n == 6u) break;
        p.matrix[n++] = f;
    }
    p.uintValue = n;
    return p;
}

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
            case PropKind::Matrix5x4:
                v = P::CreateSingleArray(prop.matrix);
                break;
            case PropKind::Vector:
                v = P::CreateSingleArray(winrt::array_view<const float>(prop.matrix.data(), prop.matrix.data() + prop.uintValue));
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
static_assert(D2D1_COLORMATRIX_PROP_COLOR_MATRIX == 0 && D2D1_COLORMATRIX_PROP_ALPHA_MODE == 1 &&
              D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT == 2,
              "ColorMatrix properties must be listed in D2D index order");
static_assert(D2D1_FLOOD_PROP_COLOR == 0, "Flood property must be listed in D2D index order");
static_assert(D2D1_2DAFFINETRANSFORM_PROP_INTERPOLATION_MODE == 0 && D2D1_2DAFFINETRANSFORM_PROP_BORDER_MODE == 1 &&
              D2D1_2DAFFINETRANSFORM_PROP_TRANSFORM_MATRIX == 2 && D2D1_2DAFFINETRANSFORM_PROP_SHARPNESS == 3,
              "2D affine transform properties must be listed in D2D index order");
static_assert(D2D1_DISTANTSPECULAR_PROP_AZIMUTH == 0 && D2D1_DISTANTSPECULAR_PROP_ELEVATION == 1 &&
              D2D1_DISTANTSPECULAR_PROP_SPECULAR_EXPONENT == 2 && D2D1_DISTANTSPECULAR_PROP_SPECULAR_CONSTANT == 3 &&
              D2D1_DISTANTSPECULAR_PROP_SURFACE_SCALE == 4 && D2D1_DISTANTSPECULAR_PROP_COLOR == 5 &&
              D2D1_DISTANTSPECULAR_PROP_KERNEL_UNIT_LENGTH == 6 && D2D1_DISTANTSPECULAR_PROP_SCALE_MODE == 7,
              "DistantSpecular properties must be listed in D2D index order");
static_assert(D2D1_DISTANTDIFFUSE_PROP_AZIMUTH == 0 && D2D1_DISTANTDIFFUSE_PROP_ELEVATION == 1 &&
              D2D1_DISTANTDIFFUSE_PROP_DIFFUSE_CONSTANT == 2 && D2D1_DISTANTDIFFUSE_PROP_SURFACE_SCALE == 3 &&
              D2D1_DISTANTDIFFUSE_PROP_COLOR == 4 && D2D1_DISTANTDIFFUSE_PROP_KERNEL_UNIT_LENGTH == 5 &&
              D2D1_DISTANTDIFFUSE_PROP_SCALE_MODE == 6,
              "DistantDiffuse properties must be listed in D2D index order");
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
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, const GlassToneCurve& c) {
    // The compositor refuses an effect node with two consumers, so the curve cannot be
    // a luminosity blend of the image with its own grey. A single chain does the same
    // job: the curve runs on R, G and B alike, then a saturation matrix (around the
    // Rec. 601 luminance, which it leaves as it is) gives the colour differences the
    // curve compressed back.
    using winrt::Windows::Graphics::Effects::IGraphicsEffectSource;
    IGraphicsEffectSource in = source;
    if (c.dark) {
        // Dark: the curve runs on 1 - x, so white maps to the ceiling and black stays.
        std::array<float, 20> inv{};
        for (int k = 0; k < 3; ++k) {
            inv[k * 4 + k] = -1.f;
            inv[4 * 4 + k] = 1.f;
        }
        inv[3 * 4 + 3] = 1.f;
        in = makeEffect(L"ToneInvert", CLSID_D2D1ColorMatrix, {in}, {
            matrixProp(L"ColorMatrix", inv),
            uintProp(L"AlphaMode", static_cast<UINT>(D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED)),
            boolProp(L"ClampOutput", true),
        }).as<IGraphicsEffectSource>();
    }
    auto curve = makeEffect(L"Tone", CLSID_D2D1GammaTransfer, {in}, {
        floatProp(L"RedAmplitude", c.amplitude),
        floatProp(L"RedExponent", c.exponent),
        floatProp(L"RedOffset", c.offset),
        boolProp(L"RedDisable", false),
        floatProp(L"GreenAmplitude", c.amplitude),
        floatProp(L"GreenExponent", c.exponent),
        floatProp(L"GreenOffset", c.offset),
        boolProp(L"GreenDisable", false),
        floatProp(L"BlueAmplitude", c.amplitude),
        floatProp(L"BlueExponent", c.exponent),
        floatProp(L"BlueOffset", c.offset),
        boolProp(L"BlueDisable", false),
        floatProp(L"AlphaAmplitude", 1.f),
        floatProp(L"AlphaExponent", 1.f),
        floatProp(L"AlphaOffset", 0.f),
        boolProp(L"AlphaDisable", true),
        boolProp(L"ClampOutput", true),
    });
    // out_c = L + s * (in_c - L), L = 0.299 R + 0.587 G + 0.114 B.
    const float w[3] = {0.299f, 0.587f, 0.114f};
    const float sat = c.saturation;
    std::array<float, 20> m{};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            m[row * 4 + col] = (1.f - sat) * w[row] + (row == col ? sat : 0.f);
        }
    }
    m[3 * 4 + 3] = 1.f;
    return makeEffect(L"ToneSaturation", CLSID_D2D1ColorMatrix, {curve.as<IGraphicsEffectSource>()}, {
        matrixProp(L"ColorMatrix", m),
        uintProp(L"AlphaMode", static_cast<UINT>(D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED)),
        boolProp(L"ClampOutput", true),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeTransform2DEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source,
    const std::array<float, 6>& m) {
    return makeEffect(name, CLSID_D2D12DAffineTransform, {source}, {
        uintProp(L"InterpolationMode", static_cast<UINT>(D2D1_2DAFFINETRANSFORM_INTERPOLATION_MODE_LINEAR)),
        uintProp(L"BorderMode", static_cast<UINT>(D2D1_BORDER_MODE_HARD)),
        vectorProp(L"TransformMatrix", {m[0], m[1], m[2], m[3], m[4], m[5]}),
        floatProp(L"Sharpness", 0.f),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeNamedSaturationEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float saturation) {
    return makeEffect(name, CLSID_D2D1Saturation, {source}, {
        floatProp(L"Saturation", saturation),
    });
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeNamedBlurEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, float amount) {
    return makeEffect(name, CLSID_D2D1GaussianBlur, {source}, {
        floatProp(L"BlurAmount", amount),
        uintProp(L"Optimization", static_cast<UINT>(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED)),
        uintProp(L"BorderMode", static_cast<UINT>(D2D1_BORDER_MODE_HARD)),
    });
}

namespace {
float styleCurveAmplitude(const GlassStyleRecipe& r) noexcept { return r.dark ? -r.span : r.span; }
float styleCurveOffset(const GlassStyleRecipe& r) noexcept { return r.dark ? r.lo + r.span : r.lo; }
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeGlassStyleCurveEffect(
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& source, const GlassStyleRecipe& r) {
    using winrt::Windows::Graphics::Effects::IGraphicsEffectSource;
    auto matrix = [](const wchar_t* name, IGraphicsEffectSource const& in, float scale, float offset) {
        std::array<float, 20> m{};
        for (int k = 0; k < 3; ++k) {
            m[k * 4 + k] = scale;
            m[4 * 4 + k] = offset;
        }
        m[3 * 4 + 3] = 1.f;
        return makeEffect(name, CLSID_D2D1ColorMatrix, {in}, {
            matrixProp(L"ColorMatrix", m),
            uintProp(L"AlphaMode", static_cast<UINT>(D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED)),
            boolProp(L"ClampOutput", true),
        });
    };
    IGraphicsEffectSource in = source;
    if (r.dark) in = matrix(L"StyleInvert", in, -1.f, 1.f).as<IGraphicsEffectSource>();
    // Light: lo + span * x^e. Dark (on 1 - x): (lo + span) - span * (1-x)^e.
    const float amp = styleCurveAmplitude(r);
    const float off = styleCurveOffset(r);
    return makeEffect(L"StyleCurve", CLSID_D2D1GammaTransfer, {in}, {
        floatProp(L"RedAmplitude", amp), floatProp(L"RedExponent", r.exponent), floatProp(L"RedOffset", off),
        boolProp(L"RedDisable", false),
        floatProp(L"GreenAmplitude", amp), floatProp(L"GreenExponent", r.exponent), floatProp(L"GreenOffset", off),
        boolProp(L"GreenDisable", false),
        floatProp(L"BlueAmplitude", amp), floatProp(L"BlueExponent", r.exponent), floatProp(L"BlueOffset", off),
        boolProp(L"BlueDisable", false),
        floatProp(L"AlphaAmplitude", 1.f), floatProp(L"AlphaExponent", 1.f), floatProp(L"AlphaOffset", 0.f),
        boolProp(L"AlphaDisable", true),
        boolProp(L"ClampOutput", true),
    });
}

winrt::Windows::UI::Color glassStyleLinearColor(const GlassStyleRecipe& r) noexcept {
    const BYTE g = static_cast<BYTE>(clampRange(r.linearTarget, 0.f, 1.f) * 255.f + 0.5f);
    const BYTE a = static_cast<BYTE>(clampRange(r.amount, 0.f, 1.f) * 255.f + 0.5f);
    return {a, g, g, g};
}

void applyGlassStyleRecipe(comp::CompositionPropertySet const& props, const GlassStyleRecipe& r,
                           std::uint32_t path, float blurScale) {
    props.InsertScalar(L"Blur.BlurAmount", r.blur * blurScale);
    props.InsertScalar(L"Saturation.Saturation", r.saturation);
    props.InsertScalar(L"StyleCalm.Saturation", r.calm);
    props.InsertColor(L"StyleAccent.Color", r.accent);
    props.InsertColor(L"StyleFill.Color", r.fill);
    if (path == 1u) {
        props.InsertScalar(L"Blur2.BlurAmount", r.blur * blurScale);
        for (const wchar_t* ch : {L"Red", L"Green", L"Blue"}) {
            const std::wstring base = std::wstring(L"StyleCurve.") + ch;
            props.InsertScalar(base + L"Amplitude", styleCurveAmplitude(r));
            props.InsertScalar(base + L"Offset", styleCurveOffset(r));
        }
    } else {
        props.InsertColor(L"StyleTarget.Color", glassStyleLinearColor(r));
    }
}

void appendGlassStyleAnimatable(std::vector<winrt::hstring>& names, std::uint32_t path) {
    for (const wchar_t* n : {L"Blur.BlurAmount", L"Saturation.Saturation", L"StyleCalm.Saturation",
                             L"StyleAccent.Color", L"StyleFill.Color"}) {
        names.emplace_back(n);
    }
    if (path == 1u) {
        for (const wchar_t* n : {L"Blur2.BlurAmount",
                                 L"StyleCurve.RedAmplitude", L"StyleCurve.RedOffset",
                                 L"StyleCurve.GreenAmplitude", L"StyleCurve.GreenOffset",
                                 L"StyleCurve.BlueAmplitude", L"StyleCurve.BlueOffset"}) {
            names.emplace_back(n);
        }
    } else {
        names.emplace_back(L"StyleTarget.Color");
    }
}

namespace {
thread_local std::uint32_t t_styleBuilds = 0u;
}
std::uint32_t glassStyleGraphBuilds() noexcept { return t_styleBuilds; }
void recordGlassStyleGraphBuild() noexcept { ++t_styleBuilds; }

void applyGlassToneCurve(comp::CompositionPropertySet const& props, const GlassToneCurve& c) {
    for (const wchar_t* ch : {L"Red", L"Green", L"Blue"}) {
        const std::wstring base = std::wstring(L"Tone.") + ch;
        props.InsertScalar(base + L"Amplitude", c.amplitude);
        props.InsertScalar(base + L"Exponent", c.exponent);
        props.InsertScalar(base + L"Offset", c.offset);
    }
}

namespace {
thread_local std::wstring t_toneError;
thread_local int t_refractState = 0;
}

int lastRefractionState() noexcept { return t_refractState; }
void recordRefractionState(int state) noexcept { t_refractState = state; }
namespace {
thread_local std::wstring t_refractLog;
}
std::wstring lastRefractionLog() { return t_refractLog; }
void recordRefractionLog(const std::wstring& log) noexcept {
    try {
        t_refractLog = log;
    } catch (...) {
    }
}

winrt::Windows::Graphics::Effects::IGraphicsEffect makeDestinationInEffect(
    const wchar_t* name, winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& destination,
    winrt::Windows::Graphics::Effects::IGraphicsEffectSource const& mask) {
    return makeEffect(name, CLSID_D2D1Composite, {destination, mask}, {
        uintProp(L"Mode", static_cast<UINT>(D2D1_COMPOSITE_MODE_DESTINATION_IN)),
    });
}

std::wstring lastGlassToneError() { return t_toneError; }

void recordGlassToneError(comp::Compositor const&, HRESULT hr) noexcept {
    try {
        wchar_t buf[32]{};
        swprintf_s(buf, L"hr=0x%08X", static_cast<unsigned>(hr));
        t_toneError = buf;
    } catch (...) {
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
