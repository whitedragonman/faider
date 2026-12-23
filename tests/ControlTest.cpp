// The control protocol: base64, the JSON commands and sessions.

#include "Check.h"
#include "faider/control/Controller.h"
#include "faider/control/Base64.h"
#include "faider/control/Plugins.h"
#include "faider/devices/DeviceControl.h"
#include "faider/hosts/Catalog.h"
#include "faider/modifiers/Builtins.h"
#include "faider/Version.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <cmath>
#include <thread>

#define NOMINMAX
#include <windows.h>

using namespace faider;
using control::Json;

namespace {

std::string b64(const std::string& s) { return control::base64(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

void base64() {
    CHECK(b64("Man") == "TWFu" && b64("Ma") == "TWE=" && b64("M") == "TQ==" && b64("") == "");
    std::vector<uint8_t> back;
    CHECK(control::unbase64("TWE=", back) && std::string(back.begin(), back.end()) == "Ma");
    CHECK(control::unbase64("TWE", back) && std::string(back.begin(), back.end()) == "Ma");  // (padding optional)
    CHECK(!control::unbase64("T!E=", back));
}

Json ok(control::Controller& c, const Json& request) {
    Json r = c.handle(request);
    if (!r.value("ok", false)) std::printf("  refused: %s -> %s\n", request.dump().c_str(), r.dump().c_str());
    return r;
}

const Json kGraph = {{"cmd", "apply"},
                     {"edits",
                      {{{"op", "addNode"}, {"id", 1}, {"kind", "source"}, {"name", "Mic"}, {"channels", 1}},
                       {{"op", "addNode"}, {"id", 10}, {"kind", "channel"}, {"name", "Voice"}},
                       {{"op", "addNode"}, {"id", 30}, {"kind", "output"}, {"name", "Speakers"}, {"device", "master"}},
                       {{"op", "connect"}, {"from", 1}, {"to", 10}},
                       {{"op", "connect"}, {"from", 10}, {"to", 30}}}}};

void commands() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    int changes = 0;
    c.onGraphChanged = [&] { ++changes; };
    CHECK(ok(c, kGraph)["ok"] == true);
    CHECK(changes == 1);
    Json g = ok(c, {{"cmd", "graph"}});
    CHECK(g["nodes"].size() == 3 && g["edges"].size() == 2);
    CHECK(g["nodes"][2]["device"] == "master");

    // Refusals say why, and change nothing.
    Json bad = c.handle(Json{{"cmd", "apply"}, {"edits", {{{"op", "connect"}, {"from", 30}, {"to", 10}}}}});
    CHECK(bad["ok"] == false && bad["error"].get<std::string>().find("edit 0") != std::string::npos);
    CHECK(c.handle(Json{{"cmd", "apply"}, {"edits", {{{"op", "explode"}}}}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "apply"}, {"edits", {{{"op", "addNode"}, {"id", -3}, {"kind", "bus"}, {"name", "x"}}}}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "nope"}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", 5}})["ok"] == false);
    CHECK(changes == 1);
    CHECK(c.handle(std::string("{not json")).find("not JSON") != std::string::npos);
    CHECK(Json::parse(c.handle(std::string(R"({"cmd":"graph","id":"abc"})")))["id"] == "abc");

    // A stack: gate (out) then gain at -6 dB.
    CHECK(ok(c, {{"cmd", "setStack"}, {"node", 10},
                 {"slots", {{{"modifier", "dev.faider.gate"}, {"bypassed", true}},
                            {{"modifier", "dev.faider.gain"}, {"params", {{"0", -6.0}}}}}}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.nothing"}}}}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gain"}, {"params", {{"0", 99.0}}}}}}})["ok"] ==
          true);  // (clamped to +24, as every host set is)
    CHECK(c.handle(Json{{"cmd", "setStack"}, {"node", 1}, {"slots", Json::array()}})["ok"] == false);
    ok(c, {{"cmd", "setStack"}, {"node", 10},
           {"slots", {{{"modifier", "dev.faider.gate"}, {"bypassed", true}}, {{"modifier", "dev.faider.gain"}, {"params", {{"0", -6.0}}}}}}});
    Json s = ok(c, {{"cmd", "stack"}, {"node", 10}});
    CHECK(s["slots"].size() == 2 && s["slots"][0]["bypassed"] == true);
    CHECK(std::fabs(s["slots"][1]["params"][0]["value"].get<float>() + 6.0f) < 1e-4f);
    // Sections kept whole ({"keep": I}): a section added in front and the rest moved, each as it was,
    // with its tag (which section it is: a plugin window follows it); the new one a tag of its own.
    const uint64_t tag0 = s["slots"][0]["tag"], tag1 = s["slots"][1]["tag"];
    CHECK(tag0 != 0 && tag1 != 0 && tag0 != tag1);
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.width"}}, {{"keep", 1}}, {{"keep", 0}}}}});
    s = ok(c, {{"cmd", "stack"}, {"node", 10}});
    CHECK(s["slots"].size() == 3 && s["slots"][1]["modifier"] == "dev.faider.gain" && s["slots"][2]["bypassed"] == true);
    CHECK(s["slots"][1]["tag"] == tag1 && s["slots"][2]["tag"] == tag0 && s["slots"][0]["tag"] != tag0 && s["slots"][0]["tag"] != tag1);
    // Undone and redone: the same sections, by tag.
    ok(c, {{"cmd", "undo"}});
    s = ok(c, {{"cmd", "stack"}, {"node", 10}});
    CHECK(s["slots"].size() == 2 && s["slots"][0]["tag"] == tag0 && s["slots"][1]["tag"] == tag1);
    ok(c, {{"cmd", "redo"}});
    s = ok(c, {{"cmd", "stack"}, {"node", 10}});
    CHECK(s["slots"].size() == 3 && s["slots"][1]["tag"] == tag1 && s["slots"][2]["tag"] == tag0);
    CHECK(std::fabs(s["slots"][1]["params"][0]["value"].get<float>() + 6.0f) < 1e-4f);
    // A section kept twice: two sections, each its own tag (the first keeps the old one).
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"keep", 1}}, {{"keep", 1}}}}});
    s = ok(c, {{"cmd", "stack"}, {"node", 10}});
    CHECK(s["slots"].size() == 2 && s["slots"][0]["tag"] == tag1 && s["slots"][1]["tag"] != tag1 && s["slots"][1]["tag"] != 0);
    ok(c, {{"cmd", "undo"}});
    CHECK(ok(c, {{"cmd", "stack"}, {"node", 10}})["slots"].size() == 3);
    CHECK(c.handle(Json{{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"keep", 7}}}}})["ok"] == false);  // (no such section)
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"keep", 2}}, {{"keep", 1}}}}});

    // Parameters are checked now and applied by the audio thread's next block.
    CHECK(ok(c, {{"cmd", "setParam"}, {"node", 10}, {"slot", 1}, {"param", 0}, {"value", 3.0}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "setParam"}, {"node", 10}, {"slot", 1}, {"param", 9}, {"value", 3.0}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "setParam"}, {"node", 10}, {"slot", 7}, {"param", 0}, {"value", 3.0}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "setParam"}, {"node", 10}, {"slot", 0}, {"param", 11}, {"value", 1.0}})["error"] ==
          "that parameter is read-only");  // the gate's "Open" reading
    e.process(256);
    CHECK(std::fabs(ok(c, {{"cmd", "stack"}, {"node", 10}})["slots"][1]["params"][0]["value"].get<float>() - 3.0f) < 1e-4f);
    CHECK(ok(c, {{"cmd", "setBypassed"}, {"node", 10}, {"slot", 0}, {"bypassed", false}})["ok"] == true);
    e.process(256);
    CHECK(ok(c, {{"cmd", "stack"}, {"node", 10}})["slots"][0]["bypassed"] == false);

    CHECK(ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -12.0}})["ok"] == true);
    CHECK(ok(c, {{"cmd", "setMute"}, {"node", 30}, {"muted", true}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "setFader"}, {"node", 1}, {"db", 0.0}})["error"] == "a source has no fader");
    CHECK(c.handle(Json{{"cmd", "setFader"}, {"node", 77}, {"db", 0.0}})["error"] == "no such node");
    Json withFader = ok(c, {{"cmd", "graph"}});
    CHECK(withFader["nodes"][1]["fader"] == -12.0 && withFader["nodes"][2]["muted"] == true && !withFader["nodes"][0].contains("fader"));

    // Choices by name, and a value's text.
    engine::Engine e3(48000.0, 256);
    control::Controller c3(e3);
    ok(c3, kGraph);
    ok(c3, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.denoise"}}, {{"modifier", "dev.faider.buscomp"}}}}});
    Json st = ok(c3, {{"cmd", "stack"}, {"node", 10}});
    CHECK(st["slots"][0]["params"][1]["choices"] == Json({"Neural", "Spectral"}));
    CHECK(st["slots"][0]["params"][1]["text"] == "Neural");
    CHECK(st["slots"][1]["params"][1]["choices"].size() == 3 && st["slots"][1]["params"][1]["text"] == "4:1");
    CHECK(!st["slots"][0]["params"][0].contains("choices"));  // (depth: a number)
    CHECK(st["slots"][0]["editor"] == false);

    // The apps using audio: none known without the platform's lister; with it, one per program
    // (an app with several processes once), by name.
    CHECK(ok(c, {{"cmd", "apps"}})["apps"].empty());
    c.setAppLister([] {
        return Json::array({{{"exe", "spotify.exe"}, {"name", "Spotify"}, {"pid", 30}}, {{"exe", "chrome.exe"}, {"name", "Google Chrome"}, {"pid", 10}},
                            {{"exe", "Chrome.exe"}, {"name", "Google Chrome"}, {"pid", 11}}, {{"exe", "Discord.exe"}, {"name", "Discord"}, {"pid", 20}}});
    });
    const Json apps = ok(c, {{"cmd", "apps"}})["apps"];
    CHECK(apps.size() == 3 && apps[0]["name"] == "Discord" && apps[1]["name"] == "Google Chrome" && apps[2]["name"] == "Spotify");

    // The version: one number everywhere (CMakeLists.txt's).
    Json v = ok(c, {{"cmd", "version"}});
    CHECK(v["version"] == FAIDER_VERSION && v["protocol"] == FAIDER_PROTOCOL_VERSION);
    CHECK(std::string(builtin::find("dev.faider.gate")->version) == FAIDER_VERSION);

    Json m = ok(c, {{"cmd", "modifiers"}});
    CHECK(m["modifiers"].size() == 15);
    CHECK(ok(c, {{"cmd", "meters"}})["meters"].contains("10"));
    CHECK(c.handle(Json{{"cmd", "devices"}})["error"] == "device control isn't available");

    // A session: out and back in, into a fresh engine.
    Json session = ok(c, {{"cmd", "session"}})["session"];
    engine::Engine e2(48000.0, 256);
    control::Controller c2(e2);
    CHECK(c2.loadSession(session).empty());
    Json s2 = ok(c2, {{"cmd", "stack"}, {"node", 10}});
    CHECK(s2["slots"].size() == 2 && s2["slots"][0]["modifier"] == "dev.faider.gate" && s2["slots"][0]["bypassed"] == false);
    CHECK(std::fabs(s2["slots"][1]["params"][0]["value"].get<float>() - 3.0f) < 1e-4f);
    CHECK(ok(c2, {{"cmd", "graph"}})["edges"].size() == 2);
    CHECK(e2.fader(graph::NodeId{10}) == -12.0f && e2.muted(graph::NodeId{30}));

    // A broken session changes nothing.
    Json broken = session;
    broken["edges"].push_back({{"from", 30}, {"to", 10}});  // an output into a channel
    CHECK(!c2.loadSession(broken).empty());
    Json wrongStack = session;
    wrongStack["stacks"]["10"][0]["modifier"] = "dev.faider.missing";
    CHECK(!c2.loadSession(wrongStack).empty());
    CHECK(!c2.loadSession(Json{{"version", 99}}).empty());
    CHECK(ok(c2, {{"cmd", "graph"}})["nodes"].size() == 3);
    CHECK(ok(c2, {{"cmd", "stack"}, {"node", 10}})["slots"].size() == 2);
    // Another mix with the same node ids: nothing of the old one's nodes is kept (node 10 has no
    // sections in it, so none; its fader is the new one's).
    Json bare = session;
    bare.erase("stacks");
    for (auto& n : bare["nodes"]) n.erase("fader");
    CHECK(c2.loadSession(bare).empty());
    CHECK(ok(c2, {{"cmd", "stack"}, {"node", 10}})["slots"].empty() && e2.fader(graph::NodeId{10}) == 0.0f);
}

// The plugins Faider knows: kept between runs, forgotten once gone (as other audio programs do),
// and carried in sessions; a session using a plugin that has gone still loads, without it.
void pluginsKept() {
    // Stand-in plugin files (listing a plugin loads nothing, so any file will do).
    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    const std::filesystem::path dir = std::filesystem::path(temp) / "faider-plugins-test";
    const std::filesystem::path scanned = dir / "VST3", elsewhere = dir / "Elsewhere";
    std::filesystem::create_directories(scanned);
    std::filesystem::create_directories(elsewhere);
    auto file = [](const std::filesystem::path& p) {
        std::ofstream(p) << "x";
        return p.string();
    };
    const std::string a = file(scanned / "A.vst3"), b = file(scanned / "B.vst3"), cFile = file(elsewhere / "C.vst3"), d = file(elsewhere / "D.vst3");
    auto info = [](const std::string& path, const char* id) { return hosts::PluginInfo{hosts::Format::Vst3, path, id, id, "Someone", "1.0", 2, 2}; };

    // Saved and loaded back; one whose file has gone since is left out.
    {
        hosts::Catalog catalog;
        for (auto [path, id] : {std::pair{a, "A"}, std::pair{b, "B"}, std::pair{cFile, "C"}, std::pair{d, "D"}}) catalog.add(info(path, id));
        const std::string list = (dir / "plugins.json").string();
        std::string why;
        CHECK(control::savePlugins(catalog, list, why) && why.empty());
        std::filesystem::remove(d);
        hosts::Catalog again;
        CHECK(control::loadPlugins(again, list) == 1);  // D: gone
        CHECK(again.size() == 3 && again.find("vst3:A") && !again.find("vst3:D"));
        CHECK(control::loadPlugins(again, (dir / "none.json").string()) == 0);  // (no list yet: nothing)
        file(elsewhere / "D.vst3");
    }

    // A whole scan of the VST3 folder finds B only: A (scanned there, not found) goes; C (elsewhere,
    // still there) stays; D (elsewhere, file gone) goes.
    {
        hosts::Catalog catalog;
        for (auto [path, id] : {std::pair{a, "A"}, std::pair{b, "B"}, std::pair{cFile, "C"}, std::pair{d, "D"}}) catalog.add(info(path, id));
        std::filesystem::remove(d);
        CHECK(control::forgetMissing(catalog, {info(b, "B")}, {scanned.string()}) == 2);
        CHECK(!catalog.find("vst3:A") && catalog.find("vst3:B") && catalog.find("vst3:C") && !catalog.find("vst3:D"));
        CHECK(catalog.size() == 2);
        // Found again later: back.
        CHECK(control::forgetMissing(catalog, {info(a, "A"), info(b, "B")}, {scanned.string()}) == 0);
        CHECK(catalog.find("vst3:A") != nullptr);
        file(elsewhere / "D.vst3");
    }

    // Sessions carry the list; a fresh controller (after a restart) gets its plugins back.
    {
        engine::Engine e(48000.0, 256);
        hosts::Catalog catalog;
        control::Controller c(e, nullptr, &catalog);
        catalog.add(info(a, "A"));
        ok(c, kGraph);
        Json s = ok(c, {{"cmd", "session"}})["session"];
        CHECK(s["plugins"].size() == 1 && s["plugins"][0]["id"] == "A" && s["plugins"][0]["format"] == "vst3");
        // A strip used a plugin that has since gone, and a built-in: it loads, without the plugin.
        s["stacks"]["10"] = Json::array({{{"modifier", "vst3:GONE"}, {"name", "Old Reverb"}}, {{"modifier", "dev.faider.gate"}}});
        engine::Engine e2(48000.0, 256);
        hosts::Catalog fresh;
        control::Controller c2(e2, nullptr, &fresh);
        CHECK(c2.loadSession(s).empty());
        CHECK(fresh.find("vst3:A") != nullptr);
        CHECK(c2.loadWarnings().size() == 1 && c2.loadWarnings()[0] == "Voice: Old Reverb");
        CHECK(e2.stack(graph::NodeId{10})->size() == 1 && std::string(e2.stack(graph::NodeId{10})->at(0).id()) == "dev.faider.gate");
        // A built-in that doesn't exist is still a broken session.
        s["stacks"]["10"] = Json::array({{{"modifier", "dev.faider.nothing"}}});
        CHECK(!c2.loadSession(s).empty());
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
// Pan, names, colours, the strips' order, loudness, and undo/redo over all of them.
void stripsAndUndo() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    const graph::NodeId voice{10}, speakers{30};

    // Pan: set, clamped, announced; a source has none.
    std::vector<Json> events;
    c.onEvent = [&](const Json& ev) { events.push_back(ev); };
    CHECK(ok(c, {{"cmd", "setPan"}, {"node", 10}, {"pan", -0.5}})["ok"] == true);
    CHECK(e.pan(voice) == -0.5f && std::any_of(events.begin(), events.end(), [](const Json& ev) { return ev["event"] == "pan"; }));
    c.onEvent = nullptr;
    CHECK(c.handle(Json{{"cmd", "setPan"}, {"node", 1}, {"pan", 0.0}})["ok"] == false);

    // MIDI: a CC on pan (0 left, 64 middle, 127 right).
    ok(c, {{"cmd", "midiMap"}, {"mapping", {{"source", {{"kind", "cc"}, {"number", 10}}}, {"target", {{"action", "pan"}, {"node", 10}}}}}});
    c.midi({"x", 0xB0, 10, 127});
    CHECK(e.pan(voice) == 1.0f);
    c.midi({"x", 0xB0, 10, 64});
    CHECK(e.pan(voice) == 0.0f);
    c.midi({"x", 0xB0, 10, 0});
    CHECK(e.pan(voice) == -1.0f);

    // Rename (a graph edit), colour, order.
    CHECK(ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "rename"}, {"id", 10}, {"name", "Host"}}}}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "apply"}, {"edits", {{{"op", "rename"}, {"id", 10}, {"name", ""}}}}})["ok"] == false);
    CHECK(ok(c, {{"cmd", "setColour"}, {"node", 10}, {"colour", "#de6fb0"}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "setColour"}, {"node", 10}, {"colour", "pink"}})["ok"] == false);
    Json g = ok(c, {{"cmd", "graph"}});
    CHECK(g["nodes"][1]["name"] == "Host" && g["nodes"][1]["colour"] == "#de6fb0" && g["nodes"][1]["pan"] == -1.0f);
    CHECK(g["order"] == Json({1, 10, 30}));
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "addNode"}, {"id", 20}, {"kind", "bus"}, {"name", "Mix"}}}}});
    CHECK(ok(c, {{"cmd", "graph"}})["order"] == Json({1, 10, 20, 30}));  // by kind until chosen
    CHECK(ok(c, {{"cmd", "setOrder"}, {"nodes", {30, 10}}})["ok"] == true);
    CHECK(ok(c, {{"cmd", "graph"}})["order"] == Json({30, 10, 1, 20}));  // the rest follow
    CHECK(c.handle(Json{{"cmd", "setOrder"}, {"nodes", {99}}})["ok"] == false);

    // Loudness: outputs only, in the meters.
    e.process(256);
    Json meters = ok(c, {{"cmd", "meters"}})["meters"];
    CHECK(meters["30"].contains("loudness") && !meters["10"].contains("loudness"));
    CHECK(ok(c, {{"cmd", "loudnessReset"}, {"node", 30}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "loudnessReset"}, {"node", 10}})["ok"] == false);

    // A session keeps pan, colour and order.
    Json session = ok(c, {{"cmd", "session"}})["session"];
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(session).empty());
        Json g2 = ok(c2, {{"cmd", "graph"}});
        CHECK(e2.pan(voice) == -1.0f && g2["nodes"][1]["colour"] == "#de6fb0" && g2["order"] == Json({30, 10, 1, 20}));
        CHECK(ok(c2, {{"cmd", "history"}})["undo"].empty());  // (a session loaded: a fresh history)
    }

    // ---- Undo and redo ----
    Json h = ok(c, {{"cmd", "history"}});
    CHECK(!h["undo"].empty() && h["redo"].empty());
    // Back through the order, the bus, the colour, the rename: each comes back as it was.
    CHECK(ok(c, {{"cmd", "undo"}})["done"] == "strip order");
    CHECK(ok(c, {{"cmd", "graph"}})["order"] == Json({1, 10, 20, 30}));
    CHECK(ok(c, {{"cmd", "undo"}})["done"] == "routing");  // the bus added
    CHECK(!e.graph().find(graph::NodeId{20}));
    CHECK(ok(c, {{"cmd", "undo"}})["done"] == "colour");
    CHECK(!ok(c, {{"cmd", "graph"}})["nodes"][1].contains("colour"));
    CHECK(ok(c, {{"cmd", "undo"}})["done"] == "routing");  // the rename
    CHECK(e.graph().find(voice)->name == "Voice");
    // ...and forward again.
    CHECK(ok(c, {{"cmd", "redo"}})["done"] == "routing");
    CHECK(e.graph().find(voice)->name == "Host");
    CHECK(ok(c, {{"cmd", "redo"}})["done"] == "colour");
    CHECK(ok(c, {{"cmd", "graph"}})["nodes"][1]["colour"] == "#de6fb0");

    // A fader dragged (many moves quickly) is one step.
    for (int i = 1; i <= 20; ++i) ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -static_cast<double>(i)}});
    CHECK(e.fader(voice) == -20.0f);
    CHECK(ok(c, {{"cmd", "history"}})["undo"][0] == "fader");
    ok(c, {{"cmd", "undo"}});
    CHECK(e.fader(voice) == 0.0f);
    ok(c, {{"cmd", "redo"}});
    CHECK(e.fader(voice) == -20.0f);
    // A new change clears what could be redone.
    ok(c, {{"cmd", "undo"}});
    ok(c, {{"cmd", "setMute"}, {"node", 30}, {"muted", true}});
    CHECK(ok(c, {{"cmd", "history"}})["redo"].empty());
    CHECK(c.handle(Json{{"cmd", "redo"}})["ok"] == false);
    ok(c, {{"cmd", "undo"}});
    CHECK(!e.muted(speakers));

    // Sections: a stack set, a parameter, a section switched out; each undone.
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gain"}, {"params", {{"0", -6.0}}}}}}});
    ok(c, {{"cmd", "setParam"}, {"node", 10}, {"slot", 0}, {"param", 0}, {"value", 4.0}});
    e.process(256);
    ok(c, {{"cmd", "setBypassed"}, {"node", 10}, {"slot", 0}, {"bypassed", true}});
    e.process(256);
    ok(c, {{"cmd", "undo"}});
    e.process(256);
    CHECK(!e.stack(voice)->at(0).bypassed.load());
    ok(c, {{"cmd", "undo"}});
    e.process(256);
    CHECK(std::fabs(e.stack(voice)->at(0).param(0) + 6.0f) < 1e-4f);
    ok(c, {{"cmd", "undo"}});
    CHECK(e.stack(voice)->size() == 0);
    ok(c, {{"cmd", "redo"}});
    CHECK(e.stack(voice)->size() == 1);

    // A node removed with everything on it: undo brings back its routes, stack, fader, pan,
    // mute and colour.
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -9.0}});
    ok(c, {{"cmd", "setPan"}, {"node", 10}, {"pan", 0.5}});
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 10}}}}});
    CHECK(!e.graph().find(voice) && e.graph().edges().empty());
    CHECK(ok(c, {{"cmd", "undo"}})["done"] == "routing");
    CHECK(e.graph().find(voice) && e.graph().hasEdge(graph::NodeId{1}, voice) && e.graph().hasEdge(voice, speakers));
    CHECK(e.stack(voice)->size() == 1 && e.fader(voice) == -9.0f && e.pan(voice) == 0.5f);
    CHECK(ok(c, {{"cmd", "graph"}})["nodes"].back()["colour"] == "#de6fb0");
    ok(c, {{"cmd", "redo"}});
    CHECK(!e.graph().find(voice));
    ok(c, {{"cmd", "undo"}});

    // Undone all the way: back to before the graph was built (an empty graph); nothing left to undo.
    int steps = 0;
    while (c.handle(Json{{"cmd", "undo"}})["ok"] == true) ++steps;
    CHECK(steps > 0 && e.graph().nodes().empty());
    CHECK(c.handle(Json{{"cmd", "undo"}})["error"] == "nothing to undo");
    // And all the way forward again: to the last thing redone (the voice removed, the rest there).
    while (c.handle(Json{{"cmd", "redo"}})["ok"] == true) {
    }
    CHECK(!e.graph().find(voice) && e.graph().find(speakers) && e.graph().find(graph::NodeId{1}));
}

// Hotkeys: what each does, checked when set; pressing and letting go; kept in sessions; a strip
// removed takes its hotkeys with it.
void hotkeys() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    const graph::NodeId voice{10};
    CHECK(ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "ctrl + alt + T"}, {"action", "talk"}, {"node", 10}}}})["index"] == 0);
    ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "ctrl + alt + M"}, {"action", "mute"}, {"node", 10}}}});
    ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "ctrl + alt + O"}, {"action", "overlay"}}}});
    CHECK(c.handle(Json{{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F9"}, {"action", "explode"}}}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F9"}, {"action", "talk"}, {"node", 1}}}})["ok"] == false);  // (a source)
    CHECK(c.handle(Json{{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F9"}, {"action", "talk"}, {"node", 77}}}})["ok"] == false);
    CHECK(ok(c, {{"cmd", "hotkeys"}})["hotkeys"].size() == 3);
    CHECK(ok(c, {{"cmd", "meters"}})["meters"]["1"].contains("level"));  // (a source's level too)
    // Hold to talk: on while held, off again when let go.
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", true}});
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 0}});
    CHECK(!e.muted(voice));
    ok(c, {{"cmd", "hotkeyRelease"}, {"index", 0}});
    CHECK(e.muted(voice));
    // Mute: each press flips it; letting go does nothing.
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 1}});
    ok(c, {{"cmd", "hotkeyRelease"}, {"index", 1}});
    CHECK(!e.muted(voice));
    // The console's own (overlay): announced for it.
    std::vector<Json> events;
    c.onEvent = [&](const Json& ev) { events.push_back(ev); };
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 2}});
    CHECK(!events.empty() && events.back()["event"] == "hotkey" && events.back()["action"] == "overlay");
    c.onEvent = nullptr;
    // Kept in a session.
    Json s = ok(c, {{"cmd", "session"}})["session"];
    CHECK(s["hotkeys"].size() == 3 && s["hotkeys"][0]["key"] == "ctrl + alt + T");
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(s).empty());
        CHECK(ok(c2, {{"cmd", "hotkeys"}})["hotkeys"].size() == 3);
    }
    // Talk held while the hotkeys change: let go first, so the mic is muted again (not left live).
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", true}});
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 0}});
    CHECK(!e.muted(voice));
    ok(c, {{"cmd", "hotkeySet"}, {"index", 1}, {"hotkey", {{"key", "ctrl + alt + N"}, {"action", "mute"}, {"node", 10}}}});
    CHECK(e.muted(voice));
    // And held while its strip is removed: let go too (nothing held is left behind).
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 0}});
    CHECK(!e.muted(voice));
    // The voice removed: its two hotkeys go; the overlay's stays.
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 10}}}}});
    const Json left = ok(c, {{"cmd", "hotkeys"}})["hotkeys"];
    CHECK(left.size() == 1 && left[0]["action"] == "overlay");
    // Undone: the voice comes back with its hotkeys; redone: they go again.
    ok(c, {{"cmd", "undo"}});
    CHECK(ok(c, {{"cmd", "hotkeys"}})["hotkeys"].size() == 3);
    ok(c, {{"cmd", "redo"}});
    CHECK(ok(c, {{"cmd", "hotkeys"}})["hotkeys"].size() == 1);
    CHECK(c.handle(Json{{"cmd", "hotkeyRemove"}, {"index", 5}})["ok"] == false);
    CHECK(ok(c, {{"cmd", "hotkeyRemove"}, {"index", 0}})["ok"] == true);
}
// Hotkeys and MIDI on solo, recording, tapes, scenes, mix levels and undo; a tape's settings kept.
void moreActions() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "addNode"}, {"id", 2}, {"kind", "source"}, {"name", "Tape"}, {"device", "tape"}}}}});
    auto add = [&](const Json& h) { return ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", h}})["index"].get<int>(); };
    auto press = [&](int i) {
        CHECK(ok(c, {{"cmd", "hotkeyPress"}, {"index", i}})["ok"] == true);
        ok(c, {{"cmd", "hotkeyRelease"}, {"index", i}});
    };
    auto solo = [&] {
        const Json graph = ok(c, {{"cmd", "graph"}});
        for (const Json& n : graph["nodes"])
            if (n["id"] == 10) return n.value("solo", false);
        return false;
    };
    auto playing = [&] { return ok(c, {{"cmd", "tape"}, {"node", 2}})["playing"] == true; };
    press(add({{"key", "F1"}, {"action", "solo"}, {"node", 10}}));
    CHECK(solo());
    const int tape = add({{"key", "F2"}, {"action", "tape"}, {"node", 2}});
    press(tape);
    CHECK(playing());
    press(tape);
    CHECK(!playing());
    press(add({{"key", "F3"}, {"action", "tapeNext"}, {"node", 2}}));
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -6}});
    press(add({{"key", "F4"}, {"action", "undo"}}));
    CHECK(e.fader(graph::NodeId{10}) == 0.0f);
    press(add({{"key", "F5"}, {"action", "redo"}}));
    CHECK(e.fader(graph::NodeId{10}) == -6.0f);
    CHECK(c.handle(Json{{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F6"}, {"action", "solo"}, {"node", 30}}}})["ok"] == false);  // (an output)
    CHECK(c.handle(Json{{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F6"}, {"action", "tape"}, {"node", 1}}}})["ok"] == false);   // (not a tape)

    // Recording, on and off, never over a file that's there.
    const auto folder = std::filesystem::temp_directory_path() / "faider-hotkey-record";
    std::filesystem::remove_all(folder);
    c.setRecordFolder(folder.string());
    c.setRecordName("{strip}");
    const int record = add({{"key", "F7"}, {"action", "record"}, {"node", 10}});
    press(record);
    CHECK(ok(c, {{"cmd", "recordings"}})["recordings"].size() == 1);
    press(record);
    CHECK(ok(c, {{"cmd", "recordings"}})["recordings"].empty() && std::filesystem::exists(folder / "Voice.wav"));
    const int all = add({{"key", "F8"}, {"action", "recordAll"}});
    press(all);
    CHECK(ok(c, {{"cmd", "recordings"}})["recordings"].size() == 2);
    press(all);
    CHECK(ok(c, {{"cmd", "recordings"}})["recordings"].empty() && std::filesystem::exists(folder / "Voice (2).wav"));
    std::filesystem::remove_all(folder);

    // MIDI: a CC button acts as it gets to its upper half, once.
    auto map = [&](int number, const Json& target) {
        CHECK(ok(c, {{"cmd", "midiMap"}, {"mapping", {{"source", {{"kind", "cc"}, {"number", number}}}, {"target", target}}}})["ok"] == true);
    };
    auto cc = [&](uint8_t number, uint8_t value) { c.midi(control::MidiMessage{"Pad", 0xB0, number, value}); };
    map(1, {{"action", "tape"}, {"node", 2}});
    cc(1, 127), cc(1, 120);
    CHECK(playing());
    cc(1, 0), cc(1, 127);
    CHECK(!playing());
    map(2, {{"action", "solo"}, {"node", 10}});
    cc(2, 0);
    CHECK(!solo());
    map(3, {{"action", "send"}, {"node", 10}, {"param", 30}});
    cc(3, 0);
    CHECK(e.send(graph::NodeId{10}, graph::NodeId{30}) == engine::kFaderMin);
    ok(c, {{"cmd", "sceneSave"}, {"name", "Low"}});
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", 0}});
    map(4, {{"action", "scene"}, {"scene", "Low"}});
    cc(4, 127);
    CHECK(e.fader(graph::NodeId{10}) == -6.0f);
    // How long a scene takes, unless its recall says.
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", 0}});
    c.setSceneGlide(30.0);
    ok(c, {{"cmd", "sceneRecall"}, {"name", "Low"}});
    CHECK(e.fader(graph::NodeId{10}) > -6.0f);
    ok(c, {{"cmd", "sceneRecall"}, {"name", "Low"}, {"glide", 0}});
    CHECK(e.fader(graph::NodeId{10}) == -6.0f);

    // A tape's settings: checked, and kept with the mix; so is all of the above.
    CHECK(c.handle(Json{{"cmd", "tapeOptions"}, {"node", 2}, {"up", 11}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "tapeGo"}, {"node", 2}, {"item", 0}})["ok"] == false);
    ok(c, {{"cmd", "tapeOptions"}, {"node", 2}, {"up", 2.5}, {"loop", true}});
    const Json s = ok(c, {{"cmd", "session"}})["session"];
    engine::Engine e2(48000.0, 256);
    control::Controller c2(e2);
    CHECK(c2.loadSession(s).empty());
    const Json options = ok(c2, {{"cmd", "tape"}, {"node", 2}})["options"];
    CHECK(options["up"] == 2.5 && options["down"] == 0.8 && options["loop"] == true);
    CHECK(ok(c2, {{"cmd", "hotkeys"}})["hotkeys"].size() == 7 && ok(c2, {{"cmd", "midiMappings"}})["mappings"].size() == 4);
    // The mix a level goes to, removed: that mapping goes; the scene's (no strip's) stays.
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 30}}}}});
    CHECK(ok(c, {{"cmd", "midiMappings"}})["mappings"].size() == 3);
}

// Ducking: the target down while the key sounds (its fader untouched), back once the key is quiet;
// checked; kept in sessions; gone with a node.
void ducking() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "apply"},
           {"edits",
            {{{"op", "addNode"}, {"id", 2}, {"kind", "source"}, {"name", "Music"}},
             {{"op", "addNode"}, {"id", 20}, {"kind", "channel"}, {"name", "Music"}},
             {{"op", "connect"}, {"from", 2}, {"to", 20}},
             {{"op", "connect"}, {"from", 20}, {"to", 30}}}}});
    struct Level : engine::SourcePort {
        float v = 0.5f;
        void read(float* const* ch, uint32_t channels, uint32_t frames) noexcept override {
            for (uint32_t k = 0; k < channels; ++k) std::fill_n(ch[k], frames, v);
        }
    };
    auto mic = std::make_shared<Level>();
    e.attachSource(graph::NodeId{1}, mic);
    CHECK(c.handle(Json{{"cmd", "duckAdd"}, {"duck", {{"key", 10}, {"target", 1}}}})["ok"] == false);   // (a source)
    CHECK(c.handle(Json{{"cmd", "duckAdd"}, {"duck", {{"key", 10}, {"target", 10}}}})["ok"] == false);  // (itself)
    CHECK(c.handle(Json{{"cmd", "duckAdd"}, {"duck", {{"key", 10}, {"target", 20}, {"db", 5}}}})["ok"] == false);
    ok(c, {{"cmd", "duckAdd"}, {"duck", {{"key", 10}, {"target", 20}, {"db", -12}, {"hold", 0}, {"release", 0}}}});
    const graph::NodeId music{20};
    e.process(256);
    c.tick();
    CHECK(e.duck(music) == -12.0f && e.fader(music) == 0.0f);
    mic->v = 0.0f;
    for (int i = 0; i < 400; ++i) e.process(256);  // (about 2 s: the voice falls under -40 dB)
    c.tick();
    CHECK(e.duck(music) == 0.0f);
    const Json s = ok(c, {{"cmd", "session"}})["session"];
    CHECK(s["ducks"].size() == 1 && s["ducks"][0]["db"] == -12.0f);
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(s).empty() && ok(c2, {{"cmd", "ducks"}})["ducks"].size() == 1);
    }
    mic->v = 0.5f;
    e.process(256);
    c.tick();
    CHECK(e.duck(music) == -12.0f);
    // Changed as it is: deeper at once; a threshold over the voice lets go; an attack takes its time.
    auto set = [&](const Json& more) {
        Json d = {{"key", 10}, {"target", 20}, {"db", -18}, {"hold", 0}, {"release", 0}};
        d.update(more);
        ok(c, {{"cmd", "duckSet"}, {"index", 0}, {"duck", d}});
    };
    set(Json::object());
    CHECK(e.duck(music) == -18.0f);
    set({{"threshold", 0}});
    CHECK(e.duck(music) == 0.0f);
    set({{"attack", 2}});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    c.tick();
    CHECK(e.duck(music) < 0.0f && e.duck(music) > -9.0f);
    CHECK(c.handle(Json{{"cmd", "duckSet"}, {"index", 0}, {"duck", {{"key", 10}, {"target", 30}}}})["ok"] == false);
    ok(c, {{"cmd", "duckRemove"}, {"index", 0}});
    CHECK(e.duck(music) == 0.0f && ok(c, {{"cmd", "ducks"}})["ducks"].empty());
    ok(c, {{"cmd", "duckAdd"}, {"duck", {{"key", 10}, {"target", 20}, {"db", -12}, {"hold", 0}, {"release", 0}}}});
    e.process(256);
    c.tick();
    CHECK(e.duck(music) == -12.0f);
    // A MIDI control on the voice: it goes with it (a new node given its id later isn't driven by it).
    ok(c, {{"cmd", "midiMap"}, {"mapping", {{"source", {{"kind", "cc"}, {"number", 30}}}, {"target", {{"action", "fader"}, {"node", 10}}}}}});
    // The key removed while it's ducking: the duck goes, and the music comes back up.
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 10}}}}});
    CHECK(ok(c, {{"cmd", "ducks"}})["ducks"].empty() && e.duck(music) == 0.0f);
    CHECK(ok(c, {{"cmd", "midiMappings"}})["mappings"].empty());
    // A mix with a malformed part still loads, without that part, and says so.
    Json bad = ok(c, {{"cmd", "session"}})["session"];
    bad["rateSync"] = Json::array({1, 2});
    bad["autoDevices"] = "yes";
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(bad).empty() && !c2.loadWarnings().empty());
        CHECK(ok(c2, {{"cmd", "graph"}})["nodes"].size() == bad["nodes"].size());
    }
}
// Solo: the others cut but what feeds or is fed by the soloed (outputs never); not kept. Switching
// off and spacers: kept, undoable.
void soloAndStrips() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "apply"},
           {"edits",
            {{{"op", "addNode"}, {"id", 2}, {"kind", "source"}, {"name", "Music"}},
             {{"op", "addNode"}, {"id", 20}, {"kind", "channel"}, {"name", "Music"}},
             {{"op", "addNode"}, {"id", 40}, {"kind", "bus"}, {"name", "Stream"}},
             {{"op", "connect"}, {"from", 2}, {"to", 20}},
             {{"op", "connect"}, {"from", 20}, {"to", 30}},
             {{"op", "connect"}, {"from", 10}, {"to", 40}},
             {{"op", "connect"}, {"from", 40}, {"to", 30}}}}});
    const graph::NodeId voice{10}, music{20}, stream{40}, speakers{30};
    CHECK(c.handle(Json{{"cmd", "setSolo"}, {"node", 1}, {"solo", true}})["ok"] == false);   // (a source)
    CHECK(c.handle(Json{{"cmd", "setSolo"}, {"node", 30}, {"solo", true}})["ok"] == false);  // (an output)
    ok(c, {{"cmd", "setSolo"}, {"node", 10}, {"solo", true}});
    CHECK(!e.soloCut(voice) && e.soloCut(music) && !e.soloCut(stream) && !e.soloCut(speakers) && !e.muted(music));
    ok(c, {{"cmd", "setSolo"}, {"node", 10}, {"solo", false}});
    ok(c, {{"cmd", "setSolo"}, {"node", 40}, {"solo", true}});
    CHECK(!e.soloCut(voice) && e.soloCut(music) && !e.soloCut(stream));  // (the voice feeds the soloed bus)
    // Switched off, a spacer: undoable, kept; solo isn't.
    ok(c, {{"cmd", "setActive"}, {"node", 20}, {"active", false}});
    ok(c, {{"cmd", "setSpacer"}, {"node", 20}, {"spacer", true}});
    CHECK(!e.active(music));
    const Json s = ok(c, {{"cmd", "session"}})["session"];
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(s).empty());
        CHECK(!e2.active(music) && !e2.soloCut(music));
        bool spacer = false;
        const Json graph2 = ok(c2, {{"cmd", "graph"}});  // (kept: a member of a temporary in a range-for dangles)
        for (const Json& n : graph2["nodes"])
            if (n["id"] == 20) spacer = n.value("spacer", false);
        CHECK(spacer);
    }
    ok(c, {{"cmd", "undo"}});
    ok(c, {{"cmd", "undo"}});
    CHECK(e.active(music));
    // Removing the soloed bus: nothing's soloed, nothing's cut.
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 40}}}}});
    CHECK(!e.soloCut(music) && !e.soloCut(voice));
}
void midi() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gate"}}, {{"modifier", "dev.faider.gain"}}}}});
    auto cc = [](int channel, int number, int value) {
        return control::MidiMessage{"Pad", static_cast<uint8_t>(0xB0 | (channel - 1)), static_cast<uint8_t>(number), static_cast<uint8_t>(value)};
    };
    auto note = [](int number) { return control::MidiMessage{"Pad", 0x90, static_cast<uint8_t>(number), 100}; };

    // A mapping by command: CC 7 on channel 1 -> the voice's fader.
    CHECK(ok(c, {{"cmd", "midiMap"}, {"mapping", {{"source", {{"channel", 1}, {"kind", "cc"}, {"number", 7}}},
                                                  {"target", {{"action", "fader"}, {"node", 10}}}}}})["index"] == 0);
    c.midi(cc(1, 7, 127));
    CHECK(e.fader(graph::NodeId{10}) == 12.0f);
    c.midi(cc(1, 7, 0));
    CHECK(e.fader(graph::NodeId{10}) == engine::kFaderMin);
    c.midi(cc(2, 7, 127));  // another channel: not this mapping
    CHECK(e.fader(graph::NodeId{10}) == engine::kFaderMin);
    CHECK(std::fabs(control::faderDbFor(106)) < 0.2f);

    // Learning: choose the target, move a control.
    CHECK(ok(c, {{"cmd", "midiLearn"}, {"target", {{"action", "mute"}, {"node", 30}}}})["ok"] == true);
    CHECK(c.learning());
    c.midi(control::MidiMessage{"Pad", 0x80, 36, 0});  // a note's release teaches nothing
    CHECK(c.learning());
    c.midi(note(36));
    CHECK(!c.learning());
    CHECK(!e.muted(graph::NodeId{30}));  // (the learning press doesn't act)
    c.midi(note(36));
    CHECK(e.muted(graph::NodeId{30}));  // a note toggles
    c.midi(note(36));
    CHECK(!e.muted(graph::NodeId{30}));

    // Cancelled: nothing learnt. One thing has one control: learning another moves it there.
    ok(c, {{"cmd", "midiLearn"}, {"target", {{"action", "mute"}, {"node", 30}}}});
    ok(c, {{"cmd", "midiCancelLearn"}});
    CHECK(!c.learning());
    c.midi(note(40));
    CHECK(ok(c, {{"cmd", "midiMappings"}})["mappings"].size() == 2);
    CHECK(ok(c, {{"cmd", "midiMappings"}})["last"]["number"] == 40);
    ok(c, {{"cmd", "midiLearn"}, {"target", {{"action", "mute"}, {"node", 30}}}});
    c.midi(note(40));
    Json learnt = ok(c, {{"cmd", "midiMappings"}});
    CHECK(learnt["mappings"].size() == 2 && learnt["mappings"][1]["source"]["number"] == 40);
    CHECK(learnt["mappings"][1]["moved"] == true);  // (its control just moved)
    c.midi(note(36));
    CHECK(!e.muted(graph::NodeId{30}));  // the old control does nothing now
    c.midi(note(40));
    CHECK(e.muted(graph::NodeId{30}));
    c.midi(note(40));
    // And one control drives one thing: learnt for another target, it leaves the first.
    ok(c, {{"cmd", "midiLearn"}, {"target", {{"action", "pan"}, {"node", 30}}}});
    c.midi(note(40));
    learnt = ok(c, {{"cmd", "midiMappings"}});
    CHECK(learnt["mappings"].size() == 2 && learnt["mappings"][1]["target"]["action"] == "pan");
    ok(c, {{"cmd", "midiUnmap"}, {"index", 1}});
    ok(c, {{"cmd", "midiLearn"}, {"target", {{"action", "mute"}, {"node", 30}}}});
    c.midi(note(36));  // (back as it was, for what follows)
    CHECK(ok(c, {{"cmd", "midiMappings"}})["mappings"].size() == 2);

    // A parameter across its range, and a section in and out.
    ok(c, {{"cmd", "midiMap"}, {"mapping", {{"source", {{"kind", "cc"}, {"number", 20}}},
                                             {"target", {{"action", "param"}, {"node", 10}, {"slot", 1}, {"param", 0}}}}}});
    c.midi(cc(5, 20, 127));  // (channel 0 in the mapping: any channel)
    e.process(256);
    CHECK(e.stack(graph::NodeId{10})->at(1).param(0) == 24.0f);
    ok(c, {{"cmd", "midiMap"}, {"mapping", {{"source", {{"kind", "cc"}, {"number", 21}, {"device", "Other"}}},
                                             {"target", {{"action", "bypass"}, {"node", 10}, {"slot", 0}}}}}});
    c.midi(cc(1, 21, 127));  // from "Pad": the mapping is for "Other"
    e.process(256);
    CHECK(!e.stack(graph::NodeId{10})->at(0).bypassed.load());
    c.midi(control::MidiMessage{"Other", 0xB0, 21, 127});
    e.process(256);
    CHECK(e.stack(graph::NodeId{10})->at(0).bypassed.load());

    // Refused: a bad mapping; listed; removed; and kept in the session.
    CHECK(c.handle(Json{{"cmd", "midiMap"}, {"mapping", {{"source", {{"number", 300}}}, {"target", {{"action", "fader"}, {"node", 10}}}}}})["ok"] ==
          false);
    CHECK(c.handle(Json{{"cmd", "midiMap"}, {"mapping", {{"source", {{"number", 1}}}, {"target", {{"action", "explode"}, {"node", 10}}}}}})["ok"] ==
          false);
    CHECK(c.handle(Json{{"cmd", "midiLearn"}, {"target", {{"action", "fader"}, {"node", 77}}}})["error"] == "no such node");
    Json list = ok(c, {{"cmd", "midiMappings"}});
    CHECK(list["mappings"].size() == 4);
    engine::Engine e2(48000.0, 256);
    control::Controller c2(e2);
    CHECK(c2.loadSession(c.session()).empty());
    CHECK(ok(c2, {{"cmd", "midiMappings"}})["mappings"].size() == 4);
    CHECK(ok(c, {{"cmd", "midiUnmap"}, {"index", 0}})["ok"] == true);
    CHECK(ok(c, {{"cmd", "midiMappings"}})["mappings"].size() == 3);
    CHECK(ok(c, {{"cmd", "midiClear"}})["ok"] == true);
    CHECK(ok(c, {{"cmd", "midiMappings"}})["mappings"].empty());
}

void events() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    std::vector<Json> seen;
    c.onEvent = [&](const Json& ev) { seen.push_back(ev); };
    ok(c, kGraph);
    CHECK(!seen.empty() && seen.back()["event"] == "graph");
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -3.0}});
    CHECK(seen.back() == Json({{"event", "fader"}, {"node", 10}, {"db", -3.0}}));
    c.handle(Json{{"cmd", "setFader"}, {"node", 1}, {"db", 0.0}});  // refused: no event
    CHECK(seen.back()["event"] == "fader" && seen.back()["node"] == 10);

}

void scenes() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gain"}}, {{"modifier", "dev.faider.denoise"}}}}});
    // "Talk": voice at 0 dB, gain +6, spectral; speakers unmuted.
    ok(c, {{"cmd", "setParam"}, {"node", 10}, {"slot", 0}, {"param", 0}, {"value", 6.0}});
    ok(c, {{"cmd", "setParam"}, {"node", 10}, {"slot", 1}, {"param", 1}, {"value", 1.0}});
    e.process(256);
    CHECK(ok(c, {{"cmd", "sceneSave"}, {"name", "Talk"}})["ok"] == true);
    // "Quiet": voice down 20, gain 0, neural, speakers muted, the gain section out.
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -20.0}});
    ok(c, {{"cmd", "setMute"}, {"node", 30}, {"muted", true}});
    ok(c, {{"cmd", "setParam"}, {"node", 10}, {"slot", 0}, {"param", 0}, {"value", 0.0}});
    ok(c, {{"cmd", "setParam"}, {"node", 10}, {"slot", 1}, {"param", 1}, {"value", 0.0}});
    ok(c, {{"cmd", "setBypassed"}, {"node", 10}, {"slot", 0}, {"bypassed", true}});
    e.process(256);
    ok(c, {{"cmd", "sceneSave"}, {"name", "Quiet"}});
    CHECK(ok(c, {{"cmd", "scenes"}})["scenes"] == Json({"Quiet", "Talk"}));

    // At once.
    ok(c, {{"cmd", "sceneRecall"}, {"name", "Talk"}});
    e.process(256);
    auto st = e.stack(graph::NodeId{10});
    CHECK(e.fader(graph::NodeId{10}) == 0.0f && !e.muted(graph::NodeId{30}));
    CHECK(st->at(0).param(0) == 6.0f && !st->at(0).bypassed.load() && st->at(1).param(1) == 1.0f);

    // A glide: the choice and the mute switch now; the fader and the gain move over 0.4 s.
    ok(c, {{"cmd", "sceneRecall"}, {"name", "Quiet"}, {"glide", 0.4}});
    e.process(256);
    CHECK(e.muted(graph::NodeId{30}) && st->at(1).param(1) == 0.0f && st->at(0).bypassed.load());
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    c.tick();
    e.process(256);
    const float halfway = e.fader(graph::NodeId{10});
    std::printf("glide halfway: fader %.1f dB, gain %.2f dB\n", halfway, st->at(0).param(0));
    CHECK(halfway < -3.0f && halfway > -17.0f);
    CHECK(st->at(0).param(0) > 0.5f && st->at(0).param(0) < 5.5f);
    CHECK(ok(c, {{"cmd", "scenes"}})["gliding"] == true);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    c.tick();
    e.process(256);
    CHECK(e.fader(graph::NodeId{10}) == -20.0f && st->at(0).param(0) == 0.0f);
    CHECK(ok(c, {{"cmd", "scenes"}})["gliding"] == false);

    // A section replaced since: left alone. Refusals. Kept in the session.
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.eq"}}}}});
    ok(c, {{"cmd", "sceneRecall"}, {"name", "Talk"}});
    e.process(256);
    CHECK(std::string(e.stack(graph::NodeId{10})->at(0).id()) == "dev.faider.eq" && e.stack(graph::NodeId{10})->at(0).param(0) == 0.0f);
    CHECK(c.handle(Json{{"cmd", "sceneRecall"}, {"name", "Nope"}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "sceneRecall"}, {"name", "Talk"}, {"glide", -1}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "sceneSave"}, {"name", ""}})["ok"] == false);
    engine::Engine e2(48000.0, 256);
    control::Controller c2(e2);
    CHECK(c2.loadSession(c.session()).empty());
    CHECK(ok(c2, {{"cmd", "scenes"}})["scenes"].size() == 2);
    CHECK(ok(c, {{"cmd", "sceneDelete"}, {"name", "Quiet"}})["ok"] == true);
}

void recording() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    struct Constant : engine::SourcePort {
        void read(float* const* ch, uint32_t channels, uint32_t frames) noexcept override {
            for (uint32_t c = 0; c < channels; ++c) std::fill_n(ch[c], frames, 0.25f);
        }
    };
    e.attachSource(graph::NodeId{1}, std::make_shared<Constant>());  // (a mono mic into a stereo channel: both sides 0.25)
    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    const std::string path = std::string(temp) + "faider-record-test.wav";
    CHECK(ok(c, {{"cmd", "record"}, {"node", 10}, {"path", path}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "record"}, {"node", 10}, {"path", path}})["error"] == "already recording that");
    CHECK(c.handle(Json{{"cmd", "record"}, {"node", 10}, {"path", "Z:\\no\\such\\folder\\x.wav"}})["ok"] == false);
    for (int i = 0; i < 10; ++i) e.process(256);
    CHECK(ok(c, {{"cmd", "recordings"}})["recordings"].size() == 1);
    Json stopped = ok(c, {{"cmd", "recordStop"}, {"node", 10}});
    CHECK(std::fabs(stopped["seconds"].get<double>() - 2560.0 / 48000.0) < 1e-9 && stopped["dropped"] == 0);
    e.process(256);  // (an old program may still hold the recorder: its write is ignored)
    CHECK(c.handle(Json{{"cmd", "recordStop"}, {"node", 10}})["ok"] == false);

    // The file: a float WAV header and the samples.
    std::FILE* f = nullptr;
    fopen_s(&f, path.c_str(), "rb");
    CHECK(f != nullptr);
    if (!f) return;
    std::vector<uint8_t> bytes;
    for (int ch; (ch = std::fgetc(f)) != EOF;) bytes.push_back(static_cast<uint8_t>(ch));
    std::fclose(f);
    auto u32 = [&](size_t at) { uint32_t v; std::memcpy(&v, &bytes[at], 4); return v; };
    auto u16 = [&](size_t at) { uint16_t v; std::memcpy(&v, &bytes[at], 2); return v; };
    CHECK(bytes.size() == 58 + 2560 * 8);
    CHECK(std::memcmp(bytes.data(), "RIFF", 4) == 0 && std::memcmp(&bytes[8], "WAVEfmt ", 8) == 0);
    CHECK(u32(4) == bytes.size() - 8 && u16(20) == 3 && u16(22) == 2 && u32(24) == 48000 && u16(34) == 32);
    CHECK(std::memcmp(&bytes[50], "data", 4) == 0 && u32(54) == 2560 * 8);
    float first, last;
    std::memcpy(&first, &bytes[58], 4);
    std::memcpy(&last, &bytes[bytes.size() - 4], 4);
    CHECK(first == 0.25f && last == 0.25f);
    std::remove(path.c_str());

    // Record all: every channel, bus and output to the record folder at once; stopping all hands
    // each finished file to onRecorded.
    std::string folder(temp);
    folder.pop_back();  // (no trailing backslash)
    c.setRecordFolder(folder);
    std::vector<std::string> finished;
    c.onRecorded = [&](uint32_t, const std::string& p) { finished.push_back(p); };
    size_t strips = 0;
    for (const auto& n : e.graph().nodes()) strips += n.kind != graph::NodeKind::Source;
    const Json all = ok(c, {{"cmd", "recordAll"}});
    CHECK(all["nodes"].size() == strips && strips >= 2);
    CHECK(ok(c, {{"cmd", "recordAll"}})["nodes"].empty());  // (all recording already)
    for (int i = 0; i < 4; ++i) e.process(256);
    CHECK(ok(c, {{"cmd", "recordAllStop"}})["nodes"].size() == strips);
    CHECK(finished.size() == strips && ok(c, {{"cmd", "recordings"}})["recordings"].empty());
    for (const auto& p : finished) {
        CHECK(GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES);
        std::remove(p.c_str());
    }
    c.onRecorded = nullptr;
    // Instant replay: the last 5 s of a strip kept while a recording runs on it too (two taps);
    // after 8 s, saving writes exactly 5 s; it's in the session and armed again from it.
    CHECK(c.handle(Json{{"cmd", "replaySave"}})["ok"] == false);  // (not on)
    CHECK(c.handle(Json{{"cmd", "replayArm"}, {"node", 10}, {"seconds", 2}})["ok"] == false);
    ok(c, {{"cmd", "replayArm"}, {"node", 10}, {"seconds", 5}});
    const std::string both = std::string(temp) + "faider-record-both.wav";
    ok(c, {{"cmd", "record"}, {"node", 10}, {"path", both}});
    for (int i = 0; i < 1500; ++i) e.process(256);  // (8 s)
    Json replay = ok(c, {{"cmd", "replay"}});
    CHECK(replay["armed"] == true && replay["node"] == 10 && replay["filled"] == 5.0);
    std::vector<std::string> saved;
    c.onRecorded = [&](uint32_t, const std::string& p) { saved.push_back(p); };
    const Json r5 = ok(c, {{"cmd", "replaySave"}});
    CHECK(r5["seconds"] == 5.0 && saved.size() == 1 && saved[0] == r5["path"].get<std::string>());
    {  // (faster than real time here: what the disk thread missed is counted as dropped)
        const Json st = ok(c, {{"cmd", "recordStop"}, {"node", 10}});
        CHECK(std::fabs(st["seconds"].get<double>() + st["dropped"].get<double>() / 48000.0 - 8.0) < 0.01);
    }
    {
        std::FILE* rf = nullptr;
        fopen_s(&rf, r5["path"].get<std::string>().c_str(), "rb");
        CHECK(rf != nullptr);
        if (rf) {
            std::fseek(rf, 0, SEEK_END);
            CHECK(std::ftell(rf) == 58 + 5 * 48000 * 8);
            std::fseek(rf, 58, SEEK_SET);
            float v = 0.0f;
            std::fread(&v, 4, 1, rf);
            std::fclose(rf);
            CHECK(v == 0.25f);
        }
    }
    std::remove(r5["path"].get<std::string>().c_str());
    std::remove(both.c_str());
    c.onRecorded = nullptr;
    const Json withReplay = c.session();
    CHECK(withReplay["replay"]["node"] == 10 && withReplay["replay"]["seconds"] == 5.0);
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(withReplay).empty());
        const Json again = ok(c2, {{"cmd", "replay"}});
        CHECK(again["armed"] == true && again["node"] == 10 && again["filled"] == 0.0);
    }
    ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "ctrl + F9"}, {"action", "replay"}}}});
    ok(c, {{"cmd", "replayDisarm"}});
    CHECK(ok(c, {{"cmd", "replay"}})["armed"] == false && c.handle(Json{{"cmd", "replaySave"}})["ok"] == false);
}

// Devices kept at the clock's rate: one or all, the nearest format at that rate, again when one
// changes or comes back, once-only reports of one that can't, and kept in the session.
struct RateDevices : devices::DeviceBackend {
    std::vector<devices::DeviceInfo> devices{{"{a}", "Headset", devices::Flow::Render, true, true},
                                             {"{b}", "Mic", devices::Flow::Capture, true, true},
                                             {"{c}", "Old", devices::Flow::Render, true, true}};
    std::map<std::string, devices::DeviceFormat> now{{"{a}", {44100, 16, 2, false}}, {"{b}", {44100, 24, 1, false}}, {"{c}", {44100, 16, 2, false}}};
    std::vector<devices::DeviceInfo> list() const override { return devices; }
    std::optional<devices::DeviceState> state(const std::string&) const override { return devices::DeviceState{}; }
    bool setVolume(const std::string&, float) override { return true; }
    bool setMuted(const std::string&, bool) override { return true; }
    bool setDefault(const std::string&, devices::Role) override { return true; }
    std::optional<devices::DeviceFormat> format(const std::string& id) const override { return now.at(id); }
    std::vector<devices::DeviceFormat> formats(const std::string& id) const override {
        if (id == "{c}") return {{44100, 16, 2, false}};  // (an old device: 44.1 kHz only)
        return {{44100, 16, 2, false}, {48000, 16, 2, false}, {48000, 24, 2, false}, {48000, 24, 1, false}, {48000, 32, 2, true}};
    }
    bool setFormat(const std::string& id, const devices::DeviceFormat& f) override {
        now[id] = f;
        return true;
    }
};

// Talking while muted: a muted channel with a microphone heard says so once (not for an app's
// channel, nor while unmuted), and not again within 15 s.
void mutedTalk() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, {{"cmd", "apply"},
           {"edits",
            {{{"op", "addNode"}, {"id", 1}, {"kind", "source"}, {"name", "Mic"}, {"device", "default"}},
             {{"op", "addNode"}, {"id", 2}, {"kind", "source"}, {"name", "Game"}, {"device", "app:game.exe"}},
             {{"op", "addNode"}, {"id", 10}, {"kind", "channel"}, {"name", "Voice"}},
             {{"op", "addNode"}, {"id", 11}, {"kind", "channel"}, {"name", "Game"}},
             {{"op", "addNode"}, {"id", 30}, {"kind", "output"}, {"name", "Out"}},
             {{"op", "connect"}, {"from", 1}, {"to", 10}},
             {{"op", "connect"}, {"from", 2}, {"to", 11}},
             {{"op", "connect"}, {"from", 10}, {"to", 30}},
             {{"op", "connect"}, {"from", 11}, {"to", 30}}}}});
    struct Level : engine::SourcePort {
        float v = 0.3f;
        void read(float* const* ch, uint32_t channels, uint32_t frames) noexcept override {
            for (uint32_t k = 0; k < channels; ++k) std::fill_n(ch[k], frames, v);
        }
    };
    e.attachSource(graph::NodeId{1}, std::make_shared<Level>());
    e.attachSource(graph::NodeId{2}, std::make_shared<Level>());
    std::vector<Json> warned;
    c.onEvent = [&](const Json& j) {
        if (j.value("event", "") == "talkingMuted") warned.push_back(j);
    };
    auto talk = [&](int tenths) {
        for (int i = 0; i < tenths; ++i) {
            e.process(256);
            c.tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(105));
        }
    };
    talk(8);
    CHECK(warned.empty());  // unmuted: nothing to say
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", true}});
    ok(c, {{"cmd", "setMute"}, {"node", 11}, {"muted", true}});
    talk(8);
    CHECK(warned.size() == 1 && warned[0]["node"] == 10 && warned[0]["name"] == "Voice");
    talk(8);
    CHECK(warned.size() == 1);  // (not again so soon)

    // Clipping: a strip at full scale says so (once in 5 s); undo and redo say what they did.
    std::vector<Json> events;
    c.onEvent = [&](const Json& j) { events.push_back(j); };
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", false}});
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", 12.0}});
    talk(3);
    auto count = [&](const char* kind) { return std::count_if(events.begin(), events.end(), [&](const Json& j) { return j.value("event", "") == kind; }); };
    CHECK(count("clip") >= 1 && count("clip") <= 2);  // (Voice, and Out it feeds: once each)
    ok(c, {{"cmd", "undo"}});
    CHECK(count("undo") == 1 && events.back().value("label", "") != "");
}

// Setup builds a mix from four answers; pre-flight finds what's wrong, and its fixes fix it.
struct CableDevices : devices::DeviceBackend {
    std::vector<devices::DeviceInfo> devices{{"{spk}", "Speakers", devices::Flow::Render, true, true},
                                             {"{cin}", "CABLE Input (VB-Audio Virtual Cable)", devices::Flow::Render, true, true},
                                             {"{mic}", "Headset Mic", devices::Flow::Capture, true, true},
                                             {"{cout}", "CABLE Output (VB-Audio Virtual Cable)", devices::Flow::Capture, true, true}};
    std::map<std::string, devices::DeviceState> states;
    CableDevices() {
        for (const auto& d : devices) states[d.id] = {};
        states["{cin}"].defaultFor = {true, true, true};  // (Windows plays into the cable: wrong)
        states["{mic}"].defaultFor = {true, true, true};
    }
    std::vector<devices::DeviceInfo> list() const override { return devices; }
    std::optional<devices::DeviceState> state(const std::string& id) const override { return states.at(id); }
    bool setVolume(const std::string&, float) override { return true; }
    bool setMuted(const std::string&, bool) override { return true; }
    bool setDefault(const std::string& id, devices::Role role) override {
        devices::Flow flow{};
        for (const auto& d : devices)
            if (d.id == id) flow = d.flow;
        for (const auto& d : devices)
            if (d.flow == flow) states[d.id].defaultFor[static_cast<size_t>(role)] = d.id == id;
        return true;
    }
};

// A strip's level in a mix: set, undone, kept in scenes and the saved mix, back with a removed strip.
void mixLevels() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    auto node = [](uint32_t id, const char* kind) { return Json{{"op", "addNode"}, {"id", id}, {"kind", kind}, {"name", "n" + std::to_string(id)}, {"channels", 2}}; };
    auto level = [&] { return e.send(graph::NodeId{10}, graph::NodeId{30}); };
    ok(c, {{"cmd", "apply"}, {"edits", {node(10, "channel"), node(30, "output"), {{"op", "connect"}, {"from", 10}, {"to", 30}, {"db", -3.0}}}}});
    CHECK(level() == -3.0f && ok(c, {{"cmd", "graph"}})["edges"][0]["db"] == -3.0f);
    ok(c, {{"cmd", "sceneSave"}, {"name", "A"}});
    ok(c, {{"cmd", "setSend"}, {"from", 10}, {"to", 30}, {"db", -12.0}});
    CHECK(level() == -12.0f && ok(c, {{"cmd", "history"}})["undo"][0] == "mix level");
    ok(c, {{"cmd", "undo"}});
    CHECK(level() == -3.0f);
    ok(c, {{"cmd", "redo"}});
    CHECK(level() == -12.0f);
    engine::Engine e2(48000.0, 256);
    control::Controller c2(e2);
    CHECK(c2.loadSession(c.session()).empty() && e2.send(graph::NodeId{10}, graph::NodeId{30}) == -12.0f);
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 10}}}}});
    ok(c, {{"cmd", "undo"}});
    CHECK(level() == -12.0f);
    ok(c, {{"cmd", "sceneRecall"}, {"name", "A"}});
    CHECK(level() == -3.0f);
    // A mix with a built-in plugin Faider no longer has: opens without it, and says so.
    Json old = c.session();
    old["stacks"] = {{"30", {{{"modifier", "dev.faider.robot"}, {"name", "Robot"}}, {{"modifier", "dev.faider.gain"}}}}};
    CHECK(c2.loadSession(old).empty() && c2.loadWarnings() == std::vector<std::string>{"n30: Robot"});
    CHECK(e2.stack(graph::NodeId{30})->size() == 1);
    CHECK(c.handle(Json{{"cmd", "setSend"}, {"from", 30}, {"to", 10}, {"db", 0.0}})["ok"] == false);
}

// Headphone EQ from AutoEq's ParametricEQ.txt: added before an output's limiter, its preamp and
// bands set; a second file replaces it (still one); a file that isn't one is refused; undo.
void headphoneEq() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "addNode"}, {"id", 1}, {"kind", "output"}, {"name", "Headphones"}, {"channels", 2}}}}});
    ok(c, {{"cmd", "setStack"}, {"node", 1}, {"slots", "output"}});
    const std::string text = "Preamp: -6.4 dB\r\nFilter 1: ON LSC Fc 105 Hz Gain 5.5 dB Q 0.70\r\nFilter 2: ON PK Fc 2400 Hz Gain -3.2 dB Q 1.41\r\n"
                             "Filter 3: OFF PK Fc 0 Hz Gain 0.0 dB Q 0.00\r\nFilter 4: ON HSC Fc 10000 Hz Gain 40 dB Q 0.70\r\n";
    ok(c, {{"cmd", "headphoneEq"}, {"node", 1}, {"text", text}});
    Json slots = ok(c, {{"cmd", "stack"}, {"node", 1}})["slots"];
    CHECK(slots.size() == 5 && slots[3]["modifier"] == "dev.faider.headphone" && slots[4]["modifier"] == "dev.faider.limiter");
    auto within = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
    auto param = [&](const Json& slot, uint32_t id) {
        for (const Json& p : slot["params"])
            if (p["id"] == id) return p["value"].get<float>();
        return -999.0f;
    };
    const Json& h = slots[3];
    CHECK(within(param(h, 0), -6.4f) && param(h, 1) == 2.0f && within(param(h, 2), 105.0f) && within(param(h, 3), 5.5f));
    CHECK(param(h, 5) == 1.0f && within(param(h, 6), 2400.0f) && within(param(h, 8), 1.41f));
    CHECK(param(h, 9) == 3.0f && within(param(h, 11), 20.0f));  // (the OFF filter skipped; 40 dB held to 20)
    CHECK(param(h, 13) == 0.0f);
    ok(c, {{"cmd", "headphoneEq"}, {"node", 1}, {"text", "Preamp: -2 dB\nFilter 1: ON PK Fc 300 Hz Gain 1 dB Q 1\n"}});
    slots = ok(c, {{"cmd", "stack"}, {"node", 1}})["slots"];
    CHECK(slots.size() == 5 && within(param(slots[3], 0), -2.0f) && param(slots[3], 5) == 0.0f);
    CHECK(c.handle(Json{{"cmd", "headphoneEq"}, {"node", 1}, {"text", "hello"}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "headphoneEq"}, {"node", 1}, {"text", "Filter 1: ON LPQ Fc 300 Hz Q 0.7"}})["ok"] == false);
    ok(c, {{"cmd", "undo"}});
    ok(c, {{"cmd", "undo"}});
    CHECK(ok(c, {{"cmd", "stack"}, {"node", 1}})["slots"].size() == 4);
}

// Combinators: a bus fed by parallel path buses (each its own sections), summed; a path more;
// kept in a session; undo takes one back.
void combinators() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    const Json r = ok(c, {{"cmd", "combinatorAdd"}, {"name", "Crush"}, {"paths", 2}});
    const uint32_t sum = r["node"];
    CHECK(r["paths"].size() == 2);
    for (const Json& p : r["paths"]) {
        CHECK(e.graph().hasEdge(graph::NodeId{p.get<uint32_t>()}, graph::NodeId{sum}));
        CHECK(e.graph().find(graph::NodeId{p.get<uint32_t>()})->kind == graph::NodeKind::Bus);
    }
    CHECK(e.graph().find(graph::NodeId{sum})->name == "Crush");
    const Json more = ok(c, {{"cmd", "combinatorPath"}, {"node", sum}});
    CHECK(more["paths"].size() == 3 && e.graph().find(graph::NodeId{more["paths"][2].get<uint32_t>()})->name == "Crush 3");
    CHECK(c.handle(Json{{"cmd", "combinatorPath"}, {"node", more["paths"][0]}})["ok"] == false);  // (a path isn't one)
    CHECK(c.handle(Json{{"cmd", "combinatorAdd"}, {"name", "x"}, {"paths", 9}})["ok"] == false);
    // A path's own sections; a source into it: heard through the sum.
    ok(c, {{"cmd", "setStack"}, {"node", r["paths"][0]}, {"slots", {{{"modifier", "dev.faider.gain"}, {"params", {{"0", -6.0}}}}}}});
    const Json s = ok(c, {{"cmd", "session"}})["session"];
    CHECK(s["combinators"].size() == 1 && s["combinators"][0]["paths"].size() == 3);
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(s).empty());
        const Json list = ok(c2, {{"cmd", "combinators"}})["combinators"];
        CHECK(list.size() == 1 && list[0]["node"] == sum && list[0]["paths"].size() == 3 && list[0]["name"] == "Crush");
    }
    ok(c, {{"cmd", "undo"}});  // (the path's sections)
    ok(c, {{"cmd", "undo"}});  // (the third path)
    CHECK(ok(c, {{"cmd", "combinators"}})["combinators"][0]["paths"].size() == 2);
}

// A starting mix on CableDevices: Headphones on the speakers, "Mic for apps" on the cable, the
// headset mic ("Headset Mic") through a channel "Microphone" to the cable, and optionally a game
// through its channel to the headphones.
void starterMix(control::Controller& c, bool game) {
    Json edits = {{{"op", "addNode"}, {"id", 1}, {"kind", "output"}, {"name", "Headphones"}, {"device", "{spk}"}},
                  {{"op", "addNode"}, {"id", 2}, {"kind", "output"}, {"name", "Mic for apps"}, {"device", "{cin}"}},
                  {{"op", "addNode"}, {"id", 3}, {"kind", "source"}, {"name", "Headset Mic"}, {"device", "{mic}"}},
                  {{"op", "addNode"}, {"id", 4}, {"kind", "channel"}, {"name", "Microphone"}},
                  {{"op", "connect"}, {"from", 3}, {"to", 4}},
                  {{"op", "connect"}, {"from", 4}, {"to", 2}}};
    if (game)
        for (const Json& e : Json::array({{{"op", "addNode"}, {"id", 5}, {"kind", "source"}, {"name", "game.exe"}, {"device", "app:game.exe"}},
                                          {{"op", "addNode"}, {"id", 6}, {"kind", "channel"}, {"name", "game.exe"}},
                                          {{"op", "connect"}, {"from", 5}, {"to", 6}},
                                          {{"op", "connect"}, {"from", 6}, {"to", 1}}}))
            edits.push_back(e);
    ok(c, {{"cmd", "apply"}, {"edits", edits}});
    for (uint32_t out : {1u, 2u}) ok(c, {{"cmd", "setStack"}, {"node", out}, {"slots", "output"}});
}

// Echo cancel added with no key: keyed from what the speakers play (not the mic cable, not an
// output the strip itself feeds).
void echoCancelKey() {
    engine::Engine e(48000.0, 256);
    CableDevices backend;
    devices::DeviceControl dc(backend);
    control::Controller c(e, &dc);
    starterMix(c, false);
    std::map<std::string, uint32_t> id;
    for (const auto& n : e.graph().nodes()) id[n.name] = n.id.value;
    const Json r = ok(c, {{"cmd", "setStack"}, {"node", id["Microphone"]}, {"slots", {{{"modifier", "dev.faider.aec"}}}}});
    CHECK(r.value("key", 0u) == id["Headphones"]);
    CHECK(e.graph().keyOf(graph::NodeId{id["Microphone"]}) == graph::NodeId{id["Headphones"]});
    // (a strip that feeds the only speakers: no key; a loop would follow)
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "disconnectKey"}, {"from", id["Headphones"]}, {"to", id["Microphone"]}},
                                         {{"op", "connect"}, {"from", id["Microphone"]}, {"to", id["Headphones"]}}}}});
    const Json again = ok(c, {{"cmd", "setStack"}, {"node", id["Microphone"]}, {"slots", {{{"modifier", "dev.faider.aec"}}}}});
    CHECK(!again.contains("key") && !e.graph().keyOf(graph::NodeId{id["Microphone"]}));
}

// The mix following the devices: one connected gets a strip, one gone (past the grace time) loses
// its strip, one switched off keeps it; off ("autoDevices"), nothing moves; kept in the session.
void autoDevices() {
    engine::Engine e(48000.0, 256);
    CableDevices backend;
    devices::DeviceControl dc(backend);
    control::Controller c(e, &dc);
    c.setDeviceGrace(std::chrono::milliseconds(0));
    CHECK(ok(c, {{"cmd", "autoDevices"}})["on"] == true);
    starterMix(c, true);
    auto idOf = [&](const std::string& name) {
        for (const auto& n : e.graph().nodes())
            if (n.name == name) return n.id;
        return graph::NodeId{};
    };
    CHECK(c.devicesChanged()["log"].empty());  // (the first look is silent)
    const size_t before = e.graph().nodes().size();

    // A mic plugged in: logged, never given a strip.
    backend.devices.push_back({"{usb}", "USB Mic", devices::Flow::Capture, true, true});
    backend.states["{usb}"] = {};
    Json r = c.devicesChanged();
    CHECK(r["log"] == Json::array({"added: USB Mic"}) && r["removed"].empty());
    CHECK(e.graph().nodes().size() == before);
    CHECK(c.devicesChanged()["log"].empty());  // (once)
    // A new playback device that becomes Windows' default: both logged, no strip.
    backend.devices.push_back({"{hp}", "USB Headset", devices::Flow::Render, true, true});
    backend.states["{hp}"] = {};
    backend.setDefault("{hp}", devices::Role::Console);
    r = c.devicesChanged();
    CHECK(r["log"] == Json::array({"added: USB Headset", "Windows default playback: USB Headset"}));
    CHECK(e.graph().nodes().size() == before);
    // Unplugged and back: state changes (back, it's Windows' default again).
    backend.devices.back().present = false;
    CHECK(c.devicesChanged()["log"] == Json::array({"USB Headset: active -> unplugged"}));
    backend.devices.back().present = true;
    CHECK(c.devicesChanged()["log"] == Json::array({"USB Headset: unplugged -> active", "Windows default playback: USB Headset"}));
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "addNode"}, {"id", 90}, {"kind", "output"}, {"name", "USB Headset"}, {"device", "{hp}"}}}}});

    // The first mic unplugged: its source and the channel it fed deleted.
    backend.devices[2].present = false;  // {mic}
    r = c.devicesChanged();
    CHECK(r["removed"] == Json::array({"Headset Mic"}));
    CHECK(!e.graph().find(idOf("Microphone")) && idOf("Microphone").value == 0);
    // Switched off (on purpose): kept.
    for (auto& d : backend.devices)
        if (d.id == "{usb}") d.present = d.enabled = false;
    CHECK(c.devicesChanged()["removed"].empty());

    // A VR headset's mic (by its hardware's name): never deleted (it goes whenever SteamVR
    // closes), even when it isn't listed at all.
    backend.devices.push_back({"{vr}", "Headset Microphone", devices::Flow::Capture, true, true, "Valve VR Radio & HMD Mic"});
    backend.states["{vr}"] = {};
    c.devicesChanged();
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "addNode"}, {"id", 91}, {"kind", "source"}, {"name", "Headset Microphone"}, {"device", "{vr}"}}}}});
    std::erase_if(backend.devices, [](const devices::DeviceInfo& d) { return d.id == "{vr}"; });
    CHECK(c.devicesChanged()["removed"].empty() && idOf("Headset Microphone").value);
    c.tick();
    CHECK(idOf("Headset Microphone").value);

    // Within the grace time: kept, then deleted from tick once it's past.
    c.setDeviceGrace(std::chrono::milliseconds(300));
    for (auto& d : backend.devices)
        if (d.id == "{hp}") d.present = false;
    CHECK(c.devicesChanged()["removed"].empty() && idOf("USB Headset").value);
    Sleep(350);
    for (int i = 0; i < 30 && idOf("USB Headset").value; ++i) {
        c.tick();
        Sleep(100);
    }
    CHECK(idOf("USB Headset").value == 0);

    // Off: nothing deleted, still logged; kept in the session.
    ok(c, {{"cmd", "setAutoDevices"}, {"on", false}});
    c.devicesChanged();
    backend.devices.push_back({"{m3}", "Other Mic", devices::Flow::Capture, true, true});
    backend.states["{m3}"] = {};
    CHECK(c.devicesChanged()["log"] == Json::array({"added: Other Mic"}));
    for (auto& d : backend.devices)
        if (d.id == "{spk}") d.present = false;
    CHECK(c.devicesChanged()["removed"].empty() && idOf("Headphones").value);
    const Json saved = c.session();
    CHECK(saved["autoDevices"] == false);
    control::Controller fresh(e, &dc);
    CHECK(fresh.loadSession(saved).empty());
    CHECK(ok(fresh, {{"cmd", "autoDevices"}})["on"] == false);
}

void preflight() {
    engine::Engine e(48000.0, 256);
    CableDevices backend;
    devices::DeviceControl dc(backend);
    control::Controller c(e, &dc);
    auto checkOf = [&](const char* id) {
        const Json reply = ok(c, {{"cmd", "preflight"}});  // (kept: a loop over a temporary's member dangles)
        for (const Json& k : reply["checks"])
            if (k["id"] == id) return k;
        return Json();
    };
    CHECK(checkOf("cable")["ok"] == true);
    CHECK(checkOf("micOutput")["ok"] == false);  // (an empty mix)
    // Headphones, a cable apps hear you on, a microphone to the cable, a game to the headphones.
    ok(c, {{"cmd", "apply"},
           {"edits",
            {{{"op", "addNode"}, {"id", 1}, {"kind", "output"}, {"name", "Headphones"}, {"device", "{spk}"}},
             {{"op", "addNode"}, {"id", 2}, {"kind", "output"}, {"name", "Mic for apps"}, {"device", "{cin}"}},
             {{"op", "addNode"}, {"id", 3}, {"kind", "source"}, {"name", "Mic"}, {"device", "{mic}"}},
             {{"op", "addNode"}, {"id", 4}, {"kind", "channel"}, {"name", "Microphone"}},
             {{"op", "addNode"}, {"id", 5}, {"kind", "source"}, {"name", "Game"}, {"device", "app:game.exe"}},
             {{"op", "addNode"}, {"id", 6}, {"kind", "channel"}, {"name", "Game channel"}},
             {{"op", "connect"}, {"from", 3}, {"to", 4}},
             {{"op", "connect"}, {"from", 4}, {"to", 2}},
             {{"op", "connect"}, {"from", 5}, {"to", 6}},
             {{"op", "connect"}, {"from", 6}, {"to", 1}}}}});
    for (uint32_t out : {1u, 2u}) ok(c, {{"cmd", "setStack"}, {"node", out}, {"slots", "output"}});
    std::map<std::string, const graph::Node*> byName;
    for (const auto& n : e.graph().nodes()) byName[n.name] = &n;

    // Windows plays into the cable: found, and the fix sets the real speakers.
    Json defaults = checkOf("defaults");
    CHECK(defaults["ok"] == false && defaults["commands"].size() == 3);
    for (const Json& cmd : defaults["commands"]) ok(c, cmd);
    CHECK(checkOf("defaults")["ok"] == true && backend.states["{spk}"].defaultFor[0]);
    CHECK(checkOf("micOutput")["ok"] == true && checkOf("micChannels")["ok"] == true);

    // The mic's channel muted on the way to the cable; a solo; an output off.
    const uint32_t mic = byName["Microphone"]->id.value, head = byName["Headphones"]->id.value;
    ok(c, {{"cmd", "setMute"}, {"node", mic}, {"muted", true}});
    ok(c, {{"cmd", "setSolo"}, {"node", mic}, {"solo", true}});
    ok(c, {{"cmd", "setActive"}, {"node", head}, {"active", false}});
    for (const char* id : {"micChannels", "solo", "outputs"}) {
        const Json k = checkOf(id);
        CHECK(k["ok"] == false && !k["fix"].get<std::string>().empty());
        for (const Json& cmd : k["commands"]) ok(c, cmd);
        CHECK(checkOf(id)["ok"] == true);
    }
}

void rateSync() {
    engine::Engine e(48000.0, 256);
    RateDevices backend;
    devices::DeviceControl dc(backend);
    control::Controller c(e, &dc);
    std::vector<Json> events;
    c.onEvent = [&](const Json& j) { events.push_back(j); };
    auto count = [&](const char* kind) { return std::count_if(events.begin(), events.end(), [&](const Json& j) { return j.value("event", "") == kind; }); };

    Json s = ok(c, {{"cmd", "rateSync"}});
    CHECK(!s["all"].get<bool>() && s["devices"].empty() && s["rate"] == 48000);
    c.tick();
    CHECK(backend.now["{a}"].sampleRate == 44100);  // nothing chosen: nothing touched

    // One device: the clock's rate, keeping its bits and channels.
    ok(c, {{"cmd", "setRateSync"}, {"device", "{a}"}, {"on", true}});
    CHECK(backend.now["{a}"] == (devices::DeviceFormat{48000, 16, 2, false}));
    CHECK(backend.now["{b}"].sampleRate == 44100);
    CHECK(count("rateSynced") == 1);
    s = ok(c, {{"cmd", "rateSync"}});
    CHECK(s["devices"] == Json::array({"{a}"}));

    // Windows (or another app) changes it back: put right at the next devices change.
    backend.now["{a}"] = {44100, 16, 2, false};
    c.devicesChanged();
    c.tick();
    CHECK(backend.now["{a}"].sampleRate == 48000);

    // All: the mic too (mono, 24-bit kept); the old one can't, said once and shown.
    ok(c, {{"cmd", "setRateSync"}, {"all", true}});
    CHECK(backend.now["{b}"] == (devices::DeviceFormat{48000, 24, 1, false}));
    CHECK(backend.now["{c}"].sampleRate == 44100);
    CHECK(count("rateSyncFailed") == 1);
    c.devicesChanged();
    c.tick();
    CHECK(count("rateSyncFailed") == 1);
    s = ok(c, {{"cmd", "rateSync"}});
    CHECK(s["all"].get<bool>() && s["errors"].contains("{c}") && !s["errors"].contains("{a}"));
    CHECK(c.handle(Json{{"cmd", "setRateSync"}, {"device", "{zz}"}, {"on", true}})["error"] == "no such device");

    // In the session, and back.
    const Json session = c.session();
    CHECK(session["rateSync"]["all"] == true && session["rateSync"]["devices"].size() == 1);
    engine::Engine e2(48000.0, 256);
    control::Controller c2(e2, &dc);
    CHECK(c2.loadSession(session).empty());
    s = ok(c2, {{"cmd", "rateSync"}});
    CHECK(s["all"].get<bool>() && s["devices"] == Json::array({"{a}"}));

    // Off: left as they are.
    ok(c, {{"cmd", "setRateSync"}, {"all", false}});
    ok(c, {{"cmd", "setRateSync"}, {"device", "{a}"}, {"on", false}});
    CHECK(ok(c, {{"cmd", "rateSync"}})["devices"].empty());
    CHECK(backend.now["{a}"].sampleRate == 48000);
}

}  // namespace

// The mic light: a mic live to an output, then muted on the way; push to talk held;
// recording. A "light" event at each change.
void light() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, {{"cmd", "apply"},
           {"edits",
            {{{"op", "addNode"}, {"id", 1}, {"kind", "source"}, {"name", "Mic"}, {"channels", 1}, {"device", "mic:test"}},
             {{"op", "addNode"}, {"id", 10}, {"kind", "channel"}, {"name", "Voice"}},
             {{"op", "addNode"}, {"id", 30}, {"kind", "output"}, {"name", "Speakers"}, {"device", "master"}},
             {{"op", "connect"}, {"from", 1}, {"to", 10}},
             {{"op", "connect"}, {"from", 10}, {"to", 30}}}}});
    int events = 0;
    c.onEvent = [&](const Json& j) {
        if (j.value("event", "") == "light") ++events;
    };
    auto settle = [&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        c.tick();
    };
    auto light = [&](const char* what) { return c.handle(Json{{"cmd", "light"}}).value(what, false); };
    settle();
    CHECK(light("live") && !light("held") && !light("recording") && events == 1);
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", true}});
    settle();
    CHECK(!light("live") && events == 2);
    ok(c, {{"cmd", "setMute"}, {"node", 30}, {"muted", false}});
    ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F7"}, {"action", "talk"}, {"node", 10}}}});
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 0}});
    settle();
    CHECK(light("held") && light("live"));
    ok(c, {{"cmd", "hotkeyRelease"}, {"index", 0}});
    settle();
    CHECK(!light("held") && !light("live"));
    const auto file = std::filesystem::temp_directory_path() / "faider-light-test.wav";
    ok(c, {{"cmd", "record"}, {"node", 10}, {"path", file.string()}});
    settle();
    CHECK(light("recording"));
    ok(c, {{"cmd", "recordStop"}, {"node", 10}});
    settle();
    CHECK(!light("recording"));
    std::filesystem::remove(file);
}
int main() {
    light();
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // (a crash still shows what came before it)
    rateSync();
    mutedTalk();
    preflight();
    autoDevices();
    echoCancelKey();
    combinators();
    mixLevels();
    headphoneEq();
    base64();
    commands();
    stripsAndUndo();
    pluginsKept();
    hotkeys();
    moreActions();
    ducking();
    soloAndStrips();
    midi();
    events();
    scenes();
    recording();
    return finish("ControlTest");
}
