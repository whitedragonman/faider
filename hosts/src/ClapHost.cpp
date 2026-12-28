// CLAP plugins as Faider modifiers.

#include "faider/hosts/Catalog.h"

#include "Library.h"

#include <clap/clap.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

namespace faider::hosts {
namespace {

struct ClapTag {};

struct ClapModule {
    std::shared_ptr<Library> library;
    const clap_plugin_entry_t* entry = nullptr;
    const clap_plugin_factory_t* factory = nullptr;
};

std::shared_ptr<ClapModule> loadClap(const std::string& path, std::string& error) {
    auto module = std::make_shared<ClapModule>();
    module->library = loadLibrary<ClapTag>(path, error, [&](Library& lib, std::string& why) {
        const auto* entry = lib.symbol<const clap_plugin_entry_t*>("clap_entry");
        if (!entry || !clap_version_is_compatible(entry->clap_version)) {
            why = path + " isn't a CLAP plugin this host understands";
            return false;
        }
        if (!entry->init(path.c_str())) {
            why = path + ": the plugin's init failed";
            return false;
        }
        lib.onUnload = [entry] { entry->deinit(); };
        return true;
    });
    if (!module->library) return nullptr;
    module->entry = module->library->symbol<const clap_plugin_entry_t*>("clap_entry");
    module->factory = static_cast<const clap_plugin_factory_t*>(module->entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    if (!module->factory) {
        error = path + " has no plugin factory";
        return nullptr;
    }
    return module;
}

// ---- the host side the plugin sees ----
void hostNothing(const clap_host_t*) {}
// Threads, as CLAP has them: the main thread is the one that makes instances (the console's);
// the audio thread is a role, held by whoever is calling process (or, once the audio has let an
// instance go, the thread stopping it).
std::thread::id g_mainThread;
thread_local bool t_audio = false;
struct AudioRole {
    bool was = t_audio;
    AudioRole() { t_audio = true; }
    ~AudioRole() { t_audio = was; }
};
const clap_host_thread_check_t kHostThreadCheck{
    [](const clap_host_t*) { return std::this_thread::get_id() == g_mainThread; },
    [](const clap_host_t*) { return t_audio; },
};
const void* hostExtension(const clap_host_t*, const char* id);

// ---- one instance ----
struct Instance {
    std::shared_ptr<ClapModule> module;
    clap_host_t host{};
    const clap_plugin_t* plugin = nullptr;
    const clap_plugin_params_t* params = nullptr;
    const clap_plugin_latency_t* latencyExt = nullptr;
    const clap_plugin_state_t* state = nullptr;
    const clap_plugin_gui_t* gui = nullptr;
    bool guiCreated = false;
    std::atomic<bool> callback{false};  // (the plugin asked for on_main_thread: any thread may)
    void* window = nullptr;  // (where its editor sits, while open)
    uint32_t ourChannels = 2, pluginIn = 2, pluginOut = 2, maxFrames = 0;
    bool active = false, processing = false;
    double rate = 48000.0;
    // A restart the plugin asked for (its latency or ports changed): 1 asked, 2 the audio thread
    // has stopped processing, 3 being reactivated on the main thread, 4 it wouldn't come back.
    std::atomic<int> restart{0};
    int64_t steady = 0;
    std::atomic<uint32_t> latency{0};

    std::vector<std::string> names, units;
    std::vector<faider_param_info> infos;
    // (the audio thread writes them: Faider's changes and the plugin's own, from its events)
    std::unique_ptr<std::atomic<float>[]> values;

    // Parameter changes for the next block (set_param and process are both on the audio thread);
    // room for every parameter, sized before the audio starts.
    std::vector<clap_event_param_value_t> pending;
    uint32_t pendingCount = 0;

    std::vector<float> inData, outData;
    std::vector<float*> inPtrs, outPtrs;
    // Every port the plugin declares gets buffers (its main one ours; a sidechain silent, an extra
    // output to scratch): a plugin may read any port it has.
    uint32_t mainIn = 0, mainOut = 0;
    std::vector<clap_audio_buffer_t> inPorts, outPorts;
    std::vector<float> silence, spare;
    std::vector<std::vector<float*>> extraIn, extraOut;

    size_t indexOf(clap_id id) const {
        for (size_t i = 0; i < infos.size(); ++i)
            if (infos[i].id == id) return i;
        return infos.size();
    }
    // Its values as it has them now (control thread).
    void readValues() {
        if (!params) return;
        for (size_t i = 0; i < infos.size(); ++i) {
            double v = values[i].load(std::memory_order_relaxed);
            if (params->get_value(plugin, infos[i].id, &v))
                values[i].store(std::clamp(static_cast<float>(v), infos[i].min_value, infos[i].max_value), std::memory_order_relaxed);
        }
    }

    ~Instance() {
        if (plugin && guiCreated) gui->destroy(plugin);
        if (plugin) {
            if (processing) {
                AudioRole role;  // (the audio thread has let it go: this thread holds the role now)
                plugin->stop_processing(plugin);
            }
            if (active) plugin->deactivate(plugin);
            plugin->destroy(plugin);
        }
    }
};

uint32_t eventsSize(const clap_input_events_t* list) { return static_cast<const Instance*>(list->ctx)->pendingCount; }
const clap_event_header_t* eventsGet(const clap_input_events_t* list, uint32_t index) {
    return &static_cast<const Instance*>(list->ctx)->pending[index].header;
}
// What the plugin says back from a block: a parameter it changed itself (its own window, a
// preset it loaded, an output it reports) is followed, so Faider's controls and its saved mix match.
bool eventsPush(const clap_output_events_t* list, const clap_event_header_t* e) {
    auto* inst = static_cast<Instance*>(list->ctx);
    if (e && e->space_id == CLAP_CORE_EVENT_SPACE_ID && e->type == CLAP_EVENT_PARAM_VALUE && e->size >= sizeof(clap_event_param_value_t)) {
        const auto* v = reinterpret_cast<const clap_event_param_value_t*>(e);
        if (const size_t i = inst->indexOf(v->param_id); i < inst->infos.size())
            inst->values[i].store(std::clamp(static_cast<float>(v->value), inst->infos[i].min_value, inst->infos[i].max_value),
                                  std::memory_order_relaxed);
    }
    return true;
}

// The host extensions Faider answers: parameters (rescan, clear, flush), latency, state.
Instance* instanceOf(const clap_host_t* host) { return host ? static_cast<Instance*>(host->host_data) : nullptr; }
// Its main-thread callback, asked for from any thread: run at the next idle.
void requestCallback(const clap_host_t* host) {
    if (auto* inst = instanceOf(host)) inst->callback.store(true, std::memory_order_release);
}
// A restart (deactivate and activate again), asked for from any thread: the audio thread stops
// processing at its next block, then idle reactivates it on the main thread.
void requestRestart(const clap_host_t* host) {
    if (auto* inst = instanceOf(host)) {
        int none = 0;
        inst->restart.compare_exchange_strong(none, 1, std::memory_order_acq_rel);
    }
}
const clap_host_params_t kHostParams{
    [](const clap_host_t* host, clap_param_rescan_flags flags) {
        if (auto* inst = instanceOf(host); inst && inst->values && (flags & CLAP_PARAM_RESCAN_VALUES)) inst->readValues();
    },
    [](const clap_host_t*, clap_id, clap_param_clear_flags) {},
    [](const clap_host_t*) {},  // (a flush: the next block carries it, and blocks run all the time)
};
const clap_host_latency_t kHostLatency{[](const clap_host_t* host) {
    if (auto* inst = instanceOf(host); inst && inst->latencyExt && inst->plugin) inst->latency = inst->latencyExt->get(inst->plugin);
}};
const clap_host_state_t kHostState{[](const clap_host_t*) {}};  // (the mix is saved with every change anyway)
// Its editor asking to be another size (its own size menu or corner grip): the window it's in is
// resized (Faider's window follows) and the plugin told. Shown and hidden only by Faider.
const clap_host_gui_t kHostGui{
    [](const clap_host_t*) {},
    [](const clap_host_t* host, uint32_t width, uint32_t height) -> bool {
        auto* inst = instanceOf(host);
        if (!inst || !inst->guiCreated || !resizeWindow(inst->window, width, height)) return false;
        inst->gui->set_size(inst->plugin, width, height);
        return true;
    },
    [](const clap_host_t*) { return false; },
    [](const clap_host_t*) { return false; },
    [](const clap_host_t*, bool) {},
};
const void* hostExtension(const clap_host_t*, const char* id) {
    if (!id) return nullptr;
    if (std::strcmp(id, CLAP_EXT_GUI) == 0) return &kHostGui;
    if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) return &kHostParams;
    if (std::strcmp(id, CLAP_EXT_LATENCY) == 0) return &kHostLatency;
    if (std::strcmp(id, CLAP_EXT_STATE) == 0) return &kHostState;
    if (std::strcmp(id, CLAP_EXT_THREAD_CHECK) == 0) return &kHostThreadCheck;
    return nullptr;
}

// The main port (the one flagged main, else the first) and its channels.
uint32_t mainPort(const clap_plugin_t* plugin, bool input) {
    const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
    const uint32_t n = ports ? ports->count(plugin, input) : 0;
    for (uint32_t i = 0; i < n; ++i) {
        clap_audio_port_info_t info{};
        if (ports->get(plugin, i, input, &info) && (info.flags & CLAP_AUDIO_PORT_IS_MAIN)) return i;
    }
    return 0;
}
uint32_t portChannels(const clap_plugin_t* plugin, bool input, uint32_t port) {
    const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
    clap_audio_port_info_t info{};
    return ports && port < ports->count(plugin, input) && ports->get(plugin, port, input, &info) ? info.channel_count : 0;
}
uint32_t portCount(const clap_plugin_t* plugin, bool input) {
    const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
    return ports ? ports->count(plugin, input) : (input ? 0u : 1u);
}
uint32_t mainChannels(const clap_plugin_t* plugin, bool input, uint32_t fallback) {
    const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
    if (!ports || ports->count(plugin, input) == 0) return input ? 0 : fallback;
    const uint32_t c = portChannels(plugin, input, mainPort(plugin, input));
    return c ? c : fallback;
}

void* create(const faider_modifier_descriptor* d, double rate, uint32_t maxFrames, uint32_t channels) {
    if (g_mainThread == std::thread::id{}) g_mainThread = std::this_thread::get_id();
    const PluginInfo* info = infoOf(d);
    if (!info) return nullptr;
    std::string error;
    auto inst = std::make_unique<Instance>();
    inst->module = loadClap(info->path, error);
    if (!inst->module) return nullptr;
    inst->host = {CLAP_VERSION, inst.get(), "Faider", "Faider", "", "0.0.1", hostExtension, requestRestart, hostNothing, requestCallback};
    inst->plugin = inst->module->factory->create_plugin(inst->module->factory, &inst->host, info->id.c_str());
    if (!inst->plugin) return nullptr;
    if (!inst->plugin->init(inst->plugin)) {
        inst->plugin->destroy(inst->plugin);
        inst->plugin = nullptr;
        return nullptr;
    }
    inst->ourChannels = channels;
    inst->maxFrames = maxFrames;
    inst->pluginIn = mainChannels(inst->plugin, true, 0);
    inst->pluginOut = mainChannels(inst->plugin, false, 2);
    inst->mainIn = mainPort(inst->plugin, true);
    inst->mainOut = mainPort(inst->plugin, false);
    if (inst->pluginOut == 0) return nullptr;  // (destroyed by ~Instance)

    inst->params = static_cast<const clap_plugin_params_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_PARAMS));
    inst->latencyExt = static_cast<const clap_plugin_latency_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_LATENCY));
    inst->state = static_cast<const clap_plugin_state_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_STATE));
    inst->gui = static_cast<const clap_plugin_gui_t*>(inst->plugin->get_extension(inst->plugin, CLAP_EXT_GUI));
    if (inst->params) {
        const uint32_t n = inst->params->count(inst->plugin);
        inst->names.reserve(n);
        for (uint32_t i = 0; i < n; ++i) {
            clap_param_info_t p{};
            if (!inst->params->get_info(inst->plugin, i, &p) || (p.flags & CLAP_PARAM_IS_HIDDEN)) continue;  // (not a control)
            inst->names.emplace_back(p.name);
            const uint32_t flags = ((p.flags & CLAP_PARAM_IS_STEPPED) ? FAIDER_PARAM_STEPPED : 0u) |
                                   ((p.flags & CLAP_PARAM_IS_READONLY) ? FAIDER_PARAM_OUTPUT : 0u);
            const float lo = static_cast<float>(std::min(p.min_value, p.max_value)), hi = static_cast<float>(std::max(p.min_value, p.max_value));
            inst->infos.push_back({p.id, nullptr, "", lo, hi, std::clamp(static_cast<float>(p.default_value), lo, hi), flags});
        }
        for (size_t i = 0; i < inst->infos.size(); ++i) inst->infos[i].name = inst->names[i].c_str();
    }
    inst->values = std::make_unique<std::atomic<float>[]>(std::max<size_t>(inst->infos.size(), 1));
    for (size_t i = 0; i < inst->infos.size(); ++i) inst->values[i].store(inst->infos[i].default_value, std::memory_order_relaxed);
    inst->readValues();
    inst->pending.resize(inst->infos.size() + 16);

    inst->rate = rate;
    if (!inst->plugin->activate(inst->plugin, rate, 1, maxFrames)) return nullptr;
    inst->active = true;
    inst->latency = inst->latencyExt ? inst->latencyExt->get(inst->plugin) : 0;
    inst->inData.assign(static_cast<size_t>(std::max(1u, inst->pluginIn)) * maxFrames, 0.0f);
    inst->outData.assign(static_cast<size_t>(inst->pluginOut) * maxFrames, 0.0f);
    for (uint32_t c = 0; c < std::max(1u, inst->pluginIn); ++c) inst->inPtrs.push_back(inst->inData.data() + static_cast<size_t>(c) * maxFrames);
    for (uint32_t c = 0; c < inst->pluginOut; ++c) inst->outPtrs.push_back(inst->outData.data() + static_cast<size_t>(c) * maxFrames);
    // The other ports: silence in, scratch out.
    const uint32_t ins = portCount(inst->plugin, true), outs = std::max(1u, portCount(inst->plugin, false));
    uint32_t most = 1;
    for (uint32_t p = 0; p < ins; ++p) most = std::max(most, portChannels(inst->plugin, true, p));
    for (uint32_t p = 0; p < outs; ++p) most = std::max(most, portChannels(inst->plugin, false, p));
    inst->silence.assign(maxFrames, 0.0f);
    inst->spare.assign(static_cast<size_t>(most) * maxFrames, 0.0f);
    inst->extraIn.resize(ins);
    inst->extraOut.resize(outs);
    for (uint32_t p = 0; p < ins; ++p) {
        if (p == inst->mainIn) {
            inst->inPorts.push_back({inst->inPtrs.data(), nullptr, inst->pluginIn, 0, 0});
            continue;
        }
        inst->extraIn[p].assign(std::max(1u, portChannels(inst->plugin, true, p)), inst->silence.data());
        inst->inPorts.push_back({inst->extraIn[p].data(), nullptr, static_cast<uint32_t>(inst->extraIn[p].size()), 0, ~0ull});
    }
    for (uint32_t p = 0; p < outs; ++p) {
        if (p == inst->mainOut) {
            inst->outPorts.push_back({inst->outPtrs.data(), nullptr, inst->pluginOut, 0, 0});
            continue;
        }
        const uint32_t c = std::max(1u, portChannels(inst->plugin, false, p));
        for (uint32_t k = 0; k < c; ++k) inst->extraOut[p].push_back(inst->spare.data() + static_cast<size_t>(k) * maxFrames);
        inst->outPorts.push_back({inst->extraOut[p].data(), nullptr, c, 0, 0});
    }
    return inst.release();
}

void destroy(void* self) { delete static_cast<Instance*>(self); }

void reset(void* self) {
    auto* inst = static_cast<Instance*>(self);
    inst->plugin->reset(inst->plugin);
}

void process(void* self, float* const* ch, uint32_t channels, uint32_t frames) {
    auto* inst = static_cast<Instance*>(self);
    AudioRole role;
    // A restart asked for: processing stopped here, then the sound passes untouched until it's back.
    if (const int r = inst->restart.load(std::memory_order_acquire); r != 0) {
        if (r == 1) {
            if (inst->processing) inst->plugin->stop_processing(inst->plugin);
            inst->processing = false;
            inst->restart.store(2, std::memory_order_release);
        }
        return;
    }
    if (!inst->processing) inst->processing = inst->plugin->start_processing(inst->plugin);
    frames = std::min(frames, inst->maxFrames);
    // Our channels onto the plugin's: each of its inputs takes ours (the last again if it has more);
    // each of ours takes its outputs the same way.
    feedPlugin(ch, channels, inst->inPtrs.data(), inst->pluginIn, frames);

    clap_input_events_t events{inst, eventsSize, eventsGet};
    clap_output_events_t outEvents{inst, eventsPush};
    clap_process_t p{inst->steady,
                     frames,
                     nullptr,
                     inst->inPorts.empty() ? nullptr : inst->inPorts.data(),
                     inst->outPorts.data(),
                     static_cast<uint32_t>(inst->inPorts.size()),
                     static_cast<uint32_t>(inst->outPorts.size()),
                     &events,
                     &outEvents};
    const clap_process_status status = inst->processing ? inst->plugin->process(inst->plugin, &p) : CLAP_PROCESS_ERROR;
    if (inst->processing) inst->pendingCount = 0;  // (not run: its changes wait for a block that is)
    inst->steady += frames;
    if (status == CLAP_PROCESS_ERROR) return;  // (the sound passes as it came)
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
    const size_t i = inst->indexOf(id);
    return i < inst->infos.size() ? inst->values[i].load(std::memory_order_relaxed) : 0.0f;
}
void setParam(void* self, uint32_t id, float value) {
    auto* inst = static_cast<Instance*>(self);
    for (size_t i = 0; i < inst->infos.size(); ++i) {
        if (inst->infos[i].id != id) continue;
        inst->values[i].store(value, std::memory_order_relaxed);
        // A second change to the same parameter before the block replaces the first.
        for (uint32_t k = 0; k < inst->pendingCount; ++k)
            if (inst->pending[k].param_id == id) {
                inst->pending[k].value = value;
                return;
            }
        if (inst->pendingCount == inst->pending.size()) return;
        clap_event_param_value_t& e = inst->pending[inst->pendingCount++];
        e = {};
        e.header = {sizeof(clap_event_param_value_t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        e.param_id = id;
        e.note_id = e.port_index = e.channel = e.key = -1;
        e.value = value;
        return;
    }
}

// ---- state, text, editor ----
int saveState(const void* self, void (*write)(void*, const void*, uint32_t), void* ctx) {
    const auto* inst = static_cast<const Instance*>(self);
    if (!inst->state) return 0;
    struct Out {
        void (*write)(void*, const void*, uint32_t);
        void* ctx;
    } out{write, ctx};
    clap_ostream_t stream{&out, [](const clap_ostream_t* s, const void* buffer, uint64_t size) -> int64_t {
                              auto* o = static_cast<Out*>(s->ctx);
                              o->write(o->ctx, buffer, static_cast<uint32_t>(size));
                              return static_cast<int64_t>(size);
                          }};
    return inst->state->save(inst->plugin, &stream) ? 1 : 0;
}

int loadState(void* self, const void* data, uint32_t size) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->state) return 0;
    struct In {
        const uint8_t* data;
        uint64_t size, at;
    } in{static_cast<const uint8_t*>(data), size, 0};
    clap_istream_t stream{&in, [](const clap_istream_t* s, void* buffer, uint64_t size) -> int64_t {
                              auto* i = static_cast<In*>(s->ctx);
                              const uint64_t n = std::min(size, i->size - i->at);
                              if (n) std::memcpy(buffer, i->data + i->at, static_cast<size_t>(n));
                              i->at += n;
                              return static_cast<int64_t>(n);
                          }};
    if (!inst->state->load(inst->plugin, &stream)) return 0;
    inst->readValues();  // (its parameters may have changed with it)
    if (inst->latencyExt) inst->latency = inst->latencyExt->get(inst->plugin);
    return 1;
}

int paramText(const void* self, uint32_t id, float value, char* out, uint32_t size) {
    const auto* inst = static_cast<const Instance*>(self);
    return inst->params && inst->params->value_to_text && inst->params->value_to_text(inst->plugin, id, value, out, size) ? 1 : 0;
}

int editorOpen(void* self, void* parent, uint32_t* width, uint32_t* height) {
    auto* inst = static_cast<Instance*>(self);
    const clap_plugin_gui_t* gui = inst->gui;
    if (!gui || !gui->is_api_supported(inst->plugin, CLAP_WINDOW_API_WIN32, false)) return 0;
    if (!gui->create(inst->plugin, CLAP_WINDOW_API_WIN32, false)) return 0;
    inst->guiCreated = true;
    inst->window = parent;
    gui->set_scale(inst->plugin, windowScale(parent));  // (one that follows the window's DPI itself says no)
    clap_window_t window{};
    window.api = CLAP_WINDOW_API_WIN32;
    window.win32 = parent;
    if (!gui->set_parent(inst->plugin, &window) || !gui->get_size(inst->plugin, width, height)) {
        gui->destroy(inst->plugin);
        inst->guiCreated = false;
        inst->window = nullptr;
        return 0;
    }
    gui->show(inst->plugin);
    return 1;
}

void idle(void* self) {
    auto* inst = static_cast<Instance*>(self);
    if (inst->plugin && inst->callback.exchange(false, std::memory_order_acquire)) inst->plugin->on_main_thread(inst->plugin);
    // A restart, once the audio thread has stopped processing: deactivated and activated again
    // here (its latency read anew, as only activate may change it).
    if (inst->plugin && inst->restart.load(std::memory_order_acquire) == 2) {
        inst->restart.store(3, std::memory_order_release);
        if (inst->active) inst->plugin->deactivate(inst->plugin);
        inst->active = inst->plugin->activate(inst->plugin, inst->rate, 1, inst->maxFrames);
        if (inst->active && inst->latencyExt) inst->latency = inst->latencyExt->get(inst->plugin);
        inst->restart.store(inst->active ? 0 : 4, std::memory_order_release);  // (4: it wouldn't: the sound passes untouched)
    }
}

void editorClose(void* self) {
    auto* inst = static_cast<Instance*>(self);
    if (!inst->guiCreated) return;
    inst->gui->hide(inst->plugin);
    inst->gui->destroy(inst->plugin);
    inst->guiCreated = false;
    inst->window = nullptr;
}

const faider_modifier_vtable kVtable = {sizeof(faider_modifier_vtable), create, destroy, reset, process, latency,
                                        paramCount, paramInfo, getParam, setParam, nullptr,
                                        saveState, loadState, paramText, editorOpen, editorClose, idle};

}  // namespace

const faider_modifier_vtable* clapVtable() { return &kVtable; }

bool clapHasWindow(const void* self) {
    const auto* inst = static_cast<const Instance*>(self);
    return inst->gui && inst->gui->is_api_supported(inst->plugin, CLAP_WINDOW_API_WIN32, false);
}

std::vector<PluginInfo> scanClap(const std::string& path, std::string& error) {
    std::vector<PluginInfo> out;
    auto module = loadClap(path, error);
    if (!module) return out;
    const uint32_t n = module->factory->get_plugin_count(module->factory);
    for (uint32_t i = 0; i < n; ++i) {
        const clap_plugin_descriptor_t* d = module->factory->get_plugin_descriptor(module->factory, i);
        if (!d || !d->id) continue;
        PluginInfo info;
        info.format = Format::Clap;
        info.path = path;
        info.id = d->id;
        info.name = d->name ? d->name : d->id;
        info.vendor = d->vendor ? d->vendor : "";
        info.version = d->version ? d->version : "";
        // The channel counts need an instance.
        clap_host_t host{CLAP_VERSION, nullptr, "Faider", "Faider", "", "0.0.1", hostExtension, hostNothing, hostNothing, hostNothing};
        if (const clap_plugin_t* plugin = module->factory->create_plugin(module->factory, &host, d->id)) {
            if (plugin->init(plugin)) {
                info.inputs = mainChannels(plugin, true, 0);
                info.outputs = mainChannels(plugin, false, 0);
            }
            plugin->destroy(plugin);
        }
        out.push_back(std::move(info));
    }
    return out;
}

}  // namespace faider::hosts
