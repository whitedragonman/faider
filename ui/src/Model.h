#pragma once

// The console's view of Faider: what the views read (graph, stacks, meters, devices, plugins) and
// the only way they change anything (Controller commands). Message thread only.

#include "faider/control/Controller.h"
#include "faider/hosts/Catalog.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace faider::ui {

using control::Json;

class Model : public juce::ChangeBroadcaster {
public:
    Model(control::Controller& controller, hosts::Catalog* catalog) : controller_(controller), catalog_(catalog) { refresh(); }

    // ---- reading ----
    const Json& graph() const { return graph_; }
    std::vector<Json> nodes(const std::string& kind) const;  // "source", "channel", "bus", "output"
    std::optional<Json> node(uint32_t id) const;
    Json stack(uint32_t node);   // {slots:[...], input}
    Json meters();               // {"<id>": {input, level, output, slots}}
    Json devices();
    Json modifiers();
    bool connected(uint32_t from, uint32_t to) const;
    std::optional<uint32_t> keyOf(uint32_t node) const;
    uint32_t nextId() const;
    // The channels a microphone feeds: a source on an input device (not pads, tape or an app).
    std::vector<uint32_t> micChannels() const;

    // ---- the selection the views share ----
    uint32_t selected() const { return selected_; }
    void select(uint32_t node);

    // ---- changing: each returns empty, or why not (also kept in lastError) ----
    std::string run(const Json& command);
    std::string addNode(const std::string& kind, const std::string& name, uint32_t channels, const std::string& device = {});
    std::string removeNode(uint32_t node);
    // Connects from -> to, or disconnects them if they are.
    std::string toggleRoute(uint32_t from, uint32_t to);
    std::string setKey(uint32_t from, uint32_t to);  // replaces the node's key
    std::string clearKey(uint32_t node);
    std::string setFader(uint32_t node, float db);
    // What `from` sends to a mix it goes to (dB, as a fader).
    std::string setSend(uint32_t from, uint32_t to, float db);
    float send(uint32_t from, uint32_t to) const;
    std::string setPan(uint32_t node, float pan);
    std::string setMute(uint32_t node, bool muted);
    std::string rename(uint32_t node, const std::string& name);
    std::string setColour(uint32_t node, const std::string& colour);  // "#rrggbb", or "" for the kind's own
    std::string setOrder(const std::vector<uint32_t>& nodes);
    std::vector<uint32_t> order() const;  // the strips, as the mixer shows them
    // Undo and redo (the controller keeps the history); what each would do next, or empty.
    std::string undo();
    std::string redo();
    std::string nextUndo();
    std::string nextRedo();
    std::string setParam(uint32_t node, uint32_t slot, uint32_t param, float value);
    std::string setBypassed(uint32_t node, uint32_t slot, bool bypassed);
    // Stack edits: the node's current slots (with their parameter values) changed and set again.
    std::string addSection(uint32_t node, const std::string& modifier);
    std::string removeSection(uint32_t node, uint32_t slot);
    std::string moveSection(uint32_t node, uint32_t slot, int by);
    std::string applyPreset(uint32_t node, const std::string& preset);  // BROADCAST, CALLS, CLEAN
    // Presets of the user's own: a strip's plugins with all their settings, or (with a slot) one
    // plugin's. A file each, in the settings' folder. By name; saving over one replaces it.
    const std::vector<std::string>& presets(const std::string& plugin = {});  // (a plugin's id: that plugin's)
    std::string savePreset(uint32_t node, const std::string& name, int slot = -1);
    std::string loadPreset(uint32_t node, const std::string& name, int slot = -1);
    void deletePreset(const std::string& name, const std::string& plugin = {});
    std::string resetSection(uint32_t node, uint32_t slot);  // its settings as they come

    std::string addPlugin(const hosts::PluginInfo& info);  // to the catalog: then it's a section like any
    // A full scan of `folders` finished: what was found is kept, what was in them before and wasn't
    // found (or whose file has gone) is forgotten. Returns how many were forgotten.
    size_t finishScan(const std::vector<hosts::PluginInfo>& found, const std::vector<std::string>& folders);
    // The plugin list changed (the console saves it).
    std::function<void()> onPluginsChanged;

    const std::string& lastError() const { return lastError_; }
    control::Controller& controller() { return controller_; }
    // After changes made outside the model (MIDI, hotkeys): read everything again.
    void sync() {
        refresh();
        sendChangeMessage();
    }
    // A plugin section's own window (the console's PluginWindows); unset: no plugin windows here.
    std::function<bool(uint32_t node, uint32_t slot)> openWindow;
    // Every error and note, as it's said (the console logs them).
    std::function<void(const std::string& text, bool problem)> onMessage;
    void report(const std::string& error) {
        lastError_ = error;
        if (onMessage && !error.empty()) onMessage(error, true);
        sendChangeMessage();
    }
    // Something to say that isn't an error (shown until the next change).
    void note(const std::string& text) {
        lastError_.clear();
        note_ = text;
        if (onMessage && !text.empty()) onMessage(text, false);
        sendChangeMessage();
    }
    const std::string& lastNote() const { return note_; }
    // Windows' devices changed: the device list is read again by whoever shows it.
    void devicesChanged() {
        ++deviceChanges_;
        sendChangeMessage();
    }
    uint64_t deviceChanges() const { return deviceChanges_; }

private:
    void refresh();
    std::map<std::string, std::vector<std::string>> presets_;  // (by plugin; "": strips') as last read
    Json slotsOf(uint32_t node);  // the setStack form of the current stack
    void logSection(uint32_t node, const std::string& what, const std::string& section);

    control::Controller& controller_;
    hosts::Catalog* catalog_;
    Json graph_;
    uint32_t selected_ = 0;
    std::string lastError_, note_;
    uint64_t deviceChanges_ = 0;
};

}  // namespace faider::ui
