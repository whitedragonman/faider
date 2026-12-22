// Faider's modifiers as CLAP plugins: one plugin per built-in (dev.faider.gate, ...), stereo in and
// out, their settable parameters, latency and state. Built from core alone.

#include "faider/modifiers/Builtins.h"
#include "faider/modifiers/Stack.h"

#include <clap/clap.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using faider::modifiers::Modifier;

constexpr uint32_t kChannels = 2;
const char* kFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_STEREO, nullptr};

struct Param {
    faider_param_info info;
    std::atomic<float> value;
};

// What one built-in looks like from outside: its descriptor and its settable parameters.
struct Kind {
    const faider_modifier_descriptor* modifier;
    clap_plugin_descriptor clap{};
    std::vector<faider_param_info> params;  // settable only (read-only ones aren't CLAP parameters)
};

std::vector<std::unique_ptr<Kind>>& kinds() {
    static std::vector<std::unique_ptr<Kind>> list = [] {
        std::vector<std::unique_ptr<Kind>> out;
        for (const auto* d : faider::builtin::forPlugins()) {
            auto k = std::make_unique<Kind>();
            k->modifier = d;
            k->clap.clap_version = CLAP_VERSION;
            k->clap.id = d->id;
            k->clap.name = d->name;
            k->clap.vendor = "Faider";
            k->clap.url = "";
            k->clap.manual_url = "";
            k->clap.support_url = "";
            k->clap.version = d->version;
            k->clap.description = "";
            k->clap.features = kFeatures;
            // The parameter table, read from a throwaway instance.
            if (auto m = Modifier::create(d, 48000.0, 64, kChannels))
                for (uint32_t i = 0; i < m->paramCount(); ++i) {
                    faider_param_info info{};
                    if (m->paramInfo(i, info) && !(info.flags & FAIDER_PARAM_OUTPUT)) k->params.push_back(info);
                }
            out.push_back(std::move(k));
        }
        return out;
    }();
    return list;
}

struct Plugin {
    clap_plugin_t clap{};
    const clap_host_t* host = nullptr;
    const Kind* kind = nullptr;
    std::vector<std::unique_ptr<Param>> params;
    std::unique_ptr<Modifier> modifier;  // made on activate
    std::atomic<uint32_t> latency{0};
    std::atomic<bool> restartAsked{false};  // (its latency moved: the host asked to restart it once)
    std::vector<float> spare;              // a channel the host's port doesn't have (a mono port)
    std::atomic<bool> reload{false};  // state loaded: the audio thread applies every value next block

    Param* find(clap_id id) {
        for (auto& p : params)
            if (p->info.id == id) return p.get();
        return nullptr;
    }
    void applyEvents(const clap_input_events_t* in) {
        if (!in) return;
        const uint32_t n = in->size(in);
        for (uint32_t i = 0; i < n; ++i) {
            const clap_event_header_t* h = in->get(in, i);
            if (h->space_id != CLAP_CORE_EVENT_SPACE_ID || h->type != CLAP_EVENT_PARAM_VALUE) continue;
            const auto* e = reinterpret_cast<const clap_event_param_value_t*>(h);
            if (Param* p = find(e->param_id)) {
                p->value = static_cast<float>(e->value);
                if (modifier) modifier->setParam(p->info.id, p->value);
            }
        }
    }
};

Plugin* self(const clap_plugin_t* p) { return static_cast<Plugin*>(p->plugin_data); }

// ---- extensions ----
uint32_t portCount(const clap_plugin_t*, bool) { return 1; }
bool portGet(const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info) {
    if (index != 0) return false;
    info->id = isInput ? 0 : 1;
    std::snprintf(info->name, sizeof info->name, "%s", isInput ? "In" : "Out");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = kChannels;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = isInput ? 1 : 0;
    return true;
}
const clap_plugin_audio_ports_t kPorts = {portCount, portGet};

uint32_t paramCount(const clap_plugin_t* p) { return static_cast<uint32_t>(self(p)->params.size()); }
bool paramInfo(const clap_plugin_t* p, uint32_t index, clap_param_info_t* out) {
    auto& params = self(p)->params;
    if (index >= params.size()) return false;
    const faider_param_info& info = params[index]->info;
    std::memset(out, 0, sizeof *out);
    out->id = info.id;
    out->flags = CLAP_PARAM_IS_AUTOMATABLE | ((info.flags & (FAIDER_PARAM_STEPPED | FAIDER_PARAM_BOOLEAN)) ? CLAP_PARAM_IS_STEPPED : 0);
    std::snprintf(out->name, sizeof out->name, "%s", info.name);
    out->min_value = info.min_value;
    out->max_value = info.max_value;
    out->default_value = info.default_value;
    return true;
}
bool paramValue(const clap_plugin_t* p, clap_id id, double* value) {
    Param* param = self(p)->find(id);
    if (!param) return false;
    *value = param->value.load();
    return true;
}
bool paramText(const clap_plugin_t* p, clap_id id, double value, char* out, uint32_t size) {
    Param* param = self(p)->find(id);
    if (!param) return false;
    std::snprintf(out, size, "%.2f %s", value, param->info.unit);
    return true;
}
bool paramFromText(const clap_plugin_t*, clap_id, const char* text, double* value) {
    char* end = nullptr;
    *value = std::strtod(text, &end);
    return end != text;
}
void paramFlush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t*) { self(p)->applyEvents(in); }
const clap_plugin_params_t kParams = {paramCount, paramInfo, paramValue, paramText, paramFromText, paramFlush};

uint32_t latencyGet(const clap_plugin_t* p) { return self(p)->latency.load(); }
const clap_plugin_latency_t kLatency = {latencyGet};

// State: the settable parameters as (id, value) pairs after a count.
bool stateSave(const clap_plugin_t* p, const clap_ostream_t* stream) {
    auto& params = self(p)->params;
    const uint32_t n = static_cast<uint32_t>(params.size());
    if (stream->write(stream, &n, sizeof n) != sizeof n) return false;
    for (auto& param : params) {
        const uint32_t id = param->info.id;
        const float v = param->value.load();
        if (stream->write(stream, &id, sizeof id) != sizeof id || stream->write(stream, &v, sizeof v) != sizeof v) return false;
    }
    return true;
}
bool stateLoad(const clap_plugin_t* p, const clap_istream_t* stream) {
    uint32_t n = 0;
    if (stream->read(stream, &n, sizeof n) != sizeof n || n > 4096) return false;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t id = 0;
        float v = 0.0f;
        if (stream->read(stream, &id, sizeof id) != sizeof id || stream->read(stream, &v, sizeof v) != sizeof v) return false;
        if (Param* param = self(p)->find(id)) param->value = std::clamp(v, param->info.min_value, param->info.max_value);
    }
    self(p)->reload = true;
    return true;
}
const clap_plugin_state_t kState = {stateSave, stateLoad};

// ---- the plugin ----
bool init(const clap_plugin_t*) { return true; }
void destroy(const clap_plugin_t* p) { delete self(p); }

bool activate(const clap_plugin_t* p, double rate, uint32_t, uint32_t maxFrames) {
    Plugin* s = self(p);
    s->modifier = Modifier::create(s->kind->modifier, rate, std::max(1u, maxFrames), kChannels);
    if (!s->modifier) return false;
    for (auto& param : s->params) s->modifier->setParam(param->info.id, param->value.load());
    s->latency = s->modifier->latencyFrames();
    s->restartAsked = false;
    s->spare.assign(std::max(1u, maxFrames), 0.0f);
    return true;
}
void deactivate(const clap_plugin_t* p) { self(p)->modifier.reset(); }
bool startProcessing(const clap_plugin_t*) { return true; }
void stopProcessing(const clap_plugin_t*) {}
void reset(const clap_plugin_t* p) {
    if (self(p)->modifier) self(p)->modifier->reset();
}

clap_process_status process(const clap_plugin_t* p, const clap_process_t* process) {
    Plugin* s = self(p);
    if (s->reload.exchange(false) && s->modifier)
        for (auto& param : s->params) s->modifier->setParam(param->info.id, param->value.load());
    s->applyEvents(process->in_events);
    if (!s->modifier || process->audio_outputs_count < 1 || process->audio_outputs[0].channel_count == 0) return CLAP_PROCESS_ERROR;
    const clap_audio_buffer_t& out = process->audio_outputs[0];
    const clap_audio_buffer_t* in = process->audio_inputs_count > 0 ? &process->audio_inputs[0] : nullptr;
    const uint32_t frames = std::min<uint32_t>(process->frames_count, static_cast<uint32_t>(s->spare.size()));
    // Always the channels it was made with: one the port hasn't is a spare buffer (a copy of the first).
    float* channels[kChannels];
    for (uint32_t c = 0; c < kChannels; ++c) {
        channels[c] = c < out.channel_count ? out.data32[c] : s->spare.data();
        const float* src = in && in->channel_count > 0 ? in->data32[std::min(c, in->channel_count - 1)] : nullptr;
        if (src && src != channels[c]) std::memcpy(channels[c], src, sizeof(float) * frames);
        else if (!src) std::memset(channels[c], 0, sizeof(float) * frames);
    }
    s->modifier->process(channels, kChannels, frames);
    // Its latency moved (a setting that changes it): only activate may change it, so the host is
    // asked to restart the plugin, once.
    if (s->modifier->latencyFrames() != s->latency.load() && !s->restartAsked.exchange(true) && s->host && s->host->request_restart)
        s->host->request_restart(s->host);
    return CLAP_PROCESS_CONTINUE;
}

const void* getExtension(const clap_plugin_t*, const char* id) {
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kPorts;
    if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kParams;
    if (!std::strcmp(id, CLAP_EXT_LATENCY)) return &kLatency;
    if (!std::strcmp(id, CLAP_EXT_STATE)) return &kState;
    return nullptr;
}
void onMainThread(const clap_plugin_t*) {}

// ---- factory and entry ----
uint32_t factoryCount(const clap_plugin_factory_t*) { return static_cast<uint32_t>(kinds().size()); }
const clap_plugin_descriptor_t* factoryDescriptor(const clap_plugin_factory_t*, uint32_t index) {
    return index < kinds().size() ? &kinds()[index]->clap : nullptr;
}
const clap_plugin_t* factoryCreate(const clap_plugin_factory_t*, const clap_host_t* host, const char* id) {
    for (auto& k : kinds()) {
        if (std::strcmp(k->clap.id, id) != 0) continue;
        auto* s = new Plugin;
        s->host = host;
        s->kind = k.get();
        for (const auto& info : k->params) {
            auto param = std::make_unique<Param>();
            param->info = info;
            param->value = info.default_value;
            s->params.push_back(std::move(param));
        }
        s->clap = {&k->clap, s, init, destroy, activate, deactivate, startProcessing, stopProcessing,
                   reset, process, getExtension, onMainThread};
        return &s->clap;
    }
    return nullptr;
}
const clap_plugin_factory_t kFactory = {factoryCount, factoryDescriptor, factoryCreate};

bool entryInit(const char*) { return true; }
void entryDeinit() {}
const void* entryFactory(const char* id) { return !std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &kFactory : nullptr; }

}  // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {CLAP_VERSION, entryInit, entryDeinit, entryFactory};
