# Faider: Manual

**Version {version} · Windows 10 and 11, 64-bit**

Faider routes and mixes the sound on a Windows PC: microphones, apps, files and pads in; headsets, speakers, streams and recordings out. Everything in between is one routing graph you can see on the desk, change while it plays, and control with MIDI and hotkeys.

## Getting started

### Install and start

1. Download `Faider-next-<version>-Setup.exe` from [Releases](https://github.com/whitedragonman/faider/releases) and run it. The installer isn't signed: if Windows holds it back, press **More info**, then **Run anyway**.
2. Choose to install for all users (Program Files; Windows asks an administrator) or only for yourself. **Boost** (Settings > General) needs all users.
3. It installs Faider Console and Faider's built-in plugins as CLAP, VST3 and LV2 for other programs. **Custom installation** lets you leave any of the plugin formats out.
4. Start **Faider Console**. The audio runs on Windows' default playback device; change it in Settings > Audio.
5. The desk starts empty. The first time, this page opens in your browser a few seconds later. Add your devices as below.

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

## The desk

One page, two groups: **Inputs** on the left, **Mixes** on the right. The sound goes down each input, then along the lines into the mixes.

![The desk: a microphone and three apps as inputs, and the Stream and Headset mixes](images/desk.webp)

1. **Simple** and **Pro**: how much of each strip shows ([Simple and Pro](#simple-and-pro))
2. **Scenes**: a key each; **+** after them saves a new one ([Scenes and recording](#scenes-and-recording))
3. **Mic live** or **Mic off**: whether a microphone can be heard. Press it to mute or unmute them all
4. **Undo** and **Redo**
5. **Find**: any setting, scene or strip
6. **Tools**: Settings and its pages, the mini mixer, the overlay, MIDI map, Record all, this manual
7. **+ Input** adds a microphone, program, file player or empty input
8. **+ Mix** adds a playback device, an empty mix or a combinator
9. An input's strip
10. A mix's strip
11. The plugins of the strip you pressed last ([Plugins](#plugins))
12. The status line: what runs the audio, or the last message; an error is red

### An input's strip

![An input's strip: Music, from Spotify](images/strip-input.webp)

1. **Name**, on the strip's colour. Press it to show the strip's plugins along the bottom
2. **Source**: the microphone, program or file it takes its sound from. Press it to choose another
3. **Plugins**: what's done to the sound, in order. A plugin's square switches it in or out. The list shows when the window is tall enough
4. **Pan**
5. **Fader**, −96 dB (silence) to +12 dB
6. **Meter**
7. **M** mutes
8. **S** solos
9. **R** records
10. **Mixes**: where it goes, a node on each mix's line

### A mix's strip

![A mix's strip: Stream, playing to OBS](images/strip-mix.webp)

1. **Name**. Press it to show the mix's plugins along the bottom
2. **Device**: what it plays on. Press it to choose
3. **Fader**, with pan, meter, **M**, **S** and **R** as on an input
4. **Loudness** (LUFS, the last three seconds), on a mix that plays to an output
5. **Inputs**: what feeds it, by name, where its line ends. Press it to tick them

### Moving and setting

Press the level in dB to type one. Double-click a fader for 0 dB, a pan for the middle. Drag a strip sideways to move it. Hover over it to see its node number.

### What + Input and + Mix list

| **+ Input** | What you get |
|---|---|
| **Microphone** | Windows' default recording device, whichever that is |
| **Pads**, **Tape** | Players for sound files ([Sources](#sources)) |
| A device by name | A recording device, or what a playback device is playing |
| **An app** | One program's sound: the programs playing now, or **Other...** to type a program's file name, such as `Spotify.exe` |
| **Empty stereo input**, **Empty mono input** | A strip with no source yet |

| **+ Mix** | What you get |
|---|---|
| **Master** | The device the audio runs on (Settings > Audio) |
| A device by name | Any playback device |
| **Empty stereo mix**, **Empty mono mix** | A mix with no device yet |
| **Combinator** | A mix split into parallel paths ([Combinators](#combinators)) |

### Routes

Each mix has a line in its colour. It runs straight along the foot of the strips and into the mix. Each input has a **node** on it: **filled**, the input goes to that mix; **hollow**, it doesn't. Press the node, or the mix's name beside it, to change that. An input can go to as many mixes as you like.

**A level for each mix.** Drag a node or its mix's name up or down to set how loud that input is in that mix alone, or right-click it for a list of levels, from +6 dB to silence. The level shows beside the name when it isn't 0 dB, and the node is drawn smaller the lower it is. Scenes and undo keep it.

A mix can go into another mix. It has a node on the line of each mix to its right, named with an arrow (**→ Speakers**); for any other, press its **Device** and tick it.

**Send to** on a strip's menu lists every place it can go. A route that would make a loop is refused, and the status line says why.

**Without a fader.** An input can go straight to its mixes with only a meter. **+ Fader** gives it a fader, pan, keys and plugins; it still goes to the same mixes.

**A mix and its device** are one strip while nothing else plays to that device. **Separate device strip** in the mix's **Device** menu gives the device a strip of its own, with its own fader. A device that several mixes play to always has one, among the mixes.

Other pages and messages use the names underneath: an input's source feeds a **channel**; a mix is a **bus**, an **output**, or a bus with the output it plays to.

### Solo

While any strip is soloed, the other channels and buses are cut, except those that feed or are fed by a soloed one, so a soloed bus still hears its inputs. Outputs are never cut, and have no **S**. Solo isn't kept with the mix.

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
| Add path | Combinators: one more parallel path |
| Duck under | This strip goes down while the chosen one sounds, and comes back when it stops; its fader doesn't move. It starts at −12 dB. Under the list, how far: −6, −12, −18 or −24 dB. **Settings...** has the numbers below |
| Preset | The strip's plugins from a preset, or saved as one. **Delete preset** has your own |
| Headphone EQ | Outputs: a correction file for your headphones (see Built in) |
| Instant replay | Keeps the last while of this strip (see Scenes and recording) |
| Reset loudness | Outputs: integrated loudness starts again |
| In mini mixer | Shows this strip in the mini mixer |
| Switch off / on | Off: its plugins stop (no CPU) and it's silent, drawn dim |
| Space after | A gap after this strip on the desk |
| Open... | A Pads or Tape source: its window |
| Remove | Takes it out, with its routes. An input takes its source with it, unless that feeds something else; a mix takes the device that's part of its strip |

![Duck under, Settings: how far, from what level, and how fast](images/duck.webp)

| Duck under > Settings... | What | Range | As it comes |
|---|---|---|---|
| Amount | How far down | −60 to 0 dB | −12 dB |
| Threshold | How loud the other strip must be | −60 to 0 dB | −40 dB |
| Attack | How long it takes to go down | 0 to 2 s | 0 s |
| Hold | How long it stays down after | 0 to 5 s | 0.3 s |
| Release | How long it takes to come back | 0 to 10 s | 1 s |

### Undo

**Ctrl+Z** undoes; **Ctrl+Y** or **Ctrl+Shift+Z** redoes (Settings > Hotkeys has other keys for these, Find and MIDI map). Quick moves of one control count as one step. Not undone: scene recalls, recordings, players, device changes, and MIDI settings.

### Find

**Ctrl+K** (or the magnifier at the top right) opens a box at the top of the desk. Type a few words and press **Enter**: a settings page by what's on it ("sample rate", "push to talk", "midi"), a scene by name, muting, soloing or switching off a strip by its name, Simple or Pro, undo and redo. **Up** and **Down** choose; **Esc** closes it.

![Find, with a strip's name typed](images/find.webp)

## Simple and Pro

The switch at the top left. **Pro** is the whole desk, and how Faider starts the first time. **Simple** keeps the same strips with less on each. Faider remembers the mode.

![Simple: each strip On or Off, its volume, and the mixes it goes to](images/simple.webp)

1. **Simple** and **Pro**
2. **On** or **Off**: the strip on or muted
3. **Volume**: the fader, as a percentage of its travel
4. **Mixes**: the nodes, as in Pro
5. **Mic live** or **Mic off**, as in Pro

Source, Inputs and Device are as in Pro too. Plugins, pan, solo, recording and adding are in Pro.

**Mic live / Mic off**, at the top right in both once a strip has a microphone, says whether any microphone can be heard: unmuted, and on all the way to an output. Press it to mute every microphone channel, and again to unmute them.

## Sources

| Source | What |
|---|---|
| Microphone | Windows' default recording device, or a chosen one |
| A device | Any recording device, or any playback device's loopback |
| An app | One program's sound alone, such as Spotify or Discord. **+ Input** > **An app** lists the apps playing now, by name; one that isn't running yet can be typed in. |
| Pads | 64 pads, each with a sound file, played from the desk, a hotkey or MIDI |
| Tape | A gapless playlist of any files Windows can play |

Pads and Tape open their controls with **Open...** in their strip's **Source**, each in a window of its own: it stays open beside a game or OBS, opens where it was last, and closes when the source is removed. Both play WAV, MP3, M4A, AAC, FLAC, WMA and OGG files that Windows can read.

### Pads

Click a pad to play it; right-click it for **Load a file...** and **Stop**. The keys **A** to **D** at the top right show 16 pads each. The pad last clicked shows beside the grid:

![The Pads window, with six sounds loaded](images/pads.webp)

1. A pad: its number and its file
2. **Mode**
3. **Choke**
4. **Level**
5. **Start**
6. **End**
7. **Fade in**
8. **Fade out**
9. **Hotkey**
10. **From replay**

| Setting | What | As it comes |
|---|---|---|
| Mode | **One-shot** plays to the end (again: from the start); **Hold** plays while held; **Loop** starts on one press and stops on the next | One-shot |
| Choke | Off, or group 1-8: pads in one group stop each other | Off |
| Level | −60 to +12 dB | 0 dB |
| Start, End | The part of the file it plays | The whole file |
| Fade in, Fade out | 0-5 s. The fade out is also used when the pad is stopped | 0 s |
| Hotkey | Click, then press the keys (Ctrl, Alt or an F key); **Esc** cancels | None |
| From replay | What instant replay has kept becomes the pad's sound (a WAV in the recording folder) | |

### Tape

![The Tape window: a cassette deck with its playlist](images/tape.webp)

1. **Add files** (eject)
2. **Play**: runs the tape up to speed
3. **Pause**: slows it to a stop
4. **Next**
5. **Clear** empties the playlist
6. **Start time**: 0 (at once) to 10 seconds; 0.6 as it comes
7. **Stop time**: 0 to 10 seconds; 0.8 as it comes
8. **Loop**: the playlist starts again at its end; off as it comes

The pitch rises and falls with the tape's speed. The track playing is on the cassette's label, the counter shows how far into the track it is, and the playlist is on the card below. The settings are kept with the mix, for each tape.

On the card, double-click a track to play it; right-click it for **Play**, **Move up**, **Move down** and **Remove**. The mouse wheel goes through a long playlist.

### Combinators

**+ Mix** > **Combinator** makes a mix split into parallel paths (two to start): each path is a bus of its own with its own plugins, and the paths are summed at the combinator's fader. Route a strip into one path or several. **Add path** on the combinator's menu adds another. Paths with different latency are lined up where they meet.

## Plugins

One strip's plugins are always shown along the bottom, a card each, in the order the sound goes through them. Press another strip to show its own. Nothing else on the desk moves.

The strips list their plugins too, when the window is tall enough.

Each card has a switch, a menu (**Preset**, **Reset**, **Move left**, **Move right**, **Remove**), its controls, its level, and a graph: an EQ's or filter's curve, a gate's or compressor's input against output, or for the others the level over the last few seconds. The arrow at a card's right edge shows the rest of its controls.

**+** after the last card opens the Plugins list. Click a plugin to add it to this strip, or drag it onto any strip.

![The Voice strip's plugins: noise reduction, gate, compressor, EQ and limiter](images/plugins.webp)

1. **Preset**: for the whole strip. The menu under it is the strip's **Key** ([Presets, keys and latency](#presets-keys-and-latency))
2. The switch: the plugin in or out
3. A control. Drag it, or type its value; double-click it to put it back as it came
4. **+** adds a plugin

### The Plugins list

**+** opens it beside the desk, under **Add plugin...**

![The Plugins list beside the desk](images/plugin-list.webp)

1. **Search...** finds a plugin by its name
2. **Scan** looks for plugins on this computer (Settings > Plugins)
3. **Close**

### Built in

Every control of each is under [Plugin controls](#plugin-controls).

| Plugin | What |
|---|---|
| Trim | Input gain, a delay (to line up a camera or a second microphone), polarity, mid/side decoding, and which side of a stereo source is used |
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

A new output starts with **Bus compressor** and **EQ** (out until you switch them in), **Width** and a **Limiter** at −1 dB. A new input starts with no plugins.

**Headphone EQ...** on an output's menu takes a `ParametricEQ.txt` for your headphones from [AutoEq](https://github.com/jaakkopasanen/AutoEq) (MIT licence; files at autoeq.app) and puts its preamp and filters into the output's **Headphone EQ**, before the limiter. Choosing another file replaces them.

### Presets, keys and latency

**Presets.** The **Preset** menu beside the plugins (also on the strip's menu) sets one of three starting chains, **BROADCAST**, **CALLS** or **CLEAN**, or one of your own. They replace the plugins on the strip. **Save preset...** keeps the strip's plugins with all their settings; a name used before is replaced. A card's menu has the same for that plugin alone, and **Reset** puts its settings back as they came. **Delete preset** removes one of yours. Your presets are files in `%APPDATA%\Faider-next\presets`.

| Chain | Its plugins, in order |
|---|---|
| **BROADCAST** | Trim, Drive (switched out), Filters, Noise reduction (switched out), Gate, Compressor, EQ, De-esser, Auto-level (switched out), Limiter |
| **CALLS** | Trim, Drive (switched out), Filters, Noise reduction (switched out), Gate, Compressor, EQ, De-esser, Auto-level (switched out), Limiter |
| **CLEAN** | Trim, Drive (switched out), Filters, Noise reduction (switched out), Gate (switched out), Compressor, EQ, De-esser, Auto-level (switched out), Limiter |

**Keys.** A gate or compressor can listen to another node through its key (strip menu > Sidechain, or the menu under **Preset** beside the plugins; **No key** clears it). For music that simply dips while you talk, use strip menu > Duck under instead.

**Latency.** Plugins that delay the sound, such as a look-ahead limiter or a plugin, are compensated on every path, so routes that meet again stay in time.

## Your own plugins

Besides its built-in ones, Faider hosts CLAP, VST3 and LV2 plugins.

- **Scan:** Settings > Plugins > **Scan for plugins** looks in each format's standard folders, below. Each plugin is checked in a separate process, so one that crashes is listed as failed and doesn't take Faider with it.
- **Drag and drop:** drop a `.vst3`, `.clap` or `.lv2` file from Explorer onto a strip. That's the way for a plugin kept anywhere else.
- **Its controls:** every plugin's controls are listed on its card like a built-in's, the ones it offers for automation (not its hidden ones).
- **Its own window:** a plugin with its own editor has a **Window** button on its card. Along the window's top: the strip it's on (in the strip's colour), its place in the strip (**3 of 5**), its name, **In** and the level after it; the title bar says the same. It stays open while you move the plugin, change the strip's other plugins, or undo and redo, and follows the plugin when it resizes itself. Changes made in Faider (its controls, MIDI, a scene) show in the window as they happen. It closes when the plugin or its strip is removed.
- **Its settings are kept:** adding, removing or moving a plugin leaves the others exactly as they were, a plugin's preset, loaded file and hidden settings too. They're saved with the mix.
- **Checked first:** a scan also starts each plugin, runs silence through it and closes it, in a separate process. One that crashes, hangs or won't start is listed as failed, by name, instead of reaching the mix; the others in the same file are kept.
- **Kept tidy:** a plugin whose file has gone, or that won't load, is left out at start. A mix that used it still opens without it, and says which it left out.

| Format | Folders scanned |
|---|---|
| CLAP | `C:\Program Files\Common Files\CLAP` and `%LOCALAPPDATA%\Programs\Common\CLAP` |
| VST3 | `C:\Program Files\Common Files\VST3` and `%LOCALAPPDATA%\Programs\Common\VST3` |
| LV2 | `C:\Program Files\Common Files\LV2` and `%APPDATA%\LV2` |

## Scenes and recording

### Scenes

Scenes keep faders, mutes, plugins in or out, and parameters. Each is a key at the top of the desk: press it to bring the scene back. The outlined key is the scene last recalled or saved. **+** after them saves a new one. Right-click a key for **Recall**, **Save** (over it), **Delete scene**, and how scenes come back: **At once** (as it comes), a glide of 1, 3 or 5 seconds, or **Other...** for up to 60. Scenes recalled by a hotkey, MIDI, Find or the overlay glide as long. Switches change at once; the rest glides. Scenes that don't fit are behind the arrow.

### Recording strips

A strip's **R** writes its sound, after the fader, to a 32-bit float WAV in `Music\Faider`, named after the strip and the time. Settings > Recording has another folder or another way to name them, such as a folder for each day; **Other...** takes a pattern of your own from `{strip}`, `{date}`, `{time}` and `\` for a folder. A recording never replaces a file that's there: it gets a number after its name. Any number of strips can record at once; **Record all** in Tools or Find (Ctrl+K) records every channel, bus and output, and **Stop all recordings** stops them.

**Recording format** in Settings > Recording: WAV, FLAC, AIFF or OGG Vorbis, or with ffmpeg MP3, AAC (M4A), Opus or ALAC (M4A). Faider records WAV, then converts the file when the recording stops and removes the WAV. If that fails, the WAV is kept and a notice says why. ffmpeg isn't included: install it (for example `winget install ffmpeg`), then Faider finds it on the PATH, or use **Pick...** to choose `ffmpeg.exe`.

### Instant replay

On a strip's menu, **Instant replay** keeps the last 30 s, 1, 2, 5 or 10 minutes of that strip, or **Other...** for 5 to 600 seconds (one strip at a time), without writing anything until you ask. **Save instant replay** (on the same menu, in Find, or a hotkey) writes it to the recording folder in the recording format. A recording can run on the same strip at the same time. Only the last while is kept, in memory: until it's saved, closing Faider loses it.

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

Click the tray icon for the mini mixer (or, in Settings > Advanced, for Faider's window or the overlay); its menu has Open, Mini mixer, Overlay and Quit. The mini mixer has a fader, meter and mute for each strip ticked *In mini mixer* (the outputs if none).

![The mini mixer with four strips](images/mini-mixer.webp)

1. **Open** brings up Faider's window
2. **Pin** keeps the mini mixer on top; off as it comes
3. A strip's fader
4. Its meter
5. **Mute**

### Overlay

The overlay stays on top of games without taking the keyboard. Faider runs with your ordinary user rights so the overlay can reach games: started as administrator, it starts itself again without (unless started with `--allow-admin`). Steps that need an administrator ask Windows themselves. Each mic channel shows **LIVE** or **MUTED** with a talk light and level; the first four scenes are keys. Its width, opacity, number of scenes and what counts as talking are in Settings > Advanced. Drag it where you want it; it reopens there.

![The overlay: the mic channel live, and a scene key](images/overlay.webp)

### Talking while muted

If a muted channel fed by a microphone hears you for half a second, the event log says so and a notice comes from the tray, so you see it even with a game in front. It says so at most once every 15 seconds. How loud, how long and how often are in Settings > Advanced. Switch it off in **Settings > General**.

## Settings

**Tools** (the sliders at the top right) > **Settings...**: one window, a page each, in groups. Tools also opens Audio, Recording, Devices, Plugins, Hotkeys, MIDI and Appearance directly.

![Settings: the pages in groups, and the General page](images/settings.webp)

1. **Find**: finds a page by what's on it
2. The pages, in three groups: Sound, Control and Faider

### Audio

![Settings: Audio, with an ASIO interface as the clock](images/settings-audio.webp)

1. **Clock**: the device whose timing everything follows
2. **Buffer**: an ASIO driver's buffer, in samples. The built-in clock has **Rate** and **Block** here
3. **Control panel**: the ASIO driver's own
4. **Streams**: every open stream and its health
5. **VB-CABLE**: the cable's rate and its largest latency
6. **Apply** sets them; Windows asks an administrator to approve

| Setting | Choices | As it comes |
|---|---|---|
| Clock | **Default device**, a playback device, an ASIO driver, or **Built-in clock** | Default device |
| Use its ASIO driver | On or off; shown for the default device | On |
| Buffer | What the driver offers | The driver's own |
| Rate (built-in clock) | 44100, 48000, 88200, 96000, 176400 or 192000 Hz | 48000 Hz |
| Block (built-in clock) | 32, 64, 128, 256, 480, 512, 1024 or 2048 samples | 480 |

**What the clock is.** **Default device** uses the ASIO driver of the hardware Windows plays through when there is one (a Focusrite's, say), else that device; untick **Use its ASIO driver** to always use the device. The clock's own hardware is never opened twice: under ASIO, its Windows devices ("Analogue 1 + 2", "Speakers") are its ASIO channels, and on a playback device, an output to that device plays in the clock's own buffer. Every other device opens once, however many channels and outputs use it, and is kept in step by drift correction.

**ASIO.** If an ASIO driver resets itself (its buffer or clock changed in its own control panel), Faider opens it again as it is now; if it won't open, the built-in clock carries on and the driver is tried again every 10 seconds.

**Changing it.** Changes apply at the next start; **Restart now** applies them at once. If the chosen clock can't start, Faider falls back to the default device, then the built-in clock, and says so.

**The master device unplugged.** If the master device is unplugged, another playback device at the same rate stands in (Windows' default first), and the master output plays there; with none, the built-in clock takes over. When the master is back, it takes the clock back. On the built-in clock, a playback device plugged in later takes over from it. The event log says each time the clock moves.

**A device that isn't there yet.** A source or output whose device isn't connected yet (a VR headset before SteamVR starts, an app not yet running) opens by itself when it appears; with Devices > **Auto** on, one whose device stays gone for 30 seconds is deleted instead (VR headsets excepted). Faider tries it again after 2, 4, 8 and 16 seconds, then every 30 seconds, and at once when Windows reports a device change. The event log says why it failed, and when a try was slow. Menus list connected devices only.

**Reading the page.** The top of the page shows the clock running now, its sample rate, its block and how long a block lasts. **Streams** shows each open stream's drift correction, its dropouts (underruns, overruns and resyncs together) and its state.

### Recording

![Settings: Recording](images/settings-recording.webp)

1. **Folder**: where recordings go. **Pick...** chooses another, **Open folder** shows it
2. **File name**: how they're named. **Other...** takes a pattern of your own
3. **Recording format**
4. **FFmpeg**: the `ffmpeg.exe` used. **Pick...** chooses one, **Use PATH** goes back to the one Windows finds

| Setting | Choices | As it comes |
|---|---|---|
| Folder | Any folder | `Music\Faider` |
| File name | Strip, date, time; date, time, strip; a folder for each day; a folder for each strip; **Other...** | Strip, date, time |
| Recording format | WAV (32-bit float), FLAC (24-bit), AIFF (24-bit), OGG Vorbis (192k); with ffmpeg MP3 (320k), AAC (256k, M4A), Opus (192k), ALAC (M4A) | WAV (32-bit float) |

### Devices

![Settings: Devices, playback devices first](images/settings-devices.webp)

1. **Auto**: strips whose device has gone are removed; on as it comes
2. **Sync all**: every device at the clock's rate; off as it comes. The clock's rate is beside it
3. **On**: the device on or off in Windows
4. **Mute**
5. **Make default**: Windows plays (or records) through it: the default for console, multimedia and communications at once. It says **Default** on the one that is
6. **Sync**: this device at the clock's rate; off as it comes
7. **Log**: the event log's latest lines

For each device: volume, mute, Windows' default, format (sample rate, bit depth) and on/off. Connected devices are listed, and those switched off. Each change is read back after it's made, so the page shows what Windows actually did.

**Auto** (top right, on by default, saved with the mix) removes strips whose device has gone. A device plugged in is never given a strip or connected by itself. When a device a source or output uses has been unplugged or missing for 30 seconds (Settings > Advanced), that strip is deleted, with the channel a missing source fed, and the event log and a notice say so. A device switched off on purpose isn't missing, and neither is a VR headset (Valve Index, Quest, Vive, Pimax and others, by name). A headset is there only while SteamVR or its own app runs, so its strip stays and opens again when the headset is back. **Undo** brings a deleted strip back.

**Sync** keeps a device at the clock's sample rate (shown at the top of the page), so Windows doesn't convert its rate on the way in or out. **Sync all** does it for every device. Faider sets the rate when you switch it on, and sets it again whenever the device reconnects or something else changes it. It keeps the device's bit depth and channels where it can. A device that doesn't offer the clock's rate shows its Sync in red, with the reason when you point at it, and the event log says so once. The choice is saved with the mix. Changing a device's rate restarts its sound for a moment, and Faider reopens its stream at the new rate.

**The event log** writes every device change, as the original Faider did: `added: USB Mic`, `removed: USB Mic`, `Speakers: active -> unplugged` (states: active, disabled, unplugged), `Windows default playback: Speakers`. A device connected or gone also shows a notice. Each strip says which device it opened, by name, and adding or removing a plugin is written too (`Voice: inserted Gate`).

### Check

![Settings: Check, with everything in order](images/settings-preflight.webp)

1. **Run** checks again
2. **At start**: checks a few seconds after each start, and opens this page only if something's wrong; on as it comes

| It checks | The fix it offers |
|---|---|
| VB-CABLE is installed | **Get VB-CABLE** opens its page |
| An output plays into the cable | **Manual** |
| Nothing is muted or off between your microphones and the cable | **Unmute** |
| Windows' defaults aren't the cable | **Set my defaults** |
| Nothing is soloed | **Clear solos** |
| Every output is on | **Turn on** |
| Windows audio is still boosted, if you asked for it | **Boost** opens General |

### Hotkeys page

![Settings: Hotkeys, with four system-wide keys and Faider's own](images/settings-hotkeys.webp)

1. **Add hotkey**
2. A key. Press it, then the new combination
3. **Remove** takes the row away
4. **In Faider**: the console's own keys

There are none as it comes. What each can do is under [Hotkeys](#hotkeys).

### MIDI

![Settings: MIDI, with three mappings](images/settings-midi.webp)

1. The inputs on this computer, a switch each; all on as they come. Red: another program has it
2. **Refresh** looks for inputs plugged in since
3. What to drive, then the strip (and plugin, parameter, mix or pad)
4. **Learn**, then move a control
5. **Clear all** removes every mapping, after asking
6. **MIDI map** maps on the desk itself

Step by step: [A MIDI controller](#a-midi-controller).

### General

![Settings: General](images/settings-general.webp)

1. **Language**: English and 12 others. **Restart now** applies it
2. **Settings file**: where it is. **Open folder** shows it
3. **Warn when talking while muted**
4. **Tips**: a short tip on each page the first time it opens. **Show again** shows them once more
5. **Notices**: which short messages show in the window's corner. The event log has everything either way
6. **Start with Windows**: **In the tray**, for your account only
7. **Windows audio**: see below
8. **Updates**: with **Check for updates** on, Faider asks GitHub at most once a day, a few seconds after it starts, whether there's a newer release (nothing is sent but the request). A newer one shows a notice and **Download** here. **Check now** asks at once
9. **Problem report**: **Save report...** zips the last three days' event logs, the last crash report, the settings and the versions of Faider, Windows and the processor (not your mix) to send with a problem

| Setting | As it comes |
|---|---|
| Language | Windows' language if Faider has it, else English |
| Warn when talking while muted | On |
| Tips | On |
| Notices: Devices, Clipping, Scenes, Undo and redo | All on |
| Start with Windows | Off |
| Pin to one core | Off |
| Check for updates | On |

**Windows audio.** **Boost** raises Windows' audio engine (audiodg.exe) from Normal to High priority, which helps some PCs that crackle on Windows devices and captured apps (ASIO goes around it). Windows asks first. It needs Faider installed for all users (Program Files). It lasts until Windows restarts its audio; Faider says when that happens, and Check offers it again. **Back to normal** undoes it. **Pin to one core** makes the next Boost also hold audiodg to the last core.

### Appearance

![Settings: Appearance](images/settings-appearance.webp)

1. **Theme**: from the next start; **Restart now** applies it
2. **Zoom**
3. **Strip width**: Auto fits the window
4. **Plugin panel**: its height
5. **Strips show**: untick a part to leave it off every strip. A solo or recording that's on keeps its key until it's off

| Setting | Choices | As it comes |
|---|---|---|
| Theme | Dark, Midnight, Graphite, High contrast | Dark |
| Zoom | 75, 90, 100, 110, 125, 150, 175 or 200% | 100% |
| Strip width | Auto, Narrow, Medium, Wide | Auto |
| Plugin panel | Auto, Small, Medium, Large | Auto |
| Strips show | Plugins, Pan, Solo, Record, Loudness | All |

![The Dark theme](images/theme-dark.webp)
![The Midnight theme](images/theme-midnight.webp)
![The Graphite theme](images/theme-graphite.webp)
![The High contrast theme](images/theme-contrast.webp)

### Plugins page

![Settings: Plugins, before the first scan](images/settings-plugins.webp)

1. **Scan for plugins** looks in the standard folders

The list has every plugin found, with its maker and format, and in red those that failed, with why. More: [Your own plugins](#your-own-plugins).

### Advanced

![Settings: Advanced](images/settings-advanced.webp)

1. **Close button**
2. **Tray icon**
3. **Defaults** puts everything on this page back

A slider each: type in the box for an exact number, double-click the slider for the usual one.

| Group | Setting | What | Range | As it comes |
|---|---|---|---|---|
| Window | Close button | What the window's close button does | **To the tray** or **Quit** | To the tray |
| Window | Tray icon | What a click on the tray icon opens | **Mini mixer**, **Open** (Faider's window) or **Overlay** | Mini mixer |
| Meters | Yellow from | Where the meters turn yellow | −40 to −1 dB | −18 dB |
| Meters | Red from | Where they turn red | −20 to 0 dB | −6 dB |
| Meters | Peak hold | How long a peak's line stays | 0 to 10 s | 1.5 s |
| Warnings | Talking from | The level that counts as talking | −60 to −10 dB | −30 dB |
| Warnings | Muted talk after | How long you talk while muted before it's said | 0.1 to 5 s | 0.5 s |
| Warnings | Again after | How soon it can be said again | 5 to 300 s | 15 s |
| Warnings | Clipping again after | How soon the same strip's clipping is said again | 1 to 60 s | 5 s |
| Notices | Shown for | How long a notice shows | 1 to 30 s | 4 s |
| Notices | At most | How many show at once | 1 to 8 | 4 |
| Scenes | Glide | How long a scene takes to come back (0: at once) | 0 to 60 s | 0 s |
| Devices | Removed after | How long a device is gone before **Auto** removes its strip | 5 to 600 s | 30 s |
| Overlay | Width | The overlay's width | 160 to 600 px | 240 px |
| Overlay | Opacity | How solid it is | 20 to 100 % | 88 % |
| Overlay | Scenes | How many scenes are keys on it | 0 to 8 | 4 |
| Overlay | Talking from | The level that lights its talk light | −60 to −10 dB | −40 dB |
| Mini mixer | Strip width | A strip's width in the mini mixer | 60 to 160 px | 72 px |
| Mini mixer | Height | The mini mixer's height | 220 to 800 px | 320 px |
| Files | Mix versions kept | How many earlier versions of the mix are kept | 5 to 500 | 60 |
| Files | A version every | How often one is kept, while the mix changes | 1 to 60 minutes | 2 minutes |
| Files | Logs kept | How many days of logs are kept | 1 to 365 days | 14 days |

## Plugin controls

Every control of every built-in plugin, its range and where it starts. A control with **A reading** shows what the plugin is doing and can't be set.

### Gain controls

| Control | Range | As it comes |
|---|---|---|
| Gain | −60 to 24 dB | 0 dB |

### Trim controls

| Control | Range | As it comes |
|---|---|---|
| Trim | −24 to 24 dB | 0 dB |
| Polarity invert | On or off | Off |
| Delay | 0 to 500 ms | 0 ms |
| Polarity left | On or off | Off |
| Polarity right | On or off | Off |
| M/S decode | On or off | Off |
| Stereo source | Stereo, Left, Right, L+R | Stereo |

### Drive controls

| Control | Range | As it comes |
|---|---|---|
| Drive | 0 to 24 dB | 0 dB |
| Mix | 0 to 100% | 100% |
| Output | −24 to 12 dB | 0 dB |

### Filters controls

| Control | Range | As it comes |
|---|---|---|
| HPF | On or off | On |
| HPF frequency | 20 to 350 Hz | 80 Hz |
| HPF 24 dB/oct | On or off | Off |
| Classic curve | On or off | Off |
| LPF | On or off | Off |
| LPF frequency | 1000 to 20000 Hz | 20000 Hz |
| LPF 24 dB/oct | On or off | Off |

### Noise reduction controls

| Control | Range | As it comes |
|---|---|---|
| Depth | −40 to −3 dB | −18 dB |
| Type | Neural, Spectral | Neural |
| Voice | A reading | |

### Gate controls

| Control | Range | As it comes |
|---|---|---|
| Threshold | −80 to −8 dB | −50 dB |
| Range | −80 to 0 dB | −80 dB |
| Attack | 0.1 to 50 ms | 1 ms |
| Hold | 0 to 500 ms | 0 ms |
| Release | 10 to 4000 ms | 150 ms |
| Hysteresis | 0 to 20 dB | 0 dB |
| Expander | On or off | Off |
| Sidechain | On or off | Off |
| Key HPF | 20 to 2000 Hz | 20 Hz |
| Key LPF | 1000 to 20000 Hz | 20000 Hz |
| Key listen | On or off | Off |
| Open | A reading | |

### Compressor controls

| Control | Range | As it comes |
|---|---|---|
| Threshold | −40 to 0 dB | −20 dB |
| Ratio | 1 to 20:1 | 3:1 |
| Makeup | 0 to 18 dB | 4 dB |
| Attack | 0.1 to 100 ms | 5 ms |
| Release | 10 to 4000 ms | 120 ms |
| Knee | 0 to 24 dB | 6 dB |
| Mix | 0 to 100% | 100% |
| Automatic make-up | On or off | Off |
| Peak detection | On or off | On |
| Sidechain | On or off | Off |
| Key HPF | 20 to 2000 Hz | 20 Hz |
| Key LPF | 1000 to 20000 Hz | 20000 Hz |
| Key listen | On or off | Off |
| Gain reduction | A reading in dB | |
| Range | 0 to 60 dB | 60 dB |

### EQ controls

| Control | Range | As it comes |
|---|---|---|
| Low | −15 to 15 dB | 0 dB |
| Low frequency | 30 to 500 Hz | 100 Hz |
| Low bell | On or off | Off |
| Mid | −15 to 15 dB | 0 dB |
| Mid frequency | 60 to 8000 Hz | 1000 Hz |
| Mid Q | 0.3 to 4 | 1 |
| Mid 2 | −15 to 15 dB | 0 dB |
| Mid 2 frequency | 300 to 21000 Hz | 3000 Hz |
| Mid 2 Q | 0.3 to 4 | 1 |
| High | −15 to 15 dB | 0 dB |
| High frequency | 1500 to 16000 Hz | 10000 Hz |
| High bell | On or off | Off |
| Classic curves | On or off | Off |
| Low Q | 0.3 to 4 | 0.9 |
| High Q | 0.3 to 4 | 0.9 |
| Output | −15 to 15 dB | 0 dB |

### De-esser controls

| Control | Range | As it comes |
|---|---|---|
| Threshold | −50 to 0 dB | −30 dB |
| Frequency | 3000 to 10000 Hz | 6500 Hz |
| Reduction | A reading in dB | |
| Range | 0 to 24 dB | 12 dB |
| Listen | On or off | Off |

### Auto-level controls

| Control | Range | As it comes |
|---|---|---|
| Target | −30 to −10 dB | −18 dB |
| Range | 0 to 24 dB | 12 dB |
| Gain | A reading in dB | |
| Speed | 0.5 to 10 s | 3 s |

### Bus compressor controls

| Control | Range | As it comes |
|---|---|---|
| Threshold | −40 to 0 dB | −10 dB |
| Ratio | 2:1, 4:1, 10:1 | 4:1 |
| Attack | 0.1 ms, 0.3 ms, 1 ms, 3 ms, 10 ms, 30 ms | 10 ms |
| Release | 0.1 s, 0.3 s, 0.6 s, 1.2 s, Auto | Auto |
| Makeup | 0 to 20 dB | 0 dB |
| Mix | 0 to 100% | 100% |
| Gain reduction | A reading in dB | |
| Key HPF | 20 to 500 Hz | 20 Hz |

### Limiter controls

| Control | Range | As it comes |
|---|---|---|
| Ceiling | −12 to 0 dB | −1 dB |
| Release | 5 to 1000 ms | 80 ms |
| Reduction | A reading in dB | |
| Input | 0 to 24 dB | 0 dB |

### Echo cancel controls

| Control | Range | As it comes |
|---|---|---|
| Removed | A reading in dB | |
| Delay | A reading in ms | |

### Width controls

| Control | Range | As it comes |
|---|---|---|
| Width | 0 to 200% | 100% |
| Mono below | 20 to 500 Hz | 20 Hz |

### Headphone EQ controls

**Preamp**, then ten bands. Each band has its frequency, type (**Bell**, **Low shelf** or **High shelf**), gain and Q. They're filled in from an AutoEq file and can be changed after.

| Control | Range | As it comes |
|---|---|---|
| Preamp | −30 to 0 dB | 0 dB |
| Band 1 type | Off, Bell, Low shelf, High shelf | Off |
| Band 1 frequency | 20 to 20000 Hz | 1000 Hz |
| Band 1 | −20 to 20 dB | 0 dB |
| Band 1 Q | 0.1 to 10 | 0.7 |

Bands 2 to 10 have the same controls as band 1; at 0 dB a band does nothing.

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

![MIDI map: three controls mapped, the others outlined](images/midi-map.webp)

**MIDI map** (on the page, in Find, or **Ctrl+L** on the desk) maps on the desk itself: every fader, pan and mute is outlined, amber with its control's name when it has one. Click one and move a control; click it again or press Esc to cancel. Right-click one for **Learn** or **Clear**. Esc (or Ctrl+L) when nothing is being learnt ends it.

### Faider in a DAW

Each built-in plugin also works in other programs, in stereo: `Faider.clap`, `Faider.vst3` and `Faider.lv2`, installed in each format's standard folder. Rescan plugins in your DAW and look for *Faider*. Parameters, latency and state work as in Faider.

## Keyboard and mouse

### Faider's own keys

They work while Faider's window is in front. The first four can be changed in Settings > Hotkeys; the second way to Find and Redo works while the usual keys are kept.

| Key | What |
|---|---|
| **Ctrl+K** or **Ctrl+Shift+P** | Find |
| **Ctrl+L** | MIDI map, on and off |
| **Ctrl+Z** | Undo |
| **Ctrl+Y** or **Ctrl+Shift+Z** | Redo |
| **Up**, **Down**, **Enter** | In Find: choose, and do it |
| **Esc** | Closes Find; stops learning a MIDI control; ends MIDI map; stops waiting for a hotkey |
| **Delete** or **Backspace** | While a hotkey waits for a key: leaves it with none (one of Faider's own: the usual one) |
| **Enter**, **Esc** | In a question: yes (or OK), and Cancel |

System-wide keys are your own: [Hotkeys](#hotkeys).

### With the mouse

| Do this | To |
|---|---|
| Press a strip's name | Show its plugins |
| Right-click a strip | Its menu; on its **Source** or **Device**, the menu of that |
| Drag a strip sideways | Move it |
| Press a node | Send the input to that mix, or stop |
| Drag a node up or down | Its level in that mix |
| Right-click a node | A list of levels |
| Double-click a fader, pan or plugin control | Put it back as it came |
| Press the level in dB | Type one |
| Click a meter | Clear its lights and its highest peak |
| Drag a plugin from the list onto a strip | Add it there |
| Drop a plugin file from Explorer onto a strip | Check it and add it there |
| Right-click a scene | Save over it, delete it, set the glide |
| Double-click a track on a tape's card | Play it |

## Extensions

An extension is a plugin written for Faider by someone else: a plain C library built against `sdk/include/faider/modifier.h`, which is MIT-licensed, so an extension can use any licence. Put it in `%APPDATA%\Faider-next\Extensions`; Faider checks it in a separate process before loading it, then it appears in the Plugins list. How to write one: [SDK.md](https://github.com/whitedragonman/faider/blob/main/docs/SDK.md).

## Files

| Where | What |
|---|---|
| `%APPDATA%\Faider-next\session.json` | The mix, saved within a second of each change |
| `%APPDATA%\Faider-next\history` | The last 60 versions of the mix, one every 2 minutes while it changes (Settings > Advanced). Their names are numbers that grow with time; sort the folder by date. Copy one over `session.json` (with Faider closed) to go back |
| `%APPDATA%\Faider-next\session.bad-<time>.json` | A mix that wouldn't load, set aside and never written over |
| `%APPDATA%\Faider-next\logs` | What happened, a file a day (the last 14; Settings > Advanced) |
| `%APPDATA%\Faider-next\crashes` | A crash report if Faider closes unexpectedly |
| `%APPDATA%\Faider-next\settings.json` | The console's own settings. A damaged one is kept as `settings.bad.json` and the usual settings are used |
| `%APPDATA%\Faider-next\plugins.json` | The plugins found |
| `%APPDATA%\Faider-next\presets` | Your presets |
| `%APPDATA%\Faider-next\Extensions` | Extensions |
| `Music\Faider` | Recordings and saved replays, unless Settings > Recording has another folder |
| Program Files or `%LOCALAPPDATA%\Programs`, in `Faider-next` | The program, its licences and the list of changes |

`%APPDATA%` is a folder of your account: type it in Explorer's address bar.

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

## Remove Faider

1. If **Start with Windows** is on, switch it off (Settings > General): the uninstaller doesn't.
2. Close Faider: tray icon > **Quit**.
3. In Windows: Settings > Apps > Installed apps > *Faider-next* > Uninstall. It takes out Faider Console and Faider's plugins in the CLAP, VST3 and LV2 folders.
4. Your mix, settings, presets and logs stay in `%APPDATA%\Faider-next`, and your recordings where they are. Delete them yourself if you don't want them.

## What's new

### 0.3.1

Capturing one app's sound could close Faider; it doesn't now. **Tape** stops at the end of its playlist and says so. **Next**, **Clear** and choosing another track no longer click, and there's no small gap between tracks or in looped pads. **Window** shows only on a plugin that has one: for plugins already in the list, scan again.

### 0.3

| New | Where |
|---|---|
| **Start time**, **Stop time** and **Loop** on a tape, and its playlist by track | [Tape](#tape) |
| The numbers Faider works by, a slider each | [Advanced](#advanced) |
| Ducking with any amount, threshold, attack, hold and release | [The strip menu](#the-strip-menu) |
| Hotkeys for solo, record, record all, undo, redo and the tape | [Hotkeys](#hotkeys) |
| MIDI for solo, record, the tape, a strip's level in a mix, and scenes | [A MIDI controller](#a-midi-controller) |
| Faider's own keys can be changed | [Keyboard and mouse](#keyboard-and-mouse) |
| Any length of glide and instant replay, and recording names of your own | [Scenes and recording](#scenes-and-recording) |

Scenes recalled by a hotkey, MIDI, Find or the overlay glide as those on the desk do. A recording never replaces a file of the same name.

### 0.2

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

The full list is in [CHANGELOG.md](https://github.com/whitedragonman/faider/blob/main/CHANGELOG.md).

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
