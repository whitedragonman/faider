// The console UI, headless: its components are built and driven offscreen (never shown, so no
// window opens or takes focus), on an engine with no devices. Each view is rendered to an image to
// check it draws.

#include "Check.h"

#include "../ui/src/Encode.h"
#include "../ui/src/EventLog.h"
#include "../ui/src/Frames.h"
#include "../ui/src/Language.h"
#include "../ui/src/Model.h"
#include "../ui/src/SessionStore.h"
#include "../ui/src/SteamVr.h"
#include "../ui/src/Settings.h"
#include "../ui/src/Views.h"

#include "faider/hosts/Extensions.h"
#include "faider/windows/AppCapture.h"
#include "faider/windows/AudioBoost.h"
#include "faider/windows/WindowsDevices.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using namespace faider;
using namespace juce;

namespace {

// How much of an image isn't the background: drawing happened.
float drawn(const Image& image) {
    int differing = 0, total = 0;
    const Colour bg = ui::colours::background;
    for (int y = 0; y < image.getHeight(); y += 4)
        for (int x = 0; x < image.getWidth(); x += 4, ++total)
            if (image.getPixelAt(x, y).getARGB() != bg.getARGB()) ++differing;
    return total ? static_cast<float>(differing) / static_cast<float>(total) : 0.0f;
}

uint32_t idOf(ui::Model& m, const char* kind, size_t i = 0) { return m.nodes(kind).at(i)["id"].get<uint32_t>(); }

// The Audio tool's machine, as a stand-in: an ASIO driver among the clocks, two streams, VB-CABLE.
struct FakeAudio : ui::AudioSystem {
    std::string now = "asio:Fake ASIO";
    bool panelOpened = false, restarted = false;
    int cableRate = 48000, cableLatency = 7168, appliedRate = 0, appliedLatency = 0;
    std::vector<Clock> clocks() override {
        return {{"default", "Default playback device"}, {"device:{speakers}", "Speakers"}, {"asio:Fake ASIO", "Fake ASIO  (ASIO)"},
                {"builtin", "Built-in clock"}};
    }
    std::string clockKeyNow() override { return now; }
    std::string clockNow() override { return "Fake ASIO (ASIO), 48000 Hz, blocks of 256"; }
    std::vector<uint32_t> asioBufferSizes() override { return now.rfind("asio:", 0) == 0 ? std::vector<uint32_t>{64, 128, 256} : std::vector<uint32_t>{}; }
    uint32_t asioBufferNow() override { return 256; }
    bool asioControlPanel() override { return panelOpened = true; }
    std::vector<Stream> streams() override {
        return {{"Mic", "default", true, true, false, false, "", 0, 0, 0, 3.5}, {"Speakers", "master", false, true, true, false, "", 0, 0, 0, 0.0}};
    }
    Cable cable() override { return {true, cableRate, cableLatency}; }
    bool applyCable(int rate, int latency, bool& done, std::string&) override {
        appliedRate = rate;
        appliedLatency = latency;
        done = true;
        return true;
    }
    void restart() override { restarted = true; }
};

void console() {
    // (settings to a file of the check's own: the real one isn't touched)
    const File settingsFile = File::getSpecialLocation(File::tempDirectory).getChildFile("faider-console-test-settings.json");
    settingsFile.deleteFile();
    ui::settings::setFile(settingsFile);
    ui::tips::setOn(false);  // (pages as they are; tips are checked on their own)
    // (an extension, one whose section has its own window, outlives the engine running it)
    hosts::Extensions extensions;
    {
        std::string why;
        CHECK(!extensions.load(FAIDER_EDITOR_EXTENSION, why).empty());
    }
    engine::Engine engine(48000.0, 256);
    hosts::Catalog catalog;  // (shared, as the console shares it: plugins listed are plugins the controller can add)
    control::Controller controller(engine, nullptr, &catalog, &extensions);
    ui::Model model(controller, &catalog);
    ui::MainComponent main(model, "faider-scan.exe", "test");
    main.setSize(1280, 760);
    CHECK(!main.isOnDesktop());

    // One page: the desk fills the window (no tabs); nothing yet, it still draws (its hint).
    main.resized();
    CHECK(main.mixer().getWidth() == 1280);
    CHECK(drawn(main.mixer().createComponentSnapshot(main.mixer().getLocalBounds())) > 0.001f);

    // Building a chain through the model, then wiring it on the desk by clicks: a source, then a
    // strip; a strip's output jack, then another strip.
    CHECK(model.addNode("source", "Mic", 1, "default").empty());
    CHECK(model.addNode("channel", "Voice", 2).empty());
    CHECK(model.addNode("output", "Speakers", 2, "master").empty());
    model.dispatchPendingMessages();
    const uint32_t mic = idOf(model, "source"), voice = idOf(model, "channel"), speakers = idOf(model, "output");
    // In the order sound flows: the source left of the channel, the channel left of the output.
    CHECK(!main.mixer().nodeBounds(mic).isEmpty() && !main.mixer().nodeBounds(voice).isEmpty());
    CHECK(main.mixer().nodeBounds(mic).getRight() < main.mixer().nodeBounds(voice).getX());
    CHECK(main.mixer().nodeBounds(voice).getRight() < main.mixer().nodeBounds(speakers).getX());
    CHECK(main.mixer().click(mic).empty() && main.mixer().armed() == mic);
    CHECK(main.mixer().click(voice).empty());
    CHECK(model.connected(mic, voice));
    main.mixer().click(voice);
    main.mixer().click(speakers);
    CHECK(model.connected(voice, speakers));
    // Not allowed: an output into a channel. Refused, said why, nothing changed.
    main.mixer().click(speakers);
    main.mixer().click(voice);
    CHECK(main.mixer().armed() == 0);
    const std::string refused = model.lastError();
    std::printf("routing refusal: %s\n", refused.c_str());
    CHECK(!refused.empty());
    CHECK(!model.connected(speakers, voice));
    // A source straight into the output as well: allowed (an output mixes all that feed it).
    main.mixer().click(mic);
    CHECK(main.mixer().click(speakers).empty() && model.connected(mic, speakers));
    main.mixer().click(mic);
    main.mixer().click(speakers);
    CHECK(!model.connected(mic, speakers));
    // Clicking the same pair again disconnects.
    main.mixer().click(voice);
    CHECK(main.mixer().click(speakers).empty());
    CHECK(!model.connected(voice, speakers));
    main.mixer().click(voice);
    main.mixer().click(speakers);
    // Armed, then the same again: disarmed.
    main.mixer().click(mic);
    main.mixer().click(mic);
    CHECK(main.mixer().armed() == 0);

    // Many into one: two channels and a source all into a bus. Each wire runs on a track of its own
    // where it would lie on another; the sources can be put in another order.
    {
        CHECK(model.addNode("source", "Line", 2, "default").empty());
        CHECK(model.addNode("channel", "Game", 2).empty());
        CHECK(model.addNode("bus", "Mix", 2).empty());
        model.dispatchPendingMessages();
        const uint32_t line = idOf(model, "source", 1), game = idOf(model, "channel", 1), mix = idOf(model, "bus");
        for (auto [from, to] : {std::pair{voice, mix}, std::pair{game, mix}, std::pair{line, mix}}) {
            main.mixer().click(from);
            CHECK(main.mixer().click(to).empty());
        }
        model.dispatchPendingMessages();
        CHECK(model.connected(voice, mix) && model.connected(game, mix) && model.connected(line, mix));
        const int a = main.mixer().trackOf(voice, mix), b = main.mixer().trackOf(game, mix), c = main.mixer().trackOf(line, mix);
        CHECK(a >= 0 && b >= 0 && c >= 0 && a != b && b != c && a != c);
        // (the wires leave above the strips: the strips start below the tracks)
        CHECK(main.mixer().nodeBounds(voice).getY() > main.mixer().nodeBounds(mic).getY() - 1);
        CHECK(main.mixer().sourceOrder() == std::vector<uint32_t>({mic, line}));
        main.mixer().moveStrip(line, 0);  // (as dragging it to the top does)
        model.dispatchPendingMessages();
        CHECK(main.mixer().sourceOrder() == std::vector<uint32_t>({line, mic}));
        CHECK(main.mixer().nodeBounds(line).getY() < main.mixer().nodeBounds(mic).getY());
        CHECK(model.removeNode(mix).empty() && model.removeNode(game).empty() && model.removeNode(line).empty());
        model.dispatchPendingMessages();
    }

    // The strips: one per channel and output (a source has none); the fader and mute reach the engine.
    model.dispatchPendingMessages();
    CHECK(main.mixer().fader(voice) && main.mixer().fader(speakers) && !main.mixer().fader(mic));
    main.mixer().fader(voice)->setValue(-6.0, sendNotificationSync);
    CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 6.0f) < 0.05f);
    auto* mute = main.mixer().mute(speakers);
    mute->setToggleState(true, dontSendNotification);
    mute->onClick();
    CHECK(engine.muted(graph::NodeId{speakers}));
    CHECK(drawn(main.mixer().createComponentSnapshot(main.mixer().getLocalBounds())) > 0.05f);

    // Scenes from the mixer's bar: save, change, recall.
    main.mixer().saveScene("Show");
    CHECK(main.mixer().sceneBox().getNumItems() == 1 && main.mixer().sceneBox().getText() == "Show");
    main.mixer().fader(voice)->setValue(-30.0, sendNotificationSync);
    CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 30.0f) < 0.05f);
    main.mixer().recallButton().onClick();
    CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 6.0f) < 0.05f);

    // Pan on the strip; undo from the mixer's bar puts it back; redo again.
    model.dispatchPendingMessages();
    CHECK(main.mixer().pan(voice) != nullptr && main.mixer().pan(voice)->isEnabled());
    main.mixer().pan(voice)->setValue(-0.5, sendNotificationSync);
    CHECK(engine.pan(graph::NodeId{voice}) == -0.5f);
    model.dispatchPendingMessages();
    CHECK(main.mixer().undoButton().isEnabled());
    main.mixer().undoButton().onClick();
    CHECK(engine.pan(graph::NodeId{voice}) == 0.0f);
    model.dispatchPendingMessages();
    CHECK(main.mixer().pan(voice)->getValue() == 0.0);  // (the knob follows)
    CHECK(main.mixer().redoButton().isEnabled());
    main.mixer().redoButton().onClick();
    CHECK(engine.pan(graph::NodeId{voice}) == -0.5f);
    // Ctrl+Z on the window does the same.
    main.keyPressed(KeyPress('z', ModifierKeys::ctrlModifier, 0));
    CHECK(engine.pan(graph::NodeId{voice}) == 0.0f);

    // An output's loudness under its fader.
    engine.process(256);
    main.mixer().updateMeters();
    CHECK(main.mixer().loudness(speakers) && main.mixer().loudness(speakers)->getText().endsWith("LUFS"));
    CHECK(main.mixer().loudness(voice) && main.mixer().loudness(voice)->getText().isEmpty());

    // The strips: coloured, renamed; moved among their own kind (as a drag drops it).
    CHECK(main.mixer().stripOrder() == std::vector<uint32_t>({voice, speakers}));
    main.mixer().moveStrip(speakers, 0);  // (the only output: nowhere else to go)
    model.dispatchPendingMessages();
    CHECK(main.mixer().stripOrder() == std::vector<uint32_t>({voice, speakers}));
    CHECK(model.setColour(voice, "#3bb7b0").empty());
    CHECK(model.rename(voice, "Host").empty());
    model.dispatchPendingMessages();
    CHECK(model.node(voice)->value("name", "") == "Host");
    CHECK(ui::colours::forNode(*model.node(voice)) == Colour(0xff3bb7b0));
    main.mixer().undoButton().onClick();  // the rename
    main.mixer().undoButton().onClick();  // the colour
    model.dispatchPendingMessages();
    CHECK(model.node(voice)->value("name", "") == "Voice" && !model.node(voice)->contains("colour"));
    {
        CHECK(model.addNode("channel", "Game", 2).empty());
        model.dispatchPendingMessages();
        const uint32_t game = idOf(model, "channel", 1);
        CHECK(main.mixer().stripOrder() == std::vector<uint32_t>({voice, game, speakers}));
        main.mixer().moveStrip(game, 0);
        model.dispatchPendingMessages();
        CHECK(main.mixer().stripOrder() == std::vector<uint32_t>({game, voice, speakers}));
        CHECK(model.removeNode(game).empty());
        model.dispatchPendingMessages();
    }

    // The strip's features: FX slides its sections out beside it, in the desk (nothing floats: no
    // popout is asked for); the strips to its right move over to make room.
    std::unique_ptr<Component> popout;
    main.mixer().showPopout = [&](std::unique_ptr<Component> c, juce::Rectangle<int>) { popout = std::move(c); };
    ui::answer = [](const String&) { return true; };  // (questions answered yes: nothing opens)
    CHECK(main.mixer().fxButton(voice) != nullptr && main.mixer().fxButton(voice)->getButtonText() == "FX");
    const int speakersWas = main.mixer().nodeBounds(speakers).getX();
    main.mixer().fxButton(voice)->onClick();
    main.mixer().settle();
    auto* sections = main.mixer().drawer();
    CHECK(sections != nullptr && popout == nullptr && model.selected() == voice && main.mixer().drawerNode() == voice);
    CHECK(sections && sections->getParentComponent() != nullptr && sections->getWidth() == 470);
    CHECK(main.mixer().nodeBounds(speakers).getX() >= speakersWas + 470);
    CHECK(main.mixer().fxButton(voice)->getToggleState() && sections && sections->closeButton().isVisible());
    if (!sections) return;
    CHECK(sections->target() == voice);
    model.select(speakers);  // the popout stays on its strip whatever's selected
    CHECK(sections->target() == voice);

    // Its sections: add one, apply a preset, turn a knob, switch a section out.
    model.dispatchPendingMessages();
    sections->rebuild();
    CHECK(sections->addBox().getNumItems() == 21);  // (20 built-ins and the test extension's)
    sections->addBox().setSelectedItemIndex(5, sendNotificationSync);  // dev.faider.gate (the 6th built-in)
    model.dispatchPendingMessages();
    CHECK(engine.stack(graph::NodeId{voice})->size() == 1);
    CHECK(std::string(engine.stack(graph::NodeId{voice})->at(0).id()) == "dev.faider.gate");
    sections->presetBox().setSelectedId(1, sendNotificationSync);  // BROADCAST
    model.dispatchPendingMessages();
    sections->rebuild();
    CHECK(engine.stack(graph::NodeId{voice})->size() == 10);
    CHECK(sections->slotCount() == 10);
    model.sync();
    model.dispatchPendingMessages();
    CHECK(main.mixer().fxButton(voice)->getButtonText() == "FX 7/10");  // BROADCAST: drive, noise, auto-level out
    auto* threshold = sections->paramSlider(5, 0);  // the compressor's threshold
    CHECK(threshold != nullptr);
    if (threshold) {
        threshold->setValue(-30.0, sendNotificationSync);
        engine.process(256);
        CHECK(std::fabs(engine.stack(graph::NodeId{voice})->at(5).param(0) + 30.0f) < 0.01f);
    }
    // A choice is a drop-down with the modifier's own names: noise reduction's type.
    auto* type = sections->paramChoice(3, 1);
    CHECK(type && type->getNumItems() == 2 && type->getItemText(1) == "Spectral");
    if (type) {
        type->setSelectedItemIndex(1, sendNotificationSync);
        engine.process(256);
        CHECK(engine.stack(graph::NodeId{voice})->at(3).param(1) == 1.0f);
    }
    auto* in = sections->bypassButton(5);
    CHECK(in && in->getToggleState());
    if (in) {
        in->setToggleState(false, dontSendNotification);
        in->onClick();
        engine.process(256);
        CHECK(engine.stack(graph::NodeId{voice})->at(5).bypassed.load());
    }
    CHECK(model.moveSection(voice, 5, -1).empty());
    CHECK(std::string(engine.stack(graph::NodeId{voice})->at(4).id()) == "dev.faider.compressor");
    CHECK(model.removeSection(voice, 0).empty());
    CHECK(engine.stack(graph::NodeId{voice})->size() == 9);
    CHECK(drawn(sections->createComponentSnapshot(sections->getLocalBounds())) > 0.05f);

    // A plugin with its own window: its parameters here all the same (no plugin windows).
    {
        CHECK(model.addSection(voice, "test.editor").empty());
        model.dispatchPendingMessages();
        sections->rebuild();
        const auto last = static_cast<uint32_t>(sections->slotCount() - 1);
        bool all = true;
        for (uint32_t p = 0; p < 40; ++p) all = all && sections->paramSlider(last, p) != nullptr;
        CHECK(all && sections->paramSlider(4, 0) != nullptr);
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            sections->setSize(470, 2400);
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile("plugin-controls.png"));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(sections->createComponentSnapshot(sections->getLocalBounds()), out);
            sections->setSize(470, 700);
        }
        // And its own window (never shown here: nothing takes focus), headed by what it works on.
        CHECK(sections->windowButton(last) == nullptr && sections->windowButton(4) == nullptr);  // (none offered yet; Faider's own have none)
        {
            ui::PluginWindows windows(model, false);
            model.openWindow = [&](uint32_t n, uint32_t s) { return windows.open(n, s); };
            sections->rebuild();
            auto* button = sections->windowButton(last);
            CHECK(button != nullptr && button->getButtonText() == "Window" && sections->windowButton(4) == nullptr);
            if (button) button->onClick();
            const String place = String(last + 1) + " of " + String(last + 1);
            CHECK(windows.count() == 1 && windows.header(0) == "Voice  " + place + "  Big Plugin");
            CHECK(windows.title(0) == String::fromUTF8("Voice \xe2\x80\xba Big Plugin"));
            CHECK(engine.stack(graph::NodeId{voice})->at(last).editorOpen());
            CHECK(windows.open(voice, last) && windows.count() == 1);  // (again: the same window)
            if (auto* body = windows.content(0)) {
                CHECK(body->getWidth() >= 300 && body->getHeight() >= 200);  // (the plugin's 300 x 200, and the strip along the top)
                if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
                    FileOutputStream out(File(folder).getChildFile("plugin-window.png"));
                    out.setPosition(0);
                    out.truncate();
                    PNGImageFormat().writeImageToStream(body->createComponentSnapshot(body->getLocalBounds()), out);
                }
            }
            // Its In is the section's bypass.
            if (auto* in = windows.inButton(0)) {
                in->setToggleState(false, dontSendNotification);
                in->onClick();
                engine.process(256);
                CHECK(engine.stack(graph::NodeId{voice})->at(last).bypassed.load());
                CHECK(model.setBypassed(voice, last, false).empty());
            }
            // Moved up: the window follows it, its editor open on the rebuilt section.
            CHECK(model.moveSection(voice, last, -1).empty());
            windows.follow();
            CHECK(windows.count() == 1 && windows.slot(0) == last - 1 && engine.stack(graph::NodeId{voice})->at(last - 1).editorOpen());
            CHECK(windows.header(0).contains(String(last) + " of "));
            // Another section added: still open (on the rebuilt stack).
            CHECK(model.addSection(voice, "dev.faider.width").empty());
            windows.follow();
            CHECK(windows.count() == 1 && engine.stack(graph::NodeId{voice})->at(last - 1).editorOpen());
            CHECK(model.removeSection(voice, last + 1).empty());
            CHECK(model.moveSection(voice, last - 1, +1).empty());
            windows.follow();
            // Removed: its window goes.
            CHECK(model.removeSection(voice, last).empty());
            windows.follow();
            CHECK(windows.count() == 0);
            model.openWindow = nullptr;
        }
        model.dispatchPendingMessages();
        sections->rebuild();
    }

    // Pictures of the pages, for a person to look at (FAIDER_SNAPSHOTS=<folder>).
    if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
        main.resized();
        auto save = [&](Component& c, const char* name) {
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile(name));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(c.createComponentSnapshot(c.getLocalBounds()), out);
        };
        engine.process(256);
        // A fuller desk for the picture: a second channel from what the speakers play, and a bus.
        CHECK(model.addNode("source", "Music", 2, "app:Spotify.exe").empty());
        CHECK(model.addNode("channel", "Music", 2).empty());
        CHECK(model.addNode("bus", "Stream", 2).empty());
        model.dispatchPendingMessages();
        const uint32_t music = idOf(model, "source", 1), musicCh = idOf(model, "channel", 1), stream = idOf(model, "bus");
        main.mixer().click(music);
        main.mixer().click(musicCh);
        main.mixer().click(musicCh);
        main.mixer().click(stream);
        main.mixer().click(voice);
        main.mixer().click(stream);
        main.mixer().click(stream);
        main.mixer().click(speakers);
        model.setPan(voice, -0.4f);
        model.dispatchPendingMessages();
        main.mixer().updateMeters();
        save(main, "desk.png");
        save(*sections, "sections.png");
        for (uint32_t n : {stream, musicCh, music}) model.removeNode(n);
        model.dispatchPendingMessages();
    }

    // FX again: the sections slide back and the strips close up; Close in their header does the same.
    main.mixer().fxButton(voice)->onClick();
    main.mixer().settle();
    CHECK(main.mixer().drawer() == nullptr && main.mixer().nodeBounds(speakers).getX() == speakersWas);
    CHECK(!main.mixer().fxButton(voice)->getToggleState());
    main.mixer().fxButton(voice)->onClick();
    main.mixer().settle();
    CHECK(main.mixer().drawer() != nullptr);
    if (main.mixer().drawer()) main.mixer().drawer()->closeButton().onClick();
    main.mixer().settle();
    CHECK(main.mixer().drawer() == nullptr);
    sections = nullptr;

    // The Audio tool: what runs the audio (here an ASIO driver), its buffer and control panel, the
    // streams, VB-CABLE; a new choice is kept for the next start, and Restart now asks for one.
    {
        FakeAudio fake;
        main.setAudioSystem(&fake);
        CHECK(main.audio() != nullptr);
        auto& audio = *main.audio();
        CHECK(audio.clockBox().getNumItems() == 4 && audio.clockBox().getText() == "Fake ASIO  (ASIO)");
        CHECK(audio.asioBufferBox().isVisible() && audio.asioBufferBox().isEnabled() && audio.asioBufferBox().getNumItems() == 3);
        CHECK(audio.asioBufferBox().getSelectedId() == 256 && audio.controlPanelButton().isEnabled());
        audio.controlPanelButton().onClick();
        CHECK(fake.panelOpened);
        audio.asioBufferBox().setSelectedId(128, sendNotificationSync);
        CHECK(ui::settings::getInt("asioBuffer", 0) == 128 && audio.restartButton().isVisible());
        CHECK(audio.clockNote().getText().contains("restart"));
        audio.restartButton().onClick();
        CHECK(fake.restarted);
        // The built-in clock chosen: its rate and block shown and kept; ASIO's buffer hidden.
        audio.clockBox().setSelectedItemIndex(3, sendNotificationSync);
        CHECK(ui::settings::get("clock") == "builtin");
        CHECK(audio.rateBox().isVisible() && audio.blockBox().isVisible() && !audio.asioBufferBox().isVisible());
        audio.rateBox().setSelectedId(96000, sendNotificationSync);
        audio.blockBox().setSelectedId(256, sendNotificationSync);
        CHECK(ui::settings::getInt("builtinRate", 0) == 96000 && ui::settings::getInt("builtinBlock", 0) == 256);
        CHECK(audio.streamRows() == 2);
        // VB-CABLE: as it is; a change waits for Apply, which asks for it.
        CHECK(audio.cableRateBox().getSelectedId() == 48000 && audio.cableLatencyBox().getSelectedId() == 7168 && !audio.cableApplyButton().isEnabled());
        audio.cableRateBox().setSelectedId(44100, sendNotificationSync);
        CHECK(audio.cableApplyButton().isEnabled() && audio.cableNote().getText() == "Not applied");
        audio.cableApplyButton().onClick();
        CHECK(fake.appliedRate == 44100 && fake.appliedLatency == 7168 && audio.cableNote().getText() == "Applying...");
        std::vector<std::string> opened;
        main.showTool = [&](Component&, const String& title) { opened.push_back(title.toStdString()); };
        main.openTool("audio");
        CHECK(opened == std::vector<std::string>({"Settings"}) && main.settingsPanel().page() == "audio");
        CHECK(audio.getParentComponent() == &main.settingsPanel() && audio.getWidth() > 900);
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile("settings-audio.png"));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(main.settingsPanel().createComponentSnapshot(main.settingsPanel().getLocalBounds()), out);
        }
        main.setAudioSystem(nullptr);
        main.showTool = nullptr;
    }

    // Settings: one window, a page each (General, Audio, Devices, Plugins, MIDI); every tool opens it
    // at its page (caught here, so nothing opens).
    {
        std::vector<std::string> opened;
        main.showTool = [&](Component& view, const String& title) {
            opened.push_back(title.toStdString());
            CHECK(&view == &main.settingsPanel() && view.getWidth() > 0 && view.getHeight() > 0);
        };
        auto& panel = main.settingsPanel();
        for (auto [tool, page] : {std::pair{"devices", "devices"}, std::pair{"plugins", "plugins"}, std::pair{"midi", "midi"},
                                  std::pair{"settings", "general"}, std::pair{"audio", "audio"}}) {
            main.openTool(tool);
            CHECK(panel.page() == page && panel.pageButton(page) && panel.pageButton(page)->getToggleState());
        }
        CHECK(opened.size() == 5 && std::all_of(opened.begin(), opened.end(), [](const std::string& t) { return t == "Settings"; }));
        // A page's view in the window; the others out of it; Audio without its machine: said so.
        main.openTool("devices");
        CHECK(main.devices().getParentComponent() == &panel && main.midi().getParentComponent() != &panel);
        main.openTool("audio");
        CHECK(main.audio() == nullptr && main.devices().getParentComponent() != &panel);
        // Pressing a page's button shows it.
        panel.pageButton("plugins")->onClick();
        CHECK(panel.page() == "plugins" && main.plugins().getParentComponent() == &panel);
        CHECK(!main.devices().isShowing() && !main.midi().isShowing());  // (not on the desk)
        // The window is the Settings' size, not the smallest a window can be.
        const auto got = main.toolWindowContentSize("settings"), want = ui::MainComponent::toolSize("settings");
        std::printf("settings window: %dx%d\n", got.getWidth(), got.getHeight());
        CHECK(got.getWidth() == want.getWidth() && got.getHeight() == want.getHeight());
    }

    // Pre-flight: its checks listed, each with a light; a failing one has its fix.
    {
        CHECK(main.preflight().run() >= 0 && main.preflight().rows() >= 2);
    }

    // Zoom: kept and applied to every window. Start with Windows: a Run value (this test's own name).
    // Windows audio: its priority shown (read only; the boost isn't started here).
    {
        auto& s = main.settings();
        s.zoomBox().setSelectedId(125, sendNotificationSync);
        CHECK(ui::settings::getInt("zoom", 0) == 125 && std::abs(Desktop::getInstance().getGlobalScaleFactor() - 1.25f) < 0.001f);
        s.zoomBox().setSelectedId(100, sendNotificationSync);
        CHECK(std::abs(Desktop::getInstance().getGlobalScaleFactor() - 1.0f) < 0.001f);
        ui::SettingsView::startupName = L"Faider ConsoleTest";
        s.startWithWindowsButton().setToggleState(true, dontSendNotification);
        s.startWithWindowsButton().onClick();
        CHECK(windows::startup::enabled(L"Faider ConsoleTest"));
        s.startWithWindowsButton().setToggleState(false, dontSendNotification);
        s.startWithWindowsButton().onClick();
        CHECK(!windows::startup::enabled(L"Faider ConsoleTest"));
        s.showBoost();
        CHECK(s.boostLabel().getText().isNotEmpty());
        // Pin to one core: kept for the next Boost.
        s.pinButton().setToggleState(true, dontSendNotification);
        s.pinButton().onClick();
        CHECK(ui::settings::getInt("boostPin", 0) == 1);
        s.pinButton().setToggleState(false, dontSendNotification);
        s.pinButton().onClick();
        CHECK(ui::settings::getInt("boostPin", 1) == 0);
        // A problem report: versions and the settings, zipped.
        {
            const File zip = File::getSpecialLocation(File::tempDirectory).getChildFile("faider-report-test.zip");
            CHECK(ui::SettingsView::saveReport(zip).isEmpty());
            ZipFile z(zip);
            CHECK(z.getEntry("versions.txt") != nullptr);
            zip.deleteFile();
        }
    }

    // Mix-minus: opened from an output's menu with it as the main mix; a strip's Minus and a stem
    // build their outputs.
    {
        main.mixer().onTool("mixminus:" + String(speakers));
        auto& mm = main.mixMinus();
        CHECK(mm.rows() >= 1);
        size_t row = 0;
        while (row < mm.rows() && mm.rowNode(row) != voice) ++row;
        CHECK(row < mm.rows());
        if (row < mm.rows()) {
            const size_t before = model.nodes("output").size();
            mm.minus(row).setToggleState(true, dontSendNotification);
            mm.stem(row).setSelectedItemIndex(1, dontSendNotification);  // Voice
            mm.buildButton().onClick();
            CHECK(mm.resultLabel().getText() == "Built");
            model.dispatchPendingMessages();
            CHECK(model.nodes("output").size() == before + 2);
            CHECK(model.run(control::Json{{"cmd", "undo"}}).empty());
            model.dispatchPendingMessages();
        }
    }

    // Updates: GitHub's reply read; versions compared part by part; the General page says what it
    // found (a newer one: Download, and the app told). No network here: replies are made up.
    {
        ui::update::Release r;
        CHECK(ui::update::parse(R"({"tag_name":"v0.2.0","html_url":"https://github.com/whitedragonman/faider/releases/tag/v0.2.0"})", r));
        CHECK(r.version == "0.2.0" && r.url.endsWith("v0.2.0"));
        CHECK(!ui::update::parse(R"({"message":"Not Found"})", r) && !ui::update::parse("not json", r));
        CHECK(ui::update::newer("0.1.10", "0.1.9") && ui::update::newer("1.0", "0.9.9") && ui::update::newer("0.1.1", "0.1"));
        CHECK(!ui::update::newer("0.1.0", "0.1.0") && !ui::update::newer("0.1.0", "0.2.0") && !ui::update::newer("0.1.0-beta", "0.1.0"));
        auto& general = main.settings();
        String told;
        general.onNewVersion = [&](const String& v) { told = v; };
        general.showRelease({"0.1.0", "x"}, {});
        CHECK(general.updateLabel().getText() == "Up to date" && !general.downloadButton().isVisible() && told.isEmpty());
        general.showRelease({}, "GitHub answered 500");
        CHECK(general.updateLabel().getText() == "Couldn't check: GitHub answered 500");
        general.showRelease({"99.0.0", "https://example.invalid/r"}, {});
        CHECK(general.updateLabel().getText() == "Faider 99.0.0 is out" && general.downloadButton().isVisible() && told == "99.0.0");
        CHECK(!ui::update::due());  // (just checked)
        general.updateCheckButton().setToggleState(false, sendNotificationSync);
        CHECK(ui::settings::getInt("updateCheck", 1) == 0);
        ui::settings::set("updateCheckedAt", "0");
        CHECK(!ui::update::due());  // (switched off)
        general.updateCheckButton().setToggleState(true, sendNotificationSync);
        CHECK(ui::update::due());
        general.onNewVersion = nullptr;
    }
    // Notices: shown in the corner, at most four; a kind switched off isn't shown.
    {
        auto& n = main.notices();
        n.add("scenes", "Scene: Live");
        CHECK(n.count() == 1 && n.isVisible() && n.getHeight() == ui::Notices::kHeight && n.getRight() <= main.getWidth());
        for (int i = 0; i < 5; ++i) n.add("macros", "Macro " + String(i));
        CHECK(n.count() == 4 && n.text(3) == "Macro 4");
        ui::Notices::enable("clip", false);
        n.add("clip", "Clipping: Voice", true);
        CHECK(n.text(3) == "Macro 4");
        ui::Notices::enable("clip", true);
    }

    // Find (Ctrl+K): a settings page by what's on it; Enter opens it and the palette closes.
    {
        CHECK(main.keyPressed(KeyPress('k', ModifierKeys::commandModifier, 0)));
        auto& p = main.palette();
        CHECK(p.isVisible() && p.shown().size() > 5);
        p.search("sync rate");
        CHECK(p.shown().size() == 1 && p.item(p.shown()[0]).title.contains("Devices"));
        p.runSelected();
        CHECK(!p.isVisible() && main.settingsPanel().page() == "devices");
        main.openPalette();
        p.search("no such thing at all");
        CHECK(p.shown().empty());
        p.runSelected();  // (nothing to run)
        main.palette().close();
        CHECK(!p.isVisible());
    }

    // Hotkeys: added from the page, the key set by pressing it (one without Ctrl, Alt or an F key
    // refused), its action and strip chosen; the controller has it all.
    {
        auto& keys = main.hotkeys();
        main.openTool("hotkeys");
        keys.refresh();
        CHECK(keys.rows() == 0);
        keys.addButton().onClick();
        CHECK(keys.rows() == 1 && keys.capturing() == 0 && keys.keyButton(0)->getButtonText() == "Press keys");
        CHECK(keys.keyPressed(KeyPress('t', ModifierKeys(), 0)));  // (no Ctrl or Alt: not taken)
        CHECK(keys.capturing() == 0 && keys.statusLabel(0)->getText().isNotEmpty());
        const KeyPress chord('t', ModifierKeys::ctrlModifier | ModifierKeys::altModifier, 0);
        CHECK(keys.keyPressed(chord));
        auto list = controller.handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"];
        CHECK(list.size() == 1 && list[0]["action"] == "talk" && list[0]["node"] == voice);
        CHECK(KeyPress::createFromDescription(String(list[0]["key"].get<std::string>())) == chord);
        CHECK(keys.capturing() == -1 && keys.keyButton(0)->getButtonText() == String(list[0]["key"].get<std::string>()).toUpperCase());
        // Another action: mute, on the speakers.
        keys.actionBox(0)->setSelectedItemIndex(0, sendNotificationSync);
        keys.targetBox(0)->setSelectedItemIndex(1, sendNotificationSync);
        list = controller.handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"];
        CHECK(list[0]["action"] == "mute" && list[0]["node"] == speakers);
        // What Windows said shows on its row.
        keys.statusOf = [](size_t) { return String("In use"); };
        keys.refresh();
        CHECK(keys.statusLabel(0)->getText() == "In use");
        keys.statusOf = nullptr;
        // Pressing it (as the console does when Windows reports it): the speakers muted, then not.
        const bool was = engine.muted(graph::NodeId{speakers});
        controller.handle(control::Json{{"cmd", "hotkeyPress"}, {"index", 0}});
        CHECK(engine.muted(graph::NodeId{speakers}) != was);
        controller.handle(control::Json{{"cmd", "hotkeyPress"}, {"index", 0}});
        CHECK(engine.muted(graph::NodeId{speakers}) == was);
        keys.refresh();
        CHECK(keys.rows() == 1);
        keys.keyButton(0)->onClick();
        CHECK(keys.keyPressed(KeyPress(KeyPress::escapeKey)) && keys.capturing() == -1);
        // Two with one key: the second says so. Delete while capturing: no key, the row kept.
        model.run(control::Json{{"cmd", "hotkeyAdd"}, {"hotkey", {{"key", list[0]["key"]}, {"action", "overlay"}}}});
        keys.refresh();
        CHECK(keys.rows() == 2 && keys.statusLabel(1)->getText().startsWith("Same key as"));
        keys.keyButton(1)->onClick();
        CHECK(keys.keyPressed(KeyPress(KeyPress::deleteKey)) && keys.capturing() == -1);
        CHECK(controller.handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"][1]["key"] == "");
        CHECK(keys.rows() == 2 && keys.statusLabel(1)->getText().isEmpty());
        model.run(control::Json{{"cmd", "hotkeyRemove"}, {"index", 1}});
        CHECK(ui::HotkeysView::fixedKeys().size() == 4);
        // (the remove button)
        model.run(control::Json{{"cmd", "hotkeyRemove"}, {"index", 0}});
        keys.refresh();
        CHECK(keys.rows() == 0);
    }

    // The mini mixer: the outputs until strips are chosen; then those, in the desk's order. Its
    // fader and mute work the strip; changes made elsewhere show on it.
    {
        ui::settings::set("mini", "");
        ui::MiniMixer mini(model);
        CHECK(mini.strips() == 1 && mini.stripId(0) == speakers);
        ui::MiniMixer::choose(voice, true);
        ui::MiniMixer::choose(speakers, true);
        CHECK(ui::MiniMixer::isChosen(voice) && ui::MiniMixer::chosen().size() == 2);
        mini.refresh();
        CHECK(mini.strips() == 2 && mini.stripId(0) == voice && mini.stripId(1) == speakers);
        CHECK(mini.getWidth() >= 2 * 72);
        mini.fader(0)->setValue(-6.0, sendNotificationSync);
        CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 6.0f) < 0.01f);
        const bool was = engine.muted(graph::NodeId{voice});
        mini.mute(0)->setToggleState(!was, dontSendNotification);
        mini.mute(0)->onClick();
        CHECK(engine.muted(graph::NodeId{voice}) == !was);
        model.setMute(voice, was);
        model.setFader(voice, 0.0f);
        model.dispatchPendingMessages();
        CHECK(mini.mute(0)->getToggleState() == was && std::fabs(mini.fader(0)->getValue()) < 0.01);
        mini.tick();  // (reads the meters)
        bool opened = false, pinned = false;
        mini.onOpen = [&] { opened = true; };
        mini.onPin = [&](bool on) { pinned = on; };
        mini.openButton().onClick();
        mini.pinButton().setToggleState(true, dontSendNotification);
        mini.pinButton().onClick();
        CHECK(opened && pinned);
        ui::MiniMixer::choose(voice, false);
        CHECK(!ui::MiniMixer::isChosen(voice));

        // SteamVR's dashboard panel (no SteamVR here): drawn as RGBA; a controller's pointer on a
        // mute mutes, and dragged on a fader moves it.
        ui::MiniMixer::choose(voice, true);
        ui::VrPanel panel(model);
        panel.refresh();
        const auto& rgba = panel.render();
        CHECK(rgba.size() == static_cast<size_t>(panel.getWidth() * panel.getHeight() * 4) && rgba[3] == 255);
        CHECK(panel.mixer().strips() >= 1 && panel.mixer().stripId(0) == voice);
        if (panel.mixer().strips() >= 1) {
            auto centreOf = [&](Component* c) { return panel.getLocalPoint(c, c->getLocalBounds().getCentre()).toFloat(); };
            const bool before = engine.muted(graph::NodeId{voice});
            panel.pointerDown(centreOf(panel.mixer().mute(0)));
            panel.pointerUp(centreOf(panel.mixer().mute(0)));
            CHECK(engine.muted(graph::NodeId{voice}) == !before);
            model.setMute(voice, before);
            Slider* f = panel.mixer().fader(0);
            const auto top = panel.getLocalPoint(f, Point<int>(f->getWidth() / 2, 2)).toFloat();
            const auto low = panel.getLocalPoint(f, Point<int>(f->getWidth() / 2, f->getHeight() * 3 / 4)).toFloat();
            panel.pointerDown(top);
            const float high = engine.fader(graph::NodeId{voice});
            panel.pointerMove(low);
            panel.pointerUp(low);
            CHECK(engine.fader(graph::NodeId{voice}) < high - 3.0f);
            model.setFader(voice, 0.0f);
        }
        // The mic badge's place, from the panel's Badge row.
        {
            ui::VrBadge::defaults(ui::VrBadge::Head).save();
            ui::VrPanel badgePanel(model);
            int placed = 0;
            badgePanel.onBadge = [&] { ++placed; };
            auto press = [&](int i) {
                Button& b = badgePanel.badgeButton(i);
                const auto at = badgePanel.getLocalPoint(&b, b.getLocalBounds().getCentre()).toFloat();
                badgePanel.pointerDown(at);
                badgePanel.pointerUp(at);
            };
            CHECK(badgePanel.badge().anchor == ui::VrBadge::Head && badgePanel.badge().y == -12);
            press(3);  // up
            press(5);  // nearer
            CHECK(placed == 2 && badgePanel.badge().y == -10 && badgePanel.badge().dist == 45);
            CHECK(ui::VrBadge::load().y == -10 && ui::VrBadge::load().dist == 45);  // kept
            const auto m = badgePanel.badge().matrix();
            CHECK(std::abs(m[3] + 0.12f) < 1e-5f && std::abs(m[7] + 0.10f) < 1e-5f && std::abs(m[11] + 0.45f) < 1e-5f);
            press(0);  // on the left hand
            CHECK(badgePanel.badge().anchor == ui::VrBadge::LeftHand && badgePanel.badge().size == 10);
            press(0);
            press(0);  // right hand, then off
            CHECK(badgePanel.badge().anchor == ui::VrBadge::Off && !badgePanel.badgeButton(1).isEnabled());
            press(0);  // back on the head
            for (int i = 0; i < 60; ++i) press(5);  // never behind you
            CHECK(badgePanel.badge().anchor == ui::VrBadge::Head && badgePanel.badge().dist == 20);
            ui::VrBadge::defaults(ui::VrBadge::Head).save();
        }
        ui::MiniMixer::choose(voice, false);
        ui::settings::set("mini", "");
    }

    // The overlay: the channels a mic feeds (an app's isn't one), live or muted, and the scenes.
    {
        if (!model.connected(mic, voice)) model.toggleRoute(mic, voice);
        ui::Overlay overlay(model);
        CHECK(overlay.mics() == std::vector<uint32_t>{voice});
        CHECK(!overlay.isOnDesktop());
        const size_t before = overlay.sceneKeys();  // (the scenes saved earlier)
        CHECK(model.run(control::Json{{"cmd", "sceneSave"}, {"name", "Live"}}).empty());
        model.dispatchPendingMessages();
        CHECK(overlay.sceneKeys() == before + 1 && overlay.sceneKey(0)->getButtonText() == "Live");
        model.setMute(voice, true);
        overlay.sceneKey(0)->onClick();  // (recalls it: the voice live again, as saved)
        CHECK(!engine.muted(graph::NodeId{voice}));
        overlay.tick();
        Image shot(Image::ARGB, overlay.getWidth(), overlay.getHeight(), true, SoftwareImageType());
        {
            Graphics g(shot);
            overlay.paint(g);
        }
        CHECK(shot.getPixelAt(overlay.getWidth() / 2, 3).getAlpha() > 0);
        main.mixer().deleteScene("Live");  // (asked: yes)
        model.dispatchPendingMessages();
        CHECK(overlay.sceneKeys() == before);
    }

    // Simple and Pro: Simple hides sections, pan, recording and routing; each strip is On/Off, its
    // volume in % and what it's doing. Pro brings it all back. The mode is kept in settings.
    {
        auto& desk = main.mixer();
        model.setMute(voice, false);
        model.dispatchPendingMessages();
        CHECK(!desk.simple());
        desk.simpleButton().onClick();
        CHECK(desk.simple() && ui::settings::get("mode") == "simple");
        CHECK(desk.simpleButton().getToggleState() && !desk.proButton().getToggleState());  // (exactly one lit)
        CHECK(!desk.fxButton(voice)->isVisible() && !desk.pan(voice)->isVisible() && desk.stateLabel(voice)->isVisible());
        CHECK(desk.mute(voice)->getButtonText() == "On");
        CHECK(desk.fader(voice)->getTextFromValue(desk.fader(voice)->getValue()).endsWith("%"));
        CHECK(std::fabs(control::Controller::dbToVolume(-6.0f) - desk.fader(voice)->valueToProportionOfLength(-6.0)) < 1e-6);  // (Simple's volume: the same %)
        desk.updateMeters();
        CHECK(desk.stateLabel(voice)->getText() == "Silent" && desk.activity(mic) == "Silent" && !desk.carrying(mic));
        desk.mute(voice)->setToggleState(true, dontSendNotification);
        desk.mute(voice)->onClick();
        CHECK(engine.muted(graph::NodeId{voice}) && desk.mute(voice)->getButtonText() == "Off" && desk.activity(voice) == "Off");
        CHECK(desk.click(mic).empty() && desk.armed() == 0);  // (no routing in Simple)
        desk.proButton().onClick();
        CHECK(!desk.simple() && ui::settings::get("mode") == "pro");
        CHECK(!desk.simpleButton().getToggleState() && desk.proButton().getToggleState());
        desk.simpleButton().onClick();
        desk.proButton().onClick();
        CHECK(!desk.simpleButton().getToggleState() && desk.proButton().getToggleState());
        // (FAIDER_SNAPSHOTS: the mode keys drawn, in each mode)
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            const auto keys = desk.simpleButton().getBounds().getUnion(desk.proButton().getBounds()).expanded(4);
            for (bool simple : {true, false}) {
                desk.setSimple(simple);
                FileOutputStream out(File(folder).getChildFile(simple ? "mode-simple.png" : "mode-pro.png"));
                out.setPosition(0);
                out.truncate();
                PNGImageFormat().writeImageToStream(desk.createComponentSnapshot(keys), out);
            }
        }
        CHECK(desk.fxButton(voice)->isVisible() && desk.pan(voice)->isVisible() && !desk.stateLabel(voice)->isVisible());
        CHECK(desk.mute(voice)->getButtonText() == "M");
        CHECK(desk.fader(voice)->getTextFromValue(desk.fader(voice)->getValue()).endsWith("dB"));
        model.setMute(voice, false);
        model.dispatchPendingMessages();
    }

    // Settings > Automation: OBS rules from the two forms, shown by name and removable.
    {
        auto& page = main.automation();
        main.openTool("automation");
        page.refresh();
        // An OBS scene recalls a Faider scene; a strip's mute mutes an OBS input.
        CHECK(page.obsStateLabel().getText() == "Not connected");
        page.obsSceneBox().setText("Gaming", dontSendNotification);
        page.faiderSceneBox().setSelectedItemIndex(0, dontSendNotification);
        const String scene = page.faiderSceneBox().getText();
        page.addSceneRuleButton().onClick();
        page.stripBox().setSelectedItemIndex(0, dontSendNotification);
        const String strip = page.stripBox().getText();
        page.obsInputBox().setText("Mic/Aux", dontSendNotification);
        page.addMuteRuleButton().onClick();
        CHECK(page.rules() == 2);
        CHECK(page.ruleText(0) == String::fromUTF8("OBS Gaming  \xe2\x86\x92  ") + scene);
        CHECK(page.ruleText(1) == strip + String::fromUTF8(" Mute  \xe2\x86\x92  OBS Mic/Aux"));
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            page.setSize(670, 300);
            FileOutputStream out(File(folder).getChildFile("automation.png"));
            out.setPosition(0);
            out.truncate();
            PNGImageFormat().writeImageToStream(page.createComponentSnapshot(page.getLocalBounds()), out);
            page.refresh();
        }
        const auto rules = controller.handle(control::Json{{"cmd", "obsRules"}});
        CHECK(rules["fromFaider"][0]["data"]["inputMuted"] == "$muted");
        page.removeRuleButton(0)->onClick();
        page.removeRuleButton(0)->onClick();
        CHECK(page.rules() == 0);
    }

    // Tips: a page's the first time it's shown, then not; closed; off; Show again. Themes.
    {
        auto& tip = main.settingsPanel().tip();
        main.settings().tipsAgainButton().onClick();
        CHECK(ui::tips::on() && main.settings().tipsButton().getToggleState() && !ui::tips::seen("midi"));
        main.openTool("midi");
        CHECK(tip.isVisible() && tip.text().contains("Learn") && ui::tips::seen("midi"));
        main.openTool("midi");
        CHECK(!tip.isVisible());
        main.openTool("macros");
        CHECK(tip.isVisible());
        tip.closeButton().onClick();
        CHECK(!tip.isVisible());
        CHECK(main.tip().offer("mixer") && main.tip().isVisible() && !main.tip().offer("mixer") && !main.tip().isVisible());
        main.settings().tipsButton().setToggleState(false, dontSendNotification);
        main.settings().tipsButton().onClick();
        main.openTool("hotkeys");
        CHECK(!ui::tips::on() && !tip.isVisible());
        for (const String& p : ui::tips::pages()) CHECK(ui::tips::text(p).isNotEmpty());
        // Themes: chosen (from the next start), and each one's colours.
        main.settings().themeBox().setSelectedItemIndex(1, sendNotificationSync);
        CHECK(ui::settings::get("theme") == "midnight");
        ui::colours::useTheme("graphite");
        CHECK(ui::colours::accent == Colour(0xff3bb7b0));
        ui::colours::useTheme("no such theme");
        CHECK(ui::colours::background == Colour(0xff16181c) && ui::colours::accent == Colour(0xffe8b04a));
        main.settings().themeBox().setSelectedItemIndex(0, sendNotificationSync);
        CHECK(ui::settings::get("theme") == "dark");
    }

    // Settings > Light: where it shows, a MIDI output and notes; the overlay's light row; the dot.
    {
        auto& page = main.lightPage();
        bool screen = false;
        int midiChanges = 0;
        page.onScreen = [&](bool on) { screen = on; };
        page.onMidi = [&] { ++midiChanges; };
        page.midiOutputs = [] { return std::vector<std::string>{"Test LEDs"}; };
        main.openTool("light");
        CHECK(page.midiBox().getNumItems() == 2 && page.midiBox().getSelectedId() == 1);
        page.screenButton().setToggleState(true, dontSendNotification);
        page.screenButton().onClick();
        CHECK(screen && ui::lightSettings::screen());
        page.trayButton().setToggleState(false, dontSendNotification);
        page.trayButton().onClick();
        CHECK(!ui::lightSettings::tray());
        page.midiBox().setSelectedId(2, sendNotificationSync);
        CHECK(ui::lightSettings::midiDevice() == "Test LEDs" && midiChanges == 1);
        page.noteBox(2).setText("36", false);
        page.noteBox(2).onTextChange();
        CHECK(ui::lightSettings::note("recording") == 36 && ui::lightSettings::note("live") == -1);
        page.noteBox(2).setText("", false);
        page.noteBox(2).onTextChange();
        CHECK(ui::lightSettings::note("recording") == -1);
        page.midiBox().setSelectedId(1, sendNotificationSync);
        CHECK(ui::lightSettings::midiDevice().isEmpty());
        page.screenButton().setToggleState(false, dontSendNotification);
        page.screenButton().onClick();
        page.trayButton().setToggleState(true, dontSendNotification);
        page.trayButton().onClick();
        ui::Overlay badge(model);
        const int plain = badge.getHeight();
        badge.setShowLight(true);
        CHECK(badge.getHeight() > plain && badge.showsLight());
        ui::LightDot dot(model);
        dot.tick();
        CHECK(!dot.light().recording);
        Image shot(Image::ARGB, 40, 40, true);
        {
            Graphics g(shot);
            ui::paintLight(g, {0.0f, 0.0f, 40.0f, 40.0f}, ui::Light{true, true, true, true});
        }
        CHECK(shot.getPixelAt(20, 20).getAlpha() > 0 && shot.getPixelAt(20, 2).getRed() > 150);  // (blue centre, red ring)
        page.onScreen = nullptr;
        page.onMidi = nullptr;
    }

    // Settings > Macros: a macro made, its steps and triggers added from the forms, run, trimmed,
    // removed (its triggers with it).
    {
        auto& page = main.macros();
        auto pick = [](ComboBox& box, const String& text) {
            for (int i = 0; i < box.getNumItems(); ++i)
                if (box.getItemText(i) == text) return box.setSelectedItemIndex(i, dontSendNotification);
        };
        main.openTool("macros");
        page.refresh();
        CHECK(page.macros() == 0);
        page.nameBox().setText("Go live", dontSendNotification);
        page.newButton().onClick();
        CHECK(page.macros() == 1 && page.selected() == "Go live");
        page.stepKindBox().setSelectedItemIndex(2, sendNotificationSync);  // Unmute
        pick(page.stepTargetBox(), "Voice");
        page.addStepButton().onClick();
        page.stepKindBox().setSelectedItemIndex(4, sendNotificationSync);  // Wait
        page.stepValueBox().setText("2", dontSendNotification);
        page.addStepButton().onClick();
        page.stepKindBox().setSelectedItemIndex(3, sendNotificationSync);  // Volume
        pick(page.stepTargetBox(), "Voice");
        page.stepValueBox().setText("50", dontSendNotification);
        page.addStepButton().onClick();
        CHECK(page.steps() == 3 && page.stepText(0) == "1.  Unmute Voice" && page.stepText(1) == "2.  Wait 2.0 s" && page.stepText(2) == "3.  Volume Voice 50%");
        const auto steps = controller.handle(control::Json{{"cmd", "macros"}})["macros"][0]["steps"];
        CHECK(std::fabs(steps[2]["db"].get<float>() - control::Controller::volumeToDb(0.5)) < 1e-4f);
        page.triggerKindBox().setSelectedItemIndex(0, sendNotificationSync);  // App starts
        page.triggerValueBox().setText("Discord.exe", dontSendNotification);
        page.addTriggerButton().onClick();
        page.triggerKindBox().setSelectedItemIndex(5, sendNotificationSync);  // Goes silent
        pick(page.triggerTargetBox(), "Mic");
        page.triggerValueBox().setText("3", dontSendNotification);
        page.addTriggerButton().onClick();
        CHECK(page.triggers() == 2 && page.triggerText(0) == "App starts Discord.exe" && page.triggerText(1) == "Goes silent Mic 3.0 s");
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            page.setSize(990, 700);
            FileOutputStream out(File(folder).getChildFile("macros.png"));
            out.setPosition(0);
            out.truncate();
            PNGImageFormat().writeImageToStream(page.createComponentSnapshot(page.getLocalBounds()), out);
        }
        // Run: up to the wait at once.
        model.setMute(voice, true);
        page.runButton().onClick();
        CHECK(!engine.muted(graph::NodeId{voice}));
        // Reorder: the volume first, then back.
        page.moveStep(2, -1);
        CHECK(page.stepText(1) == "2.  Volume Voice 50%" && page.stepText(2) == "3.  Wait 2.0 s");
        page.moveStep(1, 1);
        CHECK(page.stepText(2) == "3.  Volume Voice 50%");
        page.moveStep(0, -1);  // (the first can't go up)
        CHECK(page.stepText(0) == "1.  Unmute Voice");
        // Edit: back in the boxes, saved in place.
        page.editStep(2);
        CHECK(page.stepValueBox().getText() == "50" && page.addStepButton().getButtonText() == "Save");
        page.stepValueBox().setText("25", dontSendNotification);
        page.addStepButton().onClick();
        CHECK(page.steps() == 3 && page.stepText(2) == "3.  Volume Voice 25%" && page.addStepButton().getButtonText() == "Add");
        // Momentary, a hotkey, a new name.
        page.momentaryButton().setToggleState(true, dontSendNotification);
        page.momentaryButton().onClick();
        CHECK(controller.handle(control::Json{{"cmd", "macros"}})["macros"][0]["momentary"] == true);
        page.hotkeyButton().onClick();
        CHECK(page.hotkeyButton().getButtonText() == "Press keys");
        page.keyPressed(KeyPress('m', ModifierKeys::ctrlModifier | ModifierKeys::altModifier, 0));
        auto keys = controller.handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"];
        CHECK(!keys.empty() && keys.back()["macro"] == "Go live" && page.hotkeyButton().getButtonText() != "Press keys");
        page.titleLabel().setText("On air", sendNotificationSync);
        CHECK(page.selected() == "On air" && controller.handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"].back()["macro"] == "On air");
        page.hotkeyButton().onClick();
        page.keyPressed(KeyPress(KeyPress::deleteKey));
        CHECK(controller.handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"].size() == keys.size() - 1);
        page.removeStepButton(1)->onClick();
        page.removeTriggerButton(0)->onClick();
        CHECK(page.steps() == 2 && page.triggers() == 1 && page.triggerText(0).startsWith("Goes silent"));
        page.removeButton().onClick();
        CHECK(page.macros() == 0 && controller.handle(control::Json{{"cmd", "triggers"}})["triggers"].empty());
        model.setFader(voice, 0.0f);
        model.dispatchPendingMessages();
    }

    // Ducking from the strip menu: on (-12 dB), deeper, off again.
    {
        auto& desk = main.mixer();
        desk.toggleDuck(voice, speakers);
        auto ducks = controller.handle(control::Json{{"cmd", "ducks"}})["ducks"];
        CHECK(ducks.size() == 1 && ducks[0]["key"] == voice && ducks[0]["target"] == speakers && ducks[0]["db"] == -12.0f);
        desk.setDuckDepth(speakers, -18.0f);
        ducks = controller.handle(control::Json{{"cmd", "ducks"}})["ducks"];
        CHECK(ducks.size() == 1 && ducks[0]["db"] == -18.0f);
        desk.toggleDuck(voice, speakers);
        CHECK(controller.handle(control::Json{{"cmd", "ducks"}})["ducks"].empty());
    }

    // The mix kept: written only when it's changed, the newest 60 versions, a damaged file set aside
    // (not written over); Settings > Mix saves by name, opens, and goes back to a version.
    {
        const File folder = File::getSpecialLocation(File::tempDirectory).getChildFile("faider-store-test");
        folder.deleteRecursively();
        ui::SessionStore store(folder);
        store.versionEvery = RelativeTime(0);
        std::string why;
        CHECK(!store.load(why) && why.empty());
        const auto now = controller.session();
        CHECK(store.save(now) && store.file().existsAsFile() && !store.save(now));
        CHECK(store.versions().size() == 1);
        for (int i = 0; i < 65; ++i) store.keepVersion(control::Json{{"n", i}});
        CHECK(store.versions().size() == 60 && store.read(store.versions().front().file).value()["n"] == 64);
        store.file().replaceWithText("{ broken");
        ui::SessionStore again(folder);
        CHECK(!again.load(why) && why.find("session.bad-") != std::string::npos && !again.file().existsAsFile());
        CHECK(folder.findChildFiles(File::findFiles, false, "session.bad-*.json").size() == 1);

        auto& page = main.mix();
        page.setStore(&again);
        main.openTool("mix");
        page.nameBox().setText("Stream night", dontSendNotification);
        page.saveAsButton().onClick();
        CHECK(page.savedMixes() == 1 && page.savedName(0) == "Stream night");
        model.rename(voice, "Changed");
        model.dispatchPendingMessages();
        page.openButton(0)->onClick();
        CHECK(model.node(voice) && model.node(voice)->value("name", "") == "Voice");
        // The mix before opening was kept: back to it.
        page.refresh();
        CHECK(page.versions() >= 2);
        page.restoreButton(1)->onClick();
        CHECK(model.node(voice)->value("name", "") == "Changed");
        model.rename(voice, "Voice");
        page.refresh();
        // Export to a file, change the mix, import it back.
        const File exported = folder.getChildFile("exported.json");
        CHECK(page.exportTo(exported).isEmpty() && exported.existsAsFile());
        model.rename(voice, "Elsewhere");
        CHECK(page.importFrom(exported).isEmpty() && model.node(voice)->value("name", "") == "Voice");
        CHECK(page.importFrom(folder.getChildFile("none.json")).isNotEmpty());
        // Removing asks first: No keeps it, Yes removes it.
        ui::answer = [](const String&) { return false; };
        page.removeButton(0)->onClick();
        CHECK(page.savedMixes() == 1);
        ui::answer = [](const String&) { return true; };
        page.removeButton(0)->onClick();
        CHECK(page.savedMixes() == 0);
        page.setStore(nullptr);
        model.dispatchPendingMessages();
        folder.deleteRecursively();
    }

    // The event log: a line each, problems marked, old days gone; a crash dump written; the model's
    // errors and notes go to it.
    {
        const File folder = File::getSpecialLocation(File::tempDirectory).getChildFile("faider-log-test");
        folder.deleteRecursively();
        folder.createDirectory();
        const File old = folder.getChildFile("faider-2000-01-01.log");
        old.replaceWithText("old");
        old.setLastModificationTime(Time::getCurrentTime() - RelativeTime::days(30));
        ui::EventLog log(folder);
        CHECK(!old.existsAsFile());
        log.add("Started");
        log.add("Devices changed");
        log.add("setFader: no such node", true);
        const auto lines = log.tail(2);
        CHECK(lines.size() == 2 && lines[0].endsWith("  Devices changed") && lines[1].endsWith("  ! setFader: no such node"));
        const File dump = folder.getChildFile("crashes").getChildFile("crash-test.dmp");
        CHECK(ui::crash::writeDump(dump) && dump.getSize() > 0 && ui::crash::newest(dump.getParentDirectory()) == dump);
        std::vector<std::pair<std::string, bool>> said;
        model.onMessage = [&](const std::string& text, bool problem) { said.push_back({text, problem}); };
        model.run(control::Json{{"cmd", "setFader"}, {"node", 999}, {"db", 0}});
        model.note("Scanned");
        CHECK(said.size() == 2 && said[0].first == "setFader: no such node" && said[0].second && said[1] == std::make_pair(std::string("Scanned"), false));
        model.onMessage = nullptr;
        folder.deleteRecursively();
    }

    // Solo (S) on a strip; switching off and a spacer from the menu's commands: shown on the desk.
    {
        auto& desk = main.mixer();
        CHECK(desk.solo(voice) && desk.solo(voice)->isVisible() && !desk.solo(speakers)->isEnabled());
        desk.solo(voice)->setToggleState(true, dontSendNotification);
        desk.solo(voice)->onClick();
        CHECK(!engine.soloCut(graph::NodeId{voice}));
        desk.solo(voice)->setToggleState(false, dontSendNotification);
        desk.solo(voice)->onClick();
        const int before = desk.nodeBounds(speakers).getX();
        model.run(control::Json{{"cmd", "setSpacer"}, {"node", voice}, {"spacer", true}});
        model.run(control::Json{{"cmd", "setActive"}, {"node", voice}, {"active", false}});
        model.dispatchPendingMessages();
        CHECK(desk.nodeBounds(speakers).getX() > before);
        CHECK(!engine.active(graph::NodeId{voice}) && desk.fader(voice)->getParentComponent()->getAlpha() < 1.0f);
        model.undo();
        model.undo();
        model.dispatchPendingMessages();
        CHECK(engine.active(graph::NodeId{voice}) && desk.nodeBounds(speakers).getX() == before);
    }
    // Strips as wide as their content: room for M S R, wider for a longer name, never huge.
    {
        auto& desk = main.mixer();
        // Each strip says its node number.
        auto* tip = dynamic_cast<SettableTooltipClient*>(desk.fader(voice)->getParentComponent());
        CHECK(tip && tip->getTooltip().contains(String(static_cast<int>(voice))));
        CHECK(desk.nodeBounds(voice).getWidth() >= 96 && desk.nodeBounds(voice).getWidth() <= 150);
        CHECK(desk.mute(voice)->getWidth() >= 24);
        model.rename(speakers, "Headset and speakers");
        model.dispatchPendingMessages();
        const int wide = desk.nodeBounds(speakers).getWidth();
        CHECK(wide > desk.nodeBounds(voice).getWidth() && wide <= 150);
        model.rename(speakers, "Speakers");
        model.dispatchPendingMessages();
    }
    // The strip meter: -20 dB half way up; a peak held; clipping lit until a click; the highest kept.
    {
        CHECK(ui::StripMeter::position(0.0f) == 1.0f && ui::StripMeter::position(-60.0f) == 0.0f &&
              std::fabs(ui::StripMeter::position(-20.0f) - 0.5f) < 0.01f);
        auto* m = main.mixer().meter(voice);
        CHECK(m && m->getWidth() == ui::StripMeter::kWidth && !m->clipped());
        m->setLevel(0.5f);
        CHECK(std::fabs(m->maxDb() + 6.02f) < 0.05f && !m->clipped());
        m->setLevel(1.0f);
        m->setLevel(0.1f);
        CHECK(m->clipped() && std::fabs(m->maxDb()) < 0.05f);
        m->mouseDown(MouseEvent(Desktop::getInstance().getMainMouseSource(), {}, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, m, m, Time(), {}, Time(), 1, false));
        CHECK(!m->clipped() && m->maxDb() <= -119.0f);
        // Stereo: a side each; the right clipping lights its own light.
        m->setLevels(0.5f, 1.0f);
        CHECK(m->stereo() && m->side(0) == 0.5f && m->side(1) == 1.0f && m->clipped(1) && !m->clipped(0));
        m->reset();
        m->setLevel(0.7f);
        CHECK(!m->stereo());
    }
    // (FAIDER_SNAPSHOTS: the desk, Pro and Simple)
    if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
        auto& desk = main.mixer();
        desk.setSize(1200, 700);
        for (bool simple : {false, true}) {
            desk.setSimple(simple);
            desk.meter(voice)->setLevels(0.6f, 0.15f);  // (panned left: -4.4 and -16.5 dB)
            desk.meter(speakers)->setLevel(0.05f);  // (-26 dB: green)
            FileOutputStream out(File(folder).getChildFile(simple ? "desk-simple.png" : "desk-pro.png"));
            out.setPosition(0);
            out.truncate();
            PNGImageFormat().writeImageToStream(desk.createComponentSnapshot(desk.getLocalBounds()), out);
        }
        desk.setSimple(false);
    }

    // (FAIDER_SNAPSHOTS: a showcase desk, a streaming mix, for the project page)
    if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
        engine::Engine e2(48000.0, 256);
        control::Controller c2(e2);
        ui::Model m2(c2, nullptr);
        auto add = [&](const char* kind, const char* name, const char* device = "") { m2.addNode(kind, name, 2, device); };
        add("source", "Mic", "default");
        add("source", "Discord", "app:Discord.exe");
        add("source", "Spotify", "app:Spotify.exe");
        add("source", "Game", "app:Game.exe");
        for (const char* n : {"Voice", "Chat", "Music", "Game"}) add("channel", n);
        add("bus", "Stream");
        add("bus", "Headset mix");
        add("output", "OBS", "master");
        add("output", "Headset", "headset");
        const uint32_t src[] = {idOf(m2, "source", 0), idOf(m2, "source", 1), idOf(m2, "source", 2), idOf(m2, "source", 3)};
        const uint32_t ch[] = {idOf(m2, "channel", 0), idOf(m2, "channel", 1), idOf(m2, "channel", 2), idOf(m2, "channel", 3)};
        const uint32_t stream = idOf(m2, "bus", 0), mixBus = idOf(m2, "bus", 1), obs = idOf(m2, "output", 0), phones = idOf(m2, "output", 1);
        for (int i = 0; i < 4; ++i) {
            m2.toggleRoute(src[i], ch[i]);
            m2.toggleRoute(ch[i], mixBus);
            if (i != 1) m2.toggleRoute(ch[i], stream);
        }
        m2.toggleRoute(src[1], stream);
        m2.toggleRoute(stream, obs);
        m2.toggleRoute(mixBus, phones);
        m2.setFader(ch[2], -14.0f);
        m2.setPan(ch[2], -0.3f);
        m2.setFader(ch[3], -8.0f);
        m2.run(control::Json{{"cmd", "setStack"}, {"node", ch[0]},
                             {"slots", {{{"modifier", "dev.faider.denoise"}}, {{"modifier", "dev.faider.gate"}}, {{"modifier", "dev.faider.compressor"}},
                                        {{"modifier", "dev.faider.eq"}}, {{"modifier", "dev.faider.limiter"}}}}});
        m2.run(control::Json{{"cmd", "sceneSave"}, {"name", "Live"}});
        // Real sound through the engine (a tone per source), so the meters, Simple's Playing and the
        // lit wires are the console's own.
        struct Tone : engine::SourcePort {
            float amp, step, phase = 0.0f;
            Tone(float a, float hz) : amp(a), step(6.2831853f * hz / 48000.0f) {}
            void read(float* const* out, uint32_t channels, uint32_t frames) noexcept override {
                for (uint32_t i = 0; i < frames; ++i, phase += step)
                    for (uint32_t c = 0; c < channels; ++c) out[c][i] = amp * std::sin(phase) * (c == 0 ? 1.0f : 0.85f);
            }
        };
        const float amps[] = {0.42f, 0.12f, 0.25f, 0.3f};
        for (int i = 0; i < 4; ++i) e2.attachSource(graph::NodeId{src[i]}, std::make_shared<Tone>(amps[i], 180.0f + 60.0f * static_cast<float>(i)));
        for (int b = 0; b < 40; ++b) e2.process(256);
        m2.select(0);
        ui::MixerView showcase(m2);
        showcase.setSize(1600, 800);
        auto snap = [&](Component& c, const char* name) {
            FileOutputStream out(File(folder).getChildFile(name));
            out.setPosition(0);
            out.truncate();
            PNGImageFormat().writeImageToStream(c.createComponentSnapshot(c.getLocalBounds()), out);
        };
        for (bool simple : {false, true}) {
            showcase.setSimple(simple);
            showcase.updateMeters();
            snap(showcase, simple ? "showcase-simple.png" : "showcase-pro.png");
        }
        showcase.setSimple(false);
        showcase.openSections(ch[0]);
        showcase.settle();
        showcase.updateMeters();
        snap(showcase, "showcase-fx.png");
        showcase.closeSections();
        showcase.settle();
        // The mini mixer (four strips) and the overlay (the mic channel and the scene).
        for (int i = 0; i < 4; ++i) ui::MiniMixer::choose(ch[i], true);
        {
            ui::MiniMixer mini(m2);
            mini.tick();
            snap(mini, "mini-mixer.png");
        }
        ui::settings::set("mini", "");
        ui::Overlay overlay(m2);
        overlay.tick();
        {
            Image shot(Image::ARGB, overlay.getWidth(), overlay.getHeight(), true, SoftwareImageType());
            {
                Graphics g(shot);
                g.fillAll(Colour(0xff2b3a4a));  // (a game behind it)
                overlay.paintEntireComponent(g, false);
            }
            FileOutputStream out(File(folder).getChildFile("overlay.png"));
            out.setPosition(0);
            out.truncate();
            PNGImageFormat().writeImageToStream(shot, out);
        }        showcase.setSimple(false);
    }

    // The settings file, damaged: put aside (once), the defaults used, and written whole again after.
    {
        ui::settings::setFile(settingsFile);
        settingsFile.replaceWithText("{ \"clock\": \"builtin\", broken");
        const File bad = settingsFile.getSiblingFile("settings.bad.json");
        bad.deleteFile();
        CHECK(ui::settings::get("clock", "default") == "default");
        CHECK(bad.existsAsFile() && bad.loadFileAsString().contains("broken"));
        ui::settings::set("clock", "builtin");
        CHECK(ui::settings::get("clock") == "builtin" && !settingsFile.getSiblingFile(settingsFile.getFileName() + ".new").existsAsFile());
        bad.deleteFile();
    }

    // MIDI: learning a fader mapping from the page, then a control moving it.
    main.midi().setSize(900, 400);
    main.midi().refresh();
    CHECK(main.midi().nodeBox().getNumItems() == 2);  // the voice and the speakers
    main.midi().nodeBox().setSelectedItemIndex(0, sendNotificationSync);
    main.midi().learnButton().onClick();
    CHECK(controller.learning());
    controller.midi(control::MidiMessage{"Pad", 0xB0, 1, 100});
    CHECK(!controller.learning());
    controller.midi(control::MidiMessage{"Pad", 0xB0, 1, 127});
    CHECK(engine.fader(graph::NodeId{voice}) == 12.0f);
    main.midi().refresh();
    CHECK(main.midi().rows() == 1);
    CHECK(main.midi().rowLit(0));  // (its control just moved)
    CHECK(main.midi().lastText().contains("CC 1"));
    // Learn again cancels; so does Esc; Clear all takes every mapping.
    main.midi().learnButton().onClick();
    CHECK(controller.learning());
    main.midi().learnButton().onClick();
    CHECK(!controller.learning());
    main.midi().learnButton().onClick();
    CHECK(main.midi().keyPressed(KeyPress(KeyPress::escapeKey)));
    CHECK(!controller.learning());
    // The inputs: a switch each, which the program opens or leaves shut.
    std::vector<std::pair<std::string, bool>> switched;
    main.midi().inputs = [] { return std::vector<ui::MidiView::Input>{{"Pad", true, true}, {"Keys", false, false}}; };
    main.midi().setInput = [&](const std::string& name, bool on) { switched.emplace_back(name, on); };
    main.midi().refresh();
    CHECK(main.midi().inputButtons() == 2 && main.midi().inputButton(0).getToggleState() && !main.midi().inputButton(1).getToggleState());
    main.midi().inputButton(1).setToggleState(true, dontSendNotification);
    main.midi().inputButton(1).onClick();
    CHECK(switched.size() == 1 && switched[0] == std::make_pair(std::string("Keys"), true));
    main.midi().clearAll(false);
    CHECK(main.midi().rows() == 0);
    // MIDI map mode on the desk: Ctrl+L; a fader, pan and mute outlined per strip; click, move, mapped.
    CHECK(main.keyPressed(KeyPress('l', ModifierKeys::commandModifier, 0)));
    CHECK(main.mixer().mapping());
    CHECK(main.mixer().mapTargets() >= 4);  // (the voice's and the speakers' fader and mute at least)
    main.mixer().mapPick(voice, "mute");
    CHECK(controller.learning());
    main.mixer().mapPick(voice, "mute");  // the same again: cancelled
    CHECK(!controller.learning());
    main.mixer().mapPick(voice, "mute");
    controller.midi(control::MidiMessage{"Pad", 0x90, 44, 100});
    CHECK(!controller.learning() && controller.handle(control::Json{{"cmd", "midiMappings"}})["mappings"].size() == 1);
    main.mixer().mapPick(voice, "fader");
    main.mixer().setMapping(false);  // (ending it stops learning)
    CHECK(!main.mixer().mapping() && !controller.learning());
    main.midi().clearAll(false);
    main.midi().inputs = nullptr;
    main.midi().setInput = nullptr;

    // Adding an app as a source: the apps using audio are offered by name (not typed).
    controller.setAppLister([] {
        return control::Json::array({{{"exe", "Spotify.exe"}, {"name", "Spotify"}, {"pid", 7}}, {{"exe", "Discord.exe"}, {"name", "Discord"}, {"pid", 8}}});
    });
    CHECK(main.mixer().appChoices() == (std::vector<std::pair<std::string, std::string>>{{"Discord", "Discord.exe"}, {"Spotify", "Spotify.exe"}}));

    // Pads and tape: sources on the desk, whose controls open beside them.
    CHECK(model.addNode("source", "Pads", 2, "pads").empty());
    CHECK(model.addNode("source", "Tape", 2, "tape").empty());
    model.dispatchPendingMessages();
    const uint32_t padsNode = idOf(model, "source", 1), tapeNode = idOf(model, "source", 2);
    CHECK(main.mixer().playerButton(padsNode) && main.mixer().playerButton(tapeNode) && !main.mixer().playerButton(mic));
    main.mixer().playerButton(padsNode)->onClick();
    auto* pads = dynamic_cast<ui::PadsView*>(popout.get());
    CHECK(pads && pads->node() == padsNode);
    if (pads) {
        pads->refresh();
        pads->pad(0).onClick();  // empty: refused, said why
        CHECK(model.lastError().find("empty") != std::string::npos);
        CHECK(pads->selectedPad() == 0 && !pads->modeBox().isEnabled());  // (the editor: an empty pad has nothing to set)
        // A pad's hotkey from its editor: Ctrl+P plays pad 6.
        pads->selectPad(5);
        pads->hotkeyButton().onClick();
        CHECK(pads->hotkeyButton().getButtonText() == "Press keys...");
        pads->keyPressed(KeyPress('p', ModifierKeys::ctrlModifier, 0));
        {
            const control::Json keys = model.controller().handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"];
            const auto it = std::find_if(keys.begin(), keys.end(), [](const control::Json& h) { return h.value("action", "") == "pad" && h.value("pad", -1) == 5; });
            CHECK(it != keys.end() && (*it)["node"] == padsNode);
            CHECK(pads->hotkeyButton().getButtonText() == String::fromUTF8((*it)["key"].get<std::string>().c_str()));
            if (it != keys.end()) model.run(control::Json{{"cmd", "hotkeyRemove"}, {"index", it - keys.begin()}});
        }
        pads->setBank(2);
        CHECK(pads->pad(0).getButtonText().startsWith("33"));
        CHECK(drawn(pads->createComponentSnapshot(pads->getLocalBounds())) > 0.05f);
    }
    main.mixer().playerButton(tapeNode)->onClick();
    auto* tape = dynamic_cast<ui::TapeView*>(popout.get());
    CHECK(tape && tape->node() == tapeNode);
    if (tape) {
        tape->refresh();
        CHECK(tape->items() == 0);
        tape->playButton().onClick();
        CHECK(model.lastError().empty());
        CHECK(drawn(tape->createComponentSnapshot(tape->getLocalBounds())) > 0.05f);
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            auto save = [&](const char* name) {
                PNGImageFormat png;
                FileOutputStream out(File(folder).getChildFile(name));
                out.setPosition(0);
                out.truncate();
                png.writeImageToStream(tape->createComponentSnapshot(tape->getLocalBounds()), out);
            };
            save("tape-empty.png");
            tape->show(control::Json{{"playlist", {"C:\\Music\\Night Drive.mp3", "C:\\Music\\Lo-fi Rain.flac", "C:\\Music\\Outro.wav"}},
                                     {"playing", true}, {"current", 1}, {"position", 83.0}});
            CHECK(tape->items() == 3);
            save("tape.png");
        }
    }
    popout.reset();

    // Adding sections by drag and drop: the Sections list beside the desk, a row dropped on a strip,
    // plugin files dropped from Explorer.
    {
        auto& desk = main.mixer();
        model.dispatchPendingMessages();
        desk.rebuild();
        CHECK(desk.listedSections().size() == 21);  // the built-ins and the extension's
        desk.searchBox().setText("gate", false);
        desk.searchBox().onTextChange();
        const auto listed = desk.listedSections();
        CHECK(!listed.empty() && std::find(listed.begin(), listed.end(), "dev.faider.gate") != listed.end() &&
              std::find(listed.begin(), listed.end(), "dev.faider.eq") == listed.end());
        desk.searchBox().setText("", false);
        desk.searchBox().onTextChange();
        // A row (as the list describes it when dragged) dropped on the voice: its last section.
        const size_t before = engine.stack(graph::NodeId{voice})->size();
        auto* target = desk.dropTarget(voice);
        const DragAndDropTarget::SourceDetails limiter(var("section:dev.faider.limiter"), nullptr, {});
        CHECK(target && target->isInterestedInDragSource(limiter));
        CHECK(target && !target->isInterestedInDragSource({var("something else"), nullptr, {}}));
        if (target) target->itemDropped(limiter);
        CHECK(engine.stack(graph::NodeId{voice})->size() == before + 1);
        CHECK(std::string(engine.stack(graph::NodeId{voice})->at(before).id()) == "dev.faider.limiter");
        CHECK(!desk.dropSection(mic, "dev.faider.gate").empty());  // (a source has no sections)
        // A plugin file dropped on the voice: scanned in its own process. Faider's VST3 holds many
        // plugins, so they're listed (to drag the one wanted), not all added to the strip.
        desk.scanTool = FAIDER_SCAN_TOOL;
        auto* files = desk.fileTarget(voice);
        const StringArray bundle{FAIDER_VST3_BUNDLE};
        CHECK(files && files->isInterestedInFileDrag(bundle) && !files->isInterestedInFileDrag({"C:\\notes.txt"}));
        if (files) files->filesDropped(bundle, 0, 0);
        for (int i = 0; i < 600 && desk.scanning(); ++i) {
            desk.pollScans();
            Thread::sleep(50);
        }
        CHECK(!desk.scanning());
        std::printf("dropped Faider.vst3: %zu plugins listed; %s\n", catalog.size(), model.lastNote().c_str());
        CHECK(catalog.size() > 1 && engine.stack(graph::NodeId{voice})->size() == before + 1);
        CHECK(model.lastNote().find("plugins added") != std::string::npos);
        model.dispatchPendingMessages();
        CHECK(desk.listedSections().size() == 21 + catalog.size());
        // Not a plugin at all: said so.
        const File broken = File::getSpecialLocation(File::tempDirectory).getChildFile("Broken.vst3");
        broken.replaceWithText("not a plugin");
        desk.fileTarget(0)->filesDropped(StringArray{broken.getFullPathName()}, 0, 0);
        for (int i = 0; i < 600 && desk.scanning(); ++i) {
            desk.pollScans();
            Thread::sleep(50);
        }
        std::printf("dropped a broken file: %s\n", model.lastError().c_str());
        CHECK(model.lastError().find("Broken") != std::string::npos);
        broken.deleteFile();
        CHECK(model.removeSection(voice, static_cast<uint32_t>(before)).empty());
    }

    // Keys: the voice keyed from the mic.
    CHECK(model.setKey(mic, voice).empty() && model.keyOf(voice) == mic);
    CHECK(model.clearKey(voice).empty() && !model.keyOf(voice));

    // The whole window draws; the device page says device control isn't here.
    main.resized();
    CHECK(drawn(main.createComponentSnapshot(main.getLocalBounds())) > 0.05f);
    CHECK(main.devices().rows() == 0);
    main.devices().setSize(800, 400);
    CHECK(drawn(main.devices().createComponentSnapshot(main.devices().getLocalBounds())) > 0.0f);  // (its short "No devices")
    // The event log, live along the bottom (device changes, as the original showed them).
    main.devices().logTail = [](int) { return StringArray{"10:00:01  added: USB Mic", "10:00:05  USB Mic: active -> unplugged"}; };
    main.devices().refresh();
    CHECK(main.devices().logText().contains("USB Mic: active -> unplugged"));
    main.devices().logTail = nullptr;

    // In another language: the interface is built in it (each language's table is checked whole by
    // TranslationTest).
    {
        ui::language::apply("de");
        ui::MainComponent german(model, "faider-scan.exe", "test");
        german.setSize(1280, 760);
        CHECK(german.mixer().toolsButton().getButtonText() == "Werkzeuge");
        CHECK(german.mixer().undoButton().getButtonText() == String::fromUTF8("R\xc3\xbc" "ckg\xc3\xa4ngig"));
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile("mixer-de.png"));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(german.createComponentSnapshot(german.getLocalBounds()), out);
        }
        ui::language::apply("en");
    }
    CHECK(TRANS("Undo") == "Undo");

    // Removing the selected node clears the selection.
    model.select(voice);
    CHECK(model.removeNode(voice).empty());
    CHECK(model.selected() == 0);
    CHECK(!model.node(voice));
}

}  // namespace

#define CHECK_MSG(cond, msg)                                       \
    do {                                                           \
        if (!(cond)) std::printf("  %s\n", std::string(msg).c_str()); \
        CHECK(cond);                                               \
    } while (0)

// Recordings in other formats: a WAV converted to each (ffmpeg's only when it's here), read back
// the same length and level; the WAV removed when it worked, kept when it didn't.
void encodeFormats() {
    ui::settings::setFile(File::getSpecialLocation(File::tempDirectory).getChildFile("faider-encode-test-settings.json"));  // (not the real one)
    const File folder = File::getSpecialLocation(File::tempDirectory).getChildFile("faider-encode-test");
    folder.deleteRecursively();
    folder.createDirectory();
    auto makeWav = [&] {
        const File wav = folder.getChildFile("take.wav");
        wav.deleteFile();
        WavAudioFormat format;
        std::unique_ptr<AudioFormatWriter> w(format.createWriterFor(new FileOutputStream(wav), 48000.0, 2, 32, {}, 0));
        AudioBuffer<float> b(2, 48000);
        for (int i = 0; i < 48000; ++i) b.setSample(0, i, 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f)), b.setSample(1, i, b.getSample(0, i));
        w->writeFromAudioSampleBuffer(b, 0, 48000);
        return wav;
    };
    AudioFormatManager manager;
    manager.registerBasicFormats();
    const bool haveFfmpeg = ui::encode::ffmpeg() != File();
    std::printf("ffmpeg: %s\n", haveFfmpeg ? ui::encode::ffmpeg().getFullPathName().toRawUTF8() : "not found (its formats not tried)");
    for (const auto& f : ui::encode::formats()) {
        if (f.ffmpeg && !haveFfmpeg) continue;
        const File wav = makeWav();
        File out;
        const String error = ui::encode::convert(wav, f.id, out);
        CHECK_MSG(error.isEmpty(), (String(f.id) + ": " + error).toStdString());
        CHECK(out.getFileExtension() == String(".") + f.ext);
        CHECK(String(f.id) == "wav" ? wav.existsAsFile() : !wav.existsAsFile());
        if (String(f.id) == "aac" || String(f.id) == "alac" || String(f.id) == "opus") {  // (JUCE doesn't read these: there and not empty)
            CHECK(out.getSize() > 1000);
        } else {
            std::unique_ptr<AudioFormatReader> r(manager.createReaderFor(out));
            CHECK_MSG(r != nullptr, std::string("can't read back ") + f.id);
            if (r) {
                CHECK(r->numChannels == 2 && std::llabs(r->lengthInSamples - 48000) < 4800);
                Range<float> range[2];
                r->readMaxLevels(4800, 38400, range, 2);
                CHECK_MSG(std::fabs(range[0].getEnd() - 0.5f) < 0.05f, std::string(f.id) + " level " + std::to_string(range[0].getEnd()));
            }
        }
        out.deleteFile();
    }
    // ffmpeg's formats without ffmpeg: refused, the WAV kept.
    ui::settings::set("ffmpeg", folder.getChildFile("no-ffmpeg.exe").getFullPathName());
    const File wav = makeWav();
    File out;
    const String saved = SystemStats::getEnvironmentVariable("PATH", {});
    _putenv_s("PATH", "");
    CHECK(ui::encode::convert(wav, "mp3", out) == "ffmpeg wasn't found" && wav.existsAsFile());
    _putenv_s("PATH", saved.toRawUTF8());
    ui::settings::set("ffmpeg", String());
    CHECK(ui::encode::convert(wav, "nope", out).startsWith("no format"));
    folder.deleteRecursively();
}

// Opt-in (FAIDER_PERF_SESSION=<a session file>): what the console's UI thread spends on a mix, idle.
// The session is loaded on an engine with no devices; nothing is shown. Times are printed, not checked.
double threadMs() {
    FILETIME created, ended, kernel, user;
    GetThreadTimes(GetCurrentThread(), &created, &ended, &kernel, &user);
    auto ms = [](FILETIME f) { return static_cast<double>((static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 10000.0; };
    return ms(kernel) + ms(user);
}

void pumpFor(int ms) {
    const auto until = Time::getMillisecondCounter() + static_cast<uint32>(ms);
    while (Time::getMillisecondCounter() < until) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

void perf(const String& sessionPath) {
    const File settingsFile = File::getSpecialLocation(File::tempDirectory).getChildFile("faider-perf-settings.json");
    settingsFile.deleteFile();
    ui::settings::setFile(settingsFile);
    engine::Engine engine(48000.0, 256);
    hosts::Catalog catalog;
    control::Controller controller(engine);
    const auto json = control::Json::parse(File(sessionPath).loadFileAsString().toStdString(), nullptr, false);
    std::printf("perf: load: %s\n", json.is_discarded() ? "not JSON" : controller.loadSession(json).c_str());
    ui::Model model(controller, &catalog);
    auto timeIt = [](const char* what, int n, const std::function<void()>& f) {
        const double t0 = Time::getMillisecondCounterHiRes();
        for (int i = 0; i < n; ++i) f();
        std::printf("perf: %-28s %8.3f ms each\n", what, (Time::getMillisecondCounterHiRes() - t0) / n);
    };
    {
        Image image(Image::ARGB, 240, 100, true);
        timeIt("fill", 50, [&] { Graphics g(image); g.fillAll(Colours::grey); });
        timeIt("rounded rect", 50, [&] { Graphics g(image); g.fillRoundedRectangle(image.getBounds().toFloat(), 6.0f); });
        timeIt("text, default font", 20, [&] { Graphics g(image); g.setFont(Font(FontOptions(13.0f))); g.drawText("Voice", image.getBounds(), Justification::centred); });
        timeIt("text, bold", 20, [&] { Graphics g(image); g.setFont(Font(FontOptions(11.0f, Font::bold))); g.drawText("LIVE", image.getBounds(), Justification::centred); });
        timeIt("fitted text", 20, [&] { Graphics g(image); g.drawFittedText("Voice", image.getBounds(), Justification::centredLeft, 1, 0.8f); });
        const double c0 = threadMs(), w0 = Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 20; ++i) { Graphics g(image); g.setFont(Font(FontOptions(13.0f))); g.drawText("Voice", image.getBounds(), Justification::centred); }
        std::printf("perf: text: %.1f ms CPU of %.1f ms\n", threadMs() - c0, Time::getMillisecondCounterHiRes() - w0);
        std::printf("perf: default typeface: %s\n", Font(FontOptions(13.0f)).getTypefacePtr()->getName().toRawUTF8());
    }
    {
        // The Devices page's read, on this machine's real devices (read only).
        windows::WindowsDevices backend;
        devices::DeviceControl control(backend);
        control::Controller withDevices(engine, &control);
        timeIt("devices (Devices page)", 5, [&] { withDevices.handle(control::Json{{"cmd", "devices"}}); });
        size_t apps = 0;
        timeIt("audio apps (Apps page)", 5, [&] { apps = windows::listAudioApps().size(); });
        const double c0 = threadMs(), w0 = Time::getMillisecondCounterHiRes();
        windows::listAudioApps();
        std::printf("perf: (%zu apps playing; one listing: %.0f ms CPU of %.0f ms)\n", apps, threadMs() - c0, Time::getMillisecondCounterHiRes() - w0);
    }
    timeIt("meters", 300, [&] { model.meters(); });
    timeIt("scenes", 300, [&] { controller.handle(control::Json{{"cmd", "scenes"}}); });
    timeIt("session (autosave check)", 50, [&] { controller.session(); });
    auto idle = [&](const char* what) {
        model.dispatchPendingMessages();
        const double c0 = threadMs();
        pumpFor(3000);
        std::printf("perf: idle, %-22s %6.1f%% of a core\n", what, (threadMs() - c0) / 30.0);
    };
    idle("nothing");
    {
        ui::MainComponent main(model, "faider-scan.exe", "perf");
        main.setSize(1920, 1040);
        main.resized();
        model.dispatchPendingMessages();
        timeIt("desk paint (1920x1040)", 20, [&] { main.createComponentSnapshot(main.getLocalBounds()); });
        idle("desk");
        ui::MiniMixer mini(model);
        mini.refresh();
        timeIt("mini mixer paint", 50, [&] { mini.createComponentSnapshot(mini.getLocalBounds()); });
        idle("desk + mini mixer");
        ui::Overlay overlay(model);
        overlay.refresh();
        timeIt("overlay paint", 200, [&] { overlay.createComponentSnapshot(overlay.getLocalBounds()); });
        timeIt("overlay levels", 200, [&] { overlay.tick(); });
        Image soft(Image::ARGB, overlay.getWidth(), overlay.getHeight(), true, SoftwareImageType());
        timeIt("overlay paint, software", 200, [&] { Graphics g(soft); overlay.paintEntireComponent(g, true); });
        Image gpu(Image::ARGB, overlay.getWidth(), overlay.getHeight(), true);
        timeIt("overlay paint, GPU image", 50, [&] { Graphics g(gpu); overlay.paintEntireComponent(g, true); });
        std::vector<uint8_t> rgba;
        timeIt("SteamVR badge render", 20, [&] { ui::renderRgba(overlay, rgba); });
    }
}

int main() {    std::setvbuf(stdout, nullptr, _IONBF, 0);  // (a crash still shows what came before it)
    ScopedJuceInitialiser_GUI juce;
    ui::Look look;
    LookAndFeel::setDefaultLookAndFeel(&look);
    if (const char* session = std::getenv("FAIDER_PERF_SESSION")) {
        perf(String::fromUTF8(session));
        LookAndFeel::setDefaultLookAndFeel(nullptr);
        return 0;
    }
    console();
    encodeFormats();
    LookAndFeel::setDefaultLookAndFeel(nullptr);
    return finish("ConsoleTest");
}
