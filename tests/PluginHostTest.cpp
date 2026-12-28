// Plugin hosting: Faider's own plugins in each format (CLAP, VST3, LV2) loaded back through the
// hosts, real VST3 plugins found on this machine, the Turtle reader, and out-of-process scanning
// (including a plugin that crashes as it's scanned).

#include "Check.h"
#include "faider/hosts/Catalog.h"
#include "faider/hosts/Extensions.h"
#include "faider/control/Controller.h"
#include "faider/control/Plugins.h"
#include "faider/modifiers/Stack.h"

#include "../hosts/src/lv2/Turtle.h"

#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#define NOMINMAX
#include <windows.h>

using namespace faider;
using hosts::Format;
using modifiers::LoadError;
using modifiers::Stack;

namespace {

constexpr double kRate = 48000.0;
constexpr uint32_t kBlock = 256;

std::string here(const char* name) {
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir = exe;
    return dir.substr(0, dir.find_last_of('\\') + 1) + name;
}

float runConstant(Stack& stack, float value, int blocks = 4) {
    std::vector<float> l(kBlock), r(kBlock);
    float* ch[2] = {l.data(), r.data()};
    for (int b = 0; b < blocks; ++b) {
        std::fill(l.begin(), l.end(), value);
        std::fill(r.begin(), r.end(), value);
        stack.process(ch, kBlock);
    }
    return l[kBlock - 1];
}

const faider_param_info* findParam(const modifiers::Modifier& m, const char* name, faider_param_info& out) {
    for (uint32_t i = 0; i < m.paramCount(); ++i)
        if (m.paramInfo(i, out) && std::string(out.name) == name) return &out;
    return nullptr;
}

const hosts::PluginInfo* pick(const std::vector<hosts::PluginInfo>& list, const std::string& containing) {
    for (const auto& p : list)
        if (p.id.find(containing) != std::string::npos || p.name.find(containing) != std::string::npos) return &p;
    return nullptr;
}

// Gain at +6 dB doubles; the denoiser reports its latency through the format.
void ownPlugins(Format format, const std::string& path, float gainSetting, uint32_t gainParam) {
    std::printf("%s: %s\n", hosts::toString(format), path.c_str());
    std::string error;
    const auto found = hosts::scan(format, path, error);
    if (!error.empty()) std::printf("  scan: %s\n", error.c_str());
    CHECK(found.size() == 14);
    for (const auto& p : found) CHECK(p.inputs == 2 && p.outputs == 2 && !p.name.empty());

    hosts::Catalog catalog;
    const auto* gainInfo = pick(found, "Gain");
    const auto* denoiseInfo = pick(found, format == Format::Vst3 ? "Noise reduction" : "denoise");
    CHECK(gainInfo && denoiseInfo);
    if (!gainInfo || !denoiseInfo) return;
    const auto* gain = catalog.add(*gainInfo);
    CHECK(catalog.add(*gainInfo) == gain);  // the same plugin twice: one descriptor
    CHECK(hosts::infoOf(gain) && hosts::infoOf(gain)->path == path);

    Stack stack(kRate, kBlock, 2);
    CHECK(stack.insert(0, gain) == LoadError::None);
    if (stack.size() != 1) return;
    CHECK(std::fabs(runConstant(stack, 0.25f) - 0.25f) < 1e-4f);  // as it starts: 0 dB
    CHECK(stack.at(0).setParam(gainParam, gainSetting));
    CHECK(std::fabs(runConstant(stack, 0.25f) - 0.5f) < 2e-3f);

    // Mono: the plugin's stereo maps onto one channel and back.
    Stack mono(kRate, kBlock, 1);
    CHECK(mono.insert(0, gain) == LoadError::None);
    if (mono.size() == 1) {
        mono.at(0).setParam(gainParam, gainSetting);
        std::vector<float> m(kBlock, 0.25f);
        float* ch[1] = {m.data()};
        for (int b = 0; b < 4; ++b) {
            std::fill(m.begin(), m.end(), 0.25f);
            mono.process(ch, kBlock);
        }
        CHECK(std::fabs(m[kBlock - 1] - 0.5f) < 2e-3f);
    }

    Stack noise(kRate, kBlock, 2);
    CHECK(noise.insert(0, catalog.add(*denoiseInfo)) == LoadError::None);
    if (noise.size() == 1) {
        runConstant(noise, 0.0f, 1);  // (LV2 reports latency through a port the first run fills)
        CHECK(noise.latencyFrames() == 1440);
    }
}

// 4a: a plugin's own state, out of one instance and into another; value text; the controller's session.
void pluginState(Format format, const std::string& path, float gainSetting, uint32_t gainParam) {
    std::printf("%s state\n", hosts::toString(format));
    std::string error;
    const auto found = hosts::scan(format, path, error);
    const auto* gainInfo = pick(found, "Gain");
    CHECK(gainInfo != nullptr);
    if (!gainInfo) return;
    hosts::Catalog catalog;
    const auto* gain = catalog.add(*gainInfo);

    Stack a(kRate, kBlock, 2);
    CHECK(a.insert(0, gain) == LoadError::None);
    CHECK(a.at(0).hasState());
    a.at(0).setParam(gainParam, gainSetting);
    runConstant(a, 0.25f);  // (the change reaches the plugin in a block)
    std::vector<uint8_t> state;
    CHECK(a.at(0).saveState(state) && !state.empty());

    Stack b(kRate, kBlock, 2);
    CHECK(b.insert(0, gain) == LoadError::None);
    CHECK(b.at(0).loadState(state.data(), state.size()));
    CHECK(!b.at(0).loadState(reinterpret_cast<const uint8_t*>("junk"), 4));
    if (format == Format::Lv2) {
        // LV2 hosts keep control-port values themselves (the session's parameters); the state is
        // the plugin's own. It round-trips: saved again, it's the same.
        std::vector<uint8_t> again;
        CHECK(b.at(0).saveState(again) && again == state);
    } else {
        CHECK(std::fabs(b.at(0).param(gainParam) - gainSetting) < 1e-3f);
        CHECK(std::fabs(runConstant(b, 0.25f) - 0.5f) < 2e-3f);  // and the sound follows it
    }

    std::string text;
    if (format != Format::Lv2) {
        CHECK(b.at(0).paramText(gainParam, gainSetting, text));
        std::printf("  text: %s\n", text.c_str());
        CHECK(text.find("6.02") != std::string::npos);
    }
}

void sessionWithPluginState() {
    std::string error;
    hosts::Catalog catalog;
    for (const auto& p : hosts::scanClap(here("Faider.clap"), error)) catalog.add(p);
    engine::Engine e(kRate, kBlock);
    control::Controller c(e, nullptr, &catalog);
    const control::Json graph = {{"cmd", "apply"},
                                 {"edits", {{{"op", "addNode"}, {"id", 1}, {"kind", "source"}, {"name", "In"}},
                                            {{"op", "addNode"}, {"id", 10}, {"kind", "channel"}, {"name", "Ch"}},
                                            {{"op", "connect"}, {"from", 1}, {"to", 10}}}}};
    CHECK(c.handle(graph)["ok"] == true);
    CHECK(c.handle(control::Json{{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "clap:dev.faider.gain"}, {"params", {{"0", -9.0}}}}}}})["ok"] ==
          true);
    e.process(kBlock);
    const control::Json session = c.session();
    CHECK(session["stacks"]["10"][0].contains("state"));

    engine::Engine e2(kRate, kBlock);
    control::Controller c2(e2, nullptr, &catalog);
    CHECK(c2.loadSession(session).empty());
    CHECK(std::fabs(e2.stack(graph::NodeId{10})->at(0).param(0) + 9.0f) < 1e-3f);
    control::Json broken = session;
    broken["stacks"]["10"][0]["state"] = "%%%";
    CHECK(c2.loadSession(broken).find("base64") != std::string::npos);
}

// 4b: a real plugin's editor, opened into a window that's never shown (so nothing takes focus).
void editors() {
    hosts::Catalog catalog;
    int opened = 0;
    for (const auto& folder : hosts::standardFolders(Format::Vst3))
        for (const auto& path : hosts::findPlugins(Format::Vst3, folder)) {
            if (opened >= 2) break;
            std::string error;
            const auto found = hosts::scanOutOfProcess(Format::Vst3, path, here("faider-scan.exe"), error);
            if (found.empty()) continue;
            Stack stack(kRate, kBlock, 2);
            if (stack.insert(0, catalog.add(found.front())) != LoadError::None || !stack.at(0).hasEditor()) continue;
            HWND parent = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 800, 600, nullptr, nullptr, nullptr, nullptr);
            uint32_t w = 0, h = 0;
            const bool ok = stack.at(0).openEditor(parent, w, h);
            std::printf("  editor of %s: %s %ux%u\n", found.front().name.c_str(), ok ? "opened" : "didn't open", w, h);
            CHECK(ok && w > 0 && h > 0);
            CHECK(!IsWindowVisible(parent));
            // State from a real plugin round-trips too.
            std::vector<uint8_t> state;
            CHECK(stack.at(0).saveState(state) && !state.empty());
            CHECK(stack.at(0).loadState(state.data(), state.size()));
            stack.at(0).closeEditor();
            CHECK(!stack.at(0).editorOpen());
            DestroyWindow(parent);
            ++opened;
        }
    std::printf("real plugin editors opened: %d\n", opened);
}

void turtleReader() {
    turtle::Store store;
    std::string error;
    const char* text = R"(@prefix ex: <http://example.org/> .
PREFIX lv2: <http://lv2plug.in/ns/lv2core#>
# a comment
<thing> a ex:Plugin ; ex:name "A \"quoted\" name\u00e9"@en ; ex:list ( 1 2.5 -3e2 ) ;
    ex:port [ ex:index 0 ; ex:ok true ] , [ ex:index 1 ] ; ex:long """two
lines""" ; ex:typed "7"^^ex:int .
_:x ex:link <thing> .
)";
    CHECK(store.parse(text, "file:///C:/bundle/manifest.ttl", error));
    if (!error.empty()) std::printf("turtle: %s\n", error.c_str());
    const turtle::Node thing = turtle::iri("file:///C:/bundle/thing");
    CHECK(store.has(thing, "http://www.w3.org/1999/02/22-rdf-syntax-ns#type", turtle::iri("http://example.org/Plugin")));
    auto name = store.object(thing, "http://example.org/name");
    CHECK(name && name->value == "A \"quoted\" name\xC3\xA9");
    CHECK(store.objects(thing, "http://example.org/port").size() == 2);
    auto longText = store.object(thing, "http://example.org/long");
    CHECK(longText && longText->value == "two\nlines");
    CHECK(store.object(thing, "http://example.org/typed")->value == "7");
    CHECK(store.subjects("http://example.org/link", thing).size() == 1);

    turtle::Store bad;
    CHECK(!bad.parse("<a> <b> \"unterminated .", "file:///x", error) && !error.empty());
    CHECK(!bad.parse("<a> nope:thing <c> .", "file:///x", error));  // unknown prefix
    CHECK(bad.triples().empty());

    CHECK(turtle::pathOfFileIri("file:///C:/My%20Plugins/x.dll") == "C:/My Plugins/x.dll");
    CHECK(turtle::fileIriOf("C:\\My Plugins\\") == "file:///C:/My%20Plugins/");
}

void outOfProcess() {
    const std::string tool = here("faider-scan.exe");
    std::string error;
    const auto clap = hosts::scanOutOfProcess(Format::Clap, here("Faider.clap"), tool, error);
    CHECK(clap.size() == 14);
    CHECK(error.empty());

    // Faider's own plugins have no window: the scan says so, none is offered, and it's kept with the list.
    const auto vst3 = hosts::scanOutOfProcess(Format::Vst3, FAIDER_VST3_BUNDLE, tool, error);
    CHECK(vst3.size() == 14 && error.empty());
    for (const auto* list : {&clap, &vst3})
        for (const auto& p : *list) CHECK(!p.window);
    if (!vst3.empty()) {
        hosts::Catalog catalog;
        hosts::PluginInfo info = vst3.front();
        info.window = true;  // (as a list saved before this was asked has it)
        Stack before(kRate, kBlock, 2), after(kRate, kBlock, 2);
        CHECK(before.insert(0, catalog.add(info)) == LoadError::None && before.at(0).hasEditor());
        CHECK(after.insert(0, catalog.add(vst3.front())) == LoadError::None && !after.at(0).hasEditor());
        CHECK(hosts::infoOf(catalog.all().front()) != nullptr);
        const auto kept = control::pluginFromJson(control::pluginJson(vst3.front()));
        CHECK(kept && !kept->window);
        control::Json old = control::pluginJson(vst3.front());
        old.erase("window");
        CHECK(control::pluginFromJson(old)->window);
    }

    // A plugin that crashes as it's scanned: reported, nothing listed, and we're still here.
    error.clear();
    const auto crashed = hosts::scanOutOfProcess(Format::Clap, here("crash_plugin.clap"), tool, error);
    std::printf("crashing plugin: %s\n", error.c_str());
    CHECK(crashed.empty());
    CHECK(error.find("crashed") != std::string::npos);

    // Not a plugin at all: a plain error.
    error.clear();
    CHECK(hosts::scanOutOfProcess(Format::Clap, here("PluginHostTest.exe.missing"), tool, error).empty());
    CHECK(!error.empty());
}

void realPlugins() {
    // Whatever VST3 plugins this machine has: scanned out of process, then the first few loaded
    // and run on a quiet sine. Skipped where there are none.
    const std::string tool = here("faider-scan.exe");
    hosts::Catalog catalog;
    int loaded = 0;
    for (const auto& folder : hosts::standardFolders(Format::Vst3))
        for (const auto& path : hosts::findPlugins(Format::Vst3, folder)) {
            if (loaded >= 4) break;
            std::string error;
            const auto found = hosts::scanOutOfProcess(Format::Vst3, path, tool, error);
            if (found.empty()) {
                std::printf("  %s: %s\n", path.c_str(), error.c_str());
                continue;
            }
            Stack stack(kRate, kBlock, 2);
            if (stack.insert(0, catalog.add(found.front())) != LoadError::None) {
                std::printf("  %s: wouldn't load\n", found.front().name.c_str());
                continue;
            }
            std::vector<float> l(kBlock), r(kBlock);
            float* ch[2] = {l.data(), r.data()};
            bool finite = true;
            for (int b = 0; b < 50; ++b) {
                for (uint32_t i = 0; i < kBlock; ++i)
                    l[i] = r[i] = 0.1f * static_cast<float>(std::sin(6.2831853 * 440.0 * (b * kBlock + i) / kRate));
                stack.process(ch, kBlock);
                for (float v : l) finite = finite && std::isfinite(v);
            }
            std::printf("  %s (%s): %u parameters, latency %u, finite %d\n", found.front().name.c_str(), found.front().vendor.c_str(),
                        stack.at(0).paramCount(), stack.latencyFrames(), finite);
            CHECK(finite);
            // Its controls only: not the hidden, bypass or can't-automate ones (some plugins declare
            // thousands of "MIDI" placeholders).
            CHECK(stack.at(0).paramCount() < 500);
            ++loaded;
        }
    std::printf("real VST3 plugins run: %d\n", loaded);
}

// FAIDER_PLUGIN_SWEEP=1: every VST3 plugin here, each run on a sine for a second at its defaults;
// what comes out against what went in (silent, unchanged, or changed), for finding plugins that
// don't work. Nothing is opened on screen.
void sweep() {
    char opt[128] = {};
    if (GetEnvironmentVariableA("FAIDER_PLUGIN_SWEEP", opt, sizeof opt) == 0) return;
    const std::string only = std::string(opt) == "1" ? "" : opt;  // (else: only plugins whose name has this in it)
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string tool = here("faider-scan.exe");
    hosts::Catalog catalog;
    for (const auto& folder : hosts::standardFolders(Format::Vst3))
        for (const auto& path : hosts::findPlugins(Format::Vst3, folder)) {
            std::string error;
            const auto found = hosts::scanOutOfProcess(Format::Vst3, path, tool, error);
            for (const auto& info : found) {
                if (!only.empty() && info.name.find(only) == std::string::npos) continue;
                std::printf("SWEEP %s (%s)...\n", info.name.c_str(), path.c_str());
                Stack stack(kRate, kBlock, 2);
                if (stack.insert(0, catalog.add(info)) != LoadError::None) {
                    std::printf("SWEEP %-28s wouldn't load\n", info.name.c_str());
                    continue;
                }
                std::vector<float> l(kBlock), r(kBlock);
                float* ch[2] = {l.data(), r.data()};
                double in = 0.0, out = 0.0, diff = 0.0;
                bool finite = true;
                for (int b = 0; b < 200; ++b) {
                    for (uint32_t i = 0; i < kBlock; ++i)
                        l[i] = r[i] = 0.1f * static_cast<float>(std::sin(6.2831853 * 440.0 * (b * kBlock + i) / kRate));
                    std::vector<float> dry = l;
                    stack.process(ch, kBlock);
                    if (b < 100) continue;  // (a second to settle)
                    for (uint32_t i = 0; i < kBlock; ++i) {
                        finite = finite && std::isfinite(l[i]) && std::isfinite(r[i]);
                        in += dry[i] * dry[i];
                        out += l[i] * l[i] + r[i] * r[i];
                        diff += (l[i] - dry[i]) * (l[i] - dry[i]);
                    }
                }
                if (!only.empty()) {  // (one plugin asked for: its parameters too)
                    const auto& m = stack.at(0);
                    for (uint32_t k = 0; k < m.paramCount(); ++k) {
                        faider_param_info p{};
                        if (m.paramInfo(k, p) && (k < 30 || k + 3 >= m.paramCount()))
                            std::printf("  param %u id %u '%s' [%s] %g..%g flags %u\n", k, p.id, p.name, p.unit, p.min_value, p.max_value, p.flags);
                    }
                }
                const double ratio = std::sqrt(out / (2.0 * in));
                std::printf("SWEEP %-28s out/in %.3f  changed %.3f  finite %d  latency %u  params %u\n", info.name.c_str(), ratio,
                            std::sqrt(diff / in), finite, stack.latencyFrames(), stack.at(0).paramCount());
            }
            std::printf("SWEEP %s unloaded\n", path.c_str());
        }
    std::printf("SWEEP done\n");
}

void extensions() {
    hosts::Extensions ext;
    std::string error;
    const auto found = ext.load(here("tremolo.dll"), error);
    CHECK(found.size() == 1 && error.empty());
    if (found.empty()) return;
    CHECK(std::string(found[0]->id) == "com.example.tremolo");
    CHECK(ext.find("com.example.tremolo") == found[0]);
    CHECK(ext.load(here("tremolo.dll"), error).size() == 1);  // again: the same, not twice
    CHECK(ext.all().size() == 1);

    // Depth 0: untouched. Depth 100 at 2 Hz: over a second the level swings from full to nothing.
    Stack stack(kRate, kBlock, 2);
    CHECK(stack.insert(0, found[0]) == LoadError::None);
    CHECK(stack.at(0).setParam(1, 0.0f));
    CHECK(std::fabs(runConstant(stack, 0.5f) - 0.5f) < 1e-6f);
    stack.at(0).setParam(0, 2.0f);
    stack.at(0).setParam(1, 100.0f);
    std::vector<float> l(kBlock), r(kBlock);
    float* ch[2] = {l.data(), r.data()};
    float low = 1.0f, high = 0.0f;
    for (int b = 0; b < static_cast<int>(kRate) / static_cast<int>(kBlock); ++b) {
        std::fill(l.begin(), l.end(), 1.0f);
        std::fill(r.begin(), r.end(), 1.0f);
        stack.process(ch, kBlock);
        for (float v : l) {
            low = std::min(low, v);
            high = std::max(high, v);
        }
    }
    CHECK(low < 0.01f && high > 0.99f);
    CHECK(!stack.at(0).setParam(1, std::nanf("")));
    CHECK(stack.at(0).setParam(1, 500.0f) && stack.at(0).param(1) == 100.0f);  // clamped by the host

    // Refused, with the reason: made for another API version; not an extension at all.
    error.clear();
    CHECK(ext.load(here("bad_extension.dll"), error).empty());
    std::printf("future extension: %s\n", error.c_str());
    CHECK(error.find("another version") != std::string::npos);
    error.clear();
    CHECK(ext.load(here("Faider.clap"), error).empty() && error.find("isn't a Faider extension") != std::string::npos);
    CHECK(ext.all().size() == 1);

    // Checked out of process first; a folder of them loads the good ones and reports the rest.
    error.clear();
    CHECK(hosts::Extensions::checkOutOfProcess(here("tremolo.dll"), here("faider-scan.exe"), error));
    CHECK(!hosts::Extensions::checkOutOfProcess(here("bad_extension.dll"), here("faider-scan.exe"), error));
    CHECK(error.find("another version") != std::string::npos);
    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    const std::string folder = std::string(temp) + "faider-extensions-test";
    CreateDirectoryA(folder.c_str(), nullptr);
    CopyFileA(here("tremolo.dll").c_str(), (folder + "\\tremolo.dll").c_str(), FALSE);
    CopyFileA(here("bad_extension.dll").c_str(), (folder + "\\bad_extension.dll").c_str(), FALSE);
    hosts::Extensions fromFolder;
    std::vector<std::string> log;
    CHECK(fromFolder.loadFolder(folder, here("faider-scan.exe"), [&](const std::string& s) { log.push_back(s); }) == 1);
    CHECK(log.size() == 2 && fromFolder.find("com.example.tremolo"));
}

}  // namespace

int main() {
    turtleReader();
    ownPlugins(Format::Clap, here("Faider.clap"), 6.0206f, 0);
    ownPlugins(Format::Vst3, FAIDER_VST3_BUNDLE, 6.0206f, 0);  // (in dB: VST3 parameters are in their own units)
    ownPlugins(Format::Lv2, FAIDER_LV2_BUNDLE, 6.0206f, 4);  // (LV2: by port index; the first control is 4)
    pluginState(Format::Clap, here("Faider.clap"), 6.0206f, 0);
    pluginState(Format::Vst3, FAIDER_VST3_BUNDLE, 6.0206f, 0);
    pluginState(Format::Lv2, FAIDER_LV2_BUNDLE, 6.0206f, 4);
    sessionWithPluginState();
    outOfProcess();
    extensions();
    realPlugins();
    sweep();
    editors();
    return finish("PluginHostTest");
}
