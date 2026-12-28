# Changelog

The version is set in one place, `CMakeLists.txt`'s `project()`. From there it reaches the
console, every built-in section (the version the plugin formats report), sessions (`"faider"`),
the control protocol (`{"cmd":"version"}`) and the installer.

The format follows [Keep a Changelog](https://keepachangelog.com/). Versions follow
[Semantic Versioning](https://semver.org/). Until 1.0, a minor version may change sessions or the
control protocol; the protocol's own number (`"protocol"`) says when it has changed.

## [Unreleased]

## [0.3.1] - 2026-12-28

A pre-release.

### Fixed
- Capturing one app's sound could close Faider: Windows gives a meaningless buffer size for it (billions of
  frames), and that much memory was asked for.
- Tape: at the end of its playlist it stops, and says so: it stayed on **Playing**, so a play/pause hotkey or
  MIDI key had to be pressed twice to start it again.
- Tape: **Next**, **Clear** and choosing another track no longer click.
- Tape and pads: the last few samples of each file were left out, and three of silence put before it: a small
  gap between tracks, and in looped pads.
- Plugins: **Window** is offered only for a plugin that has one. For plugins already in the list: Settings >
  Plugins, scan again.

## [0.3.0] - 2026-12-23

A pre-release.

### Added
- Tape: **Start time** and **Stop time** (0 to 10 s), **Loop**, and its playlist by track: play, move
  up or down, remove. Kept with the mix.
- **Settings > Advanced**: the numbers that were fixed, a slider each: meter colours and peak hold, the
  talking-while-muted and clipping warnings, notices, scene glide, how long a gone device's strip is
  kept, the overlay's and mini mixer's sizes, versions of the mix and logs kept; what the close button
  and the tray icon do.
- Duck under > **Settings...**: any amount, threshold, attack, hold and release.
- Hotkeys and MIDI: solo, record, tape play and pause, tape next; hotkeys: record all, undo, redo; MIDI: a
  strip's level in a mix, and scenes.
- Faider's own keys (Find, MIDI map, Undo, Redo) can be changed, in Settings > Hotkeys.
- Any length of scene glide and instant replay, and recording names from a pattern of your own (**Other...**).

### Changed
- Scenes recalled by a hotkey, MIDI, Find or the overlay glide as those on the desk do.

### Fixed
- A recording never replaces a file of the same name.
- Tape: **Next** goes to the track after the one heard, even near its end; **Play** after the end starts again.

## [0.2.1] - 2026-12-23

### Added
- Tape: **Play** runs it up to speed and **Pause** slows it to a stop, the pitch and the reels going
  with it.

### Changed
- The website and manual have the application's look: its colours, typeface, strips and lines.

## [0.2.0] - 2026-12-23

### Changed
- The desk is redesigned: **Inputs** on the left, **Mixes** on the right. An input has its Source,
  Plugins, Fader and Mixes; a mix has its Device, Plugins, Fader and Inputs. A line runs straight
  along the strips into each mix, with a node on each input: filled, it goes there.
- A mix and the device only it plays to are one strip (**Separate device strip** in its Device menu
  splits them).
- Sections are called plugins, built-in ones and your own alike. One strip's are always
  shown along the bottom, a card each with a graph, in place of a panel beside the strip: press a
  strip to show its own. The Plugins list opens when it's wanted.
- Scenes are keys at the top of the desk; a right-click saves over, deletes, or sets the glide.
- **+ Input** and **+ Mix** add everything. Removing an input takes its source with it, unless that
  feeds something else.
- Settings pages are in groups, with a box to find one. The Audio page shows the clock running now
  at the top.
- New typeface (Barlow Semi Condensed), colours and controls. Each channel and mix has its own
  colour unless one is chosen.

- The strip menu, Tools and Settings are tidied: Sidechain and Duck are one menu each, theme and zoom
  are on an Appearance page, recording has a page of its own.

### Added
- **Mic live / Mic off** at the top of the desk: whether a microphone can be heard. A press mutes or
  unmutes them all.
- A level for each input in each mix: drag its node, or right-click it.
- Presets of your own, for a strip's plugins or for one plugin; **Reset** on a plugin's menu.
- More controls: Range on the compressor; Range and Listen on the de-esser; Speed on auto-level; Key HPF
  on the bus compressor; Input on the limiter; Low Q, High Q and Output on the EQ; Mix and Output on
  Drive; a 24 dB low-pass in Filters; Mono below on Width.
- Appearance page: strip width, the plugin panel's height, and which parts strips show.
- Recording page: the folder and how files are named. Instant replay up to 10 minutes. **Record all** in
  Tools.
- Audio: the default device without its ASIO driver, and more rates and blocks for the built-in clock.

### Removed
- The activation light (screen dot, tray, MIDI LEDs) and the SteamVR overlay.
- The Mix-minus and stems page.
- The Robot, Echo, Radio and Pitch voice effects, and the Test tone. A mix that
  used one opens without it.

## [0.1.3] - 2026-12-22

### Added
- ASIO is in the installer. Steinberg's ASIO SDK can now be used under the GPLv3; the parts Faider
  compiles (2.3.5) are in `third_party/asio`, with the licence. ASIO is a registered trademark of
  Steinberg Media Technologies GmbH.

## [0.1.2] - 2026-12-22

### Fixed
- Started with Windows (in the tray), a console last left maximised showed itself; where it was
  left is now applied when it's first shown.
- A plugin window's **In** flipped back after a click (it read the section before the audio had
  switched it), and didn't follow In switched from the desk, MIDI or a hotkey.
- A section kept twice in one stack edit shared its tag with the other copy.
- The Devices page read the whole day's log file every 2 s; the log's latest lines are kept in
  memory, and the page reads them only while it's on screen.
- From a full review:
  - A strip removed and another given its id kept the old one's meter, delay and source state; a
    channel-count change with that could crash the audio.
  - Saves (the mix, settings) are written whole and swapped in, so a crash part way can't leave a
    half file; a mix left only as `session.json.new` is picked up.
  - Restarting Faider could leave two running; the new copy waits for the old to close.
  - LV2 plugins with a bad port index are refused (they could write past Faider's buffers).
  - Device pages: a button that rebuilt its own row could crash.
  - A device that came back in a format Faider can't use is reopened, not left silent; a playback
    device removed is noticed at once.
  - A removed strip takes its ducks (the music comes back up), recordings (finished), MIDI
    mappings, combinator entries and glides with it; undoing the removal brings back its hotkeys,
    ducks, MIDI mappings and strip order.
  - Talk, cut and pad hotkeys held while their strip or the hotkey list changes are let go (a talk
    key could leave the mic live).
  - A mix with a malformed part loads without it and says which; history is cleared at once.
  - A master device that came back unusable is no longer retried every 2 s (each retry stopped
    the audio); an ASIO retry no longer stops the audio while it tries.
  - Plugin parameters are checked off the audio thread; CLAP and VST3 plugins that ask to restart
    (a latency change) are restarted; LV2 and VST3 resets are done off the audio thread.
  - Startup: the audio-failure message stays until read; the crash handler is in place before the
    mix loads, and a mix that crashed Faider while loading is set aside at the next start.
  - Denormal numbers are flushed while the engine runs (CPU spikes in silence).
  - Pad samples replaced by a reload are freed; echo cancel's auto-key is one undo step.
  - SteamVR closing by crashing is noticed, and the overlay connects again when it's back; a
    damaged `openvr_api.dll` no longer crashes Faider.
  - ASIO drivers with 32-bit containers of 16 to 24 bits; Windows' mix format when setting a
    device's format; audio files whose format changes part way.
  - Faider's own CLAP and VST3 plugins tell the host when their latency changes, and handle mono
    and empty ports.

## [0.1.1] - 2026-12-20

### Changed
- The manual: how to download and install, that the installer on GitHub has no ASIO (Steinberg's
  licence) and runs through Windows audio, plugin windows (open through undo and redo, showing
  Faider's changes live, closed with their strip), what a failed plugin scan keeps, closing
  without a tray icon, and the mix's history folder. Removed features (OBS control, macros,
  app rules, saved mixes) are out of it.

## [0.1.0] - 2026-12-20

The first version of the rebuild (`faider-next`), written from scratch. Nothing is carried over
from Faider 0.2.x except pieces that were reviewed first (see `docs/PLAN.md`).

### The model
- Channels, buses and outputs, each with a stack of sections (modifiers) behind one C interface
  (`sdk/`, MIT). The default strip is a stack: trim, filters, drive, noise reduction, gate,
  compressor, EQ, de-esser, auto-level, limiter; bus compressor, robot, echo, radio and pitch too.
  Presets: BROADCAST, CALLS, CLEAN.
- A routing graph that holds its rules (source to channel, channel to bus or output, no loops,
  channel counts that fit). Every edit is checked, and a batch of edits applies in full or not at
  all. Sidechain keys from any node. Latency compensation on every path.
- Faders, pans (balance) and mutes after each stack; LED meters; loudness (EBU R128: momentary,
  short-term, integrated) on every output.

### Devices
- WASAPI playback, recording and loopback; one app's sound (process loopback); ASIO when its SDK
  is present at build time. One master clock (a device or the built-in clock), with every other
  device kept in step through a drift-correcting buffer.
- Control of the devices Faider plays to and records from: volume, mute, Windows' default roles,
  format (sample rate and depth) and switching a device on or off. Each change is checked, made,
  then read back.
- Windows' device notifications. A device that goes and comes back is reopened. While the master
  device is gone, another playback device at the same rate stands in (Windows' default first),
  else the built-in clock; the master takes the clock back when it returns, and a playback device
  plugged in later takes over from the built-in clock.
- Device handling as the earlier Faider had it. The default clock is the ASIO driver of the
  hardware Windows plays through, if it has one. The clock's own hardware is never opened a
  second time: under ASIO its Windows endpoints are its ASIO channels, and an output to the clock
  device plays in its own buffer. Every other device opens once, however many nodes use it
  (inputs read once a block, outputs mixed and handed over once). Every stream waits on Windows'
  event instead of a 5 ms timer, which could sleep a whole 15.6 ms tick and drop sound; playback
  keeps two device periods queued and runs the engine a period at a time (10 ms, was the whole
  22 ms buffer). The built-in clock runs in the Pro Audio class at high priority. An ASIO driver
  that resets itself is reopened (the built-in clock covers until it is).
- A source or output whose device wasn't there when it was set up (a VR headset before SteamVR, an
  app not yet running) opens as soon as it appears. A stream whose device came back at another
  rate is opened again at that rate. One that keeps failing is tried less often (2, 4, 8, 16, then
  every 30 s; at once when Windows says devices changed): each try ran on the console's UI thread
  and could freeze it. Failures and slow tries go to the event log.
- The apps playing sound are listed on a thread of their own every 2 s (a listing waits on Windows
  for about 300 ms; done on the UI thread, it froze the console
  and every window it owns every 2 s). Settings pages are only read again while they're on screen.
- Sync: chosen devices, or all of them, kept at the clock's sample rate, and set again when they
  reconnect or something changes them (`rateSync`, `setRateSync`; saved with the mix).
- Menus and the Devices page list connected devices only.
- Devices > Auto (on by default; `autoDevices`, `setAutoDevices`; saved with the mix): a source or
  output whose device has been unplugged or missing for 30 s is deleted, with the channel a missing
  source fed (undo brings it back). A device connected while Faider runs is never given a strip or
  connected by itself. A device switched off isn't missing, nor is a VR
  headset (by its name or its hardware's: Valve, HMD, Oculus, Quest, Vive, Pimax...; there only while
  SteamVR or its app runs).
- Every device change in the event log, in the earlier Faider's words: `added: NAME`,
  `removed: NAME`, `NAME: active -> unplugged` (active, disabled, unplugged), `Windows default
  playback: NAME` (the `devices` event's `log`). A strip's stream opening says its device by name,
  not its id; a section added or removed is logged (`Voice: inserted Gate`). The log's latest lines
  show live along the bottom of Settings > Devices, as on the earlier Faider's Devices tab.

### Plugins and extensions
- Headphone EQ (dev.faider.headphone): preamp and ten bands; Headphone EQ... on an output's menu fills it
  from an AutoEq ParametricEQ.txt (`headphoneEq`). Test tone (dev.faider.tone): sine or pink noise.
- Width (dev.faider.width): stereo width, 0-200%. A new output starts with bus compressor and EQ
  (out), width and a limiter at -1 dB (`setStack` with `"slots":"output"`).
- Echo cancel (dev.faider.aec): WebRTC's echo canceller (AEC3) on a strip, with what the speakers
  play as its sidechain (an output may now key a strip; set by itself when added). 10 ms latency.
  Not in Faider's own plugins (no sidechain input there).
- CLAP, VST3 and LV2 plugins as sections, scanned out of process (a plugin that crashes is
  reported, not fatal). Their state is saved in sessions. A scan also starts each plugin, runs
  eight blocks of silence through it, saves its state and closes it, in that separate process: one
  that crashes or won't start is listed as failed rather than reaching the mix.
- Adding, removing or moving a section no longer resets the plugins on that strip: each section is
  kept whole (`setStack` slot `{"keep": I}`), its plugin's state too (presets, loaded files, hidden
  settings), not just its listed parameters. Before, every edit to a strip's sections recreated its
  plugins from their parameters alone.
- Every plugin's controls are listed in its section. A plugin with its own editor also opens it in
  a window (**Window**), headed by what it works on: the strip (in its colour), its place in the
  strip, its name, In and the level after it. The window follows its section when the strip's
  sections are moved or changed (each section has a tag the controller keeps across rebuilds), closes
  when it's removed, and follows the plugin when it resizes itself (VST3 IPlugFrame, CLAP gui
  request_resize). Plugins are told the screen's scale (VST3 content scale, CLAP set_scale) and the
  window is sized in the screen's pixels, so editors are the right size on a scaled screen.
- The console's window opens where it was left, at the same size; its close button hides it to the
  tray (Quit is in the tray's menu; starting Faider again shows it). Faider's windows have dark
  title bars in the theme's colours.
- A mix opens even if one of its plugins won't load or refuses its saved settings: that section is
  left out (or starts as new), and the mix says which.
- VST3: Faider's own changes reach the plugin's controller too, so its saved state matches what it
  plays; the change lists are sized to the plugin (more than 256 parameters were cut off).
- CLAP: a value the plugin changes itself (a preset it loads) is followed; Faider answers the
  params, latency and state host extensions; every audio port gets buffers (a sidechain silent),
  the main port by its flag; hidden parameters aren't listed.
- LV2: an output atom port gets its room back before every run.
- Plugins get control-thread time about 20 times a second (the SDK's optional `idle`): a VST3's
  own window shows changes made in Faider (its sections, MIDI, scenes) as they happen, and a CLAP
  plugin's main-thread callbacks are run. Undo and redo keep a section's plugin window open; a
  strip removed closes its plugins' windows first. The scan keeps the plugins of a file that ran
  before one of them crashed or hung, and names the one that did.
- A mono plugin on a stereo strip hears both sides (their sum), not the left alone.
- VST3: a knob turned in a plugin's own window now changes the sound (it reached the plugin's
  editor but not its audio), and Faider's controls follow it; a preset chosen there does too.
  Only a plugin's real controls are listed (Kilohearts plugins listed about 2,000 hidden "MIDI"
  entries each). Every bus a plugin declares gets buffers (a silent sidechain), it's told the
  transport is playing at 120 BPM (for tempo-synced effects), and it can report values back
  (meters; DPF plugins such as Dragonfly asserted without this). `FAIDER_PLUGIN_SWEEP=1`
  runs PluginHostTest over every installed VST3.
- Faider's own sections as CLAP, VST3 and LV2 plugins.
- Third-party extensions: plain C libraries in `%APPDATA%\Faider-next\Extensions`, checked out of
  process before they load.

### Control
- One JSON command set inside the console, with an event for every change. Remote control (the
  WebSocket server, OSC, the windowless `faider` program and the Stream Deck plugin) is out for
  now; what it works with will be decided later.
- OBS control, macros and triggers, app rules, the `setup` command and mixes saved by name are out
  for now (their pages and their code), until they're needed. The mix still saves itself and keeps
  its last 60 versions; a mix saved with any of them still opens (they're left out).
- MIDI mapping with learn.
- Settings > MIDI as the earlier Faider had it: learning is cancelled by Learn again (Cancel), Esc
  or leaving the page; inputs switched on or off one by one (kept per PC) and Refresh; Clear all
  (`midiClear`); the last control moved, and a mapping's row lit while its control moves; a pad as
  a target (note velocity, release lets a Hold pad go). Learning a control, or for a target, that
  has a mapping already replaces it rather than adding a second.
- MIDI map mode (Ctrl+L, Find, or MIDI map on the MIDI page): over the desk, every fader, pan and
  mute outlined (amber, with its control, when mapped); click one and move a control; again or Esc
  cancels; right-click to learn or clear; Esc ends it.
- Settings > Hotkeys: Delete or Backspace while choosing a key leaves the row with none; leaving
  the page cancels choosing; two hotkeys with one key say so (Same key as); the console's own
  keys listed under them (In Faider).
- Settings > General: Restart now after choosing a language; Pin to one core for Boost (and the
  core shown with the priority); Save report... (the last three event logs, the last crash, the
  settings and versions, zipped; never the mix).
- Scenes can be deleted (right-click Recall, or Find), asked first.
- Pads and Tape open in windows of their own (one per source; where they were is kept; closed
  with the source) instead of a popout.
- Tips: a short tip on each page the first time it opens (Settings > General: Tips, Show again).
- Settings > General: Theme (Dark, Midnight, Graphite, High contrast), from the next start.
- Activation light: mic live, talking, recording and push to talk held, shown as a dot on top of
  games, on the tray icon, on the SteamVR mic badge, and on a MIDI controller's LEDs (a note per
  signal). Settings > Light. Protocol: `light` command and event.
- Undo and redo for the graph, stacks, parameters, faders, pans, mutes, names, colours and the
  strips' order.
- Scenes (recalled at once or with a glide), a recorder (any strip to WAV), 64 pads and a gapless
  tape (any file Windows can play).
- Sessions keep all of it.
- Talking while muted: a muted channel fed by a microphone that hears you says so (the event log,
  a tray notice; `talkingMuted` event), at most every 15 s. Settings > General switches it off.
- Update check (Settings > General > Updates): GitHub's latest release, at most once a day after
  start, or Check now; a newer one shows a notice and Download. Can be switched off.
- Instant replay: a strip's last 30 s to 5 min kept (Instant replay on its menu); saved on request, by
  hotkey or as a pad's sound (`replayArm`, `replaySave`, `replayToPad`). Two taps per node, so a
  recording runs alongside.
- Recording format (Settings > General): WAV, FLAC, AIFF, OGG; MP3, AAC, Opus, ALAC with the user's
  ffmpeg. Converted when a recording stops; the WAV kept if that fails. Record all / Stop all
  recordings (`recordAll`, `recordAllStop`). FLAC and Ogg Vorbis licences in the installer.
- Pad editor beside the pads: mode (one-shot, hold, loop), choke group, level, start and end, fades,
  hotkey (`padOptions`, `padRelease`; kept in the session). A stopped pad fades out.
- Mix-minus and stems (Settings > Mix-minus, or an output's menu): a feed per guest without them,
  and Voice / Music / Game stem outputs (`mixMinus`).
- Combinators: + Bus > Combinator, a bus fed by parallel path buses (each with its own sections),
  summed at its fader; Add path on its menu (`combinators`, `combinatorAdd`, `combinatorPath`).
- SteamVR overlay (OpenVR, delay-loaded): the mini mixer, mic channels and scene keys on SteamVR's
  dashboard, pointed at with a controller; the mic's LIVE / MUTED always in view, on the head or either hand, moved and sized from the
  dashboard panel's Mic badge row. Only while
  SteamVR runs (never started from here). (`steamvr` event).
- Runs with user rights: started as administrator, the console starts itself again through the
  desktop's shell (the overlay can't reach an elevated program); `--allow-admin` keeps it.
- Settings > General: zoom (75-200%), start with Windows (in the tray), and Windows audio boost:
  audiodg to High priority through faider-boost.exe, which Windows asks about first (only from
  Program Files); undone by a Windows audio restart, which is noticed and offered again in Check.
- The first start opens the manual's Getting started, which shows how to add your devices (the
  Setup page that asked four questions is gone). Check (pre-flight): VB-CABLE, the mic output, muted on the
  way, Windows' defaults on the cable, solos, outputs off; each with a fix; run after each start.
- Notices in the window's corner: a device connected or gone, a strip clipping (`clip` event), a
  scene, undo and redo (`undo`, `redo` events); each kind switchable.
- Find (Ctrl+K, Tools > Find): settings pages by what's on them, scenes, strips (mute,
  solo, switch off), Simple/Pro, undo and redo.
- One page, in the order sound flows: sources, then channel strips, buses and outputs, with the
  routes drawn as squared-off wires, each on a track of its own above the strips. Click a source (or
  a strip's output jack), then a strip, to connect or disconnect them. Sources can go straight into
  buses and outputs, and any number of inputs can feed a bus or an output. Sources and strips can be
  dragged into a new order.
- Small-format strips: name, FX (its sections, which slide out beside the strip inside the desk;
  the strips to its right move over), pan, meter, fader, mute and record.
  They can be renamed, coloured, keyed and dragged into order among their kind.
- Adding sections by drag and drop: the Sections list beside the desk (built-ins, extensions and
  plugins, with a search) drags onto a strip; plugin files (.vst3, .clap, .lv2) dropped from
  Explorer onto a strip are scanned out of process and added; a scan puts what it finds straight in
  the list. The list is kept between runs (%APPDATA%\Faider-next\plugins.json) and tidied as
  other audio programs tidy theirs: a plugin whose file has gone is dropped at start, and one a full
  scan no longer finds in the folders it scanned is dropped then. A session that uses a plugin that
  has gone still loads, without that section, and says which it left out.
- Adding an app as a source: the apps using audio now are listed by their own names ("Spotify",
  "Discord"), one each; typing a name is still there for an app that isn't running yet. The same
  list is {"cmd":"apps"} in the control protocol.
- Settings > Audio: what runs the audio (Windows' default playback device, a chosen playback device, an
  ASIO interface or the built-in clock, with its rate and block), the ASIO buffer and the driver's
  own control panel, every open stream's health (drift, under/over/resync, lost), and VB-CABLE's
  sample rate and latency (applied with an administrator's approval). A new clock or buffer is used
  from the next start; Restart now does it at once. If the chosen clock can't start, Faider falls
  back to the default device, then the built-in clock, and says so.
- Pads and Tape open from their source. Tape is drawn as a cassette deck: the reels turn while it
  plays and the tape moves across them along the playlist, the track on the cassette's label, a
  minutes:seconds counter and a lamp, piano keys (eject adds files, play, pause, next, clear), the
  playlist on the cassette's card.
- Settings: one window with a page each (General, Audio, Devices, Plugins, MIDI), opened from the
  Tools menu at the page asked for. The settings file is written whole and then moved into place; a
  damaged one is set aside as settings.bad.json and the defaults are used.
- Global hotkeys (Settings > Hotkeys), working while a game has focus: mute, hold to talk, hold to
  mute, scene, pad, overlay, mini mixer. A combination another app owns is marked. Kept in sessions;
  the protocol has them too.
- A tray icon (click: the mini mixer; menu: Open, Mini mixer, Overlay, Quit), a mini mixer (fader,
  meter and mute for the strips ticked In mini mixer, or the outputs) and an in-game overlay (mic
  channels live or muted, a talk light and level, the first four scenes) that stays on top without
  taking the keyboard. The overlay draws in software and repaints only when what it shows changes;
  meters stop while their window is minimised or hidden (a see-through window drawn by the GPU was
  read back on every repaint and held up the mouse). FAIDER_PERF_SESSION=<session> runs ConsoleTest
  as a timing run instead.
- Simple and Pro modes on the desk. Simple: each strip On/Off, its volume in %, and Playing, Silent
  or Off; wires lit while they carry sound. Pro: the whole desk. Sources now have a level
  (`meters` reports it).
- Ducking: a strip down (-6 to -24 dB) while another sounds, back when it stops (hold, release),
  without moving its fader. Strip menu: Duck under, Duck by. Kept in sessions.
- The mix saved within a second of each change (written whole), the last 60 versions kept, a mix
  that won't load set aside instead of written over.
- An event log (logs\, a file a day, 14 days) and crash reports (a minidump in crashes\, said at the
  next start).
- Solo (S): the other channels and buses cut but what feeds or is fed by the soloed, outputs never;
  not kept. Switching a strip off (no processing, silent, drawn dim) and spacers on the desk: strip
  menu, undoable, kept.
- Strip meters: left and right bars for a stereo strip (after the pan, so panning shows), on a dB scale with its marks, the peak held, a clip light that stays, and the
  highest peak as a number (a click clears them).
- Each strip's and source's node number in its tooltip.
- The website (https://whitedragonman.github.io/faider/), built as the earlier Faider's was: a home
  page, the manual (from docs/MANUAL.md, with setup guides as checklists)
  and the credits, generated by tools/manual-page/build.py. Tools > Manual in the console opens it.
- The manual: docs/MANUAL.md.
- Twelve languages besides English. Most of the text is new and machine-written, so it needs
  reading by native speakers.
