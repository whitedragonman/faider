// LV2 plugins as Faider modifiers: the bundle's Turtle read with our own reader (Turtle.h), the
// plugin through the LV2 C API. Features offered: URID map and unmap, and isLive; a plugin that
// requires anything else is refused with what it wanted.

#include "faider/hosts/Catalog.h"

#include "../Library.h"
#include "Turtle.h"

#include "lv2/atom/atom.h"
#include "lv2/core/lv2.h"
#include "lv2/buf-size/buf-size.h"
#include "lv2/log/log.h"
#include "lv2/options/options.h"
#include "lv2/parameters/parameters.h"
#include "lv2/state/state.h"
#include "lv2/urid/urid.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <deque>
#include <set>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace faider::hosts {
namespace {

namespace fs = std::filesystem;
using turtle::Node;

const std::string kLv2 = "http://lv2plug.in/ns/lv2core#";
const std::string kRdfType = "http://www.w3.org/1999/02/22-rdf-syntax-ns#type";
const std::string kDoapName = "http://usefulinc.com/ns/doap#name";
const std::string kAtom = "http://lv2plug.in/ns/ext/atom#";

// ---- the bundle ----
struct Port {
    uint32_t index = 0;
    std::string symbol, name;
    bool input = false, audio = false, control = false, atom = false, cv = false, optional = false;
    bool toggled = false, integer = false, latency = false;
    float min = 0.0f, max = 1.0f, def = 0.0f;
    std::vector<std::pair<float, std::string>> labels;  // lv2:scalePoint: value and its label
};

struct Description {
    std::string uri, name, binary;
    std::vector<Port> ports;
    std::vector<std::string> required;  // feature URIs
};

float number(const std::optional<Node>& n, float fallback) {
    if (!n || n->kind != Node::Kind::Literal) return fallback;
    try {
        return std::stof(n->value);
    } catch (...) {
        return fallback;
    }
}

bool readBundle(const std::string& bundle, turtle::Store& store, std::string& error) {
    std::error_code ec;
    const fs::path dir = pathOf(bundle);
    if (!fs::is_directory(dir, ec)) {
        error = bundle + " isn't an LV2 bundle (a folder)";
        return false;
    }
    bool any = false;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.path().extension() != ".ttl") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        std::string why;
        if (!store.parse(text.str(), turtle::fileIriOf(utf8Of(entry.path())), why)) {
            error = utf8Of(entry.path().filename()) + ": " + why;
            return false;
        }
        any = true;
    }
    if (!any) error = bundle + " has no .ttl files";
    return any;
}

std::vector<Description> describe(const std::string& bundle, std::string& error) {
    std::vector<Description> out;
    turtle::Store store;
    if (!readBundle(bundle, store, error)) return out;
    for (const Node& plugin : store.subjects(kRdfType, turtle::iri(kLv2 + "Plugin"))) {
        Description d;
        d.uri = plugin.value;
        auto name = store.object(plugin, kDoapName);
        d.name = name ? name->value : plugin.value;
        auto binary = store.object(plugin, kLv2 + "binary");
        d.binary = binary ? turtle::pathOfFileIri(binary->value) : std::string();
        for (const Node& f : store.objects(plugin, kLv2 + "requiredFeature")) d.required.push_back(f.value);
        bool badIndex = false;
        std::set<uint32_t> indices;
        for (const Node& p : store.objects(plugin, kLv2 + "port")) {
            Port port;
            // (missing, negative, fractional, huge or repeated: the port can't be connected safely)
            const float index = number(store.object(p, kLv2 + "index"), -1.0f);
            if (!(index >= 0.0f && index <= 4096.0f && index == std::floor(index)) || !indices.insert(static_cast<uint32_t>(index)).second) {
                badIndex = true;
                break;
            }
            port.index = static_cast<uint32_t>(index);
            if (auto s = store.object(p, kLv2 + "symbol")) port.symbol = s->value;
            if (auto n = store.object(p, kLv2 + "name")) port.name = n->value;
            auto is = [&](const std::string& type) { return store.has(p, kRdfType, turtle::iri(type)); };
            port.input = is(kLv2 + "InputPort");
            port.audio = is(kLv2 + "AudioPort");
            port.control = is(kLv2 + "ControlPort");
            port.cv = is(kLv2 + "CVPort");
            port.atom = is(kAtom + "AtomPort");
            auto prop = [&](const std::string& what) { return store.has(p, kLv2 + "portProperty", turtle::iri(kLv2 + what)); };
            port.optional = prop("connectionOptional");
            port.toggled = prop("toggled");
            port.integer = prop("integer") || prop("enumeration");
            port.latency = prop("reportsLatency") || store.has(p, kLv2 + "designation", turtle::iri(kLv2 + "latency"));
            port.min = number(store.object(p, kLv2 + "minimum"), 0.0f);
            port.max = number(store.object(p, kLv2 + "maximum"), port.toggled ? 1.0f : std::max(1.0f, port.min));
            if (port.max < port.min) std::swap(port.min, port.max);
            port.def = std::clamp(number(store.object(p, kLv2 + "default"), port.min), port.min, port.max);
            for (const Node& sp : store.objects(p, kLv2 + "scalePoint")) {
                auto label = store.object(sp, "http://www.w3.org/2000/01/rdf-schema#label");
                auto value = store.object(sp, "http://www.w3.org/1999/02/22-rdf-syntax-ns#value");
                if (label && value) port.labels.emplace_back(number(value, 0.0f), label->value);
            }
            if (port.toggled) {
                port.min = 0.0f;
                port.max = 1.0f;
                port.def = port.def >= 0.5f ? 1.0f : 0.0f;
            }
            d.ports.push_back(port);
        }
        if (badIndex) {
            error = d.name + ": a port has no usable lv2:index";
            continue;
        }
        // A port Faider can't connect (an event port, a type it doesn't know) that isn't optional:
        // the plugin would read through it; it isn't offered.
        if (std::any_of(d.ports.begin(), d.ports.end(), [](const Port& p) { return !p.audio && !p.control && !p.cv && !p.atom && !p.optional; })) {
            error = d.name + ": a port of a kind Faider can't connect";
            continue;
        }
        std::sort(d.ports.begin(), d.ports.end(), [](const Port& a, const Port& b) { return a.index < b.index; });
        out.push_back(std::move(d));
    }
    if (out.empty() && error.empty()) error = bundle + " describes no plugins";
    return out;
}

// ---- features ----
struct Urids {
    std::mutex mutex;
    std::map<std::string, LV2_URID> ids;
    std::deque<std::string> uris{""};  // (a deque: unmap's pointers stay valid as it grows)
};
Urids g_urids;

LV2_URID mapUri(LV2_URID_Map_Handle, const char* uri) {
    std::lock_guard<std::mutex> lock(g_urids.mutex);
    auto [it, added] = g_urids.ids.try_emplace(uri, static_cast<LV2_URID>(g_urids.uris.size()));
    if (added) g_urids.uris.push_back(uri);
    return it->second;
}
const char* unmapUri(LV2_URID_Unmap_Handle, LV2_URID urid) {
    std::lock_guard<std::mutex> lock(g_urids.mutex);
    return urid < g_urids.uris.size() ? g_urids.uris[urid].c_str() : nullptr;
}
LV2_URID_Map g_map{nullptr, mapUri};
LV2_URID_Unmap g_unmap{nullptr, unmapUri};
const LV2_Feature g_mapFeature{LV2_URID__map, &g_map};
const LV2_Feature g_unmapFeature{LV2_URID__unmap, &g_unmap};
const LV2_Feature g_liveFeature{LV2_CORE__isLive, nullptr};
const LV2_Feature g_boundedFeature{LV2_BUF_SIZE__boundedBlockLength, nullptr};
// The log: to the debugger's output (nothing a listener would hear or see).
int logV(LV2_Log_Handle, LV2_URID, const char* format, va_list args) {
    char text[512];
    const int n = std::vsnprintf(text, sizeof text, format, args);
    OutputDebugStringA(text);
    return n;
}
int logF(LV2_Log_Handle h, LV2_URID type, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int n = logV(h, type, format, args);
    va_end(args);
    return n;
}
LV2_Log_Log g_log{nullptr, logF, logV};
const LV2_Feature g_logFeature{LV2_LOG__log, &g_log};
// (The features with no per-instance data; options are per instance.)
const LV2_Feature* g_features[] = {&g_mapFeature, &g_unmapFeature, &g_liveFeature, &g_boundedFeature, &g_logFeature, nullptr};

bool supported(const std::string& feature) {
    return feature == LV2_URID__map || feature == LV2_URID__unmap || feature == LV2_CORE__isLive ||
           feature == LV2_OPTIONS__options || feature == LV2_BUF_SIZE__boundedBlockLength || feature == LV2_LOG__log;
}

// ---- the binary ----
struct Lv2Tag {};
using DescriptorFn = const LV2_Descriptor* (*)(uint32_t);

const LV2_Descriptor* findDescriptor(Library& lib, const std::string& uri) {
    auto entry = lib.symbol<DescriptorFn>("lv2_descriptor");
    if (!entry) return nullptr;
    for (uint32_t i = 0;; ++i) {
        const LV2_Descriptor* d = entry(i);
        if (!d) return nullptr;
        if (uri == d->URI) return d;
    }
}

// ---- one instance ----
struct Instance {
    std::atomic<int> restart{0};  // a reset asked for: 1 asked, 2 the audio thread has let go
    std::shared_ptr<Library> library;
    const LV2_Descriptor* descriptor = nullptr;
    LV2_Handle handle = nullptr;
    bool active = false;
    Description desc;
    std::vector<float> controls;  // one per port (control ports' memory)
    std::vector<uint32_t> audioIn, audioOut;
    uint32_t maxFrames = 0;
    std::vector<float> inData, outData, cvData;
    std::vector<std::vector<uint8_t>> atoms;
    std::vector<LV2_Atom_Sequence*> atomOuts;  // given their room again before each run
    LV2_URID chunkType = 0;
    int32_t latencyPort = -1;
    std::atomic<uint32_t> latency{0};

    std::vector<std::string> names;
    std::vector<faider_param_info> infos;  // id: the port index

    // Options for this instance: its block lengths and sample rate.
    int32_t maxBlock = 0, minBlock = 1, nominalBlock = 0;
    float sampleRate = 0.0f;
    std::array<LV2_Options_Option, 5> options{};
    LV2_Feature optionsFeature{LV2_OPTIONS__options, nullptr};
    std::vector<const LV2_Feature*> features;

    ~Instance() {
        if (handle) {
            if (active && descriptor->deactivate) descriptor->deactivate(handle);
            descriptor->cleanup(handle);
        }
    }
};

void* create(const faider_modifier_descriptor* d, double rate, uint32_t maxFrames, uint32_t) {
    const PluginInfo* info = infoOf(d);
    if (!info) return nullptr;
    std::string error;
    auto inst = std::make_unique<Instance>();
    for (auto& desc : describe(info->path, error))
        if (desc.uri == info->id) inst->desc = std::move(desc);
    if (inst->desc.uri.empty() || inst->desc.binary.empty()) return nullptr;
    for (const auto& f : inst->desc.required)
        if (!supported(f)) return nullptr;
    inst->library = loadLibrary<Lv2Tag>(inst->desc.binary, error, [](Library&, std::string&) { return true; });
    if (!inst->library) return nullptr;
    inst->descriptor = findDescriptor(*inst->library, info->id);
    if (!inst->descriptor) return nullptr;
    const std::string bundlePath = info->path + (info->path.back() == '\\' || info->path.back() == '/' ? "" : "\\");
    inst->maxBlock = static_cast<int32_t>(maxFrames);
    inst->nominalBlock = static_cast<int32_t>(maxFrames);
    inst->sampleRate = static_cast<float>(rate);
    const LV2_URID atomInt = mapUri(nullptr, LV2_ATOM__Int), atomFloat = mapUri(nullptr, LV2_ATOM__Float);
    inst->options = {{
        {LV2_OPTIONS_INSTANCE, 0, mapUri(nullptr, LV2_BUF_SIZE__maxBlockLength), sizeof(int32_t), atomInt, &inst->maxBlock},
        {LV2_OPTIONS_INSTANCE, 0, mapUri(nullptr, LV2_BUF_SIZE__minBlockLength), sizeof(int32_t), atomInt, &inst->minBlock},
        {LV2_OPTIONS_INSTANCE, 0, mapUri(nullptr, LV2_BUF_SIZE__nominalBlockLength), sizeof(int32_t), atomInt, &inst->nominalBlock},
        {LV2_OPTIONS_INSTANCE, 0, mapUri(nullptr, LV2_PARAMETERS__sampleRate), sizeof(float), atomFloat, &inst->sampleRate},
        {LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr},
    }};
    inst->optionsFeature.data = inst->options.data();
    for (const LV2_Feature* const* f = g_features; *f; ++f) inst->features.push_back(*f);
    inst->features.push_back(&inst->optionsFeature);
    inst->features.push_back(nullptr);
    inst->handle = inst->descriptor->instantiate(inst->descriptor, rate, bundlePath.c_str(), inst->features.data());
    if (!inst->handle) return nullptr;

    inst->maxFrames = maxFrames;
    const auto& ports = inst->desc.ports;
    uint32_t portCount = 0;
    for (const Port& p : ports) portCount = std::max(portCount, p.index + 1);
    inst->controls.assign(portCount, 0.0f);
    for (const Port& p : ports) {
        if (p.audio) (p.input ? inst->audioIn : inst->audioOut).push_back(p.index);
        if (p.control) inst->controls[p.index] = p.def;
    }
    if (inst->audioOut.empty()) return nullptr;
    inst->inData.assign(static_cast<size_t>(std::max<size_t>(1, inst->audioIn.size())) * maxFrames, 0.0f);
    inst->outData.assign(inst->audioOut.size() * maxFrames, 0.0f);
    inst->cvData.assign(maxFrames, 0.0f);

    // Every port connected: audio to our buffers, controls to their values, CV to silence, atom
    // ports to an empty sequence (inputs) or room for one (outputs).
    const LV2_URID sequence = mapUri(nullptr, LV2_ATOM__Sequence), chunk = mapUri(nullptr, LV2_ATOM__Chunk);
    inst->chunkType = chunk;
    for (const Port& p : ports) {
        void* where = nullptr;
        if (p.audio) {
            auto& list = p.input ? inst->audioIn : inst->audioOut;
            const size_t k = static_cast<size_t>(std::find(list.begin(), list.end(), p.index) - list.begin());
            where = (p.input ? inst->inData.data() : inst->outData.data()) + k * maxFrames;
        } else if (p.control) {
            where = &inst->controls[p.index];
        } else if (p.cv) {
            where = inst->cvData.data();
        } else if (p.atom) {
            inst->atoms.emplace_back(8192, uint8_t{0});
            auto* seq = reinterpret_cast<LV2_Atom_Sequence*>(inst->atoms.back().data());
            seq->atom.size = p.input ? sizeof(LV2_Atom_Sequence_Body) : static_cast<uint32_t>(8192 - sizeof(LV2_Atom));
            seq->atom.type = p.input ? sequence : chunk;
            if (!p.input) inst->atomOuts.push_back(seq);
            where = seq;
        }
        inst->descriptor->connect_port(inst->handle, p.index, where);
    }
    for (const Port& p : ports)
        if (p.control && !p.input && p.latency) inst->latencyPort = static_cast<int32_t>(p.index);

    // Parameters: control inputs (settable), control outputs (read-only), by port index.
    for (const Port& p : ports) {
        if (!p.control || (!p.input && static_cast<int32_t>(p.index) == inst->latencyPort)) continue;
        inst->names.push_back(p.name.empty() ? p.symbol : p.name);
        const uint32_t flags = (p.input ? 0u : FAIDER_PARAM_OUTPUT) | (p.toggled ? FAIDER_PARAM_BOOLEAN : 0u) |
                               (p.integer && !p.toggled ? FAIDER_PARAM_STEPPED : 0u);
        inst->infos.push_back({p.index, nullptr, "", p.min, p.max, p.def, flags});
    }
    for (size_t i = 0; i < inst->infos.size(); ++i) inst->infos[i].name = inst->names[i].c_str();

    if (inst->descriptor->activate) inst->descriptor->activate(inst->handle);
    inst->active = true;
    return inst.release();
}

void destroy(void* self) { delete static_cast<Instance*>(self); }

// Reset: deactivate and activate (LV2's instantiation class: not for the audio thread). Asked for
// here, the audio thread stops running it at its next block, and idle does it on the control thread.
void reset(void* self) {
    int none = 0;
    static_cast<Instance*>(self)->restart.compare_exchange_strong(none, 1, std::memory_order_acq_rel);
}

void idle(void* self) {
    auto* inst = static_cast<Instance*>(self);
    if (inst->restart.load(std::memory_order_acquire) != 2) return;
    if (inst->descriptor->deactivate) inst->descriptor->deactivate(inst->handle);
    if (inst->descriptor->activate) inst->descriptor->activate(inst->handle);
    inst->restart.store(0, std::memory_order_release);
}

void process(void* self, float* const* ch, uint32_t channels, uint32_t frames) {
    auto* inst = static_cast<Instance*>(self);
    if (const int r = inst->restart.load(std::memory_order_acquire); r != 0) {
        if (r == 1) inst->restart.store(2, std::memory_order_release);
        return;  // (the sound passes untouched while it's reset)
    }
    frames = std::min(frames, inst->maxFrames);
    const auto ins = static_cast<uint32_t>(inst->audioIn.size()), outs = static_cast<uint32_t>(inst->audioOut.size());
    std::array<float*, 64> to{};
    const uint32_t fed = std::min<uint32_t>(ins, static_cast<uint32_t>(to.size()));
    for (uint32_t p = 0; p < fed; ++p) to[p] = inst->inData.data() + static_cast<size_t>(p) * inst->maxFrames;
    feedPlugin(ch, channels, to.data(), fed, frames);
    // An output sequence's size is its room going in and what the plugin wrote coming out: room
    // again, every run.
    for (LV2_Atom_Sequence* seq : inst->atomOuts) {
        seq->atom.size = static_cast<uint32_t>(8192 - sizeof(LV2_Atom));
        seq->atom.type = inst->chunkType;
    }
    inst->descriptor->run(inst->handle, frames);
    for (uint32_t c = 0; c < channels; ++c)
        std::memcpy(ch[c], inst->outData.data() + static_cast<size_t>(std::min(c, outs - 1)) * inst->maxFrames, sizeof(float) * frames);
    if (inst->latencyPort >= 0) inst->latency = static_cast<uint32_t>(std::max(0.0f, inst->controls[static_cast<size_t>(inst->latencyPort)]));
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
    return id < inst->controls.size() ? inst->controls[id] : 0.0f;
}
void setParam(void* self, uint32_t id, float value) {
    auto* inst = static_cast<Instance*>(self);
    if (id < inst->controls.size()) inst->controls[id] = value;  // (the port's own memory: read by the next run)
}

// ---- state and text ----
const LV2_State_Interface* stateOf(const Instance* inst) {
    return inst->descriptor->extension_data ? static_cast<const LV2_State_Interface*>(inst->descriptor->extension_data(LV2_STATE__interface))
                                            : nullptr;
}

// State: "LV2S", then entries: key URI, type URI (each a 32-bit length and bytes), flags, the value.
// By URI, not URID, so it reads back in another run.
int saveState(const void* self, void (*write)(void*, const void*, uint32_t), void* ctx) {
    const auto* inst = static_cast<const Instance*>(self);
    const LV2_State_Interface* state = stateOf(inst);
    if (!state || !state->save) return 0;
    std::vector<uint8_t> out{'L', 'V', '2', 'S'};
    auto put = [&](const void* p, uint32_t n) {
        out.insert(out.end(), reinterpret_cast<const uint8_t*>(&n), reinterpret_cast<const uint8_t*>(&n) + 4);
        if (n) out.insert(out.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
    };
    struct Ctx {
        decltype(put)& put;
    } c{put};
    auto store = [](LV2_State_Handle h, uint32_t key, const void* value, size_t size, uint32_t type, uint32_t flags) -> LV2_State_Status {
        auto& p = static_cast<Ctx*>(h)->put;
        const char* k = unmapUri(nullptr, key);
        const char* t = unmapUri(nullptr, type);
        if (!k || !t || size > 0xFFFFFFFFu) return LV2_STATE_ERR_UNKNOWN;
        p(k, static_cast<uint32_t>(std::strlen(k)));
        p(t, static_cast<uint32_t>(std::strlen(t)));
        p(&flags, 4);
        p(value, static_cast<uint32_t>(size));
        return LV2_STATE_SUCCESS;
    };
    if (state->save(inst->handle, store, &c, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE, g_features) != LV2_STATE_SUCCESS) return 0;
    write(ctx, out.data(), static_cast<uint32_t>(out.size()));
    return 1;
}

int loadState(void* self, const void* data, uint32_t size) {
    auto* inst = static_cast<Instance*>(self);
    const LV2_State_Interface* state = stateOf(inst);
    const auto* b = static_cast<const uint8_t*>(data);
    if (!state || !state->restore || size < 4 || std::memcmp(b, "LV2S", 4) != 0) return 0;
    struct Entry {
        uint32_t type, flags;
        std::vector<uint8_t> value;
    };
    std::map<uint32_t, Entry> entries;
    uint32_t at = 4;
    auto take = [&](std::vector<uint8_t>& out) {
        uint32_t n = 0;
        if (at + 4 > size) return false;
        std::memcpy(&n, b + at, 4);
        at += 4;
        if (n > size - at) return false;
        out.assign(b + at, b + at + n);
        at += n;
        return true;
    };
    while (at < size) {
        std::vector<uint8_t> key, type, flags, value;
        if (!take(key) || !take(type) || !take(flags) || !take(value) || flags.size() != 4) return 0;
        Entry e{mapUri(nullptr, std::string(key.begin(), key.end()).c_str()), 0, std::move(value)};
        e.type = mapUri(nullptr, std::string(type.begin(), type.end()).c_str());
        std::memcpy(&e.flags, flags.data(), 4);
        entries[mapUri(nullptr, std::string(key.begin(), key.end()).c_str())] = std::move(e);
    }
    auto retrieve = [](LV2_State_Handle h, uint32_t key, size_t* size, uint32_t* type, uint32_t* flags) -> const void* {
        auto& all = *static_cast<std::map<uint32_t, Entry>*>(h);
        auto it = all.find(key);
        if (it == all.end()) return nullptr;
        if (size) *size = it->second.value.size();
        if (type) *type = it->second.type;
        if (flags) *flags = it->second.flags;
        return it->second.value.data();
    };
    return state->restore(inst->handle, retrieve, &entries, 0, g_features) == LV2_STATE_SUCCESS ? 1 : 0;
}

int paramText(const void* self, uint32_t id, float value, char* out, uint32_t size) {
    const auto* inst = static_cast<const Instance*>(self);
    for (const Port& p : inst->desc.ports)
        if (p.index == id)
            for (const auto& [v, label] : p.labels)
                if (std::fabs(v - value) < 1.0e-4f) {
                    std::snprintf(out, size, "%s", label.c_str());
                    return 1;
                }
    return 0;
}

const faider_modifier_vtable kVtable = {sizeof(faider_modifier_vtable), create, destroy, reset, process, latency,
                                        paramCount, paramInfo, getParam, setParam, nullptr,
                                        saveState, loadState, paramText, nullptr, nullptr, idle};

}  // namespace

const faider_modifier_vtable* lv2Vtable() { return &kVtable; }

std::vector<PluginInfo> scanLv2(const std::string& bundle, std::string& error) {
    std::vector<PluginInfo> out;
    for (const Description& d : describe(bundle, error)) {
        std::string missing;
        for (const auto& f : d.required)
            if (!supported(f)) missing += (missing.empty() ? "" : ", ") + f;
        if (!missing.empty()) {
            error = d.uri + " needs features Faider doesn't offer: " + missing;
            continue;
        }
        PluginInfo info;
        info.format = Format::Lv2;
        info.path = bundle;
        info.id = d.uri;
        info.name = d.name;
        for (const Port& p : d.ports)
            if (p.audio) ++(p.input ? info.inputs : info.outputs);
        out.push_back(std::move(info));
    }
    return out;
}

}  // namespace faider::hosts
