# Plan

Decided 2026-11-24.

## Decisions

| Subject | Decision |
|---|---|
| Repo | New repo, started from scratch. Pieces of the old Faider are copied in only after review |
| Platform | Windows only for now. `core/` stays free of Windows and JUCE headers |
| Stack | C++20, CMake. JUCE comes in at the engine milestone |
| Model | Strip + modifier stack |
| Plugin formats | VST3, then CLAP, then LV2. No VST2 (Steinberg no longer licenses its SDK) |
| Licence | AGPLv3 for the app; MIT for `sdk/` (the modifier API) |
| Integrations | Plugin formats, Faider as a plugin, control of other apps, third-party extensions |

## Model

| Concept | Meaning |
|---|---|
| Source | Where sound comes from: device input, captured app, loopback, pads, tape, tone |
| Channel | One source, one modifier stack, fader, pan and routes |
| Modifier | One processing unit behind `sdk/include/faider/modifier.h`: built-in, hosted plugin or extension |
| Stack | Modifiers in order; each can be moved, bypassed or removed |
| Strip template | The console strip is a default stack (filters, gate, comp, EQ, de-ess, auto-level), not hard-wired |
| Bus | A sub-mix with its own stack; feeds buses or outputs |
| Output | A device (or virtual endpoint) Faider plays to, with its own stack |

## The routing graph

The rules, enforced in `core/graph/Graph`:

- Source → Channel (one source per channel). Channel → Bus | Output. Bus → Bus | Output. Output → nothing.
- No self-loops, duplicate edges or cycles. 1–8 channels. The two ends of an edge must have the same
  channel count, or one of them must be mono; mono is spread and multichannel is averaged.
- Edits come in batches, and a batch applies in full or not at all. A refusal names the edit and the
  rule it broke. A saved graph is loaded through the same rules.
- A valid graph is compiled into a **Plan**, which holds a deterministic run order, each input's mix
  rule, and latency compensation, so every path into a node arrives together.
- Plans reach the audio thread through `PlanExchange`: one atomic swap with no locks. An old plan is
  freed only after the audio thread has moved past it.

## Device control

Faider controls the devices it sends audio to and takes it from: volume, mute, and Windows' default
roles (console, multimedia, communications). `core/devices/DeviceControl` handles every request in
four steps:

1. Checks the request (range, finite number, the device exists and is present).
2. Makes the change through a backend (Windows Core Audio; a fake in tests).
3. Reads the device back and reports `NotApplied` if it didn't take the change.
4. Remembers devices by id, falling back to the name within the same flow. Where two devices share a
   name it doesn't guess.

Later: exclusive-mode format and sample rate, enable/disable, and per-device events in the graph.

## Layers

1. **sdk**: the modifier C ABI.
2. **core**: graph, plans, device control, stacks and DSP. Also builds into the plugin.
3. **hosts**: VST3, CLAP and LV2 adapters. Each format is wrapped as a modifier.
4. **engine**: devices and sources, one clock, executing plans, the Windows device backend.
5. **control**: one command/state protocol (OSC, WebSocket, MIDI) used by the UI, macros and integrations.
6. **integrations**: OBS and Stream Deck first, then Discord, DAWs and others.
7. **plugin**: Faider's strip as VST3/CLAP.
8. **app**: the console UI.

## Carry over from the old Faider (copy, then review)

`DriftFifo`, `BuiltInClock`, `AppCapture`, `MeterProcessor` / `Metering`, `Loudness`, the DSP in
`VoiceChain` (split into one modifier per section), `PluginScan` (out-of-process testing),
`MixHistory`, `EndpointWatcher`, and the i18n files.

## Milestones

1. **Skeleton**: CMake, CI, the modifier API, graph + plans + exchange, device control, stacks and
   checks. *(done)*
2. **Core DSP**: port the strip sections as modifiers, one check each. *(done: trim, filters, gate,
   compressor, EQ, de-esser, auto-level, bus compressor, limiter, robot, echo, radio, pitch; the
   default strip; the modifier API gained a sidechain key and typed (switch, choice, read-only) parameters)*
   Follow-ups, all done:
   - 2a. DRIVE: its own modifier, at 2× through a linear-phase halfband pair (23 samples of latency, reported)
   - 2b. Noise reduction: RNNoise (in `third_party/`, BSD) or the spectral reducer; latency follows the type
   - 2c. Presets (BROADCAST, CALLS, CLEAN) as strip templates; building one is all or nothing
   - 2d. Meters at the stack's input and after each slot, and the scope
3. **Engine**: the Windows device backend (Core Audio), sources, one clock, running plans headless.
   - 3a. Windows device backend: list, volume, mute, default devices (Core Audio + IPolicyConfig). *(done)*
   - 3b. The engine: runs Programs (plan + buffers + stacks + ports + delay lines) swapped in whole;
     stacks and delays carry over edits; parameters and bypass queued to the audio thread;
     refreshLatency keeps compensation in step. *(done)*
   - 3c. Real I/O: WASAPI render, capture and loopback as Output / Source ports; the master
     device's thread runs the engine; every device through a DriftFifo (ported, JUCE-free), so
     devices on other clocks and rates stay in step. *(done)*
   - 3d. Sidechain keys in the graph (a key edge from any node to a channel's stack). *(done)*
   - 3e. Per-app capture (process loopback), the built-in clock, ASIO (when the SDK is present
     locally; it isn't redistributed), and the master output written straight into the device's
     buffer. *(done; ASIO's hardware run is opt-in: FAIDER_TEST_ASIO=1)*
   - 3f. Devices going and coming back: AudioHost::maintain() reopens ports by DeviceKey (id, else
     name) and moves the engine to the built-in clock while the master is gone. *(done; it checks
     when called rather than on Windows' notifications)*
4. **Hosts**: VST3, then CLAP, then LV2. *(done: hosts/ — a Catalog turns any scanned plugin into a
   modifier; CLAP through its C API, VST3 from the MIT pluginterfaces alone (no SDK helpers), LV2
   through its C API with our own Turtle reader (no lilv); scanning out of process (faider-scan) so
   a crashing plugin is reported, not fatal. Checked on Faider's own plugins in all three formats
   and on real third-party VST3s)*
   Follow-ups:
   - 4a. Plugin state in sessions (CLAP state, VST3 get/setState, LV2 state extension) *(done)*
   - 4b. Plugin editors in their own windows (CLAP gui, VST3 IPlugView; the console's Edit button) *(done;
     LV2's separate UI binaries aren't hosted)*
   - 4c. VST3 parameters in their own units (sampled mapping), LV2 options, block-length and log
     features *(done)*
5. **Control** protocol, then the OBS and Stream Deck integrations. *(done: control/ — one JSON command set
   (graph, stacks, parameters, devices, meters, sessions) over WebSocket (127.0.0.1, foreign web pages
   refused) and OSC; an obs-websocket 5 client with rules (OBS events -> Faider commands); a Stream
   Deck plugin (plugins/streamdeck, no dependencies); and the `faider` program that runs it all on
   the devices)*
   Follow-ups: 5a. MIDI mapping: CC/note -> fader, parameter, mute, section; learn; in sessions; the
   console's MIDI page *(done; this machine has no MIDI input, so winmm input is checked only to open
   and close)*; 5b. events out: every change announced to WebSocket clients (the Stream Deck
   keys follow them), to OSC targets (TouchOSC, a DAW's OSC) and to OBS rules (Faider -> OBS), OBS
   connected and ruled through commands, kept in sessions without the password *(done)*. Discord
   isn't possible: its voice-settings scope (rpc.voice.write) is granted only to apps Discord approves.
6. **Plugin** build of the strip. *(done early, as test subjects for the hosts: every built-in as a
   CLAP (Faider.clap), a VST3 (Faider.vst3 bundle) and an LV2 plugin (Faider.lv2 bundle, .ttl
   generated from the modifiers' own tables))*
7. **Console UI**. *(done: ui/ — Faider Console, JUCE 8 for the window only, the engine in-process and every change
   through the Controller: Mixer (strips with LED meters, faders, mutes; the selected node's sections
   with every parameter, presets, keys), Routing (click a block, then another), Devices, Plugins
   (out-of-process scan). Checked headlessly: ConsoleTest drives the views offscreen)*
   Follow-ups: 7a. choice parameters as drop-downs with names *(done)*; 7b. plugin editor windows (4b) *(done)*;
   7c. scenes (save, recall at once or gliding), the recorder (any strip to WAV), pads (64, from files,
   MIDI-triggerable) and tape (gapless playlist), files through Media Foundation *(done)*; the desk is
   small-format (76 px strips: name, FX with a dot per section, meter, fader, mute, record), each strip's
   sections in a popout from its FX button *(done)*
8. **Extension SDK** docs and examples. *(done: docs/SDK.md; examples/tremolo (plain C); extensions load from
   %APPDATA%\Faider-next\Extensions, each checked out of process first, whole or not at all)*

## Next phase (decided 2026-11-26)

9. **First real run**, with the user: the console on screen, a real chain heard live, then OBS,
   Stream Deck, a MIDI controller and ASIO where the hardware is there. *(waiting for the user)*
10. **Strip basics**
    - 10a. Pan (balance) on channels, buses and outputs: equal power, the centre exactly unity; on the
      strip, in sessions and scenes (glides), MIDI ("pan" action) and OSC (/faider/pan). *(done)*
    - 10b. Undo/redo in the controller, so every client shares it: graph edits (a node removed comes
      back with its routes, stack, fader, pan, mute and colour), stacks, parameters, faders, pans,
      mutes, names, colours and order; quick moves of one control are one step. Ctrl+Z / Ctrl+Y and
      the mixer's buttons. Not undone: scene recalls, recordings, players, devices, MIDI/OSC/OBS
      settings. *(done)*
    - 10c. Loudness (EBU R128 / BS.1770-4) on every output: momentary, short-term, gated integrated,
      reset; under the output's fader. *(done)*
11. **Devices**
    - 11a. Windows' device notifications (IMMNotificationClient): devices that come or go are
      handled at once (a 2 s check stays as a fallback); the Devices page reads them again. *(done)*
    - 11b. A device's format (Windows' Default Format: rate, depth, float) from the formats it takes
      in exclusive mode, and switching devices on and off, both checked, set and read back. *(done;
      on this machine the format is only read: setting it, even to what it is, restarts the device's
      audio, so that run is opt-in: FAIDER_TEST_DEVICE_FORMAT=1)*
12. **Console**
    - 12a. Plugin editor windows belong to the console, not the popout: they stay open when it
      closes, and close when their section goes or is rebuilt. *(done)*
    - 12b. Strip names and colours (right-click a strip), and the strips' order (drag a strip, or
      Move left/right); in sessions; undoable. *(done)*
    - 12c. The interface in the old Faider's twelve languages (ui/i18n, built in; Settings > Language,
      from the next start; the system's language by default). 41 entries come from the old Faider's
      tables; the other 174 in each language are new and machine-written, so they want a native
      speaker's read. TranslationTest checks every table against the keys in the code (and the
      built-ins' section, parameter and choice names). Errors from the engine and control protocol
      and plugins' own names stay as they are. *(done)*
13. **Release**
    - 13a. A new name (the user's to choose).
    - 13b. An installer (Inno Setup 6, tools\build-installer.ps1): the console and faider, the
      plugins in their standard folders (for everyone or one user), the Stream Deck plugin; the C++
      runtime linked into every file; checks before packing (version, ASIO as asked, no runtime DLLs,
      no machine paths). ASIO is in
      since 2026-12-22 (Steinberg's SDK under the GPLv3; left out before). *(done; the installer is built, not
      run: running it would install onto this machine)*
    - 13c. Version numbers and a changelog: one version (CMakeLists.txt's project(), now 0.1.0) reaches
      the console, faider --version, the built-in sections (what the plugin formats report),
      sessions, {"cmd":"version"} and the installer; the Stream Deck manifest is checked against it;
      CHANGELOG.md. *(done)*

## The console on one page (asked 2026-11-26)

Everything on one page, the desk, laid out as sound flows: sources, channels, buses, outputs, with
the routes drawn as wires and made by clicking (a source or an output jack, then a strip). The
Routing tab is gone. Pads and Tape open from their source; Devices, Plugins, MIDI and Settings are
tools in their own windows (Tools menu). *(done)*

## Parity with the original Faider (planned 2026-11-29)

The original (~/Documents/GitHub/faider) is the reference: what it did that this doesn't, ported
from its code where it already solved it. Done first, by the user's choice: 17b, 18d, 19a; then
the rest in order.

1. **Safety and desk basics**
   - 14a. Autosave within a second of a change; 60 earlier versions; a mix that won't load set aside;
     named sessions and a timeline. *(done)*
   - 14b. Import the original's mix and settings. *(dropped: the user said no, 2026-11-29)*
   - 14c. Crash log and minidump; an event log. *(done)*
   - 14d. Solo, cut, strip off, spacers. *(done; cut is the existing mute)*
   - 14e. Meter standards (peak, true peak, RMS, VU, PPMs, K-system, momentary LUFS) and meter point.
   - 14f. Clock hand-over to the next playback device before the built-in clock. *(done)*
2. **Mixing**
   - 15a. Output strip default: bus compressor, mix EQ, width (new section), limiter. *(done)*
   - 15b. Combinators (parallel plugin paths). *(done)* 15c. Mix-minus and stems. *(done)* 15d. Test tone; headphone
     correction (AutoEq). *(done)*
3. **Tools**
   - 16a. Pad editor: trim, fades, choke groups, hotkeys. *(done)* 16b. Recorder formats (FLAC, AIFF, OGG;
     MP3/AAC/Opus/ALAC via ffmpeg); record all. *(done)* 16c. Instant replay. *(done)*
4. **Automation**
   - 17a. Macros and triggers. 17b. Global hotkeys and push-to-talk. *(first)* 17c. App rules. *(done)*
     17d. Talking-while-muted warning. *(done)*
   - Automation (added 2026-11-29, user: "osc controlling or otherwise"; first, before 14a):
     17e. OSC by name for everything (strips, routes, scenes, pads, tape, recording, sections,
     /faider/cmd). *(done)* 17f. OSC feedback (values, optional meters and activity, /faider/sync). *(done)*
     17g. Settings > Automation: OSC port and targets, OBS connection and rules, an OSC monitor. *(done)*
     Then 17a (macros and triggers) *(done)*, 17h. Ducking (Voice playing: Music -12 dB) *(done: duck rules, strip menu)*,
     17i. Control-surface templates (TouchOSC / Open Stage Control from the mix). *(skipped for now:
     neither format could be verified; the user may supply a sample session later)*
5. **Setup and everyday use**
   - 18a. SETUP and PRE-FLIGHT. *(done)* 18b. Command palette and settings search. *(done)* 18c. Notices. *(done)*
     18d. Tray, mini mixer and in-game overlay. *(first)* 18e. Looks (zoom), start with Windows,
     Windows audio boost. *(done)* 18f. Runs with user rights. *(done)*
     18g. Simple and Pro modes on the desk (user's choice, 2026-11-29; mockups in the "Faider
     interface mockups" artifact). Pro: the desk as it is. Simple: the same desk and wires, each
     strip only On/Off, volume (%) and Playing/Silent/Off; wires carrying sound lit, silent ones
     dim. No node canvas or routing matrix: they would confuse users.
6. **Docs and release**
   - 19a. The manual, written for what this version can do (the routing graph, plugin formats and
     Faider as a plugin, extensions, the control protocol, OBS, Stream Deck, MIDI, OSC, the headless
     program). *(first, after 17b and 18d)* 19b. Update check. *(done: GitHub's latest release; there is none yet)*

## Additions (chosen 2026-12-05)

Picked by the user from a list of sections, addons and integrations. In this order.

- 20a. **Echo cancellation** *(done: WebRTC AEC3 and Abseil fetched at pinned versions, not vendored)*: a section for a microphone strip that takes out what Faider is
  playing to the speakers (the far end in a call stops hearing itself). The reference is a chosen
  output (or the master), taken after the mix; the canceller is WebRTC's audio processing (BSD),
  vendored under `third_party/`. Needs: the reference path through the engine (an output tapped
  into a section), delay estimation across devices on different clocks, and a test with a known
  echo path.
- 20b. **SteamVR overlay** *(done; seen in a headset 2026-12-06)*: the mini mixer and the mic state as a SteamVR dashboard overlay
  (OpenVR SDK, BSD): faders, mute, scenes; mic live/muted always in view (Mic badge row: head, left or right hand, off; nudged, nearer/farther, sized). Runs only while SteamVR
  is running; a trigger for SteamVR starting and stopping (scenes, macros).
- 20c. **Loupedeck plugin**: dials for faders and pan, buttons for mute, scenes, pads and macros,
  with values and meters shown back, through the same command set as the Stream Deck plugin.
  Loupedeck's plugin SDK is C# (.NET); installed by the installer when Loupedeck is. Tested on the
  user's Live S. *(not started 2026-12-05: Loupedeck's software, which has PluginApi.dll, isn't
  installed; winget package Loupedeck.Loupedeck)*