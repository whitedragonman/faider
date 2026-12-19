# Faider: Manual

**Version {version} · Windows 10 and 11, 64-bit**

Faider routes and mixes the sound on a Windows PC: microphones, apps, files and pads in; headsets, speakers, streams and recordings out. Everything in between is one routing graph you can see on the desk, change while it plays, and control from OBS, MIDI, hotkeys and macros.

The website's manual page is built from this file (`tools/manual-page/build.py`).

## Getting started

1. Run the installer. It installs Faider Console and Faider's sections as CLAP, VST3 and LV2 plugins.
2. Start **Faider Console**. The audio runs on Windows' default playback device, through its ASIO driver when it has one; change it in Settings > Audio.
3. The desk starts empty, and the first time, this page opens in your browser. Add your devices as below.

### Your devices

Each device you use is a strip on the desk. A microphone is a **source** that feeds a **channel**. Headphones and speakers are **outputs**. To route, click a source (or a strip's output jack), then the strip it should feed. The same two clicks again take the route away.

1. **Your microphone.** **+ Source** > your microphone by name (**Microphone** is Windows' default one). Then **+ Channel** > **Stereo channel**, and right-click it > **Rename** to "Voice". Click the source, then the channel.
2. **Where you listen.** **+ Output** > your headphones or speakers by name. **Master** is the device the audio runs on (Settings > Audio).
3. **Programs.** **+ Source** > **An app** lists the programs playing sound now; **Other...** types one that isn't running yet. Give it a channel and route the channel to where you listen. Settings > Apps can give a program a channel by itself when it starts playing.
4. **Apps hear your voice** (Discord, OBS, games). Install [VB-CABLE](https://vb-audio.com/Cable/), then **+ Output** > *CABLE Input* and route Voice to it. In the app, choose *CABLE Output* as the microphone. Don't route Voice to your own headphones too: you'd hear yourself late, as an echo.
5. **What another device plays.** **+ Source** > that playback device by name takes its sound (loopback).
6. Speak: the meters move. **FX** on the Voice channel adds sections; the sections' **Preset** menu has ready-made chains (**BROADCAST**, **CALLS**, **CLEAN**).

A strip's menu (right-click) renames, colours, switches off or removes it. **Undo** (Ctrl+Z) takes back any step.

**Plugged in later.** A device you plug in while Faider runs is never added or connected by itself: add it as above when you want it. Each device that comes, goes or changes is written to the event log. With **Auto** on (Settings > Devices, on by default), a strip whose device has been unplugged for 30 seconds is deleted; VR headsets are kept, since they're only there while SteamVR runs. See [Devices](#devices).

**Something not working?** Settings > Check lists what's wrong (no cable, nothing playing into it, something muted on the way) with a fix for each.

Faider saves the mix within a second of each change and opens it at the next start. Settings > Mix keeps mixes by name and the last 60 versions.

## What's new since Faider 0.2

Faider was rebuilt from scratch. The earlier version is [faider-legacy](https://github.com/whitedragonman/faider-legacy).

| | Faider 0.2 | Faider now |
|---|---|---|
| Routing | Fixed paths, on a Routing page | A graph on the desk itself: any source into any channel, bus or output, as many inputs as wanted. Every edit is checked first; a batch applies whole or not at all. |
| Processing | A fixed strip | A stack of sections per strip, in any order. Built-ins, plugins and extensions are the same kind of thing. |
| Plugins | VST3 | CLAP, VST3 and LV2, each checked in a separate process. |
| Echo cancel | — | WebRTC's echo canceller on a strip, keyed from your speakers, so a call doesn't hear itself. |
| Faider elsewhere | — | Every built-in section is also a CLAP, VST3 and LV2 plugin. |
| Control | OSC, MIDI | OBS rules both ways, MIDI learn, hotkeys, macros and triggers. (Remote control over OSC and the network is out for now.) |
| Undo | — | Undo and redo for routing, sections, parameters, faders, pans, mutes, names, colours and order. |
| Timing | — | Latency compensation on every path. |
| Safety | Saved on exit | Saved within a second, 60 versions, a mix that won't load set aside, an event log and crash reports. |

## The desk

One page, in the order sound flows, left to right: **SOURCES**, **CHANNELS**, **BUSES**, **OUTPUTS**.

```mermaid
flowchart LR
  S[Sources] --> C[Channels] --> B[Buses] --> O[Outputs] --> D[Devices]
```

![The desk: four apps and a microphone through channels and two buses to OBS and a headset](images/showcase-pro.png)

### Routes

Click a source, or a strip's output jack, then the strip it should feed. The same two clicks again remove the route. Wires are squared off, each on its own track above the strips.

| From | To |
|---|---|
| Source | Channel, bus or output |
| Channel | Bus or output |
| Bus | Bus or output |

A route that would make a loop, or whose channel counts don't fit, is refused, and the status line says why.

### Strips

Each strip has its name, **FX**, pan, meter, fader in dB, and three keys: **M** mute, **S** solo and **R** record. Strips size themselves to their name. Hover over a strip to see its node number.

**Solo.** While any strip is soloed, the other channels and buses are cut, except those that feed or are fed by a soloed one, so a soloed bus still hears its inputs. Outputs are never cut. Solo isn't kept with the mix.

### Meters

A stereo strip has two bars, left and right, measured after its pan, so panning shows. The scale runs 0 to −60 dB with −20 half way up.

| Part | What it tells you |
|---|---|
| Bar colour | Green below −18 dB, yellow to −6, red above |
| Peak line | The latest peak, held for 1.5 seconds |
| Light on top | Reached 0 dBFS. Stays on until cleared |
| Number below | The highest peak since it was cleared |

Click the meter to clear the lights and the number.

### The strip menu

Right-click a strip.

| Item | What it does |
|---|---|
| Rename | Its name |
| Colour | Default, or one from the palette |
| Move left / right | Its place among its kind (or drag it) |
| Sidechain | Another node's sound drives this strip's gate or compressor |
| Duck under | This strip goes down while the chosen one sounds, and comes back when it stops; its fader doesn't move |
| Duck by | How far: −6, −12, −18 or −24 dB |
| Reset loudness | Outputs: integrated loudness starts again |
| In mini mixer | Shows this strip in the mini mixer |
| Switch off / on | Off: its sections stop (no CPU) and it's silent, drawn dim |
| Space after | A gap after this strip on the desk |
| Remove | Takes it out, with its routes |

### Undo

**Ctrl+Z** undoes; **Ctrl+Y** or **Ctrl+Shift+Z** redoes. Quick moves of one control count as one step. Not undone: scene recalls, recordings, players, device changes, and MIDI and OBS settings.

### Find

**Ctrl+K** (or **Tools > Find**) opens a box at the top of the desk. Type a few words and press **Enter**: a settings page by what's on it ("sample rate", "push to talk", "obs"), a scene or macro by name, muting, soloing or switching off a strip by its name, Simple or Pro, undo and redo. **Up** and **Down** choose; **Esc** closes it.

## Simple and Pro

The switch at the top left. **Pro** is the whole desk. **Simple** keeps the same desk and wires with less on each strip. Faider remembers the mode.

![Simple: each strip On or Off, its volume, and whether it's playing; the wires lit while they carry sound](images/showcase-simple.png)

| Simple shows | What |
|---|---|
| On / Off | The strip on or muted |
| Volume | The fader, as a percentage of its travel |
| Playing / Silent / Off | What the strip or source is doing now |
| Wires | Lit while they carry sound, dim while they don't |

Sections, pan, solo, recording, the Sections list, adding and routing are in Pro.

## Sources

| Source | What |
|---|---|
| Microphone | Windows' default recording device, or a chosen one |
| A device | Any recording device, or any playback device's loopback |
| An app | One program's sound alone, such as Spotify or Discord. **+ Source** lists the apps playing now, by name; one that isn't running yet can be typed in. |
| Pads | 64 pads, each with a sound file, played from the desk, a hotkey, MIDI or a macro |
| Tape | A gapless playlist of any files Windows can play |

**Tape** looks like a cassette deck: the track playing is on the cassette's label, the reels turn while it plays, the counter shows how far into the track it is, and the playlist is on the card below. The keys are **Add files** (eject), **Play**, **Pause**, **Next** and **Clear**.

Pads and Tape open their controls from the source, each in a window of its own: it stays open beside a game or OBS, opens where it was last, and closes when the source is removed.

### Pads

Click a pad to play it; right-click to load a file or stop it. The pad last clicked shows beside the grid:

| Setting | |
|---|---|
| Mode | **One-shot** plays to the end (again: from the start); **Hold** plays while held; **Loop** starts on one press and stops on the next |
| Choke | Off, or group 1-8: pads in one group stop each other |
| Level | -60 to +12 dB |
| Start, End | The part of the file it plays |
| Fade in, Fade out | 0-5 s. The fade out is also used when the pad is stopped |
| Hotkey | Click, then press the keys (Ctrl, Alt or an F key) |
| From replay | What instant replay has kept becomes the pad's sound (a WAV in `Music\Faider`) |

### Combinators

**+ Bus** > **Combinator** makes a bus split into parallel paths (two to start): each path is a bus of its own with its own sections, and the paths are summed at the combinator's fader. Route a strip into one path or several. **Add path** on the combinator's menu adds another. Paths with different latency are lined up where they meet.

## Sections

A strip's **FX** button slides its sections out beside it. Drag a section from the Sections list onto a strip to add it. Sections run top to bottom; up and down move them. Each has In/Out and its own meter.

![The Voice strip's sections slid out: noise reduction, gate, compressor and more](images/showcase-fx.png)

### Built in

| Section | What |
|---|---|
| Trim | Input gain |
| Filters | High-pass and low-pass |
| Drive | Drive |
| Noise reduction | Steady background noise taken out (RNNoise) |
| Gate | Silence below a threshold |
| Compressor | Level control |
| EQ | Equaliser |
| De-esser | Softens sibilance |
| Auto-level | Keeps the level steady |
| Limiter | A ceiling the signal never goes past |
| Bus compressor | Glue for a mix |
| Width | Stereo width: 0% mono, 100% as it is, 200% twice as wide |
| Headphone EQ | A preamp and ten bands that correct a pair of headphones; filled in from an AutoEq file |
| Test tone | A sine or pink noise at a set level in place of the sound, on both sides or one |
| Robot, Echo, Radio, Pitch | Voice effects |
| Echo cancel | Takes what your speakers play out of a microphone, so the other end of a call doesn't hear itself. Its reference is the strip's **Sidechain**: added to a strip with none, it takes your speakers' output (not the mic cable, and not an output the strip feeds). It finds the delay by itself; **Removed** shows how much echo it takes out. Adds 10 ms. On the desk only (Faider's plugins have no sidechain input) |
| Gain | Plain gain |

A new output starts with **Bus compressor** and **EQ** (out until you switch them in), **Width** and a **Limiter** at -1 dB.

**Headphone EQ...** on an output's menu takes a `ParametricEQ.txt` for your headphones from [AutoEq](https://github.com/jaakkopasanen/AutoEq) (MIT licence; files at autoeq.app) and puts its preamp and filters into the output's **Headphone EQ**, before the limiter. Choosing another file replaces them.

### Presets, keys and latency

**Presets.** The sections' Preset menu sets one of three starting chains: **BROADCAST**, **CALLS** or **CLEAN**.

**Keys.** A gate or compressor can listen to another node through its key (strip menu > Sidechain). For music that simply dips while you talk, use strip menu > Duck under instead.

**Latency.** Sections that delay the sound, such as a look-ahead limiter or a plugin, are compensated on every path, so routes that meet again stay in time.

## Plugins

Faider hosts CLAP, VST3 and LV2 plugins as sections.

- **Scan:** Settings > Plugins scans the standard folders and any you add. Each plugin is checked in a separate process, so one that crashes is listed as failed and doesn't take Faider with it.
- **Drag and drop:** drop a `.vst3`, `.clap` or `.lv2` file from Explorer onto a strip.
- **Its controls:** every plugin's controls are listed in its section like a built-in's, the ones it offers for automation (not its hidden ones).
- **Its own window:** a plugin with its own editor has a **Window** button on its section. Along the window's top: the strip it's on (in the strip's colour), its place in the strip (**3 of 5**), its name, **In** and the level after it; the title bar says the same. It stays open while you move the section or change the strip's other sections, follows the plugin when it resizes itself, and closes when the section is removed.
- **Its settings are kept:** adding, removing or moving a section leaves the others exactly as they were, a plugin's preset, loaded file and hidden settings too. They're saved with the mix.
- **Checked first:** a scan also starts each plugin, runs silence through it and closes it, in a separate process. One that crashes or won't start is listed as failed instead of reaching the mix.
- **Kept tidy:** a plugin whose file has gone, or that won't load, is left out at start. A mix that used it still opens, without that section, and says which it left out.

## Scenes and recording

**Scenes** keep faders, mutes, sections in or out, and parameters. **Save scene** names one; **Recall** brings it back at once or as a glide of 1, 3 or 5 seconds. Switches change at once; the rest glides. Right-click **Recall** (or use Find) to delete the chosen scene.

**Recording.** A strip's **R** writes its sound, after the fader, to a 32-bit float WAV in `Music\Faider`, named after the strip and the time. Any number of strips can record at once; **Record all** in Find (Ctrl+K) records every channel, bus and output, and **Stop all recordings** stops them.

**Recording format** in Settings > General: WAV, FLAC, AIFF or OGG Vorbis, or with ffmpeg MP3, AAC (M4A), Opus or ALAC (M4A). Faider records WAV, then converts the file when the recording stops and removes the WAV. If that fails, the WAV is kept and a notice says why. ffmpeg isn't included: install it (for example `winget install ffmpeg`), then Faider finds it on the PATH, or use **Pick...** to choose `ffmpeg.exe`.

**Instant replay.** On a strip's menu, **Instant replay** keeps the last 30 s, 1, 2 or 5 minutes of that strip (one strip at a time), without writing anything until you ask. **Save instant replay** (on the same menu, in Find, or a hotkey) writes it to `Music\Faider` in the recording format. A recording can run on the same strip at the same time.

## Hotkeys, tray and overlay

### Hotkeys

Settings > Hotkeys. They work system-wide, even while a game has focus. **Add hotkey**, press the combination (it needs Ctrl or Alt, or must be F1 to F24), then choose what it does. To change a key, click it and press the new one. **Esc**, clicking it again or leaving the page cancels; **Delete** or **Backspace** leaves the row with no key.

| Action | What |
|---|---|
| Mute | Each press switches the strip's mute |
| Hold to talk | The strip is live while the key is held |
| Hold to mute | The strip is muted while the key is held |
| Scene, Pad, Macro | Recalls a scene, plays a pad, runs a macro |
| Overlay, Mini mixer | Shows or hides them |
| Save instant replay | Saves what instant replay has kept |

A combination another app already owns is marked **In use**. Two hotkeys with one key are marked **Same key as**: only the first works. Under the list, **In Faider** lists the console's own keys: Ctrl+K Find, Ctrl+L MIDI map, Ctrl+Z Undo, Ctrl+Y Redo.

### Tray icon and mini mixer

Closing Faider's window hides it to the tray: Faider keeps running. **Open** in the tray's menu (or starting Faider again) brings the window back; **Quit** closes Faider. The window opens where it was left, at the same size.

Click the tray icon for the mini mixer; its menu has Open, Mini mixer, Overlay and Quit. The mini mixer has a fader, meter and mute for each strip ticked *In mini mixer* (the outputs if none). **Pin** keeps it on top.

![The mini mixer with four strips](images/mini-mixer.png)

### Overlay

The overlay stays on top of games without taking the keyboard. Faider runs with your ordinary user rights so the overlay can reach games: started as administrator, it starts itself again without (unless started with `--allow-admin`). Steps that need an administrator ask Windows themselves. Each mic channel shows **LIVE** or **MUTED** with a talk light and level; the first four scenes are keys. Drag it where you want it; it reopens there.

![The overlay: the mic channel live, and a scene key](images/overlay.png)

### SteamVR

While SteamVR runs, Faider is on its dashboard: the mini mixer's faders and mutes, your mic channels and the first four scenes; point and click with a controller. Your mic's **LIVE** or **MUTED** stays in view, small, below and left of where you look. To move it, use the **Mic badge** row at the bottom of Faider's dashboard panel: the first button puts it on your **Head**, **Left hand** or **Right hand**, or switches it **Off**; the arrows nudge it, **Nearer**/**Farther** and **Smaller**/**Larger** set its distance and size, and **Reset** puts it back. Faider remembers where you put it. Faider never starts SteamVR; it finds it within a few seconds of it starting. Settings > General > **SteamVR overlay** switches it off.

### Activation light

One light for whether you can be heard. It is **grey** when no mic is live, **dim green** when a mic is live (unmuted and switched on all the way to an output), and **bright green** while you talk. A **red ring** shows while anything records, and a **blue centre** while push to talk is held (a Talk hotkey, or a Momentary macro's key).

Settings > **Light** sets where it shows:

| Setting | |
|---|---|
| On screen | A small dot on top of everything, games included (borderless windowed; exclusive full screen covers it). It never takes the keyboard. Drag it where you want it; it reopens there |
| Tray icon | The light in the corner of Faider's tray icon, and in its tooltip |
| In SteamVR | A row at the top of the mic badge |
| MIDI LEDs | A MIDI output, and a note for each signal (**Live**, **Talking**, **Recording**, **Push to talk**): the note is sent at full velocity when it lights and at 0 when it goes out, which lights most controllers' button LEDs. Leave a note empty to skip that signal |

Scripts get it as the `light` event, and from the `light` command.

**Talking while muted:** if a muted channel fed by a microphone hears you for half a second, the event log says so and a notice comes from the tray, so you see it even with a game in front. It says so at most once every 15 seconds. Switch it off in **Settings > General**. Scripts get it as the `talkingMuted` event.

## Macros and triggers

A macro is a list of steps run in turn: recall a scene, mute or unmute a strip, set a volume (%), wait, play a pad, start or stop recording, or run another macro. Settings > Macros: **New** names one; add its steps and what runs it. Double-click the name to rename it (its hotkey, triggers and the macros that run it follow). Each step has up and down arrows to reorder it and **Edit** to change it (the boxes fill in and **Add** becomes **Save**). **Momentary**: while its hotkey is held the macro's mutes and volumes apply; let go, they go back (push to talk). The key button beside it sets the macro's hotkey (Delete clears it).

![Settings > Macros: a macro's steps, and what runs it](images/macros.png)

| Runs it | When |
|---|---|
| Run | The button on the page |
| A hotkey | Its key button on the Macros page, or Settings > Hotkeys, action Macro |
| App starts / closes | A program, such as `Discord.exe`, starting or closing |
| Device connects / disconnects | A device whose name contains the text |
| Goes loud / silent | A strip or source loud (or silent) for that many seconds |
| Time | Every day at HH:MM |
| Scene recalled | A scene being recalled |
| SteamVR starts / stops | SteamVR starting or closing |

Removing a macro asks first, and removes what runs it. Macros are kept with the mix.

### Example: Go live in one key

1. Settings > Macros: type *Go live*, **New**.
2. Steps: **Scene** Live, **Unmute** Voice, **Wait** 1, **Record** Stream.
3. Click **Set key** and press **Ctrl+Alt+L**.

## Mix and history

| Settings > Mix | What |
|---|---|
| Save as | Keeps the mix as it is under a name |
| Saved | Mixes kept by name: Open, Remove |
| History | The last 60 versions (one every 2 minutes while it changes, and at start and exit): Restore |

Opening a mix or restoring a version first keeps the mix you had as a version, so you can always go back. A mix that won't load is set aside as `session.bad-<time>.json`, never written over.

## Settings

Tools > Settings: one window, a page each.

| Page | What |
|---|---|
| Mix-minus | Also **Mix-minus and stems...** on an output's menu. Choose the main mix; tick **Minus** on a guest's strip for a feed of everything in the main mix but them (and any bus they're in), for their call, so they don't hear themselves; set strips' **Stem** to Voice, Music or Game for an output each, to record apart. **Build** makes the outputs on no device: pick theirs |
| Check | Pre-flight: VB-CABLE installed; an output playing into it; nothing muted or off between your microphones and it; Windows' defaults not on the cable; nothing soloed; every output on. Each problem has a fix (**Unmute**, **Set my defaults**, **Clear solos**, **Manual** for how to add an output on the cable...). It runs a few seconds after each start and opens only if something's wrong (**At start** switches that off) |
| General | Language (English and 12 others; **Restart now** applies it), where the settings file is, the talking-while-muted warning, **Tips** (a short tip on each page the first time it opens; **Show again** shows them once more), and which **Notices** show: short messages in the window's corner for a device connected or gone, a strip clipping, a scene recalled, a macro run, undo and redo. The event log has everything either way. **Zoom** (75 to 200%). **Theme**: Dark, Midnight, Graphite or High contrast (from the next start; **Restart now** applies it). **Start with Windows**: in the tray, for your account only. **SteamVR overlay** (see SteamVR). **Windows audio**: **Boost** raises Windows' audio engine (audiodg.exe) from Normal to High priority, which helps some PCs that crackle on Windows devices and captured apps (ASIO goes around it). Windows asks first. It needs Faider installed for all users (Program Files). It lasts until Windows restarts its audio; Faider says when that happens, and Check offers it again. **Back to normal** undoes it. **Pin to one core** makes the next Boost also hold audiodg to the last core. **Recording format** and **FFmpeg** (see Recording). **Updates**: with **Check for updates** on, Faider asks GitHub at most once a day, a few seconds after it starts, whether there's a newer release (nothing is sent but the request); a newer one shows a notice and **Download** here. **Check now** asks at once. **Save report...** zips the last three days' event logs, the last crash report, the settings and the versions (not your mix) to send with a problem |
| Audio | What runs the audio (the clock), ASIO, the health of every stream, VB-CABLE |
| Devices | Volume, mute, default roles, format and on/off for every device |
| Plugins | Scan folders, the plugin list, failed plugins |
| MIDI | Mappings and learn |
| Hotkeys | System-wide keys |
| Light | Where the activation light shows (see Activation light) |
| Automation | OBS: the connection and its rules |
| Macros | Macros and what runs them |
| Apps | App rules: a program that plays without a channel gets one, routed to the bus or output you chose. **Add rule** lists the programs playing now (and those with a channel), then where their channel goes. Removing a program's channel removes its rule, so it doesn't come back by itself |
| Mix | Save as, saved mixes (Remove asks first), history; **Export...** writes the mix to a file anywhere and **Import...** opens one (the mix before is kept in history) |

### Audio

The clock is the device whose timing everything follows: Windows' default playback device, a chosen playback device, an ASIO interface, or the built-in clock. **Default device** uses the ASIO driver of the hardware Windows plays through when there is one (a Focusrite's, say), else that device. The clock's own hardware is never opened twice: under ASIO, its Windows devices ("Analogue 1 + 2", "Speakers") are its ASIO channels, and on a playback device, an output to that device plays in the clock's own buffer. Every other device opens once, however many channels and outputs use it, and is kept in step by drift correction. If an ASIO driver resets itself (its buffer or clock changed in its own control panel), Faider opens it again as it is now; if it won't open, the built-in clock carries on and the driver is tried again every 10 seconds. Changes apply at the next start; **Restart now** applies them at once. If the chosen clock can't start, Faider falls back to the default device, then the built-in clock, and says so. If the master device is unplugged, another playback device at the same rate stands in (Windows' default first), and the master output plays there; with none, the built-in clock takes over. When the master is back, it takes the clock back. On the built-in clock, a playback device plugged in later takes over from it. The event log says each time the clock moves. A source or output whose device isn't connected yet (a VR headset before SteamVR starts, an app not yet running) opens by itself when it appears; with Devices > **Auto** on, one whose device stays gone for 30 seconds is deleted instead (VR headsets excepted). Faider tries it again after 2, 4, 8 and 16 seconds, then every 30 seconds, and at once when Windows reports a device change. The event log says why it failed, and when a try was slow. Menus list connected devices only. **Streams** shows each open stream's drift correction, underruns, overruns, resyncs and losses.

### Devices

For each device: volume, mute, Windows' default roles (console, multimedia, communications), format (sample rate, bit depth) and on/off. Each change is read back after it's made, so the page shows what Windows actually did.

**Auto** (top right, on by default, saved with the mix) removes strips whose device has gone. A device plugged in is never given a strip or connected by itself. When a device a source or output uses has been unplugged or missing for 30 seconds, that strip is deleted, with the channel a missing source fed, and the event log and a notice say so. A device switched off on purpose isn't missing, and neither is a VR headset (Valve Index, Quest, Vive, Pimax and others, by name). A headset is there only while SteamVR or its own app runs, so its strip stays and opens again when the headset is back. **Undo** brings a deleted strip back.

**Sync** keeps a device at the clock's sample rate (shown at the top of the page), so Windows doesn't convert its rate on the way in or out. **Sync all** does it for every device. Faider sets the rate when you switch it on, and sets it again whenever the device reconnects or something else changes it. It keeps the device's bit depth and channels where it can. A device that doesn't offer the clock's rate shows its Sync in red, with the reason when you point at it, and the event log says so once. The choice is saved with the mix. Changing a device's rate restarts its sound for a moment, and Faider reopens its stream at the new rate.

**The event log** writes every device change, as the original Faider did: `added: USB Mic`, `removed: USB Mic`, `Speakers: active -> unplugged` (states: active, disabled, unplugged), `Windows default playback: Speakers`. A device connected or gone also shows a notice. Each strip says which device it opened, by name, and adding or removing a section is written too (`Voice: inserted Gate`). The log's latest lines show live along the bottom of this page.

## Setup guides

Step by step, for the tools Faider works with. Tick steps as you go; your progress stays in this browser.

### OBS: your mix into OBS

1. Install VB-CABLE from [vb-audio.com/Cable](https://vb-audio.com/Cable/), then restart. It adds *CABLE Input* (a playback device) and *CABLE Output* (a recording device).
2. In Faider, Settings > Audio > VB-CABLE: 48000 Hz, **Apply** (Windows asks an administrator to approve). In OBS: Settings > Audio > Sample Rate 48 kHz.
3. **+ Output** on *CABLE Input (VB-Audio Virtual Cable)*; rename it "OBS".
4. **+ Bus** "Stream"; route into it what the stream should hear; route the bus to the OBS output.
5. In OBS: Sources > **+** > **Audio Input Capture**, device *CABLE Output (VB-Audio Virtual Cable)*.
6. In OBS: Settings > Audio > Global Audio Devices: **Desktop Audio** and **Mic/Auxiliary Audio** to *Disabled*, so nothing plays twice.
7. Speak and play something: the OBS output's meter in Faider and the source's meter in OBS both move.

### OBS: control both ways

1. In OBS: Tools > **WebSocket Server Settings**; tick **Enable WebSocket server**. Leave the port at 4455.
2. In the same window, **Show Connect Info** and copy the password.
3. In Faider: Settings > Automation > OBS: host `127.0.0.1`, port `4455`, the password, **Connect**. Faider never stores the password: connect again after a restart.
4. Scene rule: type an OBS scene name exactly as in OBS, choose a Faider scene, **Add**. When OBS switches to that scene, Faider recalls its own.
5. Mute rule: choose a strip, type the OBS source's name, **Add**. Muting the strip in Faider mutes that source in OBS.
6. Test: switch scenes in OBS; mute the strip in Faider. The rules show under Rules, with Remove.

![Settings > Automation: the OBS connection and its rules](images/automation.png)

### Discord

1. With Discord running: **+ Source** > An app > *Discord*, routed to a channel named "Chat".
2. For your voice: an output in Faider on a virtual cable's input, with Voice routed to it.
3. In Discord: User Settings > Voice & Video > **Input Device**: that cable's output.
4. If Faider already cleans your voice, turn Discord's own noise suppression and automatic gain off.
5. Optional: a macro run by **App starts** `Discord.exe` that sets Chat's volume or recalls a scene.

### A MIDI controller

1. Plug the controller in and open Settings > MIDI. Each input has a switch: Faider listens to those switched on (red: another program has it). **Refresh** looks for inputs plugged in since.
2. Choose a strip and what to drive: Fader, Pan, Mute, Section in/out or Parameter. For **Pad**, choose a Pads source and a pad: a note plays it at the note's velocity, and its release lets a Hold pad go.
3. **Learn**, then move the knob, fader or pad. The mapping appears in the list. **Cancel** (the same button), Esc or leaving the page stops learning.
4. Repeat for each control. A control drives one thing and a thing has one control, so learning again replaces the old mapping. Mappings are kept with the mix.

The last control moved is shown above the list, and a mapping's row lights while its control moves. **Clear all** removes every mapping.

**MIDI map** (on the page, in Find, or **Ctrl+L** on the desk) maps on the desk itself: every fader, pan and mute is outlined, amber with its control's name when it has one. Click one and move a control; click it again or press Esc to cancel. Right-click one for **Learn** or **Clear**. Esc (or Ctrl+L) when nothing is being learnt ends it.

### Faider in a DAW

Each built-in section is also a stereo plugin: `Faider.clap`, `Faider.vst3` and `Faider.lv2`, installed in each format's standard folder. Rescan plugins in your DAW and look for *Faider*. Parameters, latency and state work as in Faider.

## Extensions

An extension is a section someone else wrote: a plain C library built against `sdk/include/faider/modifier.h`, which is MIT-licensed, so an extension can use any licence. Put it in `%APPDATA%\Faider-next\Extensions`; Faider checks it in a separate process before loading it, then it appears in the Sections list. How to write one: [SDK.md](https://github.com/whitedragonman/faider/blob/main/docs/SDK.md).

## Files

| Where | What |
|---|---|
| `%APPDATA%\Faider-next\session.json` | The mix, saved within a second of each change |
| `%APPDATA%\Faider-next\history` | The last 60 versions |
| `%APPDATA%\Faider-next\mixes` | Mixes saved by name |
| `%APPDATA%\Faider-next\logs` | What happened, a file a day (the last 14) |
| `%APPDATA%\Faider-next\crashes` | A crash report if Faider closes unexpectedly |
| `%APPDATA%\Faider-next\settings.json` | The console's own settings |
| `%APPDATA%\Faider-next\plugins.json` | The plugins found |
| `%APPDATA%\Faider-next\Extensions` | Extensions |
| `Music\Faider` | Recordings |

## Problems

### No sound reaches OBS

Check the Faider output is on *CABLE Input* and its meter moves, OBS's source is *CABLE Output*, and both run at 48 kHz.

### Sound plays twice on the stream

OBS is also capturing directly. In OBS: Settings > Audio > Global Audio Devices: Desktop Audio and Mic/Auxiliary Audio to Disabled.

### Crackles

Settings > Audio > Streams shows which stream has underruns. If your interface has an ASIO driver, choose it as the clock: its own inputs and outputs then skip Windows audio. Otherwise try a larger block or ASIO buffer.

### The audio started on the built-in clock

The chosen device couldn't start; the status line says why. Check Settings > Audio.

### A plugin is missing

Scan again in Settings > Plugins, or drop its file onto a strip. "Scanner missing" means `faider-scan.exe` isn't beside Faider Console: reinstall.

### A hotkey shows In use

Another app owns that combination. Choose another, or close that app.

### OBS won't connect

The WebSocket server is on in OBS, the port matches, and the password is current (Faider doesn't keep it between runs).

### A strip disappeared

With Settings > Devices > **Auto** on, a strip whose device was unplugged or missing for 30 seconds is deleted (a VR headset's never is); the event log says which and when. **Undo** brings it back while Faider is still open; after that, Settings > Mix > History has the versions before. To keep strips for devices that come and go, switch **Auto** off.

### Something went wrong earlier

The day's file in `%APPDATA%\Faider-next\logs` says what happened and when. After "Crashed last time", send the file from `crashes` with what you were doing.
