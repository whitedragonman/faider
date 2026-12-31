# Credits

What went into Faider.

## Built in

- **JUCE 8.0.12**: Raw Material Software. AGPLv3 or commercial licence. The console's interface.
- **RNNoise**: Jean-Marc Valin, Xiph.Org Foundation, Mozilla, Amazon. BSD 3-clause licence: [third_party/rnnoise/COPYING](../third_party/rnnoise/COPYING). The Noise reduction section's neural model.
- **WebRTC audio processing 2.1**: The WebRTC project authors, packaged by freedesktop.org. BSD 3-clause licence. The Echo cancel section's echo canceller.
- **Abseil 20240722.0**: The Abseil authors. Apache licence 2.0. Used by the echo canceller.
- **Barlow Semi Condensed**: Jeremy Tribby, The Barlow Project Authors. SIL Open Font License 1.1: [ui/assets/fonts/OFL.txt](../ui/assets/fonts/OFL.txt). The interface's typeface.
- **nlohmann/json 3.11.3**: Niels Lohmann. MIT licence. The command set, mixes and settings.

## Standards and SDKs

- **CLAP 1.2.9**: Alexandre Bique and the CLAP authors. MIT licence. Hosting CLAP plugins, and Faider as a CLAP plugin.
- **VST3 plugin interfaces 3.8.1**: Steinberg Media Technologies. MIT licence. Hosting VST3 plugins, and Faider as a VST3 plugin. VST is a trademark of Steinberg Media Technologies GmbH.
- **LV2 1.18.10**: Steve Harris, David Robillard and the LV2 authors. ISC licence. Hosting LV2 plugins, and Faider as an LV2 plugin.
- **ASIO® SDK 2.3.5**: Steinberg Media Technologies. GPLv3 or Steinberg's licence; used here under the GPLv3: [third_party/asio](../third_party/asio). ASIO interfaces as the clock. ASIO is a registered trademark of Steinberg Media Technologies GmbH.
- **WASAPI** and per-app capture: Microsoft Windows.
- **ITU-R BS.1770 / EBU R 128**: loudness on every output.

<img src="images/asio-compatible.png" alt="ASIO Compatible" width="120">

## Works with (not included)

- **OBS Studio**: the mix in through a virtual cable.
- **VB-CABLE**: VB-Audio Software. Virtual cables between apps.

## Made with

- C++20, CMake and Microsoft Visual C++, on Windows 11.
- The installer: Inno Setup 6.
