// The console UI, headless: its components are built and driven offscreen (never shown, so no
// window opens or takes focus), on an engine with no devices. Each view is rendered to an image to
// check it draws.

#include "Check.h"

#include "../ui/src/Encode.h"
#include "../ui/src/EventLog.h"
#include "../ui/src/Tuning.h"
#include "../ui/src/Frames.h"
#include "../ui/src/Language.h"
#include "../ui/src/Model.h"
#include "../ui/src/SessionStore.h"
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
    std::string running = "asio:Fake ASIO";
    bool panelOpened = false, restarted = false;
    int cableRate = 48000, cableLatency = 7168, appliedRate = 0, appliedLatency = 0;
    std::vector<Clock> clocks() override {
        return {{"default", "Default playback device"}, {"device:{speakers}", "Speakers"}, {"asio:Fake ASIO", "Fake ASIO  (ASIO)"},
                {"builtin", "Built-in clock"}};
    }
    std::string clockKeyNow() override { return running; }
    Now now() override { return {"Fake ASIO (ASIO)", true, 48000, 256}; }
    std::string clockNow() override { return "Fake ASIO (ASIO), 48000 Hz, blocks of 256"; }
    std::vector<uint32_t> asioBufferSizes() override { return running.rfind("asio:", 0) == 0 ? std::vector<uint32_t>{64, 128, 256} : std::vector<uint32_t>{}; }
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

    // Building a chain through the model, then wiring it on the desk: a source that feeds no channel
    // has a strip; a node on each input for each mix's line.
    auto& desk = main.mixer();
    CHECK(model.addNode("source", "Mic", 1, "default").empty());
    CHECK(model.addNode("channel", "Voice", 2).empty());
    CHECK(model.addNode("output", "Speakers", 2, "master").empty());
    model.dispatchPendingMessages();
    const uint32_t mic = idOf(model, "source"), voice = idOf(model, "channel"), speakers = idOf(model, "output");
    // In the order sound flows: the source left of the channel, the channel left of the output.
    CHECK(!desk.nodeBounds(mic).isEmpty() && !desk.nodeBounds(voice).isEmpty());
    CHECK(desk.nodeBounds(mic).getRight() < desk.nodeBounds(voice).getX());
    CHECK(desk.nodeBounds(voice).getRight() < desk.nodeBounds(speakers).getX());
    CHECK(desk.endText(voice) == "No source");
    // The channel's source: then it's at the top of the channel's strip, and has none of its own.
    CHECK(desk.setSource(voice, mic).empty() && model.connected(mic, voice));
    model.dispatchPendingMessages();
    CHECK(desk.endText(voice).startsWith("Mic") && desk.meter(mic) == nullptr);
    CHECK(desk.nodeBounds(voice).contains(desk.nodeBounds(mic)));
    // The strip's node on the mix's line: pressed, the route's made and it's filled; again, it's gone.
    auto press = [&](uint32_t from, uint32_t to) {
        model.dispatchPendingMessages();
        Button* b = desk.routeButton(from, to);
        CHECK(b != nullptr && b->isVisible() && b->getWidth() > 60);
        if (b) b->onClick();
        model.dispatchPendingMessages();
    };
    CHECK(desk.routeButton(voice, speakers) && !desk.routeButton(voice, speakers)->getToggleState());
    press(voice, speakers);
    CHECK(model.connected(voice, speakers) && desk.routeButton(voice, speakers)->getToggleState());
    press(voice, speakers);
    CHECK(!model.connected(voice, speakers));
    press(voice, speakers);
    // The strip's level in the mix: dragged down, it's set and stays connected; back to 0 dB.
    {
        model.dispatchPendingMessages();
        Component* b = desk.routeButton(voice, speakers);
        auto at = [&](float y, bool moved) {
            const Point<float> p(20.0f, y), start(20.0f, 10.0f);
            return MouseEvent(Desktop::getInstance().getMainMouseSource(), p, ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, b, b, Time(), start, Time(), 1, moved);
        };
        b->mouseDown(at(10.0f, false));
        b->mouseDrag(at(34.0f, true));
        b->mouseUp(at(34.0f, true));
        model.dispatchPendingMessages();
        CHECK(model.connected(voice, speakers) && model.send(voice, speakers) == -6.0f);
        CHECK(desk.setLevel(voice, speakers, 0.0f).empty() && model.send(voice, speakers) == 0.0f);
    }
    // Not allowed: an output into a channel. Refused, said why, nothing changed.
    CHECK(!desk.route(speakers, voice).empty());
    const std::string refused = model.lastError();
    std::printf("routing refusal: %s\n", refused.c_str());
    CHECK(!refused.empty() && !model.connected(speakers, voice) && desk.routeButton(speakers, voice) == nullptr);
    // A source straight into the output as well: allowed (an output mixes all that feed it).
    CHECK(desk.route(mic, speakers).empty() && model.connected(mic, speakers));
    CHECK(desk.route(mic, speakers).empty() && !model.connected(mic, speakers));

    // Many into one: two channels and a source all into a bus; every strip's node in line with the
    // others', under the strip's own controls.
    {
        CHECK(model.addNode("source", "Line", 2, "default").empty());
        CHECK(model.addNode("channel", "Game", 2).empty());
        CHECK(model.addNode("bus", "Mix", 2).empty());
        model.dispatchPendingMessages();
        const uint32_t line = idOf(model, "source", 1), game = idOf(model, "channel", 1), mix = idOf(model, "bus");
        for (uint32_t from : {voice, game, line}) press(from, mix);
        CHECK(model.connected(voice, mix) && model.connected(game, mix) && model.connected(line, mix));
        auto top = [&](uint32_t from, uint32_t to) { return desk.getLocalArea(desk.routeButton(from, to), desk.routeButton(from, to)->getLocalBounds()); };
        CHECK(top(voice, mix).getY() == top(game, mix).getY() && top(voice, mix).getY() == top(line, mix).getY());
        CHECK(top(voice, speakers).getY() >= top(voice, mix).getBottom());  // (a line each, in the mixes' order)
        CHECK(desk.getLocalArea(desk.mute(voice), desk.mute(voice)->getLocalBounds()).getBottom() <= top(voice, mix).getY());
        CHECK(desk.nodeBounds(voice).contains(top(voice, speakers)));
        CHECK(desk.inputsText(mix) == "Voice, Game, Line" && desk.inputsText(speakers) == "Voice");
        CHECK(desk.sourceOrder() == std::vector<uint32_t>({mic, line}));
        // Dragged to a new place: two sources with strips of their own, and the channels.
        CHECK(desk.setSource(voice, 0).empty());
        model.dispatchPendingMessages();
        desk.moveStrip(line, 0);
        model.dispatchPendingMessages();
        CHECK(desk.sourceOrder() == std::vector<uint32_t>({line, mic}));
        CHECK(desk.nodeBounds(line).getX() < desk.nodeBounds(mic).getX());
        CHECK(desk.setSource(voice, mic).empty());
        desk.moveStrip(game, 0);
        model.dispatchPendingMessages();
        CHECK(desk.nodeBounds(game).getX() < desk.nodeBounds(voice).getX());
        desk.moveStrip(voice, 0);
        model.dispatchPendingMessages();
        // (every strip laid out alike, also one that only moved)
        CHECK(desk.pan(voice)->getY() == desk.pan(game)->getY() && desk.pan(voice)->getY() == desk.pan(speakers)->getY());

        // The bus plays to an output nothing else feeds: one strip, the output its Device. The
        // output given a level of its own, or asked for: a strip again.
        CHECK(model.addNode("output", "Cable", 2, "master").empty());
        const uint32_t cable = idOf(model, "output", 1);
        model.dispatchPendingMessages();
        CHECK(desk.endText(mix) == "No device" && desk.routeButton(cable, mix) == nullptr);
        CHECK(desk.routeButton(mix, cable) && !desk.routeButton(mix, cable)->getToggleState());  // (its line passes the mix)
        press(mix, cable);
        CHECK(desk.endText(mix).startsWith("Cable") && desk.fader(cable) == nullptr && desk.fader(mix) != nullptr);
        CHECK(desk.stripOrder() == std::vector<uint32_t>({voice, game, mix, speakers}));
        CHECK(desk.sectionRows(mix) == 4);  // (a new output's sections, listed on the mix)
        engine.process(256);
        desk.updateMeters();
        CHECK(desk.loudness(mix)->getText().endsWith("LUFS"));
        model.setFader(cable, -6.0f);  // (moved elsewhere: the strip stays, and says so)
        model.dispatchPendingMessages();
        CHECK(desk.fader(cable) == nullptr && desk.endText(mix).contains("-6.0 dB"));
        model.setFader(cable, 0.0f);
        desk.setSeparate(cable, true);
        model.dispatchPendingMessages();
        CHECK(desk.fader(cable) != nullptr && desk.loudness(mix)->getText().isEmpty());
        CHECK(desk.routeButton(mix, cable) && desk.routeButton(mix, cable)->getToggleState());  // (a mix into another: a node on its line)
        desk.setSeparate(cable, false);
        model.dispatchPendingMessages();
        CHECK(desk.fader(cable) == nullptr);
        CHECK(desk.route(voice, cable).empty());  // (something else feeds it: a strip again)
        model.dispatchPendingMessages();
        CHECK(desk.fader(cable) != nullptr && desk.routeButton(voice, cable)->getToggleState());
        CHECK(desk.route(voice, cable).empty());
        model.dispatchPendingMessages();
        // Taken out: the mix with the output that's part of it. Undone in one step.
        const size_t all = model.graph()["nodes"].size();
        CHECK(desk.removeStrip(mix).empty() && !model.node(mix) && !model.node(cable));
        model.undo();
        CHECK(model.graph()["nodes"].size() == all);
        CHECK(desk.removeStrip(mix).empty());
        // A source given a channel of its own; that strip taken out, its source with it.
        CHECK(desk.route(line, speakers).empty());
        CHECK(desk.giveChannel(line).empty());
        model.dispatchPendingMessages();
        const uint32_t lineChannel = idOf(model, "channel", 2);
        CHECK(!model.connected(line, speakers) && model.connected(lineChannel, speakers));  // (its route goes through the channel now)
        CHECK(model.connected(line, lineChannel) && desk.endText(lineChannel).startsWith("Line"));
        CHECK(desk.removeStrip(lineChannel).empty() && !model.node(line));
        // From the add menu: a source and its channel, one step; a channel's source replaced.
        const size_t before = model.graph()["nodes"].size();
        CHECK(desk.addSource("Spotify", "app:Spotify.exe").empty() && model.graph()["nodes"].size() == before + 2);
        model.dispatchPendingMessages();
        const uint32_t spotify = idOf(model, "channel", 2);
        CHECK(desk.endText(spotify) == "Spotify\nSpotify.exe");
        CHECK(desk.addSource("Tape", "tape", spotify).empty());
        model.dispatchPendingMessages();
        CHECK(desk.endText(spotify).startsWith("Tape"));
        CHECK(desk.removeStrip(spotify).empty() && model.graph()["nodes"].size() == before + 1);
        CHECK(model.removeNode(idOf(model, "source", 1)).empty() && model.removeNode(game).empty());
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
    CHECK(desk.scenes() == std::vector<std::string>{"Show"} && desk.scene() == "Show");
    CHECK(desk.sceneKey(0)->isVisible() && desk.sceneKey(0)->getToggleState());
    main.mixer().fader(voice)->setValue(-30.0, sendNotificationSync);
    CHECK(std::fabs(engine.fader(graph::NodeId{voice}) + 30.0f) < 0.05f);
    desk.sceneKey(0)->onClick();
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

    // The strip's sections: along the bottom of the desk, there from the start (nothing floats: no
    // popout is asked for); another strip's shown, no strip moves.
    std::unique_ptr<Component> popout;
    main.mixer().showPopout = [&](std::unique_ptr<Component> c, juce::Rectangle<int>) { popout = std::move(c); };
    ui::answer = [](const String&) { return true; };  // (questions answered yes: nothing opens)
    const auto speakersWas = desk.nodeBounds(speakers);
    CHECK(desk.drawer() != nullptr && desk.drawer()->isVisible());
    desk.openSections(speakers);
    CHECK(desk.drawer() && desk.drawer()->target() == speakers && desk.nodeBounds(speakers) == speakersWas);
    desk.openSections(voice);
    auto* sections = desk.drawer();
    CHECK(sections != nullptr && popout == nullptr && model.selected() == voice && desk.drawerNode() == voice);
    CHECK(sections && sections->getParentComponent() == &desk && sections->getWidth() == desk.getWidth() && sections->getHeight() >= 200);
    CHECK(desk.nodeBounds(speakers) == speakersWas);
    CHECK(sections && desk.nodeBounds(speakers).getBottom() <= sections->getY());
    if (!sections) return;
    CHECK(sections->target() == voice);
    model.select(speakers);  // they stay on their strip whatever's selected
    CHECK(sections->target() == voice);

    // Its sections: add one, apply a preset, turn a knob, switch a section out.
    model.dispatchPendingMessages();
    sections->rebuild();
    CHECK(!desk.listShown());
    sections->addButton().onClick();  // (the Sections list, beside the strips)
    CHECK(desk.listShown() && desk.listedSections().size() == 16);  // (15 built-ins and the test extension's)
    CHECK(desk.dropSection(voice, "dev.faider.gate").empty());
    desk.showList(false);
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
    CHECK(desk.sectionRows(voice) == 10);
    // Each section's card: the first controls under its graph, the rest behind the arrow.
    CHECK(sections->moreButton(5) != nullptr && sections->paramSlider(5, 0)->isVisible() && !sections->paramSlider(5, 11)->isVisible());
    if (auto* more = sections->moreButton(5)) {
        more->onClick();
        CHECK(sections->paramSlider(5, 11)->isVisible() && sections->paramSlider(5, 11)->getWidth() > 80);
        more->onClick();
    }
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
            sections->setSize(2400, 270);
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile("plugin-controls.png"));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(sections->createComponentSnapshot(sections->getLocalBounds()), out);
            sections->setSize(1280, 250);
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
            // Undone and redone: still open.
            model.undo();
            windows.follow();
            CHECK(windows.count() == 1 && engine.stack(graph::NodeId{voice})->size() == last + 1 && engine.stack(graph::NodeId{voice})->at(last - 1).editorOpen());
            model.redo();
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
        for (auto [from, to] : {std::pair{music, musicCh}, std::pair{musicCh, stream}, std::pair{voice, stream}, std::pair{stream, speakers}}) desk.route(from, to);
        model.setPan(voice, -0.4f);
        model.dispatchPendingMessages();
        main.mixer().updateMeters();
        save(main, "desk.png");
        save(*sections, "sections.png");
        for (uint32_t n : {stream, musicCh, music}) model.removeNode(n);
        model.dispatchPendingMessages();
    }

    // The strip again: they stay, and nothing has moved (ten plugins added since).
    desk.openSections(voice);
    CHECK(desk.drawer() == sections && desk.drawerNode() == voice && desk.nodeBounds(speakers) == speakersWas);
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
        // The default device: through its ASIO driver, or not.
        audio.clockBox().setSelectedItemIndex(0, sendNotificationSync);
        CHECK(audio.asioAutoButton().isVisible() && audio.asioAutoButton().getToggleState() && !audio.asioAutoButton().getBounds().intersects(audio.clockBox().getBounds()));
        audio.asioAutoButton().setToggleState(false, dontSendNotification);
        audio.asioAutoButton().onClick();
        CHECK(ui::settings::getInt("asioAuto", 1) == 0);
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
        // Steinberg's logo, where ASIO is set up: shown, over nothing else.
        {
            Component* logo = nullptr;
            for (auto* child : audio.getChildren())
                if (auto* image = dynamic_cast<ImageComponent*>(child)) logo = image->getImage().isValid() ? image : nullptr;
            CHECK(logo != nullptr && logo->isVisible() && !logo->getBounds().isEmpty());
            for (auto* child : audio.getChildren())
                if (logo != nullptr && child != logo && child->isVisible()) CHECK(!child->getBounds().intersects(logo->getBounds()));
        }
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            PNGImageFormat png;
            FileOutputStream out(File(folder).getChildFile("settings-audio.png"));
            out.setPosition(0);
            out.truncate();
            png.writeImageToStream(main.settingsPanel().createComponentSnapshot(main.settingsPanel().getLocalBounds()), out);
            main.settingsPanel().show("appearance");
            FileOutputStream looks(File(folder).getChildFile("settings-appearance.png"));
            looks.setPosition(0);
            looks.truncate();
            const auto page = main.settingsPanel().getLocalBounds().withHeight(480);
            png.writeImageToStream(main.settingsPanel().createComponentSnapshot(page), looks);
            main.settingsPanel().show("general");
            FileOutputStream general(File(folder).getChildFile("settings-general.png"));
            general.setPosition(0);
            general.truncate();
            png.writeImageToStream(main.settingsPanel().createComponentSnapshot(main.settingsPanel().getLocalBounds()), general);
            main.settingsPanel().show("audio");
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
        // Its find box: the pages with the words typed; Return opens the first.
        panel.findBox().setText("push to talk", false);
        panel.findBox().onTextChange();
        CHECK(panel.pageButton("hotkeys")->isVisible() && !panel.pageButton("audio")->isVisible());
        panel.findBox().onReturnKey();
        CHECK(panel.page() == "hotkeys");
        panel.findBox().onEscapeKey();
        CHECK(panel.pageButton("audio")->isVisible());
        panel.pageButton("plugins")->onClick();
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
        main.appearance().zoomBox().setSelectedId(125, sendNotificationSync);
        CHECK(ui::settings::getInt("zoom", 0) == 125 && std::abs(Desktop::getInstance().getGlobalScaleFactor() - 1.25f) < 0.001f);
        main.appearance().zoomBox().setSelectedId(100, sendNotificationSync);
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
        for (int i = 0; i < 5; ++i) n.add("devices", "Device " + String(i));
        CHECK(n.count() == 4 && n.text(3) == "Device 4");
        ui::Notices::enable("clip", false);
        n.add("clip", "Clipping: Voice", true);
        CHECK(n.text(3) == "Device 4");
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
        // Faider's own keys: another for Find (one of the others: refused), then the usual one again.
        CHECK(keys.ownKeyButton(ui::ownkeys::Find)->getButtonText() == "Ctrl+K");
        keys.ownKeyButton(ui::ownkeys::Find)->onClick();
        CHECK(keys.keyPressed(KeyPress('z', ModifierKeys::ctrlModifier, 0)) && ui::ownkeys::text(ui::ownkeys::Find) == "Ctrl+K");
        CHECK(keys.keyPressed(KeyPress('f', ModifierKeys::ctrlModifier, 0)) && keys.ownKeyButton(ui::ownkeys::Find)->getButtonText() == "Ctrl+F");
        CHECK(!main.keyPressed(KeyPress('k', ModifierKeys::ctrlModifier, 0)) && main.keyPressed(KeyPress('f', ModifierKeys::ctrlModifier, 0)));
        main.palette().close();
        keys.ownKeyButton(ui::ownkeys::Find)->onClick();
        CHECK(keys.keyPressed(KeyPress(KeyPress::deleteKey)) && ui::ownkeys::text(ui::ownkeys::Find) == "Ctrl+K");
        // An action with nothing to work on here: refused, the row as it was.
        keys.refresh();
        for (int i = 0; i < keys.actionBox(0)->getNumItems(); ++i)
            if (keys.actionBox(0)->getItemText(i) == "Solo") keys.actionBox(0)->setSelectedItemIndex(i, sendNotificationSync);
        CHECK(controller.handle(control::Json{{"cmd", "hotkeys"}})["hotkeys"][0]["action"] == "solo" && keys.targetBox(0)->getNumItems() == 1);  // (not the output)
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

    // Simple and Pro: Simple hides sections, pan, solo and recording; each strip is On/Off, its volume
    // in % and the mixes' buttons. Pro brings it all back. The mode is kept in settings.
    {
        model.setMute(voice, false);
        model.dispatchPendingMessages();
        CHECK(!desk.simple());
        desk.simpleButton().onClick();
        CHECK(desk.simple() && ui::settings::get("mode") == "simple");
        CHECK(desk.simpleButton().getToggleState() && !desk.proButton().getToggleState());  // (exactly one lit)
        CHECK(!desk.solo(voice)->isVisible() && !desk.pan(voice)->isVisible() && desk.routeButton(voice, speakers)->isVisible());
        desk.openSections(voice);
        CHECK(desk.drawer() == nullptr);  // (no plugins in Simple)
        CHECK(desk.mute(voice)->getButtonText() == "On");
        CHECK(desk.fader(voice)->getTextFromValue(desk.fader(voice)->getValue()).endsWith("%"));
        CHECK(std::fabs(control::Controller::dbToVolume(-6.0f) - desk.fader(voice)->valueToProportionOfLength(-6.0)) < 1e-6);  // (Simple's volume: the same %)
        desk.updateMeters();
        desk.mute(voice)->setToggleState(true, dontSendNotification);
        desk.mute(voice)->onClick();
        CHECK(engine.muted(graph::NodeId{voice}) && desk.mute(voice)->getButtonText() == "Off");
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
        CHECK(desk.solo(voice)->isVisible() && desk.pan(voice)->isVisible());
        CHECK(desk.mute(voice)->getButtonText() == "M");
        CHECK(desk.fader(voice)->getTextFromValue(desk.fader(voice)->getValue()).endsWith("dB"));
        model.setMute(voice, false);
        model.dispatchPendingMessages();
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
        main.openTool("plugins");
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
        main.appearance().themeBox().setSelectedItemIndex(1, sendNotificationSync);
        CHECK(ui::settings::get("theme") == "midnight");
        ui::colours::useTheme("graphite");
        CHECK(ui::colours::accent == Colour(0xff3bb7b0));
        ui::colours::useTheme("no such theme");
        CHECK(ui::colours::background == Colour(0xff1c1e20) && ui::colours::accent == Colour(0xffe9e4d6));
        main.appearance().themeBox().setSelectedItemIndex(0, sendNotificationSync);
        CHECK(ui::settings::get("theme") == "dark");
    }

    // Appearance: strips narrower, the panel taller, parts of a strip left out; each at once, and kept.
    {
        auto& look = main.appearance();
        ui::MixerView& mixer = main.mixer();
        const int panel = mixer.drawer() ? mixer.drawer()->getHeight() : 0;
        look.widthBox().setSelectedId(2, sendNotificationSync);
        CHECK(ui::settings::get("stripWidth") == "narrow" && mixer.nodeBounds(voice).getWidth() == 132);
        look.panelBox().setSelectedId(4, sendNotificationSync);
        CHECK(!mixer.drawer() || mixer.drawer()->getHeight() > panel);
        for (const char* part : {"pan", "solo", "loudness"}) {
            look.showButton(part)->setToggleState(false, dontSendNotification);
            look.showButton(part)->onClick();
        }
        CHECK(!mixer.pan(voice)->isVisible() && !mixer.solo(voice)->isVisible() && !mixer.loudness(speakers)->isVisible() && mixer.mute(voice)->isVisible());
        for (const char* part : {"pan", "solo", "loudness"}) {
            look.showButton(part)->setToggleState(true, dontSendNotification);
            look.showButton(part)->onClick();
        }
        look.widthBox().setSelectedId(1, sendNotificationSync);
        look.panelBox().setSelectedId(1, sendNotificationSync);
        CHECK(mixer.pan(voice)->isVisible() && mixer.solo(voice)->isVisible() && mixer.nodeBounds(voice).getWidth() > 132);
        CHECK(!mixer.drawer() || mixer.drawer()->getHeight() == panel);
    }

    // Recording: the folder and the names, in the controller from then on.
    {
        const File was = File::getSpecialLocation(File::tempDirectory).getChildFile("faider-recording-test");
        main.recording().setFolder(was);
        main.recording().nameBox().setSelectedId(3, sendNotificationSync);
        const auto on = controller.handle(control::Json{{"cmd", "record"}, {"node", voice}});
        CHECK(on.value("ok", false));
        const auto off = controller.handle(control::Json{{"cmd", "recordStop"}, {"node", voice}});
        const File made(String::fromUTF8(off.value("path", std::string()).c_str()));
        CHECK(made.existsAsFile() && made.getParentDirectory().getParentDirectory() == was && made.getParentDirectory().getFileName().length() == 10);
        was.deleteRecursively();
        // A name of one's own: what a file can't be called left out.
        main.recording().setName("Show/{strip}: {time}?");
        CHECK(ui::settings::get("recordName") == "Show\\{strip} {time}" && main.recording().nameBox().getText() == "Show\\Voice 20-15-00");
        main.recording().nameBox().setSelectedId(1, sendNotificationSync);
        CHECK(ui::settings::get("recordName") == "{strip} {date} {time}");
        CHECK(main.recording().folderLabel().getText() == was.getFullPathName());
    }

    // Presets of one's own: a strip's plugins, and one plugin's; loaded, reset, deleted.
    {
        auto at = [&](uint32_t slot, uint32_t param) { return engine.stack(graph::NodeId{voice})->at(slot).param(param); };
        const auto before = engine.stack(graph::NodeId{voice});
        const size_t count = before->size();
        uint32_t comp = 0;
        while (comp < count && std::string(before->at(comp).id()) != "dev.faider.compressor") ++comp;
        CHECK(comp < count);
        if (comp < count) {
            model.setParam(voice, comp, 0, -33.0f);
            engine.process(256);
            CHECK(model.savePreset(voice, "Mine").empty() && model.savePreset(voice, "Squeeze", static_cast<int>(comp)).empty());
            CHECK(model.presets() == std::vector<std::string>{"Mine"} && model.presets("dev.faider.compressor") == std::vector<std::string>{"Squeeze"});
            CHECK(model.resetSection(voice, comp).empty() && at(comp, 0) == -20.0f && engine.stack(graph::NodeId{voice})->size() == count);
            CHECK(model.loadPreset(voice, "Squeeze", static_cast<int>(comp)).empty() && at(comp, 0) == -33.0f);
            CHECK(model.removeSection(voice, 0).empty() && model.loadPreset(voice, "Mine").empty());
            CHECK(engine.stack(graph::NodeId{voice})->size() == count && at(comp, 0) == -33.0f);
            CHECK(!model.loadPreset(voice, "Nope").empty());
            model.deletePreset("Mine");
            model.deletePreset("Squeeze", "dev.faider.compressor");
            CHECK(model.presets().empty() && model.presets("dev.faider.compressor").empty());
        }
    }

    // Ducking from the strip menu: on (-12 dB), deeper, off again.
    {
        desk.toggleDuck(voice, speakers);
        auto ducks = controller.handle(control::Json{{"cmd", "ducks"}})["ducks"];
        CHECK(ducks.size() == 1 && ducks[0]["key"] == voice && ducks[0]["target"] == speakers && ducks[0]["db"] == -12.0f);
        desk.setDuckDepth(speakers, -18.0f);
        ducks = controller.handle(control::Json{{"cmd", "ducks"}})["ducks"];
        CHECK(ducks.size() == 1 && ducks[0]["db"] == -18.0f);
        // Its settings, beside the strip.
        desk.showDuckSettings(speakers);
        auto* duck = dynamic_cast<ui::DuckView*>(popout.get());
        CHECK(duck && duck->slider(0).getValue() == -18.0);
        if (duck) {
            duck->slider(1).setValue(-25.0, sendNotificationSync);
            duck->slider(4).setValue(3.0, sendNotificationSync);
            ducks = controller.handle(control::Json{{"cmd", "ducks"}})["ducks"];
            CHECK(ducks[0]["db"] == -18.0f && ducks[0]["threshold"] == -25.0f && ducks[0]["release"] == 3.0);
            if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
                FileOutputStream out(File(folder).getChildFile("duck.png"));
                out.setPosition(0);
                out.truncate();
                PNGImageFormat().writeImageToStream(duck->createComponentSnapshot(duck->getLocalBounds(), true, 2.0f), out);
            }
        }
        popout.reset();
        desk.toggleDuck(voice, speakers);
        CHECK(controller.handle(control::Json{{"cmd", "ducks"}})["ducks"].empty());
    }

    // Advanced: each number kept, used at once, and put back.
    {
        auto& page = main.advanced();
        int told = 0;
        page.onChange = [&] { ++told; };
        auto at = [&](ui::Tune t) -> Slider& { return page.slider(static_cast<int>(t)); };
        for (const auto& i : ui::tuning::items()) CHECK(ui::tuning::item(i.id).key == std::string(i.key) && at(i.id).getValue() == i.usual);
        main.openTool("advanced");
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            for (const char* name : {"advanced", "hotkeys"}) {
                main.settingsPanel().show(name);
                FileOutputStream out(File(folder).getChildFile("settings-" + String(name) + ".png"));
                out.setPosition(0);
                out.truncate();
                PNGImageFormat().writeImageToStream(main.settingsPanel().createComponentSnapshot(main.settingsPanel().getLocalBounds()), out);
            }
        }
        at(ui::Tune::OverlayWidth).setValue(400, sendNotificationSync);
        at(ui::Tune::OverlayScenes).setValue(0, sendNotificationSync);
        at(ui::Tune::MiniHeight).setValue(500, sendNotificationSync);
        at(ui::Tune::NoticeCount).setValue(2, sendNotificationSync);
        page.closeBox().setSelectedId(2, sendNotificationSync);
        page.trayBox().setSelectedId(3, sendNotificationSync);
        CHECK(told == 6 && ui::settings::get("overlayWidth").getIntValue() == 400 && ui::settings::get("closeTo") == "quit" && ui::settings::get("trayClick") == "overlay");
        ui::tuning::reload();  // (as the next start reads them)
        CHECK(ui::tuning::get(ui::Tune::MiniHeight) == 500.0);
        {
            ui::Overlay overlay(model);
            ui::MiniMixer mini(model);
            CHECK(overlay.getWidth() == 400 && overlay.sceneKeys() == 0 && mini.getHeight() == 500);
            ui::Notices notices;
            for (int i = 0; i < 5; ++i) notices.add("scenes", String(i));
            CHECK(notices.count() == 2 && notices.text(1) == "4");
        }
        page.defaultsButton().onClick();
        CHECK(at(ui::Tune::OverlayWidth).getValue() == 240.0 && ui::settings::get("overlayWidth").isEmpty() && ui::settings::get("closeTo").isEmpty());
        CHECK(page.closeBox().getSelectedId() == 1 && page.trayBox().getSelectedId() == 1);
        page.onChange = nullptr;
    }

    // The mix kept: written only when it's changed, the newest 60 versions, a damaged file set aside
    // (not written over).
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
        store.versionsKept = 10;
        store.keepVersion(control::Json{{"n", 65}});
        CHECK(store.versions().size() == 10);
        store.file().replaceWithText("{ broken");
        ui::SessionStore again(folder);
        CHECK(!again.load(why) && why.find("session.bad-") != std::string::npos && !again.file().existsAsFile());
        CHECK(folder.findChildFiles(File::findFiles, false, "session.bad-*.json").size() == 1);
        // A crash between writing session.json.new and swapping it in: the .new one is the mix.
        CHECK(again.save(now) && again.file().existsAsFile());
        again.file().moveFileTo(again.file().getSiblingFile("session.json.new"));
        ui::SessionStore third(folder);
        CHECK(third.load(why).has_value() && third.file().existsAsFile());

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
        log.keepDays(60);
        CHECK(old.existsAsFile());
        log.keepDays(14);
        CHECK(!old.existsAsFile());
        log.add("Started");
        log.add("Devices changed");
        log.add("setFader: no such node", true);
        const auto lines = log.tail(2);
        CHECK(lines.size() == 2 && lines[0].endsWith("  Devices changed") && lines[1].endsWith("  ! setFader: no such node"));
        CHECK(log.tail(10).size() == 3 && log.tail(0).isEmpty());
        // Another start the same day: what came before, read from the day's file, then its own.
        ui::EventLog again(folder);
        again.add("Restarted");
        const auto more = again.tail(10);
        CHECK(more.size() == 4 && more[0].endsWith("  Started") && more[3].endsWith("  Restarted"));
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
        CHECK(desk.solo(voice) && desk.solo(voice)->isVisible() && !desk.solo(speakers)->isVisible());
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
    // Strips all as wide as each other, as the window allows: room for M S R, never huge.
    {
        // Each strip says its node number.
        auto* tip = dynamic_cast<SettableTooltipClient*>(desk.fader(voice)->getParentComponent());
        CHECK(tip && tip->getTooltip().contains(String(static_cast<int>(voice))));
        const int width = desk.nodeBounds(voice).getWidth();
        CHECK(width >= 132 && width <= 232 && desk.nodeBounds(speakers).getWidth() == width);
        CHECK(desk.mute(voice)->getWidth() >= 24);
        // Many strips in a small window: narrower, then scrolled to; nothing over anything else.
        const auto was = desk.getBounds();
        std::vector<uint32_t> extra;
        for (int i = 0; i < 9; ++i) {
            extra.push_back(model.nextId());
            model.addNode(i < 6 ? "channel" : "bus", "Extra " + std::to_string(i), 2);
        }
        model.dispatchPendingMessages();
        desk.setSize(900, 520);
        CHECK(desk.nodeBounds(voice).getWidth() == 132 && desk.nodeBounds(voice).getHeight() > 400);
        CHECK(desk.fader(voice)->getHeight() >= 60 && desk.fader(voice)->getWidth() >= 40);
        for (Component* a : std::initializer_list<Component*>{desk.fader(voice), desk.meter(voice), desk.pan(voice), desk.mute(voice), desk.solo(voice)})
            for (Component* b : std::initializer_list<Component*>{desk.fader(voice), desk.meter(voice), desk.pan(voice), desk.mute(voice), desk.solo(voice)})
                CHECK(a == b || !a->getBounds().intersects(b->getBounds()));
        if (auto folder = SystemStats::getEnvironmentVariable("FAIDER_SNAPSHOTS", {}); folder.isNotEmpty()) {
            FileOutputStream out(File(folder).getChildFile("desk-crowded.png"));
            out.setPosition(0);
            out.truncate();
            PNGImageFormat().writeImageToStream(desk.createComponentSnapshot(desk.getLocalBounds()), out);
        }
        for (uint32_t id : extra) model.removeNode(id);
        desk.setBounds(was);
        // More scenes than fit: the rest behind the arrow.
        for (int i = 0; i < 12; ++i) model.run(control::Json{{"cmd", "sceneSave"}, {"name", "A long scene name " + std::to_string(i)}});
        model.dispatchPendingMessages();
        CHECK(desk.scenes().size() >= 12 && desk.scenesShown() > 0 && desk.scenesShown() < desk.scenes().size());
        for (int i = 0; i < 12; ++i) model.run(control::Json{{"cmd", "sceneDelete"}, {"name", "A long scene name " + std::to_string(i)}});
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
        m2.toggleRoute(stream, obs);
        m2.toggleRoute(mixBus, phones);
        m2.setFader(ch[2], -14.0f);
        m2.setPan(ch[2], -0.3f);
        m2.setSend(ch[2], mixBus, -9.0f);
        m2.setFader(ch[3], -8.0f);
        m2.run(control::Json{{"cmd", "setStack"}, {"node", ch[0]},
                             {"slots", {{{"modifier", "dev.faider.denoise"}}, {{"modifier", "dev.faider.gate"}}, {{"modifier", "dev.faider.compressor"}},
                                        {{"modifier", "dev.faider.eq"}}, {{"modifier", "dev.faider.limiter"}}}}});
        m2.run(control::Json{{"cmd", "setStack"}, {"node", ch[1]}, {"slots", {{{"modifier", "dev.faider.autolevel"}}}}});
        m2.run(control::Json{{"cmd", "setStack"}, {"node", ch[2]}, {"slots", {{{"modifier", "dev.faider.eq"}, {"bypassed", true}}}}});
        for (const char* scene : {"Starting", "Live", "Break"}) m2.run(control::Json{{"cmd", "sceneSave"}, {"name", scene}});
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
        c2.tick();  // (the mic key)
        ui::MixerView showcase(m2);
        showcase.setSize(1440, 860);
        showcase.showScene("Live");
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
        showcase.updateMeters();
        if (showcase.drawer()) snap(*showcase.drawer(), "showcase-fx.png");
        showcase.showList(true);
        snap(showcase, "desk-list.png");
        showcase.showList(false);
        // The mini mixer (four strips) and the overlay (the mic channel and the scene).
        for (int i = 0; i < 4; ++i) ui::MiniMixer::choose(ch[i], true);
        {
            ui::MiniMixer mini(m2);
            mini.tick();
            snap(mini, "mini-mixer.png");
        }
        {
            ui::AppearanceView look;
            look.setSize(ui::MainComponent::toolSize("").getWidth() - 220, 420);
            snap(look, "appearance.png");
            ui::RecordingView rec(m2);
            rec.setSize(look.getWidth(), 300);
            snap(rec, "recording.png");
            ui::SettingsView general;
            general.setSize(look.getWidth(), 700);
            snap(general, "general.png");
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
        }
        // The mic key: live; pressed, every mic muted; again, unmuted.
        CHECK(showcase.micButton().isVisible() && showcase.micButton().getToggleState());
        showcase.micButton().onClick();
        c2.tick();
        showcase.updateMeters();
        CHECK(e2.muted(graph::NodeId{ch[0]}) && !e2.muted(graph::NodeId{ch[1]}) && !showcase.micButton().getToggleState());
        showcase.micButton().onClick();
        CHECK(!e2.muted(graph::NodeId{ch[0]}));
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
    // A scene as a target: the scenes in place of the strips.
    controller.handle(control::Json{{"cmd", "sceneSave"}, {"name", "Midi"}});
    for (int i = 0; i < main.midi().actionBox().getNumItems(); ++i)
        if (main.midi().actionBox().getItemText(i) == "Scene") main.midi().actionBox().setSelectedItemIndex(i, sendNotificationSync);
    CHECK(main.midi().nodeBox().getNumItems() >= 1);
    main.midi().nodeBox().setSelectedItemIndex(0, sendNotificationSync);
    main.midi().learnButton().onClick();
    CHECK(controller.learning());
    controller.midi(control::MidiMessage{"Pad", 0x90, 50, 100});
    CHECK(controller.handle(control::Json{{"cmd", "midiMappings"}})["mappings"][0]["target"].contains("scene"));
    main.midi().clearAll(false);
    controller.handle(control::Json{{"cmd", "sceneDelete"}, {"name", "Midi"}});
    main.midi().actionBox().setSelectedItemIndex(0, sendNotificationSync);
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
        // Its times and loop, the tape's; its playlist, by item.
        tape->upSlider().setValue(2.0, sendNotificationSync);
        tape->downSlider().setValue(0.0, sendNotificationSync);
        tape->loopButton().setToggleState(true, dontSendNotification);
        tape->loopButton().onClick();
        const auto of = [&](const char* what) { return controller.handle(control::Json{{"cmd", "tape"}, {"node", tapeNode}})[what]; };
        CHECK(of("options") == (control::Json{{"up", 2.0}, {"down", 0.0}, {"loop", true}}));
        controller.setAudioOpener([](const std::string&, double, std::string& why) { why = "no"; return std::unique_ptr<engine::AudioReader>(); });
        for (const char* f : {"a.wav", "b.wav", "c.wav"}) controller.handle(control::Json{{"cmd", "tapeAdd"}, {"node", tapeNode}, {"path", f}});
        tape->refresh();
        tape->moveItem(2, -1);
        tape->removeItem(0);
        CHECK(tape->items() == 2 && of("playlist") == (control::Json{"c.wav", "b.wav"}));
        tape->playItem(1);
        CHECK(model.lastError().empty() && of("playing") == true);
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
            tape->refresh();
        }
    }
    popout.reset();

    // Adding sections by drag and drop: the Sections list beside the desk, a row dropped on a strip,
    // plugin files dropped from Explorer.
    {
        model.dispatchPendingMessages();
        desk.rebuild();
        CHECK(desk.listedSections().size() == 16);  // the built-ins and the extension's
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
        CHECK(desk.listedSections().size() == 16 + catalog.size());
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
        if (const char* folder = std::getenv("FAIDER_SNAPSHOTS")) {  // (the mix as the desk shows it)
            FileOutputStream out(File(String::fromUTF8(folder)).getChildFile("perf-desk.png"));
            out.setPosition(0);
            out.truncate();
            PNGImageFormat().writeImageToStream(main.createComponentSnapshot(main.getLocalBounds()), out);
        }
        timeIt("desk rebuild", 20, [&] { main.mixer().rebuild(); });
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
