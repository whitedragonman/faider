#pragma once

// The control protocol: one set of JSON commands for everything outside the engine (the console,
// MIDI, hotkeys). Every command is checked before anything changes;
// a reply is {"ok": true, ...} or {"ok": false, "error": "..."}, with the request's "id" echoed.
//
//   {"cmd":"version"}                                 Faider's version and the protocol's
//   {"cmd":"graph"}                                   nodes, edges, keys, latencies, colours, the strips' order
//   {"cmd":"apply","edits":[{"op":"addNode",...},...]} all or nothing (the graph's rules)
//       ops: addNode {id,kind,name,channels?,device?} removeNode {id} connect/disconnect {from,to}
//            connectKey/disconnectKey {from,to} rename {id,name}
//   {"cmd":"setColour","node":N,"colour":"#rrggbb"|""} ("": the kind's own colour)
//   {"cmd":"setOrder","nodes":[N,...]}                 the strips' order (nodes left out follow, by kind)
//   {"cmd":"setPan","node":N,"pan":P}                  -1..+1, balance (stereo nodes)
//   {"cmd":"loudnessReset","node":N}                   an output's integrated loudness starts again
//   {"cmd":"hotkeys"} / {"cmd":"hotkeyAdd","hotkey":H} / {"cmd":"hotkeySet","index":I,"hotkey":H}
//       / {"cmd":"hotkeyRemove","index":I} / {"cmd":"hotkeyPress","index":I} / {"cmd":"hotkeyRelease","index":I}
//       H = {key:"ctrl + alt + M", action, node?, scene?, pad?}; actions: "mute" (toggles), "talk" (on while
//       held), "cut" (off while held), "solo", "record" (each on, off), "recordAll", "scene", "pad",
//       "tape" (play, pause), "tapeNext", "undo", "redo", "replay", "overlay", "mini" (the last two:
//       the console's)
//   {"cmd":"light"} -> {live, talking, recording, held}: what the desk's mic key shows (an event "light"
//       with the same when any changes). live: a mic unmuted and on all the way to an output;
//       talking: a live mic above setWarnings' level (-30 dBFS; held 0.25 s); held: a talk hotkey.
//   {"cmd":"setSolo","node":N,"solo":B}              channels and buses: while any is soloed, the others are
//       cut but those that feed or are fed by a soloed one (outputs never); mutes don't move; not
//       kept in sessions, not undone
//   {"cmd":"setActive","node":N,"active":B}          switched off: no processing, silent (undoable, kept)
//   {"cmd":"setSpacer","node":N,"spacer":B}          a gap after the strip on the desk (undoable, kept)
//   {"cmd":"ducks"} / {"cmd":"duckAdd","duck":D} / {"cmd":"duckSet","index":I,"duck":D} / {"cmd":"duckRemove","index":I}
//       D = {key, target, db (-60..0, -12), threshold (-60..0 dB, -40), attack (0..2 s, 0), hold
//       (0..5 s, 0.3), release (0..10 s, 1)}: while the key is over threshold the target goes down
//       db over attack (on top of its fader, which doesn't move); once the key has been quiet for
//       hold, it comes back over release. duckSet keeps the key and target.
//   {"cmd":"autoDevices"} / {"cmd":"setAutoDevices","on":B}  strips of gone devices deleted (devicesChanged; kept)
//   {"cmd":"undo"} / {"cmd":"redo"} / {"cmd":"history"} edits to the graph, stacks, parameters,
//       faders, pans, mutes, names, colours and order; quick moves of one control are one step.
//       Not undone: scenes recalled, recordings, players, devices, MIDI settings. A
//       session loaded starts the history again.
//   {"cmd":"stack","node":N}                           slots, parameters, levels
//   {"cmd":"setStack","node":N,"slots":[{"modifier":"dev.faider.gate","bypassed":false,"params":{"0":-40}}]}
//       ("slots":"output": a new output's sections, builtin::outputStrip)
//   {"cmd":"combinators"} / {"cmd":"combinatorAdd","name":S,"paths":N,"channels":C} / {"cmd":"combinatorPath","node":N}
//       a bus fed by parallel path buses (each its own sections), summed at its fader; one more path
//   {"cmd":"headphoneEq","node":N,"text":S}: AutoEq's ParametricEQ.txt into the node's Headphone EQ
//   {"cmd":"setParam","node":N,"slot":S,"param":P,"value":V}
//   {"cmd":"setBypassed","node":N,"slot":S,"bypassed":B}
//   {"cmd":"setFader","node":N,"db":D} / {"cmd":"setMute","node":N,"muted":B}   (after the stack)
//   {"cmd":"setSend","from":N,"to":N,"db":D}: the level of a route into a bus or an output (what one input
//       sends to one mix; 0: as it is). In "graph" on each edge; "connect" takes "db" too.
//   {"cmd":"modifiers"}                                built-ins and catalogued plugins
//   {"cmd":"meters"}                                   every node's levels (level, left, right: after the pan)
//   {"cmd":"apps"}                                    the apps using audio now (one each, by name): a source's
//       device is then "app:<exe>"
//   {"cmd":"devices"} / {"cmd":"setVolume","device":ID,"value":V} / {"cmd":"setMuted",...}
//       / {"cmd":"setDefault","device":ID,"role":"console|multimedia|communications"}
//       / {"cmd":"deviceFormats","device":ID} (the formats it takes) / {"cmd":"setFormat","device":ID,
//       "format":{rate,bits,channels,float}} / {"cmd":"setEnabled","device":ID,"enabled":B}
//   {"cmd":"session"} / {"cmd":"loadSession","session":{...}}
//   {"cmd":"midiMappings"} / {"cmd":"midiMap","mapping":{source,target}} / {"cmd":"midiUnmap","index":I}
//       / {"cmd":"midiLearn","target":{action,node?,slot?,param?,scene?}} (the next CC or note becomes its source)
//       / {"cmd":"midiCancelLearn"} / {"cmd":"midiClear"} (every mapping) / {"cmd":"midiDevices"}
//       Learning a control that drives something already, or for something that has a control
//       already, replaces that mapping. midiMappings also says which moved just now ("moved"), what
//       is being learnt ("learningTarget") and the last CC or note in ("last").
//   {"cmd":"scenes"} / {"cmd":"sceneSave","name":N} / {"cmd":"sceneRecall","name":N,"glide":seconds?}
//       / {"cmd":"sceneDelete","name":N}: faders, mix levels, mutes, sections in or out and parameters; a recall
//       switches mutes, sections, switches and choices at once and glides the rest
//   {"cmd":"record","node":N,"path":P} / {"cmd":"recordStop","node":N} / {"cmd":"recordings"}
//       a node's sound (after its fader) to a 32-bit float WAV (no path: the record folder)
//   {"cmd":"recordAll"} / {"cmd":"recordAllStop"}: every channel, bus and output not recording yet, to
//       the record folder; every recording stopped
//   {"cmd":"replayArm","node":N,"seconds":S} / {"cmd":"replayDisarm"} / {"cmd":"replay"}: instant replay,
//       the last S seconds (5-600) of one strip kept / {"cmd":"replaySave","path":P} (no path: the record
//       folder) / {"cmd":"replayToPad","node":PADS,"pad":I}: saved as that pad's sound
//   pads (a source node whose device is "pads"): {"cmd":"padLoad","node","pad","path"}
//       / {"cmd":"padTrigger","node","pad","gain"?} / {"cmd":"padStop","node","pad"?} / {"cmd":"pads","node"}
//   tape (device "tape"): {"cmd":"tapeAdd","node","path"} / tapeClear / tapePlay / tapePause / tapeNext
//       / {"cmd":"tapeGo","node","item"} (plays it) / {"cmd":"tapeRemove","node","item"} / {"cmd":"tapeMove","node","item","to"}
//       / {"cmd":"tapeOptions","node","up"?,"down"?,"loop"?} (seconds to full speed and to a stop; 0..10)
//       / {"cmd":"tape","node"} (playlist, playing, speed, current, position, options)
//
// Events: after each change the controller announces it ({"event":"fader","node","db"},
// "pan", "mute", "param", "bypass", "deviceMuted", "devices", "graph") to onEvent.
//
// Control thread only (it calls the engine's control side).

#include "faider/control/Midi.h"
#include "faider/devices/DeviceControl.h"
#include "faider/engine/Engine.h"
#include "faider/engine/Players.h"
#include "faider/engine/Recorder.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <functional>
#include <map>
#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace faider::hosts {
class Catalog;
class Extensions;
}

namespace faider::control {

using Json = nlohmann::json;

class Controller {
public:
    explicit Controller(engine::Engine& engine, devices::DeviceControl* devices = nullptr, hosts::Catalog* catalog = nullptr,
                        hosts::Extensions* extensions = nullptr);
    ~Controller();

    std::function<void(const Json&)> onEvent;

    Json handle(const Json& request);
    std::string handle(const std::string& request);  // (malformed JSON gets an error reply)

    // Simple's volume (0..1: the fader's travel as the console draws it) to dB, and back.
    static float volumeToDb(double volume);
    static double dbToVolume(float db);
    // Where recordings go (empty: can't record), and each one's name: {strip}, {date} and {time}, a
    // backslash for a folder (made as it's needed).
    void setRecordFolder(std::string folder) { recordFolder_ = std::move(folder); }
    void setRecordName(std::string pattern) { recordName_ = std::move(pattern); }

    // Housekeeping: frees what the audio thread is done with; keeps latency compensation in step;
    // lets each section's plugin do its control-thread work (idle, about 20 times a second).
    void tick();

    // Called after the graph changes (apply, loadSession): the program binds devices to new nodes.
    std::function<void()> onGraphChanged;
    // A recording finished (its WAV closed): the app may convert it to another format.
    std::function<void(uint32_t node, const std::string& path)> onRecorded;

    // A MIDI message from an input: learnt (if learning), else every mapping it matches is applied.
    void midi(const MidiMessage& message);
    void setMidiDevices(std::vector<std::string> names) { midiDevices_ = std::move(names); }
    // How pads and tape open files (the platform's decoder). Without it they can't load.
    void setAudioOpener(engine::AudioOpener opener) { opener_ = std::move(opener); }
    // The apps using audio now (the platform's), for {"cmd":"apps"}: each {exe, name, pid}.
    void setAppLister(std::function<Json()> lister) { appLister_ = std::move(lister); }
    bool learning() const { return learning_.has_value(); }

    // A section's modifier, for what the protocol can't carry (its editor window). Control thread.
    modifiers::Modifier* modifier(uint32_t node, uint32_t slot) const;

    // Windows' devices changed (one came, went, or a default moved): announced as a "devices" event
    // with "log", what changed since the last look (the first look is silent): "added: NAME",
    // "removed: NAME", "NAME: active -> unplugged" (states: active, disabled, unplugged),
    // "Windows default playback|recording: NAME". With "autoDevices" on (the default; saved with
    // the mix), a source or output whose device has gone (unplugged or not found; one switched off
    // isn't gone; a VR headset's never is: it's there only while its software runs) is
    // deleted once it has been gone for the grace time (30 s), with the channel a gone source fed.
    // A new device is never given a strip. Returns {"removed":[names],"log":[lines]} for now
    // (deletions also come from tick()).
    Json devicesChanged();
    void setDeviceGrace(std::chrono::milliseconds grace) { deviceGrace_ = grace; }

    // When it warns, and what counts as talking.
    struct Warnings {
        float talkDb = -30.0f;     // a mic at this level is talking
        double talkAfter = 0.5;    // seconds of it, muted, before a "talkingMuted" event
        double talkEvery = 15.0;   // and the least time between two
        double clipEvery = 5.0;    // between two "clip" events of one strip
    };
    void setWarnings(const Warnings& w) { warnings_ = w; }
    // How long a scene takes to come in (seconds, 0 to 60) when its recall doesn't say.
    void setSceneGlide(double seconds) { sceneGlide_ = std::clamp(seconds, 0.0, 60.0); }

    Json session() const;
    // Replaces the whole graph and its stacks (all or nothing). Empty string: done. A plugin it
    // uses that has gone is left out of its strip, not a reason to refuse the session: those are
    // named in loadWarnings().
    std::string loadSession(const Json& session);
    const std::vector<std::string>& loadWarnings() const { return loadWarnings_; }

private:
    Json handleOne(const Json& request);
    Json graphJson() const;
    Json stackJson(uint32_t node) const;
    // A stack in setStack's form, with each plugin's own state (base64).
    Json slotsJson(const modifiers::Stack& stack) const;

    // ---- undo ----
    struct Step {
        std::string label;
        std::vector<Json> undo, redo;  // commands, run in order
        std::string merge;             // quick moves of the same control become one step
        double at = 0.0;
    };
    // The commands that put back what request is about to change (finished once it's done).
    struct Pending {
        Step step;
        std::function<void(Step&)> finish;
    };
    std::optional<Pending> prepareUndo(const Json& request);
    void record(Step step);
    std::string replay(const std::vector<Json>& commands);
    std::vector<Step> undo_, redo_;
    bool replaying_ = false;
    std::map<uint32_t, std::string> colours_;
    std::vector<uint32_t> order_;
    struct Hotkey {
        std::string key, action, scene;
        uint32_t node = 0, pad = 0;
    };
    std::vector<Hotkey> hotkeys_;
    Hotkey hotkeyOf(const Json& j) const;  // checked: throws saying what's wrong
    static Json hotkeyJson(const Hotkey& h);
    const faider_modifier_descriptor* findModifier(const std::string& id) const;
    // leftOut: given, a plugin that has gone is left out (named there) rather than refused.
    std::string buildStack(const graph::Node& node, const Json& slots, std::shared_ptr<modifiers::Stack>& out,
                           std::vector<std::string>* leftOut = nullptr) const;
    std::vector<std::string> loadWarnings_;
    mutable uint64_t nextTag_ = 0;  // (each section built gets the next; one kept keeps its own)
    void closeEditors(uint32_t node);  // a stack about to be replaced: its plugins' windows shut first
    static void closeEditorsOf(const std::shared_ptr<modifiers::Stack>& stack);
    void releaseHeld();  // held hotkeys let go, as their keys would be (before the list changes)
    void forgetNodes(const std::function<bool(uint32_t)>& gone);  // hotkeys, ducks, recordings, mappings of nodes gone
    std::chrono::steady_clock::time_point nextIdle_{};

    engine::Engine& engine_;
    devices::DeviceControl* devices_;
    hosts::Catalog* catalog_;
    hosts::Extensions* extensions_;
    std::vector<MidiMapping> midi_;
    std::optional<MidiTarget> learning_;
    std::vector<std::string> midiDevices_;
    Json lastMidi_;  // the last CC or note that came in, for the MIDI page

    void emit(Json event);
    Json snapshot() const;
    std::string recall(const Json& scene, double glideSeconds);
    void glideStep();
    std::map<std::string, Json> scenes_;
    std::map<uint32_t, std::shared_ptr<engine::Recorder>> recordings_;
    uint32_t replayNode_ = 0;  // instant replay's strip (one at a time), and what it keeps
    std::shared_ptr<engine::ReplayBuffer> replay_;
    engine::AudioOpener opener_;
    std::function<Json()> appLister_;
    std::map<uint32_t, std::shared_ptr<engine::PadPlayer>> pads_;
    std::map<uint32_t, std::shared_ptr<engine::TapePlayer>> tapes_;
    void bindPlayers();
    engine::PadPlayer* padsOf(const Json& request);
    engine::TapePlayer* tapeOf(const Json& request);
    struct Glide {
        uint32_t node = 0, slot = 0, param = 0;
        bool fader = false, pan = false;
        float from = 0.0f, to = 0.0f;
        uint32_t send = 0;  // (a mix level: into node, from this one)
    };
    std::vector<Glide> glides_;
    double glideStart_ = 0.0, glideLength_ = 0.0;
    std::string recordFolder_;
    std::string recordName_ = "{strip} {date} {time}";
    std::string recordPath(std::string strip) const;  // a new recording's, its folder made; empty: no record folder
    struct Duck {
        uint32_t key = 0, target = 0;
        float db = -12.0f, threshold = -40.0f;  // (how far down; the key's level that starts it)
        double attack = 0.0, hold = 0.3, release = 1.0;
        float now = 0.0f;  // how far down it is now
        std::chrono::steady_clock::time_point quietSince{}, last{};
    };
    std::vector<Duck> ducks_;
    std::set<uint32_t> solo_, spacers_;
    void applySolo();  // who's cut by solo, to the engine
    Duck duckOf(const Json& j) const;  // checked: throws saying what's wrong
    static Json duckJson(const Duck& d);
    void runDucks();
    // Talking while muted: a muted channel fed by a microphone that's heard (a "talkingMuted" event,
    // as setWarnings says). How long each has been heard, in tenths of a second.
    Warnings warnings_;
    double sceneGlide_ = 0.0;
    std::map<uint32_t, int> mutedTalk_;
    std::chrono::steady_clock::time_point nextMutedCheck_{}, lastMutedWarning_{};
    void watchMutedTalk();  // (and clipping)
    // The mic light: a mic live (unmuted all the way to an output), talking (a live mic
    // heard), recording, push to talk held (a talk hotkey). "light" events.
    void watchLight();
    Json light_ = Json{{"live", false}, {"talking", false}, {"recording", false}, {"held", false}};
    std::set<size_t> held_;  // talk, cut and pad hotkeys held down
    std::chrono::steady_clock::time_point nextLight_, talkingUntil_;
    std::map<uint32_t, std::chrono::steady_clock::time_point> lastClip_;
    std::map<uint32_t, std::vector<uint32_t>> combinators_;  // sum bus -> its path buses (kept with the session)
    // Pre-flight: each check {id, ok, text, fix, commands}: commands are this protocol's, or
    // {"open": a web address or a settings page} for the console.
    Json preflight() const;
    // Devices kept at the clock's rate (their Windows format): every device, or these. Checked
    // when devices change; why one can't be, by device id.
    bool rateSyncAll_ = false;
    std::vector<devices::DeviceKey> rateSync_;
    bool rateDirty_ = true;
    std::map<std::string, std::string> rateSyncErrors_;
    void syncRates();
    bool autoDevices_ = true;
    std::chrono::milliseconds deviceGrace_{30000};
    struct SeenDevice {
        std::string name, state;  // state: active, disabled or unplugged
        bool playback = false, isDefault = false;  // isDefault: Windows' default (console role)
    };
    std::map<std::string, SeenDevice> endpoints_;  // id -> as at the last look
    bool endpointsKnown_ = false, followPending_ = true;
    std::map<std::string, std::chrono::steady_clock::time_point> deviceGoneSince_;  // ids a node uses
    std::map<std::string, std::string> deviceNames_;  // id -> name and adapter, of every device seen
    std::chrono::steady_clock::time_point nextDeviceCheck_{};
    Json followDevices();
};

}  // namespace faider::control
