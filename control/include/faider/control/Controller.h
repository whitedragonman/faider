#pragma once

// The control protocol: one set of JSON commands for everything outside the engine (the console,
// the WebSocket, OSC, OBS rules, Stream Deck). Every command is checked before anything changes;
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
//       held), "cut" (off while held), "scene", "pad", "macro" (macro: its name), "overlay", "mini" (the last
//       two: the console's)
//   {"cmd":"macros"} / {"cmd":"macroSet","name":N,"steps":[S,...]} / {"cmd":"macroRemove","name":N}
//       / {"cmd":"macroRun","name":N} / {"cmd":"macroRelease","name":N} / {"cmd":"macroRename","name":N,"to":M}
//       (its triggers, hotkeys and the macros that run it follow); macroSet takes "momentary":B (kept
//       if left out): a momentary macro's mutes and faders go back as they were on release (a
//       hotkey let go). S = any command ({"cmd":...}) or {"wait":seconds} (0..3600);
//       the steps run in turn (a wait holds the rest), each checked as it runs; a macro may run
//       another, 8 deep at most. Also: OSC /faider/macro/<name>, the hotkey action "macro".
//   {"cmd":"light"} -> {live, talking, recording, held}: the activation light (an event "light"
//       with the same when any changes). live: a mic unmuted and on all the way to an output;
//       talking: a live mic above -30 dBFS (held 0.25 s); held: a talk hotkey or momentary macro.
//   {"cmd":"triggers"} / {"cmd":"triggerAdd","trigger":T} / {"cmd":"triggerRemove","index":I}
//       T = {on, macro, ...}: "appStart"/"appStop" (exe), "deviceOn"/"deviceOff" (device: part of
//       its name), "loud"/"silent" (node, seconds: held that long), "time" (at: "HH:MM", local),
//       "scene" (name: when it's recalled), "steamvrStart"/"steamvrStop". A macro removed takes its triggers with it.
//   {"cmd":"setSolo","node":N,"solo":B}              channels and buses: while any is soloed, the others are
//       cut but those that feed or are fed by a soloed one (outputs never); mutes don't move; not
//       kept in sessions, not undone
//   {"cmd":"setActive","node":N,"active":B}          switched off: no processing, silent (undoable, kept)
//   {"cmd":"setSpacer","node":N,"spacer":B}          a gap after the strip on the desk (undoable, kept)
//   {"cmd":"ducks"} / {"cmd":"duckAdd","duck":D} / {"cmd":"duckRemove","index":I}
//       D = {key, target, db (-60..0, -12), hold (0..5 s, 0.3), release (0..10 s, 1)}: while the key
//       is over -40 dB the target is down db at once (on top of its fader, which doesn't move);
//       once the key has been quiet for hold, it comes back over release.
//   {"cmd":"autoDevices"} / {"cmd":"setAutoDevices","on":B}  the mix follows devices (devicesChanged; kept)
//   {"cmd":"undo"} / {"cmd":"redo"} / {"cmd":"history"} edits to the graph, stacks, parameters,
//       faders, pans, mutes, names, colours and order; quick moves of one control are one step.
//       Not undone: scenes recalled, recordings, players, devices, MIDI/OSC/OBS settings. A
//       session loaded starts the history again.
//   {"cmd":"stack","node":N}                           slots, parameters, levels
//   {"cmd":"setStack","node":N,"slots":[{"modifier":"dev.faider.gate","bypassed":false,"params":{"0":-40}}]}
//       ("slots":"output": a new output's sections, builtin::outputStrip)
//   {"cmd":"combinators"} / {"cmd":"combinatorAdd","name":S,"paths":N,"channels":C} / {"cmd":"combinatorPath","node":N}
//       a bus fed by parallel path buses (each its own sections), summed at its fader; one more path
//   {"cmd":"mixMinus","main":N,"minus":[N...],"stems":{"voice":[N...],"music":[...],"game":[...]}}: an output
//       per guest (what feeds main but the guest and what it feeds) and per stem; on no device yet
//   {"cmd":"headphoneEq","node":N,"text":S}: AutoEq's ParametricEQ.txt into the node's Headphone EQ
//   {"cmd":"setParam","node":N,"slot":S,"param":P,"value":V}
//   {"cmd":"setBypassed","node":N,"slot":S,"bypassed":B}
//   {"cmd":"setFader","node":N,"db":D} / {"cmd":"setMute","node":N,"muted":B}   (after the stack)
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
//       / {"cmd":"midiLearn","target":{action,node,slot?,param?}} (the next CC or note becomes its source)
//       / {"cmd":"midiCancelLearn"} / {"cmd":"midiClear"} (every mapping) / {"cmd":"midiDevices"}
//       Learning a control that drives something already, or for something that has a control
//       already, replaces that mapping. midiMappings also says which moved just now ("moved"), what
//       is being learnt ("learningTarget") and the last CC or note in ("last").
//   {"cmd":"scenes"} / {"cmd":"sceneSave","name":N} / {"cmd":"sceneRecall","name":N,"glide":seconds?}
//       / {"cmd":"sceneDelete","name":N}: faders, mutes, sections in or out and parameters; a recall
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
//       / {"cmd":"tape","node"} (playlist, playing, current, position)
//   {"cmd":"oscTargets"} / {"cmd":"oscTargetAdd","host":H,"port":P,"meters":Hz?} / {"cmd":"oscTargetRemove","index":I}
//       every event, as OSC, to each target: by id (/faider/fader i:node f:db, /faider/mute i:node T|F,
//       /faider/param i i i f, /faider/bypass i i T|F) and by name (/faider/strip/<name>/fader, /volume,
//       /mute, /on, /pan, /section/<n>/in, /section/<n>/<p>: the addresses OSC takes, below). With
//       "meters" (1..30 a second): /faider/strip/<name>/level f:0..1 and /activity s:playing|silent|off,
//       sources' as /faider/source/<name>/...
//   {"cmd":"oscLog"}                                 the last 50 OSC messages in: {address, args, result: "ok"|why|"unknown"}
//   {"cmd":"oscSync"} (OSC: /faider/sync)            every strip's state, by name, to every target
//   {"cmd":"obsConnect","host"?,"port"?,"password"?} / {"cmd":"obsStatus"} / {"cmd":"obsRules"}
//       / {"cmd":"obsRuleAdd","from":"obs","event":E,"match":{...},"command":{...}}
//       / {"cmd":"obsRuleAdd","from":"faider","match":{...},"request":R,"data":{...}}
//       / {"cmd":"obsRuleRemove","from":"obs"|"faider","index":I}
//
// OSC by name (port 7291; strips, scenes and sources by name, any case, spaces/_/- ignored, or by id;
// a strip's name wins over a source's; numbers from 1):
//   /faider/strip/<s>/fader f:dB | /volume f:0..1 (the fader's travel, as Simple's %) | /mute T|F | /solo T|F
//       | /on T|F | /pan f | /record T|F (to the record folder) | /section/<n>/in T|F | /section/<n>/<p> f
//   /faider/scene/<name> [f:glide s] | /faider/pad/<source>/<n> | /faider/pad/<source>/stop
//   /faider/tape/<source>/play|pause|next | /faider/route/<from>/<to> T|F | /faider/undo | /faider/redo
//   /faider/cmd s:<any command as JSON>
//   One-shot addresses (scene, pad, tape, undo, redo) ignore a 0 or F first argument: a button let go.
//
// Events: after each change the controller announces it ({"event":"fader","node","db"},
// "pan", "mute", "param", "bypass", "deviceMuted", "devices", "graph") to onEvent,
// WebSocket clients, OSC targets and OBS rules.
//
// Control thread only (it calls the engine's control side).

#include "faider/control/Midi.h"
#include "faider/control/Osc.h"
#include "faider/control/WebSocket.h"
#include "faider/devices/DeviceControl.h"
#include "faider/engine/Engine.h"
#include "faider/engine/Players.h"
#include "faider/engine/Recorder.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <deque>
#include <functional>
#include <map>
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
class ObsClient;
class ObsBridge;

class Controller {
public:
    explicit Controller(engine::Engine& engine, devices::DeviceControl* devices = nullptr, hosts::Catalog* catalog = nullptr,
                        hosts::Extensions* extensions = nullptr);
    ~Controller();

    std::function<void(const Json&)> onEvent;

    Json handle(const Json& request);
    std::string handle(const std::string& request);  // (malformed JSON gets an error reply)

    // The command an OSC message stands for, if it's one Faider knows.
    static std::optional<Json> fromOsc(const OscMessage& message);
    // The same, with the addresses by name (above): what OSC messages run.
    std::optional<Json> oscCommand(const OscMessage& message) const;
    // Simple's volume (0..1: the fader's travel as the console draws it) to dB, and back.
    static float volumeToDb(double volume);
    static double dbToVolume(float db);
    // Where OSC recordings go (<folder>\<strip> <date time>.wav); empty: OSC can't record.
    void setRecordFolder(std::string folder) { recordFolder_ = std::move(folder); }

    // Answers everything waiting on the servers (either may be null), then housekeeping.
    void serve(WebSocketServer* ws, OscServer* osc);
    // One OSC message: run (by oscCommand) and logged (oscLog). serve does it for each that came in.
    void serveOsc(const OscMessage& message);
    // Housekeeping: frees what the audio thread is done with; keeps latency compensation in step.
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

    // Windows' devices changed (one came, went, or a default moved): announced as a "devices" event.
    // With "autoDevices" on (the default; saved with the mix), the mix follows them: a device
    // connected while Faider runs gets a strip (a recording device a source and channel into the mic
    // cable, a playback device an output fed what the first output is), and a source or output whose
    // device has gone (unplugged or not found; one switched off isn't gone; a VR headset's never is:
    // it's there only while SteamVR or the like runs) is deleted once it has
    // been gone for the grace time (30 s), with the channel a gone source fed. Returns
    // {"added":[names],"removed":[names]} for what it did now (deletions also come from tick()).
    Json devicesChanged();
    void setDeviceGrace(std::chrono::milliseconds grace) { deviceGrace_ = grace; }
    // SteamVR started or stopped (the console's SteamVR overlay sees it): a "steamvr" event, and the
    // steamvrStart / steamvrStop triggers.
    void steamVrChanged(bool running);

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
        std::string key, action, scene, macro;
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
    };
    std::vector<Glide> glides_;
    double glideStart_ = 0.0, glideLength_ = 0.0;
    std::vector<Json> pending_;  // events not yet sent to WebSocket clients and OBS
    struct OscTarget {
        std::string host;
        uint16_t port;
        int meters = 0;  // a second; 0: none
        std::chrono::steady_clock::time_point next{};
    };
    std::vector<OscTarget> oscTargets_;
    std::string recordFolder_;
    std::deque<Json> oscLog_;  // the last OSC messages in (newest last)
    std::string recordPath(uint32_t node) const;  // <record folder>\<name> <date time>.wav, or empty
    // Macros and triggers.
    struct MacroRun {
        std::string name;
        size_t step = 0;
        std::chrono::steady_clock::time_point due{};
        int depth = 0;
    };
    struct TriggerState {
        bool on = false;
        std::chrono::steady_clock::time_point since{};
    };
    struct Duck {
        uint32_t key = 0, target = 0;
        float db = -12.0f;
        double hold = 0.3, release = 1.0;
        float now = 0.0f;  // how far down it is now
        std::chrono::steady_clock::time_point quietSince{}, last{};
    };
    std::vector<Duck> ducks_;
    std::set<uint32_t> solo_, spacers_;
    void applySolo();  // who's cut by solo, to the engine
    Duck duckOf(const Json& j) const;  // checked: throws saying what's wrong
    static Json duckJson(const Duck& d);
    void runDucks();
    std::map<std::string, Json> macros_;  // name -> steps
    std::set<std::string> momentary_;     // macros undone on release (hotkey let go, macroRelease)
    std::map<std::string, Json> undoOnRelease_;  // a momentary macro pressed: the commands that undo it
    std::vector<Json> triggers_;
    std::vector<TriggerState> triggerStates_;  // (one per trigger)
    std::vector<MacroRun> runs_;
    int macroDepth_ = 0;       // (while a macro's step runs: how deep)
    bool runningMacros_ = false;
    // Devices kept at the clock's rate (their Windows format): every device, or these. Checked
    // when devices change; why one can't be, by device id.
    // Talking while muted: a muted channel fed by a microphone that's heard (a "talkingMuted" event,
    // at most every 15 s). How long each has been heard, in tenths of a second.
    std::map<uint32_t, int> mutedTalk_;
    std::chrono::steady_clock::time_point nextMutedCheck_{}, lastMutedWarning_{};
    void watchMutedTalk();  // (and clipping)
    // The activation light: a mic live (unmuted all the way to an output), talking (a live mic
    // heard), recording, push to talk held (a talk hotkey or a momentary macro). "light" events.
    void watchLight();
    Json light_ = Json{{"live", false}, {"talking", false}, {"recording", false}, {"held", false}};
    std::set<size_t> talkHeld_;  // talk hotkeys held down
    std::chrono::steady_clock::time_point nextLight_, talkingUntil_;
    std::map<uint32_t, std::chrono::steady_clock::time_point> lastClip_;
    // App rules: a program that plays without a channel gets one, routed to `to` (a channel, bus or
    // output). Removing that program's source removes its rule.
    struct AppRule {
        std::string exe;  // as the app lister names it ("discord.exe")
        uint32_t to = 0;
    };
    std::vector<AppRule> appRules_;
    std::map<uint32_t, std::vector<uint32_t>> combinators_;  // sum bus -> its path buses (kept with the session)
    // Pre-flight: each check {id, ok, text, fix, commands}: commands are this protocol's, or
    // {"open": a web address or a settings page} for the console. Setup: a mix from four answers.
    Json preflight() const;
    Json setup(const Json& request);
    AppRule appRuleOf(const Json& j) const;  // checked: throws saying what's wrong
    void applyAppRules(const std::map<std::string, std::string>& playing);  // exe (lower case) -> its name
    bool rateSyncAll_ = false;
    std::vector<devices::DeviceKey> rateSync_;
    bool rateDirty_ = true;
    std::map<std::string, std::string> rateSyncErrors_;
    void syncRates();
    bool autoDevices_ = true;
    std::chrono::milliseconds deviceGrace_{30000};
    std::set<std::string> devicePresent_;  // ids present (and on) at the last look
    bool devicePresentKnown_ = false, followPending_ = true;
    std::map<std::string, std::chrono::steady_clock::time_point> deviceGoneSince_;  // ids a node uses
    std::map<std::string, std::string> deviceNames_;  // id -> name and adapter, of every device seen
    std::chrono::steady_clock::time_point nextDeviceCheck_{};
    Json followDevices();
    std::set<std::string> appsSeen_, devicesSeen_;
    bool appsKnown_ = false, devicesKnown_ = false, devicesDirty_ = false;
    std::chrono::steady_clock::time_point nextAppCheck_{};
    std::string lastMinute_;
    std::string startMacro(const std::string& name);  // queued; empty, or why not
    void runMacros();
    void checkTriggers();
    void fire(const std::string& on, const std::function<bool(const Json&)>& matches);
    Json triggerOf(const Json& j) const;     // checked: throws saying what's wrong
    static Json macroStepsOf(const Json& j);  // checked: throws saying what's wrong
    std::string oscName(uint32_t node) const;                  // a node's name, fit for an OSC address
    std::vector<OscMessage> namedOsc(const Json& event) const;  // an event's messages by name
    void oscSync();
    void sendMeters();
    // A node named in an OSC address (or by its id): a strip's first, then (if allowed) a source's.
    std::optional<uint32_t> oscNode(const std::string& segment, bool strips, bool sources) const;
    std::unique_ptr<ObsClient> obs_;
    std::unique_ptr<ObsBridge> obsBridge_;
    std::string obsHost_ = "127.0.0.1";
    uint16_t obsPort_ = 4455;
};

}  // namespace faider::control
