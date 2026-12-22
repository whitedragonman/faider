// Faider's modifiers as VST3 plugins (one class per built-in), from the VST3 interfaces alone.
// Each is a single component (processor and controller in one object), mono or stereo, with its
// settable parameters (VST3's 0..1, mapped linearly onto the modifier's range), latency and state.

#include "faider/modifiers/Builtins.h"
#include "faider/modifiers/Stack.h"

#include "Vst3Support.h"

#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/vstspeaker.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace faider::vst3;
using faider::modifiers::Modifier;

namespace {

// A stable class id per modifier: FNV-1a over its id, four times with different seeds.
void classIdOf(const char* id, TUID out) {
    for (uint32 part = 0; part < 4; ++part) {
        uint32 h = 2166136261u ^ (part * 0x9E3779B9u);
        for (const char* p = id; *p; ++p) h = (h ^ static_cast<uint8_t>(*p)) * 16777619u;
        h ^= 0x46414944u;  // "FAID"
        for (int b = 0; b < 4; ++b) out[part * 4 + static_cast<uint32>(b)] = static_cast<char>(h >> (8 * b));
    }
}

struct Kind {
    const faider_modifier_descriptor* modifier;
    TUID cid;
    std::vector<faider_param_info> params;  // settable only
};

const std::vector<Kind>& kinds() {
    static const std::vector<Kind> list = [] {
        std::vector<Kind> out;
        for (const auto* d : faider::builtin::forPlugins()) {
            Kind k{d, {}, {}};
            classIdOf(d->id, k.cid);
            if (auto m = Modifier::create(d, 48000.0, 64, 2))
                for (uint32_t i = 0; i < m->paramCount(); ++i) {
                    faider_param_info info{};
                    if (m->paramInfo(i, info) && !(info.flags & FAIDER_PARAM_OUTPUT)) k.params.push_back(info);
                }
            out.push_back(std::move(k));
        }
        return out;
    }();
    return list;
}

float toNormal(const faider_param_info& p, float plain) {
    return p.max_value > p.min_value ? (plain - p.min_value) / (p.max_value - p.min_value) : 0.0f;
}
float toPlain(const faider_param_info& p, double normal) {
    float v = p.min_value + static_cast<float>(std::clamp(normal, 0.0, 1.0)) * (p.max_value - p.min_value);
    if (p.flags & (FAIDER_PARAM_STEPPED | FAIDER_PARAM_BOOLEAN)) v = std::round(v);
    return v;
}

class Effect : public Vst::IComponent, public Vst::IAudioProcessor, public Vst::IEditController {
public:
    explicit Effect(const Kind& kind) : kind_(kind), values_(kind.params.size()) {
        for (size_t i = 0; i < kind.params.size(); ++i) values_[i] = toNormal(kind.params[i], kind.params[i].default_value);
    }
    virtual ~Effect() { setComponentHandler(nullptr); }

    // ---- FUnknown ----
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IComponent)
        QUERY_INTERFACE(queried, obj, IPluginBase::iid, Vst::IComponent)
        QUERY_INTERFACE(queried, obj, Vst::IComponent::iid, Vst::IComponent)
        QUERY_INTERFACE(queried, obj, Vst::IAudioProcessor::iid, Vst::IAudioProcessor)
        QUERY_INTERFACE(queried, obj, Vst::IEditController::iid, Vst::IEditController)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return ++refs_; }
    uint32 PLUGIN_API release() override {
        const uint32 r = --refs_;
        if (r == 0) delete this;
        return r;
    }

    // ---- IPluginBase (both bases share these) ----
    tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
    tresult PLUGIN_API terminate() override {
        modifier_.reset();
        setComponentHandler(nullptr);
        return kResultOk;
    }

    // ---- IComponent ----
    tresult PLUGIN_API getControllerClassId(TUID) override { return kNotImplemented; }  // (it's its own)
    tresult PLUGIN_API setIoMode(Vst::IoMode) override { return kResultOk; }
    int32 PLUGIN_API getBusCount(Vst::MediaType type, Vst::BusDirection) override { return type == Vst::kAudio ? 1 : 0; }
    tresult PLUGIN_API getBusInfo(Vst::MediaType type, Vst::BusDirection dir, int32 index, Vst::BusInfo& bus) override {
        if (type != Vst::kAudio || index != 0) return kInvalidArgument;
        bus.mediaType = Vst::kAudio;
        bus.direction = dir;
        bus.channelCount = static_cast<int32>(channels_);
        utf16(dir == Vst::kInput ? "In" : "Out", bus.name, 128);
        bus.busType = Vst::kMain;
        bus.flags = Vst::BusInfo::kDefaultActive;
        return kResultOk;
    }
    tresult PLUGIN_API getRoutingInfo(Vst::RoutingInfo&, Vst::RoutingInfo&) override { return kNotImplemented; }
    tresult PLUGIN_API activateBus(Vst::MediaType, Vst::BusDirection, int32, TBool) override { return kResultOk; }
    tresult PLUGIN_API setActive(TBool state) override {
        if (state) {
            modifier_ = Modifier::create(kind_.modifier, rate_, maxFrames_, channels_);
            if (!modifier_) return kResultFalse;
            spare_.assign(maxFrames_, 0.0f);
            for (size_t i = 0; i < kind_.params.size(); ++i)
                modifier_->setParam(kind_.params[i].id, toPlain(kind_.params[i], values_[i].load()));
        } else {
            modifier_.reset();
        }
        return kResultOk;
    }
    tresult PLUGIN_API setState(IBStream* stream) override { return readState(stream); }
    tresult PLUGIN_API getState(IBStream* stream) override {
        // (count, then id and plain value per parameter)
        const uint32 n = static_cast<uint32>(kind_.params.size());
        if (stream->write(const_cast<uint32*>(&n), sizeof n, nullptr) != kResultOk) return kResultFalse;
        for (size_t i = 0; i < kind_.params.size(); ++i) {
            uint32 id = kind_.params[i].id;
            float v = toPlain(kind_.params[i], values_[i].load());
            stream->write(&id, sizeof id, nullptr);
            stream->write(&v, sizeof v, nullptr);
        }
        return kResultOk;
    }

    // ---- IAudioProcessor ----
    tresult PLUGIN_API setBusArrangements(Vst::SpeakerArrangement* ins, int32 numIns, Vst::SpeakerArrangement* outs,
                                          int32 numOuts) override {
        if (numIns != 1 || numOuts != 1 || ins[0] != outs[0]) return kResultFalse;
        if (ins[0] == Vst::SpeakerArr::kMono) channels_ = 1;
        else if (ins[0] == Vst::SpeakerArr::kStereo) channels_ = 2;
        else return kResultFalse;
        return kResultOk;
    }
    tresult PLUGIN_API getBusArrangement(Vst::BusDirection, int32 index, Vst::SpeakerArrangement& arr) override {
        if (index != 0) return kInvalidArgument;
        arr = channels_ == 1 ? Vst::SpeakerArr::kMono : Vst::SpeakerArr::kStereo;
        return kResultOk;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 size) override { return size == Vst::kSample32 ? kResultOk : kResultFalse; }
    uint32 PLUGIN_API getLatencySamples() override {
        reported_ = modifier_ ? modifier_->latencyFrames() : 0;
        return reported_;
    }
    tresult PLUGIN_API setupProcessing(Vst::ProcessSetup& setup) override {
        rate_ = setup.sampleRate;
        maxFrames_ = static_cast<uint32_t>(std::max<int32>(1, setup.maxSamplesPerBlock));
        return kResultOk;
    }
    tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
    tresult PLUGIN_API process(Vst::ProcessData& data) override {
        if (reload_.exchange(false) && modifier_)
            for (size_t i = 0; i < kind_.params.size(); ++i) modifier_->setParam(kind_.params[i].id, toPlain(kind_.params[i], values_[i].load()));
        if (Vst::IParameterChanges* changes = data.inputParameterChanges) {
            const int32 n = changes->getParameterCount();
            for (int32 i = 0; i < n; ++i) {
                Vst::IParamValueQueue* q = changes->getParameterData(i);
                const int32 points = q ? q->getPointCount() : 0;
                int32 offset = 0;
                Vst::ParamValue value = 0.0;
                if (points < 1 || q->getPoint(points - 1, offset, value) != kResultOk) continue;
                setNormal(q->getParameterId(), value);
            }
        }
        if (!modifier_ || data.numOutputs < 1 || data.numSamples <= 0) return kResultOk;
        Vst::AudioBusBuffers& out = data.outputs[0];
        const Vst::AudioBusBuffers* in = data.numInputs > 0 ? &data.inputs[0] : nullptr;
        const auto frames = std::min<uint32_t>(static_cast<uint32_t>(data.numSamples), static_cast<uint32_t>(spare_.size()));
        const auto n = static_cast<uint32_t>(std::clamp<int32>(out.numChannels, 0, static_cast<int32>(channels_)));
        if (n == 0) return kResultOk;
        // Always the channels it was made with: one the bus hasn't is a spare buffer.
        float* channels[2] = {nullptr, nullptr};
        for (uint32_t c = 0; c < channels_ && c < 2; ++c) {
            float* dst = c < n ? out.channelBuffers32[c] : spare_.data();
            const float* src = in && static_cast<int32>(c) < in->numChannels ? in->channelBuffers32[c] : nullptr;
            if (src && src != dst) std::memcpy(dst, src, sizeof(float) * frames);
            else if (!src) std::memset(dst, 0, sizeof(float) * frames);
            channels[c] = dst;
        }
        modifier_->process(channels, channels_, frames);
        out.silenceFlags = 0;
        if (modifier_->latencyFrames() != reported_.load()) latencyMoved_ = true;  // (told from the UI thread)
        return kResultOk;
    }
    uint32 PLUGIN_API getTailSamples() override { return 0; }

    // ---- IEditController ----
    tresult PLUGIN_API setComponentState(IBStream* stream) override { return readState(stream); }
    int32 PLUGIN_API getParameterCount() override { return static_cast<int32>(kind_.params.size()); }
    tresult PLUGIN_API getParameterInfo(int32 index, Vst::ParameterInfo& info) override {
        if (index < 0 || static_cast<size_t>(index) >= kind_.params.size()) return kInvalidArgument;
        const faider_param_info& p = kind_.params[static_cast<size_t>(index)];
        info = {};
        info.id = p.id;
        utf16(p.name, info.title, 128);
        utf16(p.name, info.shortTitle, 128);
        utf16(p.unit, info.units, 128);
        info.stepCount = (p.flags & FAIDER_PARAM_BOOLEAN) ? 1
                       : (p.flags & FAIDER_PARAM_STEPPED) ? static_cast<int32>(p.max_value - p.min_value) : 0;
        info.defaultNormalizedValue = toNormal(p, p.default_value);
        info.flags = Vst::ParameterInfo::kCanAutomate;
        return kResultOk;
    }
    tresult PLUGIN_API getParamStringByValue(Vst::ParamID id, Vst::ParamValue normal, Vst::String128 out) override {
        const faider_param_info* p = find(id);
        if (!p) return kInvalidArgument;
        char text[64];
        std::snprintf(text, sizeof text, "%.2f %s", toPlain(*p, normal), p->unit);
        utf16(text, out, 128);
        return kResultOk;
    }
    tresult PLUGIN_API getParamValueByString(Vst::ParamID id, Vst::TChar* text, Vst::ParamValue& normal) override {
        const faider_param_info* p = find(id);
        if (!p) return kInvalidArgument;
        normal = toNormal(*p, static_cast<float>(std::strtod(utf8(text).c_str(), nullptr)));
        return kResultOk;
    }
    Vst::ParamValue PLUGIN_API normalizedParamToPlain(Vst::ParamID id, Vst::ParamValue normal) override {
        const faider_param_info* p = find(id);
        return p ? toPlain(*p, normal) : normal;
    }
    Vst::ParamValue PLUGIN_API plainParamToNormalized(Vst::ParamID id, Vst::ParamValue plain) override {
        const faider_param_info* p = find(id);
        return p ? toNormal(*p, static_cast<float>(plain)) : plain;
    }
    Vst::ParamValue PLUGIN_API getParamNormalized(Vst::ParamID id) override {
        tellLatency();
        for (size_t i = 0; i < kind_.params.size(); ++i)
            if (kind_.params[i].id == id) return values_[i].load();
        return 0.0;
    }
    tresult PLUGIN_API setParamNormalized(Vst::ParamID id, Vst::ParamValue value) override {
        tellLatency();
        for (size_t i = 0; i < kind_.params.size(); ++i)
            if (kind_.params[i].id == id) {
                values_[i] = static_cast<float>(std::clamp(value, 0.0, 1.0));
                return kResultOk;
            }
        return kInvalidArgument;
    }
    tresult PLUGIN_API setComponentHandler(Vst::IComponentHandler* handler) override {
        if (handler) handler->addRef();
        if (handler_) handler_->release();
        handler_ = handler;
        return kResultOk;
    }
    // UI thread: a latency change the audio thread saw, said to the host (it reads it again).
    void tellLatency() {
        if (latencyMoved_.exchange(false) && handler_) handler_->restartComponent(Vst::kLatencyChanged);
    }
    IPlugView* PLUGIN_API createView(FIDString) override { return nullptr; }

private:
    const faider_param_info* find(Vst::ParamID id) const {
        for (const auto& p : kind_.params)
            if (p.id == id) return &p;
        return nullptr;
    }
    // Audio thread (from process): the value goes to the running modifier too.
    void setNormal(Vst::ParamID id, double normal) {
        for (size_t i = 0; i < kind_.params.size(); ++i) {
            if (kind_.params[i].id != id) continue;
            values_[i] = static_cast<float>(std::clamp(normal, 0.0, 1.0));
            if (modifier_) modifier_->setParam(id, toPlain(kind_.params[i], normal));
            return;
        }
    }
    tresult readState(IBStream* stream) {
        uint32 n = 0;
        int32 got = 0;
        if (!stream || stream->read(&n, sizeof n, &got) != kResultOk || got != sizeof n || n > 4096) return kResultFalse;
        for (uint32 i = 0; i < n; ++i) {
            uint32 id = 0;
            float v = 0.0f;
            stream->read(&id, sizeof id, &got);
            if (got != sizeof id) return kResultFalse;
            stream->read(&v, sizeof v, &got);
            if (got != sizeof v) return kResultFalse;
            for (size_t k = 0; k < kind_.params.size(); ++k)
                if (kind_.params[k].id == id) values_[k] = toNormal(kind_.params[k], std::clamp(v, kind_.params[k].min_value, kind_.params[k].max_value));
        }
        reload_ = true;
        return kResultOk;
    }

    const Kind& kind_;
    std::vector<std::atomic<float>> values_;  // normalised
    std::unique_ptr<Modifier> modifier_;
    std::vector<float> spare_;
    Vst::IComponentHandler* handler_ = nullptr;
    std::atomic<uint32_t> reported_{0};
    std::atomic<bool> latencyMoved_{false};
    double rate_ = 48000.0;
    uint32_t maxFrames_ = 1024, channels_ = 2;
    std::atomic<uint32> refs_{1};
    std::atomic<bool> reload_{false};  // state loaded: the audio thread applies every value next block
};

class Factory : public IPluginFactory2 {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, IPluginFactory2)
        QUERY_INTERFACE(queried, obj, IPluginFactory::iid, IPluginFactory2)
        QUERY_INTERFACE(queried, obj, IPluginFactory2::iid, IPluginFactory2)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }  // one for the whole module
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override {
        *info = {};
        std::snprintf(info->vendor, sizeof info->vendor, "Faider");
        info->flags = PFactoryInfo::kUnicode;
        return kResultOk;
    }
    int32 PLUGIN_API countClasses() override { return static_cast<int32>(kinds().size()); }
    tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override {
        if (index < 0 || static_cast<size_t>(index) >= kinds().size()) return kInvalidArgument;
        const Kind& k = kinds()[static_cast<size_t>(index)];
        *info = {};
        std::memcpy(info->cid, k.cid, sizeof(TUID));
        info->cardinality = PClassInfo::kManyInstances;
        std::snprintf(info->category, sizeof info->category, "%s", kVstAudioEffectClass);
        std::snprintf(info->name, sizeof info->name, "Faider %s", k.modifier->name);
        return kResultOk;
    }
    tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) override {
        PClassInfo base{};
        if (getClassInfo(index, &base) != kResultOk) return kInvalidArgument;
        *info = {};
        std::memcpy(info->cid, base.cid, sizeof(TUID));
        info->cardinality = base.cardinality;
        std::memcpy(info->category, base.category, sizeof info->category);
        std::memcpy(info->name, base.name, sizeof info->name);
        std::snprintf(info->subCategories, sizeof info->subCategories, "Fx");
        std::snprintf(info->vendor, sizeof info->vendor, "Faider");
        std::snprintf(info->version, sizeof info->version, "%s", kinds()[static_cast<size_t>(index)].modifier->version);
        std::snprintf(info->sdkVersion, sizeof info->sdkVersion, "VST 3.8.1");
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(FIDString cid, FIDString wanted, void** obj) override {
        for (const Kind& k : kinds())
            if (FUnknownPrivate::iidEqual(cid, k.cid)) {
                auto* e = new Effect(k);
                const tresult r = e->queryInterface(wanted, obj);
                e->release();
                return r;
            }
        *obj = nullptr;
        return kNoInterface;
    }
};
Factory g_factory;

}  // namespace

extern "C" {
__declspec(dllexport) bool InitDll() { return true; }
__declspec(dllexport) bool ExitDll() { return true; }
__declspec(dllexport) IPluginFactory* PLUGIN_API GetPluginFactory() { return &g_factory; }
}
