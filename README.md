# Faider

**Audio routing and mixing for Windows.** Microphones, apps, files and pads in; headsets, speakers,
streams and recordings out. Everything in between is one routing graph you can see on the desk,
change while it plays, and control from MIDI and hotkeys.

[**Manual**](https://whitedragonman.github.io/faider/) · [Download](https://github.com/whitedragonman/faider/releases) ·
[Changelog](CHANGELOG.md) · [Writing an extension](docs/SDK.md) · [Earlier version (faider-legacy)](https://github.com/whitedragonman/faider-legacy)

![The desk: inputs on the left, mixes on the right, and a line to each mix with a node on each input](docs/images/showcase-pro.png)

## What it does

| | |
|---|---|
| **One desk** | Inputs and mixes on one page. Each input has its source, plugins, fader and mixes. A line runs straight into each mix, with a node on each input to press; as many inputs as you like. Every edit is checked first, so a loop or a mismatch is refused, not heard. |
| **Simple and Pro** | Simple shows each strip's on/off, its volume and the mixes it goes to. Pro is the whole desk. |
| **Built-in plugins** | A stack per strip, in any order: noise reduction, echo cancel, gate, compressor, EQ, de-esser, auto-level, limiter, width, headphone EQ (from AutoEq files), with presets for broadcast, calls or clean and your own. |
| **A level per mix** | How loud each input is in each mix, set on its node, so your stream and your headset can differ. Combinators add parallel paths summed at one fader. |
| **Recording** | Any strip, or all at once, to WAV, FLAC, AIFF or OGG (MP3, AAC, Opus, ALAC with ffmpeg). Instant replay keeps a strip's last 30 s to 10 min, saved by hotkey or into a pad. |
| **Pads** | 64 pads with one-shot, hold and loop, choke groups, fades and hotkeys, and a gapless tape player, each in a window of its own. |
| **Devices** | The mix follows them: one that has gone is removed (VR headsets kept). A Check finds what's wrong and fixes it. The manual's Getting started shows how to add your devices. |
| **Your own plugins** | CLAP, VST3 and LV2, each checked in a separate process so a crashing plugin can't take the mix down. Drop a plugin file onto a strip to add it. Faider's own plugins also come as CLAP, VST3 and LV2 for your DAW. |
| **Apps as sources** | Capture one program's sound (Discord, Spotify, a game) and give it its own fader. |
| **Meters** | Left and right after the pan, on a dB scale, with peak hold, a clip light and the highest peak. Loudness (EBU R128) on every output. |
| **Devices** | Volume, mute, Windows' default roles, format and on/off for every device, read back after each change. One master clock (a device, ASIO® or the built-in clock) with the rest kept in step, and their sample rates kept to the clock's (Sync). |
| **Safe** | Saved within a second of every change, the last 60 versions kept, a mix that won't load set aside instead of lost, undo for nearly everything, an event log and crash reports. Mixes export and import as files, and a problem report zips the logs in one click. |

## Control it your way

| | |
|---|---|
| **Hotkeys** | System-wide, even while a game has focus: mute, hold to talk, scenes, pads. |
| **In game** | A tray mini mixer, and an overlay that shows whether your mic is live. |
| **Ducking** | Music drops while you talk and comes back after, without moving its fader. |
| **MIDI** | MIDI learn for any fader, pan, mute or parameter, or a whole desk at once in MIDI map mode (Ctrl+L). |

![The mini mixer](docs/images/mini-mixer.png)

## Install

Download the installer from [Releases](https://github.com/whitedragonman/faider/releases) and run it.
It installs Faider Console and Faider's own plugins as CLAP, VST3 and LV2. Windows 10 and 11,
64-bit.

Then follow [Getting started](https://whitedragonman.github.io/faider/#getting-started) in the
manual, and the setup guides for [OBS, Discord, MIDI and more](https://whitedragonman.github.io/faider/#setup-guides).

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
| Plugins | `build\Release\Faider.clap`, `build\vst3\Release\Faider.vst3`, `build\lv2\Release\Faider.lv2` |

The installer (Inno Setup 6):

```powershell
powershell -ExecutionPolicy Bypass -File tools\build-installer.ps1
```

It builds Release in `build\package`, checks it, and writes
`build\package\installer\Faider-next-<version>-Setup.exe`.

**ASIO** is built in, from three headers of Steinberg's ASIO SDK used under the GPLv3
([third_party/asio](third_party/asio)).

<img src="docs/images/asio-compatible.png" alt="ASIO Compatible" width="120">

ASIO is a registered trademark of Steinberg Media Technologies GmbH.

| Folder | What |
|---|---|
| `sdk/` | The section interface (C, MIT): built-ins, plugin hosts and extensions all implement it |
| `core/` | The routing graph, the engine and its sections, device control |
| `control/` | The command set, MIDI, hotkeys |
| `hosts/` | CLAP, VST3 and LV2 hosting and scanning |
| `platform/windows/` | WASAPI, ASIO, app capture, devices |
| `ui/` | The console (JUCE) |
| `plugins/` | Faider as CLAP, VST3 and LV2 |
| `tests/` | One program per area; each prints PASS or FAIL |

## Licence

AGPLv3 (`LICENSE`), except `sdk/`, which is MIT (`sdk/LICENSE`) so extensions can use any licence.
`third_party/rnnoise` is RNNoise (BSD, `third_party/rnnoise/COPYING`).
