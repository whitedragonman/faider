# Faider: Manual

**Version {version} · Windows 10 and 11, 64-bit**

Faider routes and mixes the sound on a Windows PC: microphones, apps, files and pads in; headsets, speakers, streams and recordings out. Everything in between is one routing graph you can see on the desk, change while it plays, and control with MIDI and hotkeys.

## Getting started

1. Download `Faider-next-<version>-Setup.exe` from [Releases](https://github.com/whitedragonman/faider/releases) and run it. It installs Faider Console and, if ticked, Faider's built-in plugins as CLAP, VST3 and LV2 for other programs. Install for all users (Program Files) if you want **Boost** (Settings > General).
2. Start **Faider Console**. The audio runs on Windows' default playback device; change it in Settings > Audio.
3. The desk starts empty, and the first time, this page opens in your browser. Add your devices as below.

An audio interface with an ASIO® driver can run the audio itself, with the lowest latency: choose it in Settings > Audio. Everything else runs through Windows (WASAPI).

<img src="images/asio-compatible.png" alt="ASIO Compatible" width="120"> ASIO is a registered trademark of Steinberg Media Technologies GmbH.

### Your devices

Everything you hear or capture is a strip on the desk. **Inputs**, on the left, are microphones, programs and files. **Mixes**, on the right, are what your headphones, stream or recording gets. A line runs from the inputs to each mix, with a node on each input: filled, it goes there.

1. **Your microphone.** **+ Input** > your microphone by name (**Microphone** is Windows' default one). Right-click its strip > **Rename** to "Voice".
2. **Where you listen.** **+ Mix** > your headphones or speakers by name. **Master** is the device the audio runs on (Settings > Audio). Its line now runs along the inputs: press its node on the ones you want to hear.
3. **Programs.** **+ Input** > **An app** lists the programs playing sound now; **Other...** types one that isn't running yet.
4. **Apps hear your voice** (Discord, OBS, games). Install [VB-CABLE](https://vb-audio.com/Cable/), then **+ Mix** > *CABLE Input*, and press its node on Voice. In the app, choose *CABLE Output* as the microphone. Don't send Voice to your own headphones too: you'd hear yourself late, as an echo.
5. **What another device plays.** **+ Input** > that playback device by name takes its sound (loopback).
6. Speak: the meters move. Press the Voice strip: its plugins are along the bottom, and their **Preset** menu has ready-made chains (**BROADCAST**, **CALLS**, **CLEAN**).

A strip's menu (right-click) renames, colours, switches off or removes it. **Undo** (Ctrl+Z) takes back any step.

**Plugged in later.** A device you plug in while Faider runs is never added or connected by itself: add it as above when you want it. Each device that comes, goes or changes is written to the event log. With **Auto** on (Settings > Devices, on by default), a strip whose device has been unplugged for 30 seconds is deleted; VR headsets are kept, since they're only there while SteamVR runs. See [Devices](#devices).

**Something not working?** Settings > Check lists what's wrong (no cable, nothing playing into it, something muted on the way) with a fix for each.

Faider saves the mix within a second of each change and opens it at the next start.

## What's new in 0.2

| New | Where |
|---|---|
| Inputs on the left, mixes on the right, a straight line into each mix with a node on every input | [The desk](#the-desk) |
| A level for each input in each mix | [Routes](#routes) |
| A strip's plugins always along the bottom, each with a graph | [Plugins](#plugins) |
| Presets of your own, for a strip or one plugin, and more controls on the built-in plugins | [Presets](#presets-keys-and-latency) |
| **Mic live / Mic off** at the top right | [Simple and Pro](#simple-and-pro) |
| Scenes as keys at the top | [Scenes and recording](#scenes-and-recording) |
| Appearance and Recording pages | [Settings](#settings) |

A mix from 0.1 opens as it was: its channels are now under Inputs, its buses and outputs under Mixes, and a bus with the only output it plays to is one strip.

Gone: the activation light, the SteamVR overlay, the Mix-minus page, the Robot, Echo, Radio and Pitch effects, and the Test tone. A mix that used one of those effects opens without it.

## What's new since the earlier Faider

Faider was rebuilt from scratch. The earlier version is [faider-legacy](https://github.com/whitedragonman/faider-legacy).

| | Earlier Faider | Faider now |
|---|---|---|
| Routing | Fixed paths, on a Routing page | A graph on the desk itself: any source into any channel, bus or output, as many inputs as wanted. Every edit is checked first; a batch applies whole or not at all. |
| Processing | A fixed strip | A stack of plugins per strip, in any order. Built-in plugins, your own and extensions are the same kind of thing. |
| Plugins | VST3 | CLAP, VST3 and LV2, each checked in a separate process; their windows show which strip and place they're on. |
| Echo cancel | — | WebRTC's echo canceller on a strip, keyed from your speakers, so a call doesn't hear itself. |
| Faider elsewhere | — | Every built-in plugin also comes as CLAP, VST3 and LV2. |
| Control | OSC, MIDI | MIDI learn, MIDI map on the desk, and system-wide hotkeys. |
| Undo | — | Undo and redo for routing, plugins, parameters, faders, pans, mutes, names, colours and order. |
| Timing | — | Latency compensation on every path. |
| Safety | Saved on exit | Saved within a second, 60 versions, a mix that won't load set aside, an event log and crash reports. |

## The desk

One page, two groups: **Inputs** on the left, **Mixes** on the right. The sound goes down each input, then along the lines into the mixes.

![The desk: a microphone and three apps as inputs, and the Stream and Headset mixes](images/showcase-pro.png)

| Part of an input | What it is |
|---|---|
| Name | Press it to show the strip's plugins along the bottom |
| **Source** | The microphone, program or file it takes its sound from. Press it to choose another |
| **Plugins** | What's done to the sound, in order: built-in ones and your own. A plugin's square switches it in or out |
| **Fader** | How loud it is: pan, fader, meter, **M** mute, **S** solo, **R** record |
| **Mixes** | Where it goes: a node on each mix's line |

| Part of a mix | What it is |
|---|---|
| Name | Press it to show the strip's plugins along the bottom |
| **Device** | What it plays on. Press it to choose |
| **Plugins** | As on an input, on the whole mix |
| **Fader** | As on an input, and its loudness |
| **Inputs** | What feeds it, by name, where its line ends. Press it to tick them |

Double-click the level in dB to type one. Drag a strip sideways to move it. Hover over it to see its node number.

### Routes

Each mix has a line in its colour. It runs straight along the foot of the strips and into the mix. Each input has a **node** on it: **filled**, the input goes to that mix; **hollow**, it doesn't. Press the node, or the mix's name beside it, to change that. An input can go to as many mixes as you like.

**A level for each mix.** Drag a node or its mix's name up or down to set how loud that input is in that mix alone, or right-click it for a list of levels. The level shows beside the name when it isn't 0 dB, and the node is drawn smaller the lower it is. Scenes and undo keep it.

A mix can go into another mix. It has a node on the line of each mix to its right, named with an arrow (**→ Speakers**); for any other, press its **Device** and tick it.

**Send to** on a strip's menu lists every place it can go. A route that would make a loop is refused, and the status line says why.

**Without a fader.** An input can go straight to its mixes with only a meter. **+ Fader** gives it a fader, pan, keys and plugins; it still goes to the same mixes.

**A mix and its device** are one strip while nothing else plays to that device. **Separate device strip** in the mix's **Device** menu gives the device a strip of its own, with its own fader. A device that several mixes play to always has one, among the mixes.

Other pages and messages use the names underneath: an input's source feeds a **channel**; a mix is a **bus**, an **output**, or a bus with the output it plays to.

### Strips

**Solo.** While any strip is soloed, the other channels and buses are cut, except those that feed or are fed by a soloed one, so a soloed bus still hears its inputs. Outputs are never cut, and have no **S**. Solo isn't kept with the mix.

### Meters

A stereo strip has two bars, left and right, measured after its pan, so panning shows. The scale runs 0 to −60 dB with −20 half way up.

| Part | What it tells you |
|---|---|
| Bar colour | Green below −18 dB, yellow to −6, red above (or from where Settings > Advanced says) |
| Peak line | The latest peak, held for 1.5 seconds (Settings > Advanced) |
| Light on top | Reached 0 dBFS. Stays on until cleared |
| Number below | The highest peak since it was cleared |

Click the meter to clear the lights and the number. A mix that plays to an output also shows its loudness (LUFS, short-term); hover for momentary and integrated.

### The strip menu

Right-click a strip. Right-click an input's **Source** for the menu of its source, or a mix's **Device** for the menu of its output.

| Item | What it does |
|---|---|
| Rename | Its name |
| Colour | Default, or one from the palette |
| Move left / right | Its place among its kind (or drag it) |
| Send to | Where its sound goes |
| Sidechain | Another node's sound drives this strip's gate or compressor; **No key** clears it |
| Duck under | This strip goes down while the chosen one sounds, and comes back when it stops; its fader doesn't move. Under the list, how far: −6, −12, −18 or −24 dB. **Settings...** has any **Amount** (to −60 dB), the **Threshold** the other must pass, and the **Attack**, **Hold** and **Release** |
| Preset | The strip's plugins from a preset, or saved as one |
| Headphone EQ | Outputs: a correction file for your headphones (see Built in) |
| Instant replay | Keeps the last while of this strip (see Scenes and recording) |
| Reset loudness | Outputs: integrated loudness starts again |
| In mini mixer | Shows this strip in the mini mixer |
| Switch off / on | Off: its plugins stop (no CPU) and it's silent, drawn dim |
| Space after | A gap after this strip on the desk |
| Remove | Takes it out, with its routes. An input takes its source with it, unless that feeds something else; a mix takes the device that's part of its strip |

### Undo

**Ctrl+Z** undoes; **Ctrl+Y** or **Ctrl+Shift+Z** redoes (Settings > Hotkeys has other keys for these, Find and MIDI map). Quick moves of one control count as one step. Not undone: scene recalls, recordings, players, device changes, and MIDI settings.

### Find

**Ctrl+K** (or the magnifier at the top right) opens a box at the top of the desk. Type a few words and press **Enter**: a settings page by what's on it ("sample rate", "push to talk", "midi"), a scene by name, muting, soloing or switching off a strip by its name, Simple or Pro, undo and redo. **Up** and **Down** choose; **Esc** closes it.

## Simple and Pro

The switch at the top left. **Pro** is the whole desk. **Simple** keeps the same strips with less on each. Faider remembers the mode.

![Simple: each strip On or Off, its volume, and the mixes it goes to](images/showcase-simple.png)

| Simple shows | What |
|---|---|
| On / Off | The strip on or muted |
| Volume | The fader, as a percentage of its travel |
| Source, Inputs, Mixes, Device | Where its sound comes from and goes, as in Pro |

Plugins, pan, solo, recording and adding are in Pro.

**Mic live / Mic off**, at the top right in both, says whether any microphone can be heard: unmuted, and on all the way to an output. Press it to mute every microphone channel, and again to unmute them.

## Sources

| Source | What |
|---|---|
| Microphone | Windows' default recording device, or a chosen one |
| A device | Any recording device, or any playback device's loopback |
| An app | One program's sound alone, such as Spotify or Discord. **+ Input** > **An app** lists the apps playing now, by name; one that isn't running yet can be typed in. |
| Pads | 64 pads, each with a sound file, played from the desk, a hotkey or MIDI |
| Tape | A gapless playlist of any files Windows can play |

**Tape** looks like a cassette deck: the track playing is on the cassette's label, the reels turn as fast as it plays, the counter shows how far into the track it is, and the playlist is on the card below. The keys are **Add files** (eject), **Play**, **Pause**, **Next** and **Clear**. **Play** runs the tape up to speed and **Pause** slows it to a stop, the pitch rising and falling with it: **Start time** and **Stop time** are how long each takes, from at once (0) to 10 seconds, and **Loop** starts the playlist again at its end. They're kept with the mix, for each tape.

On the card, double-click a track to play it; right-click it for **Play**, **Move up**, **Move down** and **Remove**. The mouse wheel goes through a long playlist.

Pads and Tape open their controls with **Open...** in their strip's **Source**, each in a window of its own: it stays open beside a game or OBS, opens where it was last, and closes when the source is removed.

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

**+ Mix** > **Combinator** makes a mix split into parallel paths (two to start): each path is a bus of its own with its own plugins, and the paths are summed at the combinator's fader. Route a strip into one path or several. **Add path** on the combinator's menu adds another. Paths with different latency are lined up where they meet.

## Plugins

One strip's plugins are always shown along the bottom, a card each, in the order the sound goes through them. Press another strip to show its own. Nothing else on the desk moves.

The strips list their plugins too, when the window is tall enough.

Each card has a switch, a menu (**Preset**, **Reset**, **Move left**, **Move right**, **Remove**), its controls, its level, and a graph: an EQ's or filter's curve, a gate's or compressor's input against output, or for the others the level over the last few seconds. The arrow at a card's right edge shows the rest of its controls.

**+** after the last card opens the Plugins list. Click a plugin to add it to this strip, or drag it onto any strip.

![The Voice strip's plugins: noise reduction, gate, compressor, EQ and limiter](images/showcase-fx.png)

### Built in

| Plugin | What |
|---|---|
| Trim | Input gain |
| Filters | High-pass and low-pass, each 12 or 24 dB an octave |
| Drive | Warm saturation, with how much of it is mixed in and an output level |
| Noise reduction | Steady background noise taken out (RNNoise) |
| Gate | Silence below a threshold |
| Compressor | Level control. **Range** is the most it turns down |
| EQ | Four bands, a Q for each bell, and an output level |
| De-esser | Softens sibilance. **Range** is the most it takes off; **Listen** plays only what it hears |
| Auto-level | Keeps the level steady; **Speed** is how fast it follows |
| Limiter | A ceiling the signal never goes past; **Input** drives into it |
| Bus compressor | Glue for a mix. **Key HPF** stops the bass from setting it off |
| Width | Stereo width: 0% mono, 100% as it is, 200% twice as wide. **Mono below** puts the bass in the middle |
| Headphone EQ | A preamp and ten bands that correct a pair of headphones; filled in from an AutoEq file |
| Echo cancel | Takes what your speakers play out of a microphone, so the other end of a call doesn't hear itself. Its reference is the strip's **Sidechain**: added to a strip with none, it takes your speakers' output (not the mic cable, and not an output the strip feeds). It finds the delay by itself; **Removed** shows how much echo it takes out. Adds 10 ms. On the desk only (Faider's plugins have no sidechain input) |
| Gain | Plain gain |

A new output starts with **Bus compressor** and **EQ** (out until you switch them in), **Width** and a **Limiter** at -1 dB.

**Headphone EQ...** on an output's menu takes a `ParametricEQ.txt` for your headphones from [AutoEq](https://github.com/jaakkopasanen/AutoEq) (MIT licence; files at autoeq.app) and puts its preamp and filters into the output's **Headphone EQ**, before the limiter. Choosing another file replaces them.

### Presets, keys and latency

**Presets.** The **Preset** menu beside the plugins (also on the strip's menu) sets one of three starting chains, **BROADCAST**, **CALLS** or **CLEAN**, or one of your own. **Save preset...** keeps the strip's plugins with all their settings; a name used before is replaced. A card's menu has the same for that plugin alone, and **Reset** puts its settings back as they came. Your presets are files in `%APPDATA%\Faider-next\presets`.

**Keys.** A gate or compressor can listen to another node through its key (strip menu > Sidechain). For music that simply dips while you talk, use strip menu > Duck under instead.

**Latency.** Plugins that delay the sound, such as a look-ahead limiter or a plugin, are compensated on every path, so routes that meet again stay in time.

## Your own plugins

Besides its built-in ones, Faider hosts CLAP, VST3 and LV2 plugins.

- **Scan:** Settings > Plugins scans the standard folders and any you add. Each plugin is checked in a separate process, so one that crashes is listed as failed and doesn't take Faider with it.
- **Drag and drop:** drop a `.vst3`, `.clap` or `.lv2` file from Explorer onto a strip.
- **Its controls:** every plugin's controls are listed on its card like a built-in's, the ones it offers for automation (not its hidden ones).
- **Its own window:** a plugin with its own editor has a **Window** button on its card. Along the window's top: the strip it's on (in the strip's colour), its place in the strip (**3 of 5**), its name, **In** and the level after it; the title bar says the same. It stays open while you move the plugin, change the strip's other plugins, or undo and redo, and follows the plugin when it resizes itself. Changes made in Faider (its controls, MIDI, a scene) show in the window as they happen. It closes when the plugin or its strip is removed.
- **Its settings are kept:** adding, removing or moving a plugin leaves the others exactly as they were, a plugin's preset, loaded file and hidden settings too. They're saved with the mix.
- **Checked first:** a scan also starts each plugin, runs silence through it and closes it, in a separate process. One that crashes, hangs or won't start is listed as failed, by name, instead of reaching the mix; the others in the same file are kept.
- **Kept tidy:** a plugin whose file has gone, or that won't load, is left out at start. A mix that used it still opens without it, and says which it left out.

## Scenes and recording

**Scenes** keep faders, mutes, plugins in or out, and parameters. Each is a key at the top of the desk: press it to bring the scene back. The outlined key is the scene last recalled or saved. **+** after them saves a new one. Right-click a key to save over it, to delete it, or to choose how scenes come back: **At once**, or a glide of 1, 3 or 5 seconds, or **Other...** for up to 60. Scenes recalled by a hotkey, MIDI, Find or the overlay glide as long. Switches change at once; the rest glides. Scenes that don't fit are behind the arrow.

**Recording.** A strip's **R** writes its sound, after the fader, to a 32-bit float WAV in `Music\Faider`, named after the strip and the time. Settings > Recording has another folder or another way to name them, such as a folder for each day; **Other...** takes a pattern of your own from `{strip}`, `{date}`, `{time}` and `\` for a folder. A recording never replaces a file that's there: it gets a number after its name. Any number of strips can record at once; **Record all** in Tools or Find (Ctrl+K) records every channel, bus and output, and **Stop all recordings** stops them.

**Recording format** in Settings > Recording: WAV, FLAC, AIFF or OGG Vorbis, or with ffmpeg MP3, AAC (M4A), Opus or ALAC (M4A). Faider records WAV, then converts the file when the recording stops and removes the WAV. If that fails, the WAV is kept and a notice says why. ffmpeg isn't included: install it (for example `winget install ffmpeg`), then Faider finds it on the PATH, or use **Pick...** to choose `ffmpeg.exe`.

**Instant replay.** On a strip's menu, **Instant replay** keeps the last 30 s, 1, 2, 5 or 10 minutes of that strip, or **Other...** for 5 to 600 seconds (one strip at a time), without writing anything until you ask. **Save instant replay** (on the same menu, in Find, or a hotkey) writes it to the recording folder in the recording format. A recording can run on the same strip at the same time.

## Hotkeys, tray and overlay

### Hotkeys

Settings > Hotkeys. They work system-wide, even while a game has focus. **Add hotkey**, press the combination (it needs Ctrl or Alt, or must be F1 to F24), then choose what it does. To change a key, click it and press the new one. **Esc**, clicking it again or leaving the page cancels; **Delete** or **Backspace** leaves the row with no key.

| Action | What |
|---|---|
| Mute | Each press switches the strip's mute |
| Hold to talk | The strip is live while the key is held |
| Hold to mute | The strip is muted while the key is held |
| Solo, Record | Each press switches it, for one strip |
| Record all | Records every strip, or stops every recording |
| Scene, Pad | Recalls a scene, plays a pad |
| Tape: play, pause; Tape: next | A tape's keys |
| Undo, Redo | As on the desk |
| Overlay, Mini mixer | Shows or hides them |
| Save instant replay | Saves what instant replay has kept |

A combination another app already owns is marked **In use**. Two hotkeys with one key are marked **Same key as**: only the first works. Under the list, **In Faider** has the console's own keys: Ctrl+K Find, Ctrl+L MIDI map, Ctrl+Z Undo, Ctrl+Y Redo. Click one and press another combination; **Delete** puts the usual one back.

### Tray icon and mini mixer

Closing Faider's window hides it to the tray: Faider keeps running (if Windows has no tray icon for it, closing quits). **Open** in the tray's menu (or starting Faider again) brings the window back; **Quit** closes Faider. Settings > Advanced can make the close button quit instead. The window opens where it was left, at the same size.

Click the tray icon for the mini mixer (or, in Settings > Advanced, for Faider's window or the overlay); its menu has Open, Mini mixer, Overlay and Quit. The mini mixer has a fader, meter and mute for each strip ticked *In mini mixer* (the outputs if none). **Pin** keeps it on top.

![The mini mixer with four strips](images/mini-mixer.png)

### Overlay

The overlay stays on top of games without taking the keyboard. Faider runs with your ordinary user rights so the overlay can reach games: started as administrator, it starts itself again without (unless started with `--allow-admin`). Steps that need an administrator ask Windows themselves. Each mic channel shows **LIVE** or **MUTED** with a talk light and level; the first four scenes are keys. Its width, opacity, number of scenes and what counts as talking are in Settings > Advanced. Drag it where you want it; it reopens there.

![The overlay: the mic channel live, and a scene key](images/overlay.png)

### Talking while muted

If a muted channel fed by a microphone hears you for half a second, the event log says so and a notice comes from the tray, so you see it even with a game in front. It says so at most once every 15 seconds. How loud, how long and how often are in Settings > Advanced. Switch it off in **Settings > General**.

A mix that won't load is set aside as `session.bad-<time>.json`, never written over.

## Settings

**Tools** (the sliders at the top right) > Settings: one window, a page each, in groups. **Find** above them finds a page by what's on it. Tools also opens Audio, Recording, Devices, Plugins, Hotkeys, MIDI and Appearance directly, the mini mixer, the overlay, MIDI map and this manual, and has **Record all** and **Stop all recordings**.

![Settings: the pages in groups, and the Appearance page](images/settings.png)

| Page | What |
|---|---|
| Check | Pre-flight: VB-CABLE installed; an output playing into it; nothing muted or off between your microphones and it; Windows' defaults not on the cable; nothing soloed; every output on. Each problem has a fix (**Unmute**, **Set my defaults**, **Clear solos**, **Manual** for how to add an output on the cable...). It runs a few seconds after each start and opens only if something's wrong (**At start** switches that off) |
| General | Language (English and 12 others; **Restart now** applies it), where the settings file is, the talking-while-muted warning, **Tips** (a short tip on each page the first time it opens; **Show again** shows them once more), and which **Notices** show: short messages in the window's corner for a device connected or gone, a strip clipping, a scene recalled, undo and redo. The event log has everything either way. **Start with Windows**: in the tray, for your account only. **Windows audio**: **Boost** raises Windows' audio engine (audiodg.exe) from Normal to High priority, which helps some PCs that crackle on Windows devices and captured apps (ASIO goes around it). Windows asks first. It needs Faider installed for all users (Program Files). It lasts until Windows restarts its audio; Faider says when that happens, and Check offers it again. **Back to normal** undoes it. **Pin to one core** makes the next Boost also hold audiodg to the last core. **Updates**: with **Check for updates** on, Faider asks GitHub at most once a day, a few seconds after it starts, whether there's a newer release (nothing is sent but the request); a newer one shows a notice and **Download** here. **Check now** asks at once. **Save report...** zips the last three days' event logs, the last crash report, the settings and the versions (not your mix) to send with a problem |
| Appearance | **Theme**: Dark, Midnight, Graphite or High contrast (from the next start; **Restart now** applies it). **Zoom** (75 to 200%). **Strip width** and the **Plugin panel**'s height: Auto fits the window. **Strips show**: untick Plugins, Pan, Solo, Record or Loudness to leave it off every strip; a solo or recording that's on keeps its key until it's off |
| Recording | The folder recordings go in, how they're named, their format, and FFmpeg (see Scenes and recording) |
| Audio | What runs the audio (the clock), ASIO, the health of every stream, VB-CABLE |
| Devices | Volume, mute, default roles, format and on/off for every device |
| Plugins | Scan folders, the plugin list, failed plugins |
| MIDI | Mappings and learn |
| Hotkeys | System-wide keys, and Faider's own |
| Advanced | The numbers Faider works by, a slider each (type in the box for an exact one, double-click the slider for the usual one); **Defaults** puts them all back. **Window**: what the close button and the tray icon do. **Meters**: where yellow and red start, how long a peak is held. **Warnings**: the level that counts as talking, how long talking while muted goes on before it's said, and how soon it, or clipping, is said again. **Notices**: how long and how many. **Scenes**: the glide. **Devices**: how long a device is gone before **Auto** removes its strip. **Overlay** and **Mini mixer**: their sizes, and the overlay's opacity, scenes and talk light. **Files**: how many versions of the mix are kept and how often, and how many days of logs |

### Audio

The clock is the device whose timing everything follows: Windows' default playback device, a chosen playback device, an ASIO interface, or the built-in clock. **Default device** uses the ASIO driver of the hardware Windows plays through when there is one (a Focusrite's, say), else that device; untick **Use its ASIO driver** to always use the device. The clock's own hardware is never opened twice: under ASIO, its Windows devices ("Analogue 1 + 2", "Speakers") are its ASIO channels, and on a playback device, an output to that device plays in the clock's own buffer. Every other device opens once, however many channels and outputs use it, and is kept in step by drift correction. If an ASIO driver resets itself (its buffer or clock changed in its own control panel), Faider opens it again as it is now; if it won't open, the built-in clock carries on and the driver is tried again every 10 seconds. Changes apply at the next start; **Restart now** applies them at once. If the chosen clock can't start, Faider falls back to the default device, then the built-in clock, and says so. If the master device is unplugged, another playback device at the same rate stands in (Windows' default first), and the master output plays there; with none, the built-in clock takes over. When the master is back, it takes the clock back. On the built-in clock, a playback device plugged in later takes over from it. The event log says each time the clock moves. A source or output whose device isn't connected yet (a VR headset before SteamVR starts, an app not yet running) opens by itself when it appears; with Devices > **Auto** on, one whose device stays gone for 30 seconds is deleted instead (VR headsets excepted). Faider tries it again after 2, 4, 8 and 16 seconds, then every 30 seconds, and at once when Windows reports a device change. The event log says why it failed, and when a try was slow. Menus list connected devices only. The top of the page shows the clock running now, its sample rate, its block and how long a block lasts. **Streams** shows each open stream's drift correction, its dropouts (underruns, overruns and resyncs together) and its state.

### Devices

For each device: volume, mute, Windows' default roles (console, multimedia, communications), format (sample rate, bit depth) and on/off. Each change is read back after it's made, so the page shows what Windows actually did.

**Auto** (top right, on by default, saved with the mix) removes strips whose device has gone. A device plugged in is never given a strip or connected by itself. When a device a source or output uses has been unplugged or missing for 30 seconds (Settings > Advanced), that strip is deleted, with the channel a missing source fed, and the event log and a notice say so. A device switched off on purpose isn't missing, and neither is a VR headset (Valve Index, Quest, Vive, Pimax and others, by name). A headset is there only while SteamVR or its own app runs, so its strip stays and opens again when the headset is back. **Undo** brings a deleted strip back.

**Sync** keeps a device at the clock's sample rate (shown at the top of the page), so Windows doesn't convert its rate on the way in or out. **Sync all** does it for every device. Faider sets the rate when you switch it on, and sets it again whenever the device reconnects or something else changes it. It keeps the device's bit depth and channels where it can. A device that doesn't offer the clock's rate shows its Sync in red, with the reason when you point at it, and the event log says so once. The choice is saved with the mix. Changing a device's rate restarts its sound for a moment, and Faider reopens its stream at the new rate.

**The event log** writes every device change, as the original Faider did: `added: USB Mic`, `removed: USB Mic`, `Speakers: active -> unplugged` (states: active, disabled, unplugged), `Windows default playback: Speakers`. A device connected or gone also shows a notice. Each strip says which device it opened, by name, and adding or removing a plugin is written too (`Voice: inserted Gate`). The log's latest lines show live along the bottom of this page.

## Setup guides

Step by step, for the tools Faider works with. Tick steps as you go; your progress stays in this browser.

### OBS: your mix into OBS

1. Install VB-CABLE from [vb-audio.com/Cable](https://vb-audio.com/Cable/), then restart. It adds *CABLE Input* (a playback device) and *CABLE Output* (a recording device).
2. In Faider, Settings > Audio > VB-CABLE: 48000 Hz, **Apply** (Windows asks an administrator to approve). In OBS: Settings > Audio > Sample Rate 48 kHz.
3. **+ Mix** > *CABLE Input (VB-Audio Virtual Cable)*; rename it "Stream".
4. Press Stream's node on each input the stream should hear.
5. In OBS: Sources > **+** > **Audio Input Capture**, device *CABLE Output (VB-Audio Virtual Cable)*.
6. In OBS: Settings > Audio > Global Audio Devices: **Desktop Audio** and **Mic/Auxiliary Audio** to *Disabled*, so nothing plays twice.
7. Speak and play something: the Stream strip's meter in Faider and the source's meter in OBS both move.

### Discord

1. With Discord running: **+ Input** > **An app** > *Discord*.
2. For your voice: a mix in Faider on a virtual cable's input, with its node on Voice pressed.
3. In Discord: User Settings > Voice & Video > **Input Device**: that cable's output.
4. If Faider already cleans your voice, turn Discord's own noise suppression and automatic gain off.

### A MIDI controller

1. Plug the controller in and open Settings > MIDI. Each input has a switch: Faider listens to those switched on (red: another program has it). **Refresh** looks for inputs plugged in since.
2. Choose a strip and what to drive: Fader, Pan, Mute, Plugin in/out, Parameter, Solo, Record, or **Mix level** (then the mix). **Scene** recalls a scene; **Tape: play, pause** and **Tape: next** work a tape. For **Pad**, choose a Pads source and a pad: a note plays it at the note's velocity, and its release lets a Hold pad go.
3. **Learn**, then move the knob, fader or pad. The mapping appears in the list. **Cancel** (the same button), Esc or leaving the page stops learning.
4. Repeat for each control. A control drives one thing and a thing has one control, so learning again replaces the old mapping. Mappings are kept with the mix.

The last control moved is shown above the list, and a mapping's row lights while its control moves. **Clear all** removes every mapping.

**MIDI map** (on the page, in Find, or **Ctrl+L** on the desk) maps on the desk itself: every fader, pan and mute is outlined, amber with its control's name when it has one. Click one and move a control; click it again or press Esc to cancel. Right-click one for **Learn** or **Clear**. Esc (or Ctrl+L) when nothing is being learnt ends it.

### Faider in a DAW

Each built-in plugin also works in other programs, in stereo: `Faider.clap`, `Faider.vst3` and `Faider.lv2`, installed in each format's standard folder. Rescan plugins in your DAW and look for *Faider*. Parameters, latency and state work as in Faider.

## Extensions

An extension is a plugin written for Faider by someone else: a plain C library built against `sdk/include/faider/modifier.h`, which is MIT-licensed, so an extension can use any licence. Put it in `%APPDATA%\Faider-next\Extensions`; Faider checks it in a separate process before loading it, then it appears in the Plugins list. How to write one: [SDK.md](https://github.com/whitedragonman/faider/blob/main/docs/SDK.md).

## Files

| Where | What |
|---|---|
| `%APPDATA%\Faider-next\session.json` | The mix, saved within a second of each change |
| `%APPDATA%\Faider-next\history` | The last 60 versions of the mix (Settings > Advanced), named by time; copy one over `session.json` (with Faider closed) to go back |
| `%APPDATA%\Faider-next\logs` | What happened, a file a day (the last 14; Settings > Advanced) |
| `%APPDATA%\Faider-next\crashes` | A crash report if Faider closes unexpectedly |
| `%APPDATA%\Faider-next\settings.json` | The console's own settings |
| `%APPDATA%\Faider-next\plugins.json` | The plugins found |
| `%APPDATA%\Faider-next\presets` | Your presets |
| `%APPDATA%\Faider-next\Extensions` | Extensions |
| `Music\Faider` | Recordings, unless Settings > Recording has another folder |

## Problems

### No sound reaches OBS

Check a mix in Faider has *CABLE Input* as its **Device** and its meter moves, OBS's source is *CABLE Output*, and both run at 48 kHz.

### Sound plays twice on the stream

OBS is also capturing directly. In OBS: Settings > Audio > Global Audio Devices: Desktop Audio and Mic/Auxiliary Audio to Disabled.

### Crackles

Settings > Audio > Streams shows which stream has dropouts. Make the device you listen on the clock, so its output plays in the clock's own buffer. **Boost** (Settings > General) helps some PCs. With an ASIO interface, choose your interface's ASIO driver as the clock: its own inputs and outputs then skip Windows audio; otherwise try a larger ASIO buffer.

### The audio started on the built-in clock

The chosen device couldn't start; the status line says why. Check Settings > Audio.

### A plugin is missing

Scan again in Settings > Plugins, or drop its file onto a strip. "Scanner missing" means `faider-scan.exe` isn't beside Faider Console: reinstall.

### A hotkey shows In use

Another app owns that combination. Choose another, or close that app.

### A strip disappeared

With Settings > Devices > **Auto** on, a strip whose device was unplugged or missing for 30 seconds is deleted (a VR headset's never is); the event log says which and when. **Undo** brings it back while Faider is still open; after that, `%APPDATA%\Faider-next\history` holds the last 60 versions of the mix (close Faider, then copy one over `session.json`). To keep strips for devices that come and go, switch **Auto** off.

### Something went wrong earlier

The day's file in `%APPDATA%\Faider-next\logs` says what happened and when. After "Crashed last time", send the file from `crashes` with what you were doing.
