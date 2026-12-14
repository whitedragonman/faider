# Faider

**Audio routing and mixing for Windows.** Microphones, apps, files and pads in; headsets, speakers,
streams and recordings out. Everything in between is one routing graph you can see on the desk,
change while it plays, and control from OBS, Stream Deck, MIDI, OSC or your own scripts.

[**Manual**](https://whitedragonman.github.io/faider/) · [Download](https://github.com/whitedragonman/faider/releases) ·
[Changelog](CHANGELOG.md) · [Writing an extension](docs/SDK.md) · [Earlier version (faider-legacy)](https://github.com/whitedragonman/faider-legacy)

![The desk: sources, channels, buses and outputs with the routes drawn between them](docs/images/showcase-pro.png)

## What it does

| | |
|---|---|
| **One desk** | Sources, channels, buses and outputs on one page, in the order sound flows, with every route drawn. Any source into any channel, bus or output; as many inputs as you like. Every edit is checked first, so a loop or a mismatch is refused, not heard. |
| **Simple and Pro** | Simple shows each strip's on/off, volume and whether it's playing, with wires lit while they carry sound. Pro is the whole desk. |
| **Sections** | A stack per strip, in any order: noise reduction, echo cancel, gate, compressor, EQ, de-esser, auto-level, limiter, width, headphone EQ (from AutoEq files), voice effects, and presets for broadcast, calls or clean. |
| **Streaming** | Mix-minus feeds for guests, Voice / Music / Game stem outputs, and combinators: parallel paths summed at one fader. |
| **Recording** | Any strip, or all at once, to WAV, FLAC, AIFF or OGG (MP3, AAC, Opus, ALAC with ffmpeg). Instant replay keeps a strip's last 30 s to 5 min, saved by hotkey or into a pad. |
| **Pads** | 64 pads with one-shot, hold and loop, choke groups, fades and hotkeys, and a gapless tape player, each in a window of its own. |
| **Devices** | The mix follows them: a device plugged in gets a strip, one gone is removed (VR headsets kept). A Check finds what's wrong and fixes it. The manual's Getting started shows how to add your devices. |
| **Plugins** | CLAP, VST3 and LV2, each checked in a separate process so a crashing plugin can't take the mix down. Drop a plugin file onto a strip to add it. Faider's own sections are also CLAP, VST3 and LV2 plugins for your DAW. |
| **Apps as sources** | Capture one program's sound (Discord, Spotify, a game) and give it its own fader. |
| **Meters** | Left and right after the pan, on a dB scale, with peak hold, a clip light and the highest peak. Loudness (EBU R128) on every output. |
| **Devices** | Volume, mute, Windows' default roles, format and on/off for every device, read back after each change. One master clock (a device, ASIO or the built-in clock) with the rest kept in step, and their sample rates kept to the clock's (Sync). |
| **Safe** | Saved within a second of every change, the last 60 versions kept, a mix that won't load set aside instead of lost, undo for nearly everything, an event log and crash reports. Mixes export and import as files, and a problem report zips the logs in one click. |

## Control it from anywhere

| | |
|---|---|
| **OBS** | Rules both ways over OBS's WebSocket: an OBS scene recalls a Faider scene; muting a strip mutes an OBS source. |
| **Hotkeys** | System-wide, even while a game has focus: mute, hold to talk, scenes, pads, macros. |
| **Activation light** | Mic live, talking, recording and push to talk in one light: a dot on top of games, the tray icon, the SteamVR mic badge, and a MIDI controller's LEDs. |
| **In game and VR** | A tray mini mixer, an overlay that shows whether your mic is live, and in SteamVR the mini mixer on the dashboard with a mic badge on your head or either hand. |
| **Macros** | Steps (scene, mute, volume, wait, pad, record) run from a key, OSC, or a trigger: an app starting, a device connecting, a strip going loud or silent, a time of day. Momentary macros undo their mutes and volumes when the key is let go (push to talk). |
| **Ducking** | Music drops while you talk and comes back after, without moving its fader. |
| **OSC** | Every strip by name (`/faider/strip/Voice/fader -6`), with feedback and meters for tablet apps. |
| **Stream Deck, MIDI** | A Stream Deck plugin, and MIDI learn for any fader, pan, mute or parameter, or a whole desk at once in MIDI map mode (Ctrl+L). |
| **Scripts** | One JSON command set over WebSocket, with an event for every change. |
| **No screen** | `faider.exe` runs the same engine and protocol on a streaming PC. |

![Settings > Automation: OSC targets and the messages received, and OBS rules](docs/images/automation.png)

## Install

Download the installer from [Releases](https://github.com/whitedragonman/faider/releases) and run it.
It installs Faider Console and `faider.exe`, Faider's sections as CLAP, VST3 and LV2 plugins, and the
Stream Deck plugin if Stream Deck is installed. Windows 10 and 11, 64-bit.

Then follow [Getting started](https://whitedragonman.github.io/faider/#getting-started) in the
manual, and the setup guides for [OBS, Discord, Stream Deck, MIDI and more](https://whitedragonman.github.io/faider/#setup-guides).

## Build it

Visual Studio 2022 (C++20) and CMake.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

| Program | Where |
|---|---|
| The console | `build\FaiderConsole_artefacts\Release\Faider Console.exe` |
| No window | `build\Release\faider.exe` (`--clock` runs without a device) |
| Plugins | `build\Release\Faider.clap`, `build\vst3\Release\Faider.vst3`, `build\lv2\Release\Faider.lv2` |

The installer (Inno Setup 6):

```powershell
powershell -ExecutionPolicy Bypass -File tools\build-installer.ps1
```

It builds Release in `build\package`, checks it, and writes
`build\package\installer\Faider-next-<version>-Setup.exe`.

**ASIO** is left out unless `-WithAsio` is given. The Steinberg ASIO SDK (`third_party/asiosdk*`,
never committed) comes under Steinberg's own licence agreement, which is not the AGPL; check it
before giving anyone a build with ASIO in it.

| Folder | What |
|---|---|
| `sdk/` | The section interface (C, MIT): built-ins, plugin hosts and extensions all implement it |
| `core/` | The routing graph, the engine and its sections, device control |
| `control/` | The command set, WebSocket, OSC, OBS, MIDI, macros |
| `hosts/` | CLAP, VST3 and LV2 hosting and scanning |
| `platform/windows/` | WASAPI, ASIO, app capture, devices |
| `ui/` | The console (JUCE) |
| `plugins/` | Faider as CLAP, VST3 and LV2; the Stream Deck plugin |
| `tests/` | One program per area; each prints PASS or FAIL |

## Licence

AGPLv3 (`LICENSE`), except `sdk/`, which is MIT (`sdk/LICENSE`) so extensions can use any licence.
`third_party/rnnoise` is RNNoise (BSD, `third_party/rnnoise/COPYING`).
