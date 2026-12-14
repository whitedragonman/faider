// The control protocol: crypto against published vectors, the JSON commands, sessions, the
// WebSocket (and refusing a foreign web page), OSC, OBS (against a stand-in OBS with a password),
// and the Stream Deck plugin end to end through Node (skipped without Node).

#include "Check.h"
#include "faider/control/Controller.h"
#include "faider/control/Crypto.h"
#include "faider/control/Obs.h"
#include "faider/control/Osc.h"
#include "faider/control/WebSocket.h"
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

std::string hexOf(const auto& a) { return control::hex(a.data(), a.size()); }
std::string b64(const std::string& s) { return control::base64(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

void crypto() {
    CHECK(hexOf(control::sha1("abc")) == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(hexOf(control::sha1("")) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(hexOf(control::sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hexOf(control::sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    // 56 bytes: the padding crosses into a second block.
    CHECK(hexOf(control::sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(b64("Man") == "TWFu" && b64("Ma") == "TWE=" && b64("M") == "TQ==" && b64("") == "");
    CHECK(control::acceptKeyFor("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");  // RFC 6455's example

    CHECK(control::originAllowed(""));
    CHECK(control::originAllowed("null"));
    CHECK(control::originAllowed("http://localhost:3000"));
    CHECK(control::originAllowed("http://127.0.0.1"));
    CHECK(control::originAllowed("file://"));
    CHECK(!control::originAllowed("https://evil.example"));
    CHECK(!control::originAllowed("http://localhost.evil.example"));  // not localhost
    CHECK(!control::originAllowed("http://127.0.0.1.evil.example"));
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

    // The version: one number everywhere (CMakeLists.txt's), the Stream Deck plugin's manifest too.
    Json v = ok(c, {{"cmd", "version"}});
    CHECK(v["version"] == FAIDER_VERSION && v["protocol"] == FAIDER_PROTOCOL_VERSION);
    CHECK(std::string(builtin::find("dev.faider.gate")->version) == FAIDER_VERSION);
    {
        std::FILE* f = nullptr;
        const std::string manifest = std::string(FAIDER_STREAMDECK_PLUGIN).substr(0, std::string(FAIDER_STREAMDECK_PLUGIN).rfind("bin/")) + "manifest.json";
        fopen_s(&f, manifest.c_str(), "rb");
        CHECK(f != nullptr);
        if (f) {
            std::string text;
            for (int ch; (ch = std::fgetc(f)) != EOF;) text += static_cast<char>(ch);
            std::fclose(f);
            CHECK(Json::parse(text, nullptr, false).value("Version", "") == std::string(FAIDER_VERSION) + ".0");
        }
    }

    Json m = ok(c, {{"cmd", "modifiers"}});
    CHECK(m["modifiers"].size() == 20);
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
    auto osc = control::Controller::fromOsc({"/faider/pan", {int32_t{10}, 0.25f}});
    CHECK(osc && (*osc)["cmd"] == "setPan" && (*osc)["pan"] == 0.25f);
    auto oscFader = control::Controller::fromOsc({"/faider/fader", {int32_t{10}, -3.0f}});
    CHECK(oscFader && (*oscFader)["cmd"] == "setFader");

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
    // The voice removed: its two hotkeys go; the overlay's stays.
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 10}}}}});
    const Json left = ok(c, {{"cmd", "hotkeys"}})["hotkeys"];
    CHECK(left.size() == 1 && left[0]["action"] == "overlay");
    CHECK(c.handle(Json{{"cmd", "hotkeyRemove"}, {"index", 5}})["ok"] == false);
    CHECK(ok(c, {{"cmd", "hotkeyRemove"}, {"index", 0}})["ok"] == true);
}

// OSC by name: strips, routes, scenes, sections, any command; buttons let go ignored; the volume
// matches the console's fader travel; numbers still work.
void oscByName() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "addNode"}, {"id", 20}, {"kind", "bus"}, {"name", "Headset mix"}}}}});
    auto run = [&](const std::string& address, std::vector<control::OscArg> args) {
        auto cmd = c.oscCommand({address, std::move(args)});
        if (cmd) CHECK(c.handle(*cmd)["ok"] == true);
        return cmd.has_value();
    };
    const graph::NodeId voice{10};
    CHECK(run("/faider/strip/Voice/fader", {-6.0f}) && std::fabs(e.fader(voice) + 6.0f) < 1e-4f);
    CHECK(run("/faider/strip/voice/mute", {int32_t{1}}) && e.muted(voice));
    CHECK(run("/faider/strip/VOICE/on", {true}) && !e.muted(voice));
    CHECK(run("/faider/strip/10/pan", {-0.5f}) && std::fabs(e.pan(voice) + 0.5f) < 1e-4f);
    CHECK(run("/faider/strip/Voice/volume", {1.0f}) && e.fader(voice) == engine::kFaderMax);
    CHECK(run("/faider/strip/Voice/volume", {0.0f}) && e.fader(voice) == engine::kFaderMin);
    CHECK(std::fabs(control::Controller::dbToVolume(-12.0f) - 0.5) < 1e-6);  // (the fader's middle)
    CHECK(std::fabs(control::Controller::volumeToDb(control::Controller::dbToVolume(-30.0f)) + 30.0f) < 1e-3f);
    CHECK(!c.oscCommand({"/faider/strip/Mic/fader", {0.0f}}));  // (a source isn't a strip)
    CHECK(!c.oscCommand({"/faider/strip/Nobody/fader", {0.0f}}));
    // Routes by name (spaces, _ and - alike): on, on again (nothing to do), off.
    CHECK(run("/faider/route/Mic/Headset_mix", {int32_t{1}}) && e.graph().hasEdge(graph::NodeId{1}, graph::NodeId{20}));
    CHECK(!c.oscCommand({"/faider/route/Mic/Headset_mix", {int32_t{1}}}));
    CHECK(run("/faider/route/mic/headset-mix", {int32_t{0}}) && !e.graph().hasEdge(graph::NodeId{1}, graph::NodeId{20}));
    // Scenes: by name; a button let go does nothing; a glide in seconds.
    ok(c, {{"cmd", "sceneSave"}, {"name", "Live Show"}});
    CHECK(c.oscCommand({"/faider/scene/live_show", {int32_t{1}}}).value()["name"] == "Live Show");
    CHECK(!c.oscCommand({"/faider/scene/live_show", {int32_t{0}}}));
    CHECK(c.oscCommand({"/faider/scene/LiveShow", {3.0f}}).value()["glide"] == 3.0);
    CHECK(!c.oscCommand({"/faider/scene/nothing", {}}));
    // A section in or out, by its place (from 1).
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gate"}}}}});
    CHECK(run("/faider/strip/Voice/section/1/in", {false}));
    e.process(256);  // (in or out reaches the section through the audio thread)
    CHECK(ok(c, {{"cmd", "stack"}, {"node", 10}})["slots"][0]["bypassed"] == true);
    CHECK(!c.oscCommand({"/faider/strip/Voice/section/0/in", {true}}));
    // Any command; undo; recording only with a folder.
    CHECK(c.oscCommand({"/faider/cmd", {std::string(R"({"cmd":"version"})")}}).value()["cmd"] == "version");
    CHECK(!c.oscCommand({"/faider/cmd", {std::string("not json")}}));
    CHECK(c.oscCommand({"/faider/undo", {}}).value()["cmd"] == "undo");
    CHECK(!c.oscCommand({"/faider/undo", {int32_t{0}}}));
    CHECK(!c.oscCommand({"/faider/strip/Voice/record", {true}}));
    c.setRecordFolder("C:\\rec");
    const auto rec = c.oscCommand({"/faider/strip/Voice/record", {true}});
    CHECK(rec && (*rec)["path"].get<std::string>().rfind("C:\\rec\\Voice ", 0) == 0);
    CHECK(c.oscCommand({"/faider/strip/Voice/record", {false}}).value()["cmd"] == "recordStop");
    // By id, as before.
    CHECK(c.oscCommand({"/faider/fader", {int32_t{10}, -3.0f}}).value()["cmd"] == "setFader");
    CHECK(!c.oscCommand({"/elsewhere/strip/Voice/fader", {0.0f}}));
}

// OSC feedback: changes by name too; a sync sends every strip's state; meters at a target's rate.
void oscFeedback() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    control::OscServer listener;
    std::string error;
    CHECK(listener.start(0, error));
    CHECK(c.handle(Json{{"cmd", "oscTargetAdd"}, {"host", "127.0.0.1"}, {"port", listener.port()}, {"meters", 31}})["ok"] == false);
    ok(c, {{"cmd", "oscTargetAdd"}, {"host", "127.0.0.1"}, {"port", listener.port()}, {"meters", 30}});
    auto collect = [&](auto done) {
        std::vector<control::OscMessage> got;
        for (int i = 0; i < 200 && !done(got); ++i) {
            for (auto& m : listener.take()) got.push_back(std::move(m));
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return got;
    };
    auto find = [](const std::vector<control::OscMessage>& got, const std::string& address) -> const control::OscMessage* {
        for (const auto& m : got)
            if (m.address == address) return &m;
        return nullptr;
    };
    const graph::NodeId voice10{10};
    // A fader moved: its dB and its volume, by name.
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -12.0f}});
    auto got = collect([&](const auto& g) { return find(g, "/faider/strip/Voice/volume") != nullptr; });
    CHECK(find(got, "/faider/strip/Voice/fader") && std::get<float>(find(got, "/faider/strip/Voice/fader")->args[0]) == -12.0f);
    CHECK(find(got, "/faider/strip/Voice/volume") && std::fabs(std::get<float>(find(got, "/faider/strip/Voice/volume")->args[0]) - 0.5f) < 1e-4f);
    // A section in or out: by its place from 1.
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gate"}}}}});
    listener.take();
    ok(c, {{"cmd", "setBypassed"}, {"node", 10}, {"slot", 0}, {"bypassed", true}});
    got = collect([&](const auto& g) { return find(g, "/faider/strip/Voice/section/1/in") != nullptr; });
    CHECK(find(got, "/faider/strip/Voice/section/1/in") && !std::get<bool>(find(got, "/faider/strip/Voice/section/1/in")->args[0]));
    // /faider/sync: every strip's state.
    listener.take();
    const auto sync = c.oscCommand({"/faider/sync", {}});
    CHECK(sync && (*sync)["cmd"] == "oscSync");
    ok(c, *sync);
    got = collect([&](const auto& g) { return find(g, "/faider/strip/Speakers/pan") != nullptr; });
    CHECK(find(got, "/faider/strip/Voice/on") && find(got, "/faider/strip/Speakers/fader") && !find(got, "/faider/strip/Mic/fader"));
    // Meters, at the target's rate: levels and what each is doing (sources too).
    listener.take();
    c.tick();
    got = collect([&](const auto& g) { return find(g, "/faider/source/Mic/activity") != nullptr; });
    CHECK(find(got, "/faider/strip/Voice/level") && find(got, "/faider/source/Mic/level"));
    CHECK(find(got, "/faider/source/Mic/activity") && std::get<std::string>(find(got, "/faider/source/Mic/activity")->args[0]) == "silent");
    // What came in, logged with what came of it (a real packet, through serve).
    control::OscServer in;
    CHECK(in.start(0, error));
    control::sendOsc("127.0.0.1", in.port(), {"/faider/strip/Voice/mute", {true}});
    control::sendOsc("127.0.0.1", in.port(), {"/faider/nothing", {int32_t{1}}});
    Json log;
    for (int i = 0; i < 200 && log.size() < 2; ++i) {
        c.serve(nullptr, &in);
        log = ok(c, {{"cmd", "oscLog"}})["messages"];
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(log.size() == 2 && log[0]["address"] == "/faider/strip/Voice/mute" && log[0]["args"] == "T" && log[0]["result"] == "ok");
    CHECK(log[1]["result"] == "unknown" && e.muted(voice10));
    in.stop();
    // Kept in a session, with its rate.
    const Json s = ok(c, {{"cmd", "session"}})["session"];
    CHECK(s["oscTargets"][0]["meters"] == 30);
    // Open to other devices: still reached from this PC.
    control::OscServer open;
    CHECK(open.start(0, error, true) && open.network());
    control::sendOsc("127.0.0.1", open.port(), {"/faider/undo", {}});
    std::vector<control::OscMessage> heard;
    for (int i = 0; i < 100 && heard.empty(); ++i) {
        heard = open.take();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(heard.size() == 1 && heard[0].address == "/faider/undo");
    open.stop();
    listener.stop();
}
// Macros: checked; steps run in turn, a wait holding the rest; nesting stops; run by OSC and hotkey.
// Triggers: checked; a level held, a scene recalled, an app started; kept in sessions; a macro
// removed takes its triggers.
void macros() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    const graph::NodeId voice{10};
    CHECK(c.handle(Json{{"cmd", "macroSet"}, {"name", "x"}, {"steps", {{{"wait", -1}}}}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "macroSet"}, {"name", ""}, {"steps", Json::array()}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "macroSet"}, {"name", "x"}, {"steps", {{{"nope", 1}}}}})["ok"] == false);
    ok(c, {{"cmd", "macroSet"}, {"name", "Go live"},
           {"steps", {{{"cmd", "setMute"}, {"node", 10}, {"muted", false}}, {{"wait", 0.05}}, {{"cmd", "setFader"}, {"node", 10}, {"db", -6.0}}}}});
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", true}});
    ok(c, {{"cmd", "macroRun"}, {"name", "Go live"}});
    CHECK(!e.muted(voice) && e.fader(voice) == 0.0f);  // (up to the wait)
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    c.tick();
    CHECK(std::fabs(e.fader(voice) + 6.0f) < 1e-4f);
    CHECK(c.handle(Json{{"cmd", "macroRun"}, {"name", "nothing"}})["ok"] == false);
    ok(c, {{"cmd", "macroSet"}, {"name", "Loop"}, {"steps", {{{"cmd", "macroRun"}, {"name", "Loop"}}}}});
    ok(c, {{"cmd", "macroRun"}, {"name", "Loop"}});  // (runs itself: stops, 8 deep)
    CHECK(c.oscCommand({"/faider/macro/go_live", {}}).value()["name"] == "Go live");
    ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F8"}, {"action", "macro"}, {"macro", "Go live"}}}});
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", true}});
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 0}});
    CHECK(!e.muted(voice));
    ok(c, {{"cmd", "hotkeyRelease"}, {"index", 0}});
    CHECK(!e.muted(voice));  // (not momentary: stays)
    // Momentary: held, its mute and fader; let go, both back.
    ok(c, {{"cmd", "macroSet"}, {"name", "Talk"}, {"momentary", true},
           {"steps", {{{"cmd", "setMute"}, {"node", 10}, {"muted", false}}, {{"cmd", "setFader"}, {"node", 10}, {"db", -3.0}}}}});
    CHECK(c.handle(Json{{"cmd", "macros"}})["macros"][2]["momentary"] == true);
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", true}});
    ok(c, {{"cmd", "setFader"}, {"node", 10}, {"db", -10.0}});
    ok(c, {{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", "F9"}, {"action", "macro"}, {"macro", "Talk"}}}});
    ok(c, {{"cmd", "hotkeyPress"}, {"index", 1}});
    CHECK(!e.muted(voice) && std::fabs(e.fader(voice) + 3.0f) < 1e-4f);
    ok(c, {{"cmd", "hotkeyRelease"}, {"index", 1}});
    CHECK(e.muted(voice) && std::fabs(e.fader(voice) + 10.0f) < 1e-4f);
    // Kept in a session; leaving momentary out keeps it.
    ok(c, {{"cmd", "macroSet"}, {"name", "Talk"}, {"steps", {{{"cmd", "setMute"}, {"node", 10}, {"muted", false}}}}});
    {
        engine::Engine e2(48000.0, 256);
        control::Controller again(e2);
        ok(again, kGraph);
        ok(again, {{"cmd", "loadSession"}, {"session", c.session()}});
        CHECK(again.handle(Json{{"cmd", "macros"}})["macros"][2]["momentary"] == true);
    }
    // Renamed: its hotkey, triggers and the macros that run it follow.
    ok(c, {{"cmd", "macroSet"}, {"name", "Both"}, {"steps", {{{"cmd", "macroRun"}, {"name", "Talk"}}}}});
    ok(c, {{"cmd", "triggerAdd"}, {"trigger", {{"on", "steamvrStart"}, {"macro", "Talk"}}}});
    CHECK(c.handle(Json{{"cmd", "macroRename"}, {"name", "Talk"}, {"to", "Go live"}})["ok"] == false);  // (taken)
    ok(c, {{"cmd", "macroRename"}, {"name", "Talk"}, {"to", "Push to talk"}});
    CHECK(c.handle(Json{{"cmd", "hotkeys"}})["hotkeys"][1]["macro"] == "Push to talk");
    CHECK(c.handle(Json{{"cmd", "triggers"}})["triggers"][0]["macro"] == "Push to talk");
    bool runsIt = false, momentary = false;
    const Json renamed = c.handle(Json{{"cmd", "macros"}});
    for (const Json& m : renamed["macros"]) {
        if (m["name"] == "Both") runsIt = m["steps"][0]["name"] == "Push to talk";
        if (m["name"] == "Push to talk") momentary = m["momentary"] == true;
    }
    CHECK(runsIt && momentary);
    ok(c, {{"cmd", "macroRemove"}, {"name", "Both"}});
    ok(c, {{"cmd", "macroRemove"}, {"name", "Push to talk"}});
    ok(c, {{"cmd", "hotkeyRemove"}, {"index", 1}});
    // Triggers, checked.
    CHECK(c.handle(Json{{"cmd", "triggerAdd"}, {"trigger", {{"on", "time"}, {"macro", "Go live"}, {"at", "25:00"}}}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "triggerAdd"}, {"trigger", {{"on", "explode"}, {"macro", "Go live"}}}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "triggerAdd"}, {"trigger", {{"on", "loud"}, {"macro", "Go live"}, {"node", 77}}}})["ok"] == false);
    ok(c, {{"cmd", "triggerAdd"}, {"trigger", {{"on", "time"}, {"macro", "Go live"}, {"at", "18:00"}}}});
    // Silent (held 0 s): runs once, not again while it stays silent.
    ok(c, {{"cmd", "macroSet"}, {"name", "Muted"}, {"steps", {{{"cmd", "setMute"}, {"node", 10}, {"muted", true}}}}});
    ok(c, {{"cmd", "triggerAdd"}, {"trigger", {{"on", "silent"}, {"node", 10}, {"seconds", 0}, {"macro", "Muted"}}}});
    c.tick();
    CHECK(e.muted(voice));
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", false}});
    c.tick();
    CHECK(!e.muted(voice));
    // SteamVR starting (the console's overlay sees it): its trigger runs; stopping doesn't.
    ok(c, {{"cmd", "triggerAdd"}, {"trigger", {{"on", "steamvrStart"}, {"macro", "Muted"}}}});
    c.steamVrChanged(false);
    c.tick();
    CHECK(!e.muted(voice));
    c.steamVrChanged(true);
    c.tick();
    CHECK(e.muted(voice));
    ok(c, {{"cmd", "setMute"}, {"node", 10}, {"muted", false}});
    // A scene recalled.
    ok(c, {{"cmd", "sceneSave"}, {"name", "Show"}});
    ok(c, {{"cmd", "triggerAdd"}, {"trigger", {{"on", "scene"}, {"name", "Show"}, {"macro", "Muted"}}}});
    ok(c, {{"cmd", "sceneRecall"}, {"name", "Show"}});
    c.tick();
    CHECK(e.muted(voice));
    // An app started (apps are looked at every 2 s).
    std::vector<std::string> running;
    c.setAppLister([&] {
        Json list = Json::array();
        for (const auto& exe : running) list.push_back({{"exe", exe}, {"name", exe}, {"pid", 1}});
        return list;
    });
    ok(c, {{"cmd", "macroSet"}, {"name", "Chat"}, {"steps", {{{"cmd", "setFader"}, {"node", 10}, {"db", -20.0}}}}});
    ok(c, {{"cmd", "triggerAdd"}, {"trigger", {{"on", "appStart"}, {"exe", "discord.exe"}, {"macro", "Chat"}}}});
    c.tick();  // (what's running now: nothing started)
    running = {"Discord.exe"};
    std::this_thread::sleep_for(std::chrono::milliseconds(2100));
    c.tick();
    CHECK(std::fabs(e.fader(voice) + 20.0f) < 1e-4f);
    // Kept in a session.
    const Json s = ok(c, {{"cmd", "session"}})["session"];
    CHECK(s["macros"].contains("Go live") && s["triggers"].size() == 5);
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(s).empty());
        CHECK(ok(c2, {{"cmd", "macros"}})["macros"].size() == 4 && ok(c2, {{"cmd", "triggers"}})["triggers"].size() == 5);
    }
    // A macro removed: its triggers go too.
    ok(c, {{"cmd", "macroRemove"}, {"name", "Muted"}});
    CHECK(ok(c, {{"cmd", "triggers"}})["triggers"].size() == 2);
    // Recording without a path: the record folder's, or refused without one.
    CHECK(c.handle(Json{{"cmd", "record"}, {"node", 10}})["ok"] == false);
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
    ok(c, {{"cmd", "duckRemove"}, {"index", 0}});
    CHECK(e.duck(music) == 0.0f && ok(c, {{"cmd", "ducks"}})["ducks"].empty());
    ok(c, {{"cmd", "duckAdd"}, {"duck", {{"key", 10}, {"target", 20}}}});
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", 10}}}}});
    CHECK(ok(c, {{"cmd", "ducks"}})["ducks"].empty());
}
// Solo: the others cut but what feeds or is fed by the soloed (outputs never); not kept. Switching
// off and spacers: kept, undoable. OSC solo, with feedback.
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
    // OSC.
    CHECK(c.oscCommand({"/faider/strip/Voice/solo", {true}}).value()["cmd"] == "setSolo");
    control::OscServer listener;
    std::string error;
    CHECK(listener.start(0, error));
    ok(c, {{"cmd", "oscTargetAdd"}, {"host", "127.0.0.1"}, {"port", listener.port()}});
    ok(c, {{"cmd", "setSolo"}, {"node", 10}, {"solo", true}});
    std::vector<control::OscMessage> got;
    for (int i = 0; i < 100 && got.empty(); ++i) {
        for (auto& m : listener.take()) got.push_back(std::move(m));
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(got.size() == 1 && got[0].address == "/faider/strip/Voice/solo" && std::get<bool>(got[0].args[0]));
    listener.stop();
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

// The next reply (not an event) from a WebSocket.
std::optional<std::string> reply(control::WebSocketClient& client, int timeoutMs = 2000) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < until) {
        auto text = client.receive(100);
        if (text && !Json::parse(*text).contains("event")) return text;
    }
    return std::nullopt;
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

    // To OSC targets: a mute arrives as /faider/mute.
    control::OscServer listener;
    std::string error;
    CHECK(listener.start(0, error));
    CHECK(ok(c, {{"cmd", "oscTargetAdd"}, {"host", "127.0.0.1"}, {"port", listener.port()}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "oscTargetAdd"}, {"host", "127.0.0.1"}, {"port", 70000}})["ok"] == false);
    ok(c, {{"cmd", "setMute"}, {"node", 30}, {"muted", true}});
    std::vector<control::OscMessage> got;
    for (int i = 0; i < 100 && got.size() < 3; ++i) {  // (by id, then by name: /mute and /on)
        for (auto& m : listener.take()) got.push_back(std::move(m));
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(got.size() == 3 && got[0].address == "/faider/mute" && std::get<int32_t>(got[0].args[0]) == 30 && std::get<bool>(got[0].args[1]));
    CHECK(got[1].address == "/faider/strip/Speakers/mute" && std::get<bool>(got[1].args[0]));
    CHECK(got[2].address == "/faider/strip/Speakers/on" && !std::get<bool>(got[2].args[0]));
    CHECK(ok(c, {{"cmd", "oscTargets"}})["targets"].size() == 1);

    // To WebSocket clients: one client's change, the other hears it.
    control::WebSocketServer server;
    CHECK(server.start(0, error));
    control::WebSocketClient a, b;
    CHECK(a.connect("127.0.0.1", server.port(), "/", error) && b.connect("127.0.0.1", server.port(), "/", error));
    for (int i = 0; i < 50 && server.clients() < 2; ++i) {
        c.serve(&server, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    a.send(Json{{"cmd", "setFader"}, {"node", 10}, {"db", -9.0}, {"id", 1}}.dump());
    std::optional<Json> heard;
    for (int i = 0; i < 200 && !heard; ++i) {
        c.serve(&server, nullptr);
        if (auto text = b.receive(10)) {
            Json j = Json::parse(*text);
            if (j.value("event", "") == "fader" && j["db"] == -9.0) heard = j;  // (earlier events may come first)
        }
    }
    CHECK(heard && (*heard)["event"] == "fader" && (*heard)["db"] == -9.0);

    // Kept in the session.
    engine::Engine e2(48000.0, 256);
    control::Controller c2(e2);
    CHECK(c2.loadSession(c.session()).empty());
    CHECK(ok(c2, {{"cmd", "oscTargets"}})["targets"].size() == 1);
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

void webSocket() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    control::WebSocketServer server;
    std::string error;
    CHECK(server.start(0, error));
    std::atomic<bool> stop{false};
    std::thread control([&] {
        while (!stop) {
            c.serve(&server, nullptr);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });

    control::WebSocketClient client;
    CHECK(client.connect("127.0.0.1", server.port(), "/", error));
    CHECK(client.send(kGraph.dump()));
    auto answer = reply(client);
    CHECK(answer && Json::parse(*answer)["ok"] == true);
    CHECK(client.send(R"({"cmd":"graph","id":7})"));
    answer = reply(client);
    CHECK(answer && Json::parse(*answer)["id"] == 7 && Json::parse(*answer)["nodes"].size() == 3);

    // A big message (the 64-bit length form) both ways.
    Json big = {{"cmd", "nope"}, {"padding", std::string(200000, 'x')}};
    CHECK(client.send(big.dump()));
    answer = reply(client, 3000);
    CHECK(answer && Json::parse(*answer)["ok"] == false);

    // A page on another site is turned away; a local one is let in.
    control::WebSocketClient evil, local;
    const uint32_t refusedBefore = server.refused();
    CHECK(!evil.connect("127.0.0.1", server.port(), "/", error, 2000, "https://evil.example"));
    CHECK(server.refused() == refusedBefore + 1);
    CHECK(local.connect("127.0.0.1", server.port(), "/", error, 2000, "http://localhost:8080"));
    stop = true;
    control.join();
}

void osc() {
    control::OscMessage m{"/faider/param", {int32_t{10}, int32_t{1}, int32_t{0}, -12.5f}};
    const std::string packet = control::buildOsc(m);
    CHECK(packet.size() % 4 == 0);
    auto back = control::parseOsc(reinterpret_cast<const uint8_t*>(packet.data()), packet.size());
    CHECK(back.size() == 1 && back[0].address == "/faider/param" && back[0].args.size() == 4);
    CHECK(std::get<float>(back[0].args[3]) == -12.5f);
    // A bundle of two.
    std::string bundle = std::string("#bundle\0", 8) + std::string(8, '\0');
    for (const auto& msg : {m, control::OscMessage{"/faider/mute", {std::string("dev"), true}}}) {
        const std::string p = control::buildOsc(msg);
        const auto n = static_cast<uint32_t>(p.size());
        bundle += static_cast<char>(n >> 24) + std::string() + static_cast<char>(n >> 16) + static_cast<char>(n >> 8) + static_cast<char>(n);
        bundle += p;
    }
    auto two = control::parseOsc(reinterpret_cast<const uint8_t*>(bundle.data()), bundle.size());
    CHECK(two.size() == 2 && two[1].address == "/faider/mute" && std::get<bool>(two[1].args[1]));
    CHECK(control::parseOsc(reinterpret_cast<const uint8_t*>("junk"), 4).empty());

    auto cmd = control::Controller::fromOsc(m);
    CHECK(cmd && (*cmd)["cmd"] == "setParam" && (*cmd)["node"] == 10 && (*cmd)["value"] == -12.5);
    CHECK(!control::Controller::fromOsc({"/faider/param", {int32_t{1}}}));
    CHECK(!control::Controller::fromOsc({"/elsewhere", {}}));

    // Over UDP into a running controller.
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gate"}}, {{"modifier", "dev.faider.gain"}}}}});
    control::OscServer server;
    std::string error;
    CHECK(server.start(0, error));
    CHECK(control::sendOsc("127.0.0.1", server.port(), m));
    for (int i = 0; i < 100 && std::fabs(e.stack(graph::NodeId{10})->at(1).param(0) + 12.5f) > 1e-4f; ++i) {
        c.serve(nullptr, &server);
        e.process(256);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(std::fabs(e.stack(graph::NodeId{10})->at(1).param(0) + 12.5f) < 1e-4f);
}

// A stand-in for obs-websocket 5: password "secret"; scene "Gaming"; an event after identifying.
void obs() {
    control::WebSocketServer fake;
    std::string error;
    CHECK(fake.start(0, error));
    std::atomic<bool> stop{false};
    std::mutex lastMuteLock;
    Json lastMute;
    std::thread obsThread([&] {
        const std::string salt = "lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI=", challenge = "+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY=";
        while (!stop) {
            for (uint64_t client : fake.takeJoined())
                fake.send(client, Json{{"op", 0}, {"d", {{"obsWebSocketVersion", "5.5.0"}, {"rpcVersion", 1},
                                                         {"authentication", {{"challenge", challenge}, {"salt", salt}}}}}}.dump());
            for (const auto& msg : fake.take()) {
                Json m = Json::parse(msg.text);
                const int op = m["op"];
                if (op == 1) {
                    if (m["d"].value("authentication", "") == control::ObsClient::authFor("secret", salt, challenge)) {
                        fake.send(msg.client, Json{{"op", 2}, {"d", {{"negotiatedRpcVersion", 1}}}}.dump());
                        fake.send(msg.client, Json{{"op", 5}, {"d", {{"eventType", "CurrentProgramSceneChanged"}, {"eventIntent", 4},
                                                                     {"eventData", {{"sceneName", "Gaming"}}}}}}.dump());
                    }
                } else if (op == 6) {
                    const std::string type = m["d"]["requestType"];
                    Json response = {{"requestType", type}, {"requestId", m["d"]["requestId"]}};
                    if (type == "GetCurrentProgramScene") {
                        response["requestStatus"] = {{"result", true}, {"code", 100}};
                        response["responseData"] = {{"currentProgramSceneName", "Gaming"}};
                    } else if (type == "SetInputMute" && m["d"]["requestData"]["inputName"] == "Mic/Aux") {
                        response["requestStatus"] = {{"result", true}, {"code", 100}};
                        std::lock_guard<std::mutex> lock(lastMuteLock);
                        lastMute = m["d"]["requestData"];
                    } else {
                        response["requestStatus"] = {{"result", false}, {"code", 600}, {"comment", "No source was found"}};
                    }
                    fake.send(msg.client, Json{{"op", 7}, {"d", response}}.dump());
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });

    control::ObsClient wrong;
    CHECK(!wrong.connect("127.0.0.1", fake.port(), "guess", error, 1000));
    control::ObsClient none;
    CHECK(!none.connect("127.0.0.1", fake.port(), "", error, 1000) && error.find("password") != std::string::npos);

    control::ObsClient obs;
    CHECK(obs.connect("127.0.0.1", fake.port(), "secret", error));
    auto scene = obs.currentScene(error);
    CHECK(scene && *scene == "Gaming");
    CHECK(obs.setInputMute("Mic/Aux", true, error));
    CHECK(!obs.setInputMute("Nothing", true, error) && error.find("No source") != std::string::npos);

    // A rule: OBS switches to Gaming -> Faider bypasses the voice channel's gate.
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gate"}}}}});
    control::ObsBridge bridge(obs, c);
    bridge.add({"CurrentProgramSceneChanged", {{"sceneName", "Gaming"}}, {{"cmd", "setBypassed"}, {"node", 10}, {"slot", 0}, {"bypassed", true}}});
    bridge.add({"CurrentProgramSceneChanged", {{"sceneName", "Chatting"}}, {{"cmd", "nope"}}});
    CHECK(bridge.pump(1000) == 1);
    CHECK(bridge.replies().size() == 1 && bridge.replies()[0]["ok"] == true);
    e.process(256);
    CHECK(e.stack(graph::NodeId{10})->at(0).bypassed.load());

    // Through the controller's commands: connect, and a rule from Faider to OBS.
    CHECK(c.handle(Json{{"cmd", "obsConnect"}, {"port", fake.port()}, {"password", "guess"}})["ok"] == false);
    CHECK(ok(c, {{"cmd", "obsConnect"}, {"port", fake.port()}, {"password", "secret"}})["ok"] == true);
    CHECK(ok(c, {{"cmd", "obsStatus"}})["connected"] == true);
    CHECK(ok(c, {{"cmd", "obsRuleAdd"}, {"from", "faider"}, {"match", {{"event", "mute"}, {"node", 30}}}, {"request", "SetInputMute"},
                 {"data", {{"inputName", "Mic/Aux"}, {"inputMuted", "$muted"}}}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "obsRuleAdd"}, {"from", "elsewhere"}})["ok"] == false);
    ok(c, {{"cmd", "setMute"}, {"node", 30}, {"muted", true}});
    c.serve(nullptr, nullptr);
    {
        std::lock_guard<std::mutex> lock(lastMuteLock);
        CHECK(lastMute == Json({{"inputName", "Mic/Aux"}, {"inputMuted", true}}));
    }
    CHECK(ok(c, {{"cmd", "obsRules"}})["fromFaider"].size() == 1);
    const std::string session = c.session().dump();
    CHECK(session.find("SetInputMute") != std::string::npos);
    CHECK(session.find("secret") == std::string::npos);  // the password is never kept
    CHECK(ok(c, {{"cmd", "obsRuleRemove"}, {"from", "faider"}, {"index", 0}})["ok"] == true);
    stop = true;
    obsThread.join();
}

// The Stream Deck plugin under Node, between a stand-in Stream Deck and a running controller.
void streamDeck() {
    char node[MAX_PATH] = {};
    if (!SearchPathA(nullptr, "node.exe", nullptr, MAX_PATH, node, nullptr)) {
        std::printf("Stream Deck plugin: skipped (no Node.js)\n");
        return;
    }
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, kGraph);
    ok(c, {{"cmd", "setStack"}, {"node", 10}, {"slots", {{{"modifier", "dev.faider.gain"}}}}});
    control::WebSocketServer faider, deck;
    std::string error;
    CHECK(faider.start(0, error) && deck.start(0, error));

    SetEnvironmentVariableA("FAIDER_PORT", std::to_string(faider.port()).c_str());
    std::string command = std::string("\"") + node + "\" \"" FAIDER_STREAMDECK_PLUGIN "\" -port " + std::to_string(deck.port()) +
                          " -pluginUUID test-uuid -registerEvent registerPlugin -info {}";
    STARTUPINFOA si{sizeof si};
    PROCESS_INFORMATION pi{};
    CHECK(CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));

    bool registered = false, okShown = false;
    uint64_t deckClient = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < until && !okShown) {
        c.serve(&faider, nullptr);
        e.process(256);
        for (const auto& m : deck.take()) {
            Json j = Json::parse(m.text);
            if (j.value("event", "") == "registerPlugin" && j.value("uuid", "") == "test-uuid") {
                registered = true;
                deckClient = m.client;
                deck.send(deckClient, Json{{"event", "keyDown"}, {"action", "dev.faider.param"}, {"context", "key1"},
                                           {"payload", {{"settings", {{"node", 10}, {"slot", 0}, {"param", 0}, {"value", "-9"}}}}}}.dump());
            }
            if (j.value("event", "") == "showOk" && j.value("context", "") == "key1") okShown = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    e.process(256);
    std::printf("Stream Deck plugin: registered %d, key answered %d\n", registered, okShown);
    CHECK(registered);
    CHECK(okShown);
    CHECK(std::fabs(e.stack(graph::NodeId{10})->at(0).param(0) + 9.0f) < 1e-4f);
    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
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

// Mix-minus: a guest's feed has what feeds the main mix but the guest (and a bus the guest is in);
// stems are an output each with the strips given.
void mixMinus() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    auto node = [](uint32_t id, const char* kind, const char* name) { return Json{{"op", "addNode"}, {"id", id}, {"kind", kind}, {"name", name}, {"channels", 2}}; };
    auto wire = [](uint32_t from, uint32_t to) { return Json{{"op", "connect"}, {"from", from}, {"to", to}}; };
    ok(c, {{"cmd", "apply"},
           {"edits", {node(1, "channel", "Host"), node(2, "channel", "Guest"), node(3, "channel", "Music"), node(4, "output", "Main"),
                      node(5, "bus", "Talk"), wire(1, 4), wire(3, 4), wire(2, 5), wire(5, 4)}}});
    const Json r = ok(c, {{"cmd", "mixMinus"}, {"main", 4}, {"minus", {2}}, {"stems", {{"voice", {1, 2}}, {"music", {3}}}}});
    CHECK(r["made"].size() == 3);
    std::map<std::string, uint32_t> id;
    for (const auto& n : e.graph().nodes()) id[n.name] = n.id.value;
    auto feeds = [&](uint32_t from, const char* to) { return e.graph().hasEdge(graph::NodeId{from}, graph::NodeId{id[to]}); };
    CHECK(id.count("Minus Guest") && id.count("Stem Voice") && id.count("Stem Music") && !id.count("Stem Game"));
    CHECK(feeds(1, "Minus Guest") && feeds(3, "Minus Guest") && !feeds(2, "Minus Guest") && !feeds(5, "Minus Guest"));
    CHECK(feeds(1, "Stem Voice") && feeds(2, "Stem Voice") && feeds(3, "Stem Music") && !feeds(1, "Stem Music"));
    CHECK(c.handle(Json{{"cmd", "mixMinus"}, {"main", 1}, {"minus", {2}}})["ok"] == false);  // (a channel isn't a mix)
    CHECK(c.handle(Json{{"cmd", "mixMinus"}, {"main", 4}})["ok"] == false);                  // (nothing chosen)
    ok(c, {{"cmd", "undo"}});
    CHECK(!e.graph().find(graph::NodeId{id["Minus Guest"]}));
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

// Echo cancel added with no key: keyed from what the speakers play (not the mic cable, not an
// output the strip itself feeds).
void echoCancelKey() {
    engine::Engine e(48000.0, 256);
    CableDevices backend;
    devices::DeviceControl dc(backend);
    control::Controller c(e, &dc);
    ok(c, {{"cmd", "setup"}, {"listen", {"{spk}"}}, {"mics", {"{mic}"}}, {"cable", "{cin}"}});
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
    ok(c, {{"cmd", "setup"}, {"listen", {"{spk}"}}, {"mics", {"{mic}"}}, {"cable", "{cin}"}, {"apps", {{{"exe", "game.exe"}}}}});
    auto idOf = [&](const std::string& name) {
        for (const auto& n : e.graph().nodes())
            if (n.name == name) return n.id;
        return graph::NodeId{};
    };
    CHECK(c.devicesChanged()["added"].empty());  // (what's there at the first look isn't new)
    const size_t before = e.graph().nodes().size();

    // A mic plugged in: a source and channel, into the mic cable.
    backend.devices.push_back({"{usb}", "USB Mic", devices::Flow::Capture, true, true});
    Json r = c.devicesChanged();
    CHECK(r["added"] == Json::array({"USB Mic"}) && r["removed"].empty());
    CHECK(e.graph().nodes().size() == before + 2);
    const auto usbChannel = [&] {
        for (const auto& n : e.graph().nodes())
            if (n.kind == graph::NodeKind::Channel && n.name == "USB Mic") return n.id;
        return graph::NodeId{};
    }();
    CHECK(e.graph().hasEdge(usbChannel, idOf("Mic for apps")));
    CHECK(c.devicesChanged()["added"].empty());  // (once)

    // Headphones plugged in: an output fed what the first output is (the game).
    backend.devices.push_back({"{hp}", "USB Headset", devices::Flow::Render, true, true});
    r = c.devicesChanged();
    CHECK(r["added"] == Json::array({"USB Headset"}));
    bool fedGame = false;
    for (const auto& ed : e.graph().edges())
        if (!ed.key && ed.to == idOf("USB Headset") && e.graph().hasEdge(ed.from, idOf("Headphones"))) fedGame = true;
    CHECK(fedGame);
    // A cable connected isn't given a strip.
    backend.devices.push_back({"{c2}", "CABLE Input (VB-Audio Virtual Cable)", devices::Flow::Render, true, true});
    CHECK(c.devicesChanged()["added"].empty());

    // The first mic unplugged: its source and the channel it fed deleted.
    backend.devices[2].present = false;  // {mic}
    r = c.devicesChanged();
    CHECK(r["removed"] == Json::array({"Headset Mic"}));
    CHECK(!e.graph().find(idOf("Microphone")) && idOf("Microphone").value == 0);
    // Switched off (on purpose): kept.
    for (auto& d : backend.devices)
        if (d.id == "{usb}") d.present = d.enabled = false;
    CHECK(c.devicesChanged()["removed"].empty() && usbChannel.value && e.graph().find(usbChannel));

    // A VR headset's mic (by its hardware's name): given a strip, but never deleted (it goes
    // whenever SteamVR closes), even when it isn't listed at all.
    backend.devices.push_back({"{vr}", "Headset Microphone", devices::Flow::Capture, true, true, "Valve VR Radio & HMD Mic"});
    CHECK(c.devicesChanged()["added"] == Json::array({"Headset Microphone"}));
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

    // Off: nothing added or deleted; kept in the session.
    ok(c, {{"cmd", "setAutoDevices"}, {"on", false}});
    c.devicesChanged();
    backend.devices.push_back({"{m3}", "Other Mic", devices::Flow::Capture, true, true});
    CHECK(c.devicesChanged()["added"].empty());
    for (auto& d : backend.devices)
        if (d.id == "{spk}") d.present = false;
    CHECK(c.devicesChanged()["removed"].empty() && idOf("Headphones").value);
    const Json saved = c.session();
    CHECK(saved["autoDevices"] == false);
    control::Controller fresh(e, &dc);
    CHECK(fresh.loadSession(saved).empty());
    CHECK(ok(fresh, {{"cmd", "autoDevices"}})["on"] == false);
}

void setupAndPreflight() {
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
    CHECK(c.handle(Json{{"cmd", "setup"}})["ok"] == false);  // (nothing chosen)

    Json r = ok(c, {{"cmd", "setup"},
                    {"listen", {"{spk}"}},
                    {"mics", {"{mic}"}},
                    {"cable", "{cin}"},
                    {"apps", {{{"exe", "Game.exe"}, {"name", "Game"}}}}});
    std::map<std::string, const graph::Node*> byName;
    for (const auto& n : e.graph().nodes()) byName[n.name] = &n;
    CHECK(byName.count("Headphones") && byName["Headphones"]->deviceKey == "{spk}");
    CHECK(byName.count("Mic for apps") && byName["Mic for apps"]->deviceKey == "{cin}");
    CHECK(byName.count("Microphone") && byName.count("Game"));
    for (const char* out : {"Headphones", "Mic for apps"})  // (an output's sections: bus comp, EQ, width, limiter)
        CHECK(ok(c, {{"cmd", "stack"}, {"node", byName[out]->id.value}})["slots"].size() == 4);
    auto connected = [&](const char* from, const char* to) {
        for (const auto& edge : e.graph().edges())
            if (edge.from == byName[from]->id && edge.to == byName[to]->id) return true;
        return false;
    };
    CHECK(connected("Microphone", "Mic for apps") && !connected("Microphone", "Headphones"));
    CHECK(ok(c, {{"cmd", "appRules"}})["rules"].size() == 1);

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

// App rules: a program that plays gets a channel routed where its rule says, once; removing its
// source removes the rule; kept in the session.
void appRules() {
    engine::Engine e(48000.0, 256);
    control::Controller c(e);
    ok(c, {{"cmd", "apply"},
           {"edits",
            {{{"op", "addNode"}, {"id", 1}, {"kind", "source"}, {"name", "Mic"}},
             {{"op", "addNode"}, {"id", 30}, {"kind", "output"}, {"name", "Stream"}}}}});
    std::vector<Json> playing;
    c.setAppLister([&] { return Json(playing); });
    CHECK(c.handle(Json{{"cmd", "appRuleAdd"}, {"rule", {{"exe", "game.exe"}, {"to", 1}}}})["ok"] == false);  // (a source)
    CHECK(c.handle(Json{{"cmd", "appRuleAdd"}, {"rule", {{"exe", ""}, {"to", 30}}}})["ok"] == false);
    const Json rule = {{"cmd", "appRuleAdd"}, {"rule", {{"exe", "Game.exe"}, {"to", 30}}}};
    ok(c, rule);
    c.tick();
    CHECK(e.graph().nodes().size() == 2);  // not playing: nothing yet
    playing = {Json{{"exe", "game.exe"}, {"name", "The Game"}, {"pid", 42}}};
    ok(c, rule);  // (the same rule again: replaces it, and looks at once)
    CHECK(ok(c, {{"cmd", "appRules"}})["rules"].size() == 1);
    c.tick();
    const graph::Node* source = nullptr;
    for (const auto& n : e.graph().nodes())
        if (n.deviceKey == "app:game.exe") source = &n;
    CHECK(source && source->name == "The Game" && e.graph().nodes().size() == 4);
    if (!source) return;
    const graph::NodeId src = source->id, channel{src.value + 1};
    CHECK(e.graph().find(channel) && e.graph().find(channel)->kind == graph::NodeKind::Channel);
    bool routed = false;
    for (const auto& edge : e.graph().edges()) routed |= edge.from == channel && edge.to == graph::NodeId{30};
    CHECK(routed);
    ok(c, rule);
    c.tick();
    CHECK(e.graph().nodes().size() == 4);  // (has its channel: not again)

    const Json s = ok(c, {{"cmd", "session"}})["session"];
    CHECK(s["appRules"].size() == 1 && s["appRules"][0]["exe"] == "game.exe");
    {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        CHECK(c2.loadSession(s).empty() && ok(c2, {{"cmd", "appRules"}})["rules"].size() == 1);
    }
    // Its source removed: the rule goes, so the channel doesn't come back by itself.
    ok(c, {{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", src.value}}, {{"op", "removeNode"}, {"id", channel.value}}}}});
    CHECK(ok(c, {{"cmd", "appRules"}})["rules"].empty());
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
    c.serve(nullptr, nullptr);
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
    c.serve(nullptr, nullptr);
    CHECK(backend.now["{a}"].sampleRate == 48000);

    // All: the mic too (mono, 24-bit kept); the old one can't, said once and shown.
    ok(c, {{"cmd", "setRateSync"}, {"all", true}});
    CHECK(backend.now["{b}"] == (devices::DeviceFormat{48000, 24, 1, false}));
    CHECK(backend.now["{c}"].sampleRate == 44100);
    CHECK(count("rateSyncFailed") == 1);
    c.devicesChanged();
    c.serve(nullptr, nullptr);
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

// The activation light: a mic live to an output, then muted on the way; push to talk held;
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
    appRules();
    setupAndPreflight();
    autoDevices();
    echoCancelKey();
    combinators();
    mixMinus();
    headphoneEq();
    crypto();
    commands();
    stripsAndUndo();
    pluginsKept();
    hotkeys();
    oscByName();
    oscFeedback();
    macros();
    ducking();
    soloAndStrips();
    midi();
    events();
    scenes();
    recording();
    webSocket();
    osc();
    obs();
    streamDeck();
    return finish("ControlTest");
}
