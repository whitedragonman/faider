// VST3 plugins as Faider modifiers, from the VST3 interfaces alone (pluginterfaces, MIT).

#include "faider/hosts/Catalog.h"

#include "../Library.h"
#include "Vst3Support.h"

#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/base/smartpointer.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "pluginterfaces/vst/ivstattributes.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <variant>

namespace faider::hosts {
namespace {

using namespace Steinberg;
using namespace faider::vst3;

// ---- what the plugin may ask the host to make ----
class Attributes : public Vst::IAttributeList {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IAttributeList)
        QUERY_INTERFACE(queried, obj, Vst::IAttributeList::iid, Vst::IAttributeList)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return ++refs_; }
    uint32 PLUGIN_API release() override {
        const uint32 r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    tresult PLUGIN_API setInt(AttrID id, int64 v) override { return set(id, v); }
    tresult PLUGIN_API getInt(AttrID id, int64& v) override { return get(id, v); }
    tresult PLUGIN_API setFloat(AttrID id, double v) override { return set(id, v); }
    tresult PLUGIN_API getFloat(AttrID id, double& v) override { return get(id, v); }
    tresult PLUGIN_API setString(AttrID id, const Vst::TChar* s) override {
        std::u16string v;
        for (; s && *s; ++s) v += static_cast<char16_t>(*s);
        return set(id, v);
    }
    tresult PLUGIN_API getString(AttrID id, Vst::TChar* out, uint32 bytes) override {
        std::u16string v;
        if (get(id, v) != kResultOk || !out || bytes < sizeof(Vst::TChar)) return kResultFalse;  // (no room even for the end)
        const size_t n = std::min<size_t>(v.size(), bytes / sizeof(Vst::TChar) - 1);
        for (size_t i = 0; i < n; ++i) out[i] = static_cast<Vst::TChar>(v[i]);
        out[n] = 0;
        return kResultOk;
    }
    tresult PLUGIN_API setBinary(AttrID id, const void* data, uint32 bytes) override {
        const auto* b = static_cast<const char*>(data);
        return set(id, std::vector<char>(b, b + bytes));
    }
    tresult PLUGIN_API getBinary(AttrID id, const void*& data, uint32& bytes) override {
        auto it = values_.find(id);
        if (it == values_.end() || !std::holds_alternative<std::vector<char>>(it->second)) return kResultFalse;
        const auto& v = std::get<std::vector<char>>(it->second);
        data = v.data();
        bytes = static_cast<uint32>(v.size());
        return kResultOk;
    }

private:
    using Value = std::variant<int64, double, std::u16string, std::vector<char>>;
    template <class T>
    tresult set(AttrID id, T v) {
        if (!id) return kInvalidArgument;
        values_[id] = std::move(v);
        return kResultOk;
    }
    template <class T>
    tresult get(AttrID id, T& v) {
        auto it = values_.find(id ? id : "");
        if (it == values_.end() || !std::holds_alternative<T>(it->second)) return kResultFalse;
        v = std::get<T>(it->second);
        return kResultOk;
    }
    std::map<std::string, Value> values_;
    std::atomic<uint32> refs_{1};
};

class Message : public Vst::IMessage {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IMessage)
        QUERY_INTERFACE(queried, obj, Vst::IMessage::iid, Vst::IMessage)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return ++refs_; }
    uint32 PLUGIN_API release() override {
        const uint32 r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    FIDString PLUGIN_API getMessageID() override { return id_.c_str(); }
    void PLUGIN_API setMessageID(FIDString id) override { id_ = id ? id : ""; }
    Vst::IAttributeList* PLUGIN_API getAttributes() override { return attributes_; }
    ~Message() { attributes_->release(); }

private:
    std::string id_;
    Attributes* attributes_ = new Attributes;
    std::atomic<uint32> refs_{1};
};

class HostApplication : public Vst::IHostApplication {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IHostApplication)
        QUERY_INTERFACE(queried, obj, Vst::IHostApplication::iid, Vst::IHostApplication)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }  // one for the whole program
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API getName(Vst::String128 name) override {
        utf16("Faider", name, 128);
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(TUID cid, TUID wanted, void** obj) override {
        if (FUnknownPrivate::iidEqual(cid, Vst::IMessage::iid) && FUnknownPrivate::iidEqual(wanted, Vst::IMessage::iid)) {
            *obj = static_cast<Vst::IMessage*>(new Message);
            return kResultOk;
        }
        if (FUnknownPrivate::iidEqual(cid, Vst::IAttributeList::iid) && FUnknownPrivate::iidEqual(wanted, Vst::IAttributeList::iid)) {
            *obj = static_cast<Vst::IAttributeList*>(new Attributes);
            return kResultOk;
        }
        *obj = nullptr;
        return kResultFalse;
    }
};
HostApplication g_host;

// ---- a module ----
struct Vst3Tag {};
using InitModule = bool(PLUGIN_API*)();
using GetFactory = IPluginFactory*(PLUGIN_API*)();

struct Vst3Module {
    std::shared_ptr<Library> library;
    IPluginFactory* factory = nullptr;  // this module's own reference, let go before the library
    ~Vst3Module() {
        if (factory) factory->release();
    }
};

std::string binaryOf(const std::string& path) {
    namespace fs = std::filesystem;
    const fs::path p = pathOf(path);
    std::error_code ec;
    if (fs::is_directory(p, ec)) return utf8Of(p / "Contents" / "x86_64-win" / p.filename());
    return path;
}

std::shared_ptr<Vst3Module> loadVst3(const std::string& path, std::string& error) {
    auto module = std::make_shared<Vst3Module>();
    const std::string binary = binaryOf(path);
    IPluginFactory* factory = nullptr;
    module->library = loadLibrary<Vst3Tag>(binary, error, [&](Library& lib, std::string& why) {
        if (auto init = lib.symbol<InitModule>("InitDll"); init && !init()) {
            why = path + ": the plugin's InitDll failed";
            return false;
        }
        auto get = lib.symbol<GetFactory>("GetPluginFactory");
        IPluginFactory* f = get ? get() : nullptr;
        if (!f) {
            why = path + " isn't a VST3 plugin (no factory)";
            return false;
        }
        IPluginFactory3* f3 = nullptr;
        if (f->queryInterface(IPluginFactory3::iid, reinterpret_cast<void**>(&f3)) == kResultOk && f3) {
            f3->setHostContext(&g_host);
            f3->release();
        }
        auto exit = lib.symbol<InitModule>("ExitDll");
        lib.onUnload = [f, exit] {
            f->release();
            if (exit) exit();
        };
        return true;
    });
    if (!module->library) return nullptr;
    // The factory is fetched again (cheap, refcounted) so this module holds its own reference.
    auto get = module->library->symbol<GetFactory>("GetPluginFactory");
    factory = get ? get() : nullptr;
    if (!factory) {
        error = path + ": no factory";
        return nullptr;
    }
    module->factory = factory;
    return module;
}

std::string hexOf(const TUID cid) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    for (int i = 0; i < 16; ++i) {
        const auto b = static_cast<uint8_t>(cid[i]);
        s += digits[b >> 4];
        s += digits[b & 15];
    }
    return s;
}

bool cidOf(const std::string& hex, TUID out) {
    if (hex.size() != 32) return false;
    auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (int i = 0; i < 16; ++i) {
        const int hi = digit(hex[static_cast<size_t>(2 * i)]), lo = digit(hex[static_cast<size_t>(2 * i + 1)]);
        if (hi < 0 || lo < 0) return false;  // (not hex: no such class, rather than an exception through C)
        out[i] = static_cast<char>(hi * 16 + lo);
    }
    return true;
}

// ---- one instance ----
struct Instance;

class Handler : public Vst::IComponentHandler {
public:
    explicit Handler(Instance* owner) : owner_(owner) {}
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IComponentHandler)
        QUERY_INTERFACE(queried, obj, Vst::IComponentHandler::iid, Vst::IComponentHandler)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }  // (owned by its Instance)
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API beginEdit(Vst::ParamID) override { return kResultOk; }
    // A knob turned in the plugin's own window: its controller tells the host, which hands it to
    // the processor (the two are separate objects; without this the sound never changes).
    tresult PLUGIN_API performEdit(Vst::ParamID id, Vst::ParamValue normal) override;
    tresult PLUGIN_API endEdit(Vst::ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override;

private:
    Instance* owner_;
};

// Where the plugin's window sits: it asks here to be another size (its own size menu or corner
// grip). The window it's in is resized and the plugin told; Faider's window follows.
class Frame : public IPlugFrame {
public:
    void* window = nullptr;
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, IPlugFrame)
        QUERY_INTERFACE(queried, obj, IPlugFrame::iid, IPlugFrame)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }  // (owned by its Instance)
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API resizeView(IPlugView* view, ViewRect* size) override {
        if (!view || !size || size->getWidth() <= 0 || size->getHeight() <= 0) return kInvalidArgument;
        if (!resizeWindow(window, static_cast<uint32_t>(size->getWidth()), static_cast<uint32_t>(size->getHeight()))) return kResultFalse;
        view->onSize(size);
        return kResultTrue;
    }
};

// A parameter's normalised (0..1) <-> plain mapping, sampled from the controller once (it may only be
// asked on the control thread) so the audio thread can convert. If the plugin's mapping isn't
// monotonic, the parameter stays normalised.
struct Mapping {
    bool plain = false;
    std::vector<double> normal, value;  // samples, normal ascending
    double toPlain(double n) const {
        if (!plain) return n;
        n = std::clamp(n, 0.0, 1.0);
        const auto at = std::min<size_t>(static_cast<size_t>(n * static_cast<double>(normal.size() - 1)), normal.size() - 2);
        const double t = (n - normal[at]) / (normal[at + 1] - normal[at]);
        return value[at] + (value[at + 1] - value[at]) * std::clamp(t, 0.0, 1.0);
    }
    double toNormal(double v) const {
        if (!plain) return std::clamp(v, 0.0, 1.0);
        const bool rising = value.back() >= value.front();
        size_t lo = 0, hi = value.size() - 1;
        while (hi - lo > 1) {
            const size_t mid = (lo + hi) / 2;
            if ((value[mid] <= v) == rising) lo = mid;
            else hi = mid;
        }
        const double span = value[hi] - value[lo];
        const double t = span != 0.0 ? (v - value[lo]) / span : 0.0;
        return std::clamp(normal[lo] + (normal[hi] - normal[lo]) * std::clamp(t, 0.0, 1.0), 0.0, 1.0);
    }
};

struct Instance {
    std::shared_ptr<Vst3Module> module;
    Vst::IComponent* component = nullptr;
    Vst::IAudioProcessor* processor = nullptr;
    Vst::IEditController* controller = nullptr;
    bool separateController = false, connected = false, active = false, processing = false;
    // Reactivation asked for (its latency changed, or a reset): 1 asked, 2 the audio thread has
    // stopped processing, 3 being reactivated on the UI thread, 4 it wouldn't come back.
    std::atomic<int> restart{0};
    void askRestart() {
        int none = 0;
        restart.compare_exchange_strong(none, 1, std::memory_order_acq_rel);
    }
    Handler handler{this};
    std::atomic<uint32_t> latency{0};
    IPlugView* view = nullptr;
    Frame frame;

    uint32_t ourChannels = 2, pluginIn = 0, pluginOut = 0, maxFrames = 0;
    std::vector<float> inData, outData;
    std::vector<float*> inPtrs, outPtrs;
    // Every bus the plugin has gets buffers (a sidechain input silent, extra outputs to scratch):
    // plugins may read any bus they declare.
    std::vector<Vst::AudioBusBuffers> inBuses, outBuses;
    std::vector<float> silence, spare;
    std::vector<std::vector<float*>> extraIn, extraOut;
    Vst::ProcessContext context{};

    std::vector<std::string> names, units;
    std::vector<faider_param_info> infos;
    std::unique_ptr<std::atomic<float>[]> values;  // plain (the audio thread and the plugin's window both write)
    std::vector<Mapping> mappings;
    std::map<Vst::ParamID, size_t> indexOf;
    ParamChanges changes, outChanges;
    // Set by Faider's own changes (on the audio thread), taken to the controller on the control
    // thread (syncController), so its state and its window match what the processor plays.
    std::unique_ptr<std::atomic<bool>[]> toController;

    void syncController() {
        if (!controller || !toController) return;
        for (size_t i = 0; i < infos.size(); ++i)
            if (toController[i].exchange(false, std::memory_order_acquire))
                controller->setParamNormalized(infos[i].id, mappings[i].toNormal(values[i].load(std::memory_order_relaxed)));
    }

    // The plugin's window -> the audio thread: one writer (the UI thread), one reader.
    struct Edit {
        Vst::ParamID id;
        double normal;
    };
    static constexpr uint32_t kEdits = 512;
    std::array<Edit, kEdits> edits{};
    std::atomic<uint32_t> editWrite{0}, editRead{0};

    void storeNormal(Vst::ParamID id, double normal) {
        if (auto it = indexOf.find(id); it != indexOf.end())
            values[it->second].store(std::clamp(static_cast<float>(mappings[it->second].toPlain(normal)), infos[it->second].min_value,
                                                infos[it->second].max_value),
                                     std::memory_order_relaxed);
    }

    ~Instance() {
        if (view) {
            view->removed();
            view->setFrame(nullptr);
            view->release();
        }
        if (processor && processing) processor->setProcessing(false);
        if (component && active) component->setActive(false);
        if (connected) {
            FUnknownPtr<Vst::IConnectionPoint> a(component), b(controller);
            if (a && b) {
                a->disconnect(b);
                b->disconnect(a);
            }
        }
        if (controller) {
            controller->setComponentHandler(nullptr);
            if (separateController) controller->terminate();
            controller->release();
        }
        if (processor) processor->release();
        if (component) {
            component->terminate();
            component->release();
        }
    }
};

tresult PLUGIN_API Handler::restartComponent(int32 flags) {
    // (latency: many plugins work it out again only in setActive(true): reactivated, then read)
    if ((flags & Vst::kLatencyChanged) && owner_->processor) {
        owner_->latency = owner_->processor->getLatencySamples();
        owner_->askRestart();
    }
    owner_->syncController();  // (Faider's own changes first: else they'd be read back as they were)
    if ((flags & Vst::kParamValuesChanged) && owner_->controller)  // (a preset chosen in its window, say)
        for (const auto& [id, i] : owner_->indexOf) owner_->storeNormal(id, owner_->controller->getParamNormalized(id));
    return kResultOk;
}

tresult PLUGIN_API Handler::performEdit(Vst::ParamID id, Vst::ParamValue normal) {
    Instance& inst = *owner_;
    const uint32_t w = inst.editWrite.load(std::memory_order_relaxed);
    if (w - inst.editRead.load(std::memory_order_acquire) >= Instance::kEdits) return kResultFalse;  // (full: the audio has stopped)
    inst.edits[w % Instance::kEdits] = {id, normal};
    inst.editWrite.store(w + 1, std::memory_order_release);
    inst.storeNormal(id, normal);  // (Faider's own controls follow it)
    return kResultOk;
}

uint32_t busChannels(Vst::IComponent* c, Vst::BusDirection dir) {
    if (c->getBusCount(Vst::kAudio, dir) < 1) return 0;
    Vst::BusInfo info{};
    return c->getBusInfo(Vst::kAudio, dir, 0, info) == kResultOk ? static_cast<uint32_t>(info.channelCount) : 0;
}

void* create(const faider_modifier_descriptor* d, double rate, uint32_t maxFrames, uint32_t channels) {
    const PluginInfo* info = infoOf(d);
    TUID cid{};
    if (!info || !cidOf(info->id, cid)) return nullptr;
    std::string error;
    auto inst = std::make_unique<Instance>();
    inst->module = loadVst3(info->path, error);
    if (!inst->module) return nullptr;
    IPluginFactory* factory = inst->module->factory;
    if (factory->createInstance(cid, Vst::IComponent::iid, reinterpret_cast<void**>(&inst->component)) != kResultOk || !inst->component)
        return nullptr;
    if (inst->component->initialize(&g_host) != kResultOk) {
        inst->component->release();
        inst->component = nullptr;
        return nullptr;
    }
    if (inst->component->queryInterface(Vst::IAudioProcessor::iid, reinterpret_cast<void**>(&inst->processor)) != kResultOk)
        return nullptr;

    // The controller: the component itself, or a separate class connected to it.
    if (inst->component->queryInterface(Vst::IEditController::iid, reinterpret_cast<void**>(&inst->controller)) != kResultOk) {
        inst->controller = nullptr;
        TUID controllerId{};
        if (inst->component->getControllerClassId(controllerId) == kResultOk &&
            factory->createInstance(controllerId, Vst::IEditController::iid, reinterpret_cast<void**>(&inst->controller)) == kResultOk &&
            inst->controller) {
            inst->separateController = true;
            inst->controller->initialize(&g_host);
            FUnknownPtr<Vst::IConnectionPoint> a(inst->component), b(inst->controller);
            if (a && b) {
                a->connect(b);
                b->connect(a);
                inst->connected = true;
            }
        }
    }
    if (inst->controller) {
        inst->controller->setComponentHandler(&inst->handler);
        auto* stream = new MemoryStream;
        if (inst->component->getState(stream) == kResultOk) {
            stream->seek(0, IBStream::kIBSeekSet, nullptr);
            inst->controller->setComponentState(stream);
        }
        stream->release();
    }

    // Buses: the main ones stereo (or what the plugin insists on), the rest left off.
    const int32 ins = inst->component->getBusCount(Vst::kAudio, Vst::kInput);
    const int32 outs = inst->component->getBusCount(Vst::kAudio, Vst::kOutput);
    if (outs < 1) return nullptr;
    std::vector<Vst::SpeakerArrangement> inArr(static_cast<size_t>(ins)), outArr(static_cast<size_t>(outs));
    for (int32 i = 0; i < ins; ++i) inst->processor->getBusArrangement(Vst::kInput, i, inArr[static_cast<size_t>(i)]);
    for (int32 i = 0; i < outs; ++i) inst->processor->getBusArrangement(Vst::kOutput, i, outArr[static_cast<size_t>(i)]);
    auto wanted = inArr, wantedOut = outArr;
    const Vst::SpeakerArrangement ours = channels == 1 ? Vst::SpeakerArr::kMono : Vst::SpeakerArr::kStereo;
    if (ins > 0) wanted[0] = ours;
    wantedOut[0] = ours;
    if (inst->processor->setBusArrangements(wanted.data(), ins, wantedOut.data(), outs) != kResultOk && channels == 1) {
        if (ins > 0) wanted[0] = Vst::SpeakerArr::kStereo;
        wantedOut[0] = Vst::SpeakerArr::kStereo;
        inst->processor->setBusArrangements(wanted.data(), ins, wantedOut.data(), outs);
    }
    if (ins > 0) inst->component->activateBus(Vst::kAudio, Vst::kInput, 0, true);
    inst->component->activateBus(Vst::kAudio, Vst::kOutput, 0, true);
    Vst::SpeakerArrangement arr = 0;
    inst->pluginIn = ins > 0 && inst->processor->getBusArrangement(Vst::kInput, 0, arr) == kResultOk
                         ? static_cast<uint32_t>(Vst::SpeakerArr::getChannelCount(arr)) : 0;
    inst->pluginOut = inst->processor->getBusArrangement(Vst::kOutput, 0, arr) == kResultOk
                          ? static_cast<uint32_t>(Vst::SpeakerArr::getChannelCount(arr)) : 0;
    if (inst->pluginOut == 0 || inst->processor->canProcessSampleSize(Vst::kSample32) != kResultOk) return nullptr;

    Vst::ProcessSetup setup{Vst::kRealtime, Vst::kSample32, static_cast<int32>(maxFrames), rate};
    if (inst->processor->setupProcessing(setup) != kResultOk) return nullptr;
    if (inst->component->setActive(true) != kResultOk) return nullptr;
    inst->active = true;
    inst->latency = inst->processor->getLatencySamples();
    inst->ourChannels = channels;
    inst->maxFrames = maxFrames;
    inst->inData.assign(static_cast<size_t>(std::max(1u, inst->pluginIn)) * maxFrames, 0.0f);
    inst->outData.assign(static_cast<size_t>(inst->pluginOut) * maxFrames, 0.0f);
    for (uint32_t c = 0; c < std::max(1u, inst->pluginIn); ++c) inst->inPtrs.push_back(inst->inData.data() + static_cast<size_t>(c) * maxFrames);
    for (uint32_t c = 0; c < inst->pluginOut; ++c) inst->outPtrs.push_back(inst->outData.data() + static_cast<size_t>(c) * maxFrames);

    // The other buses (a sidechain input, extra outputs): left inactive, but each given buffers of
    // its own width, silence in and scratch out.
    auto widthOf = [&](Vst::BusDirection dir, int32 bus) {
        Vst::SpeakerArrangement a = 0;
        return inst->processor->getBusArrangement(dir, bus, a) == kResultOk ? static_cast<uint32_t>(Vst::SpeakerArr::getChannelCount(a)) : 0u;
    };
    uint32_t widest = 0;
    for (int32 i = 1; i < ins; ++i) widest = std::max(widest, widthOf(Vst::kInput, i));
    for (int32 i = 1; i < outs; ++i) widest = std::max(widest, widthOf(Vst::kOutput, i));
    inst->silence.assign(static_cast<size_t>(maxFrames), 0.0f);
    inst->spare.assign(static_cast<size_t>(std::max(1u, widest)) * maxFrames, 0.0f);
    inst->inBuses.resize(static_cast<size_t>(std::max(0, ins)));
    inst->outBuses.resize(static_cast<size_t>(outs));
    inst->extraIn.resize(inst->inBuses.size());
    inst->extraOut.resize(inst->outBuses.size());
    for (int32 i = 1; i < ins; ++i) {
        auto& ptrs = inst->extraIn[static_cast<size_t>(i)];
        ptrs.assign(widthOf(Vst::kInput, i), inst->silence.data());
        inst->inBuses[static_cast<size_t>(i)].numChannels = static_cast<int32>(ptrs.size());
        inst->inBuses[static_cast<size_t>(i)].channelBuffers32 = ptrs.data();
        inst->inBuses[static_cast<size_t>(i)].silenceFlags = ~0ull;
    }
    for (int32 i = 1; i < outs; ++i) {
        auto& ptrs = inst->extraOut[static_cast<size_t>(i)];
        for (uint32_t c = 0; c < widthOf(Vst::kOutput, i); ++c) ptrs.push_back(inst->spare.data() + static_cast<size_t>(c) * maxFrames);
        inst->outBuses[static_cast<size_t>(i)].numChannels = static_cast<int32>(ptrs.size());
        inst->outBuses[static_cast<size_t>(i)].channelBuffers32 = ptrs.data();
    }
    if (ins > 0) {
        inst->inBuses[0].numChannels = static_cast<int32>(inst->pluginIn);
        inst->inBuses[0].channelBuffers32 = inst->inPtrs.data();
    }
    inst->outBuses[0].numChannels = static_cast<int32>(inst->pluginOut);
    inst->outBuses[0].channelBuffers32 = inst->outPtrs.data();

    // Live audio: always playing, at 120 BPM in 4/4 (tempo-synced effects run as they would in a
    // DAW that's playing; Faider has no tempo of its own).
    inst->context.state = Vst::ProcessContext::kPlaying | Vst::ProcessContext::kTempoValid | Vst::ProcessContext::kTimeSigValid |
                          Vst::ProcessContext::kProjectTimeMusicValid | Vst::ProcessContext::kContTimeValid;
    inst->context.sampleRate = rate;
    inst->context.tempo = 120.0;
    inst->context.timeSigNumerator = 4;
    inst->context.timeSigDenominator = 4;

    // Parameters in the plugin's own units where its mapping allows (see Mapping).
    if (inst->controller) {
        const int32 n = inst->controller->getParameterCount();
        inst->names.reserve(static_cast<size_t>(std::max(0, n)));
        inst->units.reserve(static_cast<size_t>(std::max(0, n)));
        for (int32 i = 0; i < n; ++i) {
            Vst::ParameterInfo p{};
            if (inst->controller->getParameterInfo(i, p) != kResultOk) continue;
            // Not a control: hidden ones, program changes, the plugin's own bypass (Faider's
            // bypass does that), and ones that can't be automated (the thousands of "MIDI"
            // placeholders some plugins declare so controllers can be mapped to them). Meters
            // (read-only) stay.
            const bool readOnly = (p.flags & Vst::ParameterInfo::kIsReadOnly) != 0;
            if ((p.flags & (Vst::ParameterInfo::kIsHidden | Vst::ParameterInfo::kIsProgramChange | Vst::ParameterInfo::kIsBypass)) ||
                (!readOnly && !(p.flags & Vst::ParameterInfo::kCanAutomate)))
                continue;
            Mapping m;
            const int steps = p.stepCount > 0 && p.stepCount <= 4096 ? p.stepCount : 128;
            bool integral = p.stepCount > 0, rising = true, falling = true;
            for (int k = 0; k <= steps; ++k) {
                const double nv = static_cast<double>(k) / steps;
                const double pv = inst->controller->normalizedParamToPlain(p.id, nv);
                if (!std::isfinite(pv)) {
                    rising = falling = false;
                    break;
                }
                if (!m.value.empty()) {
                    rising = rising && pv > m.value.back();
                    falling = falling && pv < m.value.back();
                }
                integral = integral && std::fabs(pv - std::round(pv)) < 1e-6;
                m.normal.push_back(nv);
                m.value.push_back(pv);
            }
            m.plain = (rising || falling) && m.value.size() >= 2;
            const float lo = m.plain ? static_cast<float>(std::min(m.value.front(), m.value.back())) : 0.0f;
            const float hi = m.plain ? static_cast<float>(std::max(m.value.front(), m.value.back())) : 1.0f;
            uint32_t flags = (p.flags & Vst::ParameterInfo::kIsReadOnly) ? FAIDER_PARAM_OUTPUT : 0u;
            if (p.stepCount == 1 && lo == 0.0f && hi == 1.0f) flags |= FAIDER_PARAM_BOOLEAN;
            else if (p.stepCount >= 1 && (!m.plain || integral)) flags |= m.plain ? FAIDER_PARAM_STEPPED : 0u;
            inst->names.push_back(utf8(p.title));
            inst->units.push_back(m.plain ? utf8(p.units) : std::string());
            const auto def = static_cast<float>(m.toPlain(p.defaultNormalizedValue));
            inst->infos.push_back({p.id, nullptr, nullptr, lo, hi, std::clamp(def, lo, hi), flags});
            inst->mappings.push_back(std::move(m));
        }
        inst->values = std::make_unique<std::atomic<float>[]>(inst->infos.size());
        inst->toController = std::make_unique<std::atomic<bool>[]>(inst->infos.size());
        // Every parameter it has (a hidden one too) may change in one block.
        inst->changes.setCapacity(static_cast<size_t>(std::max(0, n)) + 16);
        inst->outChanges.setCapacity(static_cast<size_t>(std::max(0, n)) + 16);
        for (size_t i = 0; i < inst->infos.size(); ++i) {
            inst->infos[i].name = inst->names[i].c_str();
            inst->infos[i].unit = inst->units[i].c_str();
            inst->indexOf[inst->infos[i].id] = i;
            inst->storeNormal(inst->infos[i].id, inst->controller->getParamNormalized(inst->infos[i].id));
        }
    }
    if (!inst->values) inst->values = std::make_unique<std::atomic<float>[]>(1);
    return inst.release();
}

void destroy(void* self) { delete static_cast<Instance*>(self); }

void reset(void* self) {
    auto* inst = static_cast<Instance*>(self);
    // VST3 resets by going inactive and back: setActive is for the UI thread, so it's asked for here
    // and done at the next idle (processing stops at the next block).
    inst->askRestart();
}

void process(void* self, float* const* ch, uint32_t channels, uint32_t frames) {
    auto* inst = static_cast<Instance*>(self);
    if (const int r = inst->restart.load(std::memory_order_acquire); r != 0) {
        if (r == 1) {
            if (inst->processing) inst->processor->setProcessing(false);
            inst->processing = false;
            inst->restart.store(2, std::memory_order_release);
        }
        return;  // (the sound passes untouched until it's active again)
    }
    if (!inst->processing) {
        inst->processor->setProcessing(true);  // (some plugins return kNotImplemented: that's fine)
        inst->processing = true;
    }
    frames = std::min(frames, inst->maxFrames);
    feedPlugin(ch, channels, inst->inPtrs.data(), inst->pluginIn, frames);

    // Knobs turned in the plugin's window since the last block.
    const uint32_t end = inst->editWrite.load(std::memory_order_acquire);
    for (uint32_t r = inst->editRead.load(std::memory_order_relaxed); r != end; ++r) {
        const auto& e = inst->edits[r % Instance::kEdits];
        int32 index = 0;
        if (Vst::IParamValueQueue* q = inst->changes.addParameterData(e.id, index)) q->addPoint(0, e.normal, index);
    }
    inst->editRead.store(end, std::memory_order_release);

    for (auto& b : inst->inBuses) b.silenceFlags = b.channelBuffers32 == inst->inPtrs.data() ? 0 : ~0ull;
    for (auto& b : inst->outBuses) b.silenceFlags = 0;
    Vst::ProcessData data{};
    data.processMode = Vst::kRealtime;
    data.symbolicSampleSize = Vst::kSample32;
    data.numSamples = static_cast<int32>(frames);
    data.numInputs = static_cast<int32>(inst->inBuses.size());
    data.numOutputs = static_cast<int32>(inst->outBuses.size());
    data.inputs = inst->inBuses.empty() ? nullptr : inst->inBuses.data();
    data.outputs = inst->outBuses.data();
    data.inputParameterChanges = &inst->changes;
    inst->outChanges.clear();
    data.outputParameterChanges = &inst->outChanges;
    data.processContext = &inst->context;
    const tresult result = inst->processor->process(data);
    inst->changes.clear();

    // Time moves on (a beat is half a second at 120 BPM).
    inst->context.projectTimeSamples += frames;
    inst->context.continousTimeSamples += frames;
    inst->context.projectTimeMusic = static_cast<double>(inst->context.projectTimeSamples) / inst->context.sampleRate * 2.0;
    inst->context.barPositionMusic = std::floor(inst->context.projectTimeMusic / 4.0) * 4.0;

    // What the plugin reports back (meters, mostly).
    for (int32 i = 0; i < inst->outChanges.getParameterCount(); ++i) {
        Vst::IParamValueQueue* q = inst->outChanges.getParameterData(i);
        int32 offset = 0;
        Vst::ParamValue v = 0.0;
        if (q && q->getPointCount() > 0 && q->getPoint(q->getPointCount() - 1, offset, v) == kResultOk) inst->storeNormal(q->getParameterId(), v);
    }
    if (result != kResultOk) return;  // (the sound passes as it came)
    for (uint32_t c = 0; c < channels; ++c) std::memcpy(ch[c], inst->outPtrs[std::min(c, inst->pluginOut - 1)], sizeof(float) * frames);
}

uint32_t latency(const void* self) { return static_cast<const Instance*>(self)->latency.load(); }
uint32_t paramCount(const void* self) { return static_cast<uint32_t>(static_cast<const Instance*>(self)->infos.size()); }
int paramInfo(const void* self, uint32_t index, faider_param_info* out) {
    const auto* inst = static_cast<const Instance*>(self);
    if (index >= inst->infos.size()) return 0;
    *out = inst->infos[index];
    return 1;
}
float getParam(const void* self, uint32_t id) {
    const auto* inst = static_cast<const Instance*>(self);
    auto it = inst->indexOf.find(id);
    return it == inst->indexOf.end() ? 0.0f : inst->values[it->second].load(std::memory_order_relaxed);
}
void setParam(void* self, uint32_t id, float value) {
    auto* inst = static_cast<Instance*>(self);
    auto it = inst->indexOf.find(id);
    if (it == inst->indexOf.end()) return;
    const size_t i = it->second;
    inst->values[i].store(value, std::memory_order_relaxed);
    if (inst->toController) inst->toController[i].store(true, std::memory_order_release);
    int32 index = 0;
    if (Vst::IParamValueQueue* q = inst->changes.addParameterData(id, index)) q->addPoint(0, inst->mappings[i].toNormal(value), index);
}

// ---- state, text, editor ----
// State: "FV3S", then the component's state and the controller's (each a 32-bit length and bytes).
int saveState(const void* self, void (*write)(void*, const void*, uint32_t), void* ctx) {
    const auto* inst = static_cast<const Instance*>(self);
    const_cast<Instance*>(inst)->syncController();  // (control thread: its controller's state as played)
    auto* component = new MemoryStream;
    auto* controller = new MemoryStream;
    const bool ok = inst->component->getState(component) == kResultOk;
    if (ok && inst->controller && inst->separateController) inst->controller->getState(controller);
    if (ok) {
        write(ctx, "FV3S", 4);
        for (MemoryStream* s : {component, controller}) {
            const auto n = static_cast<uint32_t>(s->data.size());
            write(ctx, &n, 4);
            if (n) write(ctx, s->data.data(), n);
        }
    }
    component->release();
    controller->release();
    return ok ? 1 : 0;
}

int loadState(void* self, const void* data, uint32_t size) {
    auto* inst = static_cast<Instance*>(self);
    const auto* b = static_cast<const uint8_t*>(data);
    if (size < 12 || std::memcmp(b, "FV3S", 4) != 0) return 0;
    uint32_t at = 4, n = 0;
    auto next = [&](MemoryStream* s) {
        if (at + 4 > size) return false;
        std::memcpy(&n, b + at, 4);
        at += 4;
        if (n > size - at) return false;
        s->data.assign(b + at, b + at + n);
        at += n;
        return true;
    };
    auto* component = new MemoryStream;
    auto* controller = new MemoryStream;
    bool ok = next(component) && next(controller) && inst->component->setState(component) == kResultOk;
    if (ok && inst->controller) {
        component->seek(0, IBStream::kIBSeekSet, nullptr);
        inst->controller->setComponentState(component);
        if (inst->separateController && !controller->data.empty()) inst->controller->setState(controller);
        for (const auto& info : inst->infos) inst->storeNormal(info.id, inst->controller->getParamNormalized(info.id));
    }
    if (ok) inst->latency = inst->processor->getLatencySamples();
    component->release();
    controller->release();
    return ok ? 1 : 0;
}

int paramText(const void* self, uint32_t id, float value, char* out, uint32_t size) {
    const auto* inst = static_cast<const Instance*>(self);
    Vst::String128 text{};
    double normal = value;
    for (size_t i = 0; i < inst->infos.size(); ++i)
        if (inst->infos[i].id == id) normal = inst->mappings[i].toNormal(value);
    if (!inst->controller || inst->controller->getParamStringByValue(id, normal, text) != kResultOk) return 0;
    std::snprintf(out, size, "%s", utf8(text).c_str());
    return 1;
}

int editorOpen(void* self, void* parent, uint32_t* width, uint32_t* height) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->controller || inst->view) return 0;
    inst->syncController();
    IPlugView* view = inst->controller->createView(Vst::ViewType::kEditor);
    if (!view) return 0;
    ViewRect rect{};
    if (view->isPlatformTypeSupported(kPlatformTypeHWND) != kResultTrue) {
        view->release();
        return 0;
    }
    // Before it's attached: where it may ask to be resized, and the screen's scale (else it draws
    // at 100% on a scaled screen: small, or blurred by Windows).
    inst->frame.window = parent;
    view->setFrame(&inst->frame);
    if (FUnknownPtr<IPlugViewContentScaleSupport> scale(view); scale)
        scale->setContentScaleFactor(static_cast<IPlugViewContentScaleSupport::ScaleFactor>(windowScale(parent)));
    if (view->attached(parent, kPlatformTypeHWND) != kResultOk) {
        view->setFrame(nullptr);
        view->release();
        return 0;
    }
    view->getSize(&rect);
    *width = static_cast<uint32_t>(std::max(0, rect.getWidth()));
    *height = static_cast<uint32_t>(std::max(0, rect.getHeight()));
    inst->view = view;
    return 1;
}

void idle(void* self) {
    auto* inst = static_cast<Instance*>(self);
    inst->syncController();
    if (inst->component && inst->restart.load(std::memory_order_acquire) == 2) {
        inst->restart.store(3, std::memory_order_release);
        if (inst->active) inst->component->setActive(false);
        inst->active = inst->component->setActive(true) == kResultOk;
        if (inst->active) inst->latency = inst->processor->getLatencySamples();
        inst->restart.store(inst->active ? 0 : 4, std::memory_order_release);
    }
}

void editorClose(void* self) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->view) return;
    inst->view->removed();
    inst->view->setFrame(nullptr);
    inst->view->release();
    inst->view = nullptr;
    inst->frame.window = nullptr;
}

const faider_modifier_vtable kVtable = {sizeof(faider_modifier_vtable), create, destroy, reset, process, latency,
                                        paramCount, paramInfo, getParam, setParam, nullptr,
                                        saveState, loadState, paramText, editorOpen, editorClose, idle};

}  // namespace

const faider_modifier_vtable* vst3Vtable() { return &kVtable; }

bool vst3HasWindow(const void* self) {
    const auto* inst = static_cast<const Instance*>(self);
    if (inst->view) return true;
    IPlugView* view = inst->controller ? inst->controller->createView(Vst::ViewType::kEditor) : nullptr;
    if (!view) return false;
    const bool fits = view->isPlatformTypeSupported(kPlatformTypeHWND) == kResultTrue;
    view->release();
    return fits;
}

std::vector<PluginInfo> scanVst3(const std::string& path, std::string& error) {
    std::vector<PluginInfo> out;
    auto module = loadVst3(path, error);
    if (!module) return out;
    IPluginFactory* factory = module->factory;
    PFactoryInfo fi{};
    factory->getFactoryInfo(&fi);
    IPluginFactory2* f2 = nullptr;
    factory->queryInterface(IPluginFactory2::iid, reinterpret_cast<void**>(&f2));
    const int32 n = factory->countClasses();
    for (int32 i = 0; i < n; ++i) {
        PClassInfo ci{};
        if (factory->getClassInfo(i, &ci) != kResultOk || std::strcmp(ci.category, kVstAudioEffectClass) != 0) continue;
        PluginInfo info;
        info.format = Format::Vst3;
        info.path = path;
        info.id = hexOf(ci.cid);
        info.name = ci.name;
        info.vendor = fi.vendor;
        PClassInfo2 c2{};
        if (f2 && f2->getClassInfo2(i, &c2) == kResultOk) {
            if (*c2.vendor) info.vendor = c2.vendor;
            info.version = c2.version;
        }
        // The channel counts need an instance.
        Vst::IComponent* component = nullptr;
        if (factory->createInstance(ci.cid, Vst::IComponent::iid, reinterpret_cast<void**>(&component)) == kResultOk && component) {
            if (component->initialize(&g_host) == kResultOk) {
                info.inputs = busChannels(component, Vst::kInput);
                info.outputs = busChannels(component, Vst::kOutput);
                component->terminate();
            }
            component->release();
        }
        out.push_back(std::move(info));
    }
    if (f2) f2->release();
    return out;
}

}  // namespace faider::hosts
