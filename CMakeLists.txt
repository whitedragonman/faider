cmake_minimum_required(VERSION 3.22)
project(Faider VERSION 0.1.0 LANGUAGES C CXX)
# (the version is written here only: core/include/faider/Version.h.in carries it into the code,
# the console, the plugins, the installer)
configure_file(core/include/faider/Version.h.in "${CMAKE_BINARY_DIR}/generated/faider/Version.h" @ONLY)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(FAIDER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (CI turns it on)" OFF)
option(FAIDER_WITH_ASIO "Build ASIO in when the Steinberg SDK is in third_party (it has its own licence: see README)" ON)

# The C++ runtime linked in, everywhere: the plugins load into other programs, which may be on a
# machine without the Visual C++ runtime installed, and nothing has to be installed beside them.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Source paths in __FILE__ (WebRTC's checks keep them) cut down to the part inside the source and
# build folders, so no folder of the machine that built it is written into what ships.
if(MSVC)
    foreach(_dir "${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}")
        file(TO_NATIVE_PATH "${_dir}" _native)
        add_compile_options("/d1trimfile:${_native}")
    endforeach()
endif()

function(faider_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        if(FAIDER_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    endif()
endfunction()

# RNNoise 0.2 (Xiph.Org / Jean-Marc Valin, BSD: third_party/rnnoise/COPYING), with its built-in
# model. Plain C on its SSE2 path (every x64 CPU has SSE2).
set(_rnnoise "${CMAKE_SOURCE_DIR}/third_party/rnnoise")
add_library(rnnoise STATIC
    ${_rnnoise}/src/denoise.c
    ${_rnnoise}/src/rnn.c
    ${_rnnoise}/src/pitch.c
    ${_rnnoise}/src/kiss_fft.c
    ${_rnnoise}/src/celt_lpc.c
    ${_rnnoise}/src/nnet.c
    ${_rnnoise}/src/nnet_default.c
    ${_rnnoise}/src/parse_lpcnet_weights.c
    ${_rnnoise}/src/rnnoise_data.c
    ${_rnnoise}/src/rnnoise_tables.c)
target_include_directories(rnnoise PUBLIC ${_rnnoise}/include PRIVATE ${_rnnoise}/src)
target_compile_definitions(rnnoise PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS RNNOISE_BUILD
    OPUS_X86_MAY_HAVE_SSE OPUS_X86_MAY_HAVE_SSE2)
if(MSVC)
    target_compile_options(rnnoise PRIVATE /W0 /O2 /fp:fast)
endif()

# The echo canceller: WebRTC's audio processing (BSD) and Abseil (Apache-2.0), fetched and built here.
add_subdirectory(third_party/webrtc-apm)

# The modifier API: one C header, MIT-licensed (sdk/LICENSE).
add_library(faider_sdk INTERFACE)
target_include_directories(faider_sdk INTERFACE sdk/include)

# core: graph, plans, device control and modifier stacks. No JUCE, no GUI, no Windows headers, so
# it also goes into the plugin build later.
add_library(faider_core STATIC
    core/src/graph/Graph.cpp
    core/src/graph/Plan.cpp
    core/src/devices/DeviceControl.cpp
    core/src/modifiers/Stack.cpp
    core/src/modifiers/Gain.cpp
    core/src/modifiers/Input.cpp
    core/src/modifiers/Dynamics.cpp
    core/src/modifiers/Eq.cpp
    core/src/modifiers/VoiceFx.cpp
    core/src/modifiers/Denoise.cpp
    core/src/modifiers/EchoCancel.cpp
    core/src/modifiers/Width.cpp
    core/src/modifiers/Monitor.cpp
    core/src/modifiers/Strip.cpp
    core/src/engine/Engine.cpp
    core/src/engine/Loudness.cpp
    core/src/engine/DriftFifo.cpp
    core/src/engine/Recorder.cpp
    core/src/engine/Players.cpp)
target_include_directories(faider_core PUBLIC core/include "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(faider_core PUBLIC faider_sdk PRIVATE rnnoise webrtc_apm)
faider_warnings(faider_core)

# Windows: the platform's side (device control through Core Audio). Kept out of core.
add_library(faider_windows STATIC
    platform/windows/src/WindowsDevices.cpp
    platform/windows/src/WasapiStream.cpp
    platform/windows/src/AppCapture.cpp
    platform/windows/src/AsioDevice.cpp
    platform/windows/src/AudioHost.cpp
    platform/windows/src/Binder.cpp
    platform/windows/src/MidiInputs.cpp
    platform/windows/src/MediaFile.cpp
    platform/windows/src/Cable.cpp
    platform/windows/src/AudioBoost.cpp
    platform/windows/src/Unelevated.cpp)
target_include_directories(faider_windows PUBLIC platform/windows/include)
target_link_libraries(faider_windows PUBLIC faider_core PRIVATE ole32 avrt mmdevapi winmm mfplat mfreadwrite mfuuid version setupapi shell32 oleaut32)

# Steinberg ASIO SDK (GPLv3 or proprietary licence; not redistributed: third_party/asiosdk* is
# ignored). Optional: without it, ASIO drivers are listed but not opened.
file(GLOB _asio_candidates "${CMAKE_SOURCE_DIR}/third_party/asiosdk*")
set(_asio "")
foreach(dir ${_asio_candidates})
    if(EXISTS "${dir}/common/iasiodrv.h")
        set(_asio "${dir}")
    endif()
endforeach()
set(ASIO_SDK_DIR "${_asio}" CACHE PATH "The extracted Steinberg ASIO SDK (the folder holding 'common')")
if(FAIDER_WITH_ASIO AND ASIO_SDK_DIR AND EXISTS "${ASIO_SDK_DIR}/common/iasiodrv.h")
    target_include_directories(faider_windows PRIVATE "${ASIO_SDK_DIR}/common" "${ASIO_SDK_DIR}/host" "${ASIO_SDK_DIR}/host/pc")
    target_compile_definitions(faider_windows PRIVATE FAIDER_HAS_ASIO=1)
    message(STATUS "ASIO: ${ASIO_SDK_DIR}")
else()
    target_compile_definitions(faider_windows PRIVATE FAIDER_HAS_ASIO=0)
    message(STATUS "ASIO: built without (no SDK, or FAIDER_WITH_ASIO is off)")
endif()
faider_warnings(faider_windows)

# ---- Plugin formats (milestones 4 and 6) ----
# The formats' interface headers, fetched at pinned versions (all permissively licensed: CLAP MIT,
# VST3 pluginterfaces MIT since 3.8, LV2 ISC).
include(FetchContent)
FetchContent_Declare(clap GIT_REPOSITORY https://github.com/free-audio/clap.git GIT_TAG 1.2.9 GIT_SHALLOW ON)
FetchContent_Declare(vst3_pluginterfaces GIT_REPOSITORY https://github.com/steinbergmedia/vst3_pluginterfaces.git
    GIT_TAG v3.8.1_build_84 GIT_SHALLOW ON)
FetchContent_Declare(lv2 GIT_REPOSITORY https://github.com/lv2/lv2.git GIT_TAG v1.18.10 GIT_SHALLOW ON)
FetchContent_GetProperties(clap)
if(NOT clap_POPULATED)
    FetchContent_Populate(clap)
endif()
FetchContent_GetProperties(vst3_pluginterfaces)
if(NOT vst3_pluginterfaces_POPULATED)
    FetchContent_Populate(vst3_pluginterfaces)
endif()
FetchContent_GetProperties(lv2)
if(NOT lv2_POPULATED)
    FetchContent_Populate(lv2)
endif()

add_library(clap_headers INTERFACE)
target_include_directories(clap_headers INTERFACE "${clap_SOURCE_DIR}/include")

# pluginterfaces expects to be included as "pluginterfaces/...": a folder that holds it.
set(_vst3_root "${CMAKE_BINARY_DIR}/vst3_include")
file(MAKE_DIRECTORY "${_vst3_root}")
if(NOT EXISTS "${_vst3_root}/pluginterfaces")
    file(COPY "${vst3_pluginterfaces_SOURCE_DIR}/" DESTINATION "${_vst3_root}/pluginterfaces")
endif()
add_library(vst3_interfaces STATIC
    ${_vst3_root}/pluginterfaces/base/conststringtable.cpp
    ${_vst3_root}/pluginterfaces/base/funknown.cpp
    ${_vst3_root}/pluginterfaces/base/ustring.cpp
    hosts/src/vst3/Vst3Iids.cpp)
target_include_directories(vst3_interfaces PUBLIC "${_vst3_root}" hosts/src/vst3)
if(MSVC)
    target_compile_options(vst3_interfaces PRIVATE /W0)
endif()

# LV2's headers are laid out as include/lv2/<area>/<file>.h in the repo.
add_library(lv2_headers INTERFACE)
target_include_directories(lv2_headers INTERFACE "${lv2_SOURCE_DIR}/include")

# Hosting: CLAP, VST3 and LV2 plugins as modifiers.
add_library(faider_hosts STATIC
    hosts/src/Catalog.cpp
    hosts/src/Scanning.cpp
    hosts/src/Extensions.cpp
    hosts/src/ClapHost.cpp
    hosts/src/vst3/Vst3Host.cpp
    hosts/src/lv2/Lv2Host.cpp
    hosts/src/lv2/Turtle.cpp)
target_include_directories(faider_hosts PUBLIC hosts/include)
target_link_libraries(faider_hosts PUBLIC faider_core PRIVATE clap_headers vst3_interfaces lv2_headers ole32 shell32)
faider_warnings(faider_hosts)

add_executable(faider-scan tools/faider-scan/main.cpp)
target_link_libraries(faider-scan PRIVATE faider_hosts)
faider_warnings(faider-scan)

# Faider's modifiers as plugins.
add_library(faider_clap MODULE plugins/clap/FaiderClap.cpp)
set_target_properties(faider_clap PROPERTIES OUTPUT_NAME "Faider" SUFFIX ".clap")
target_link_libraries(faider_clap PRIVATE faider_core clap_headers)
faider_warnings(faider_clap)

# The VST3 plugin, built straight into its bundle: build/vst3/<config>/Faider.vst3/Contents/x86_64-win/.
add_library(faider_vst3 MODULE plugins/vst3/FaiderVst3.cpp)
set_target_properties(faider_vst3 PROPERTIES OUTPUT_NAME "Faider" SUFFIX ".vst3"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/vst3/$<CONFIG>/Faider.vst3/Contents/x86_64-win"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/vst3/$<CONFIG>/lib")
target_link_libraries(faider_vst3 PRIVATE faider_core vst3_interfaces)
faider_warnings(faider_vst3)

# The LV2 plugin, built into its bundle (build/lv2/<config>/Faider.lv2/) with its .ttl written
# beside it from the modifiers' own parameter tables.
add_executable(faider-lv2-ttl tools/faider-lv2-ttl/main.cpp)
target_include_directories(faider-lv2-ttl PRIVATE plugins/lv2)
target_link_libraries(faider-lv2-ttl PRIVATE faider_core)
faider_warnings(faider-lv2-ttl)
add_library(faider_lv2 MODULE plugins/lv2/FaiderLv2.cpp)
set_target_properties(faider_lv2 PROPERTIES OUTPUT_NAME "Faider"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lv2/$<CONFIG>/Faider.lv2"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lv2/$<CONFIG>/lib")
target_include_directories(faider_lv2 PRIVATE plugins/lv2)
target_link_libraries(faider_lv2 PRIVATE faider_core lv2_headers)
faider_warnings(faider_lv2)
add_dependencies(faider_lv2 faider-lv2-ttl)
add_custom_command(TARGET faider_lv2 POST_BUILD
    COMMAND faider-lv2-ttl "$<TARGET_FILE_DIR:faider_lv2>" "$<TARGET_FILE_NAME:faider_lv2>"
    COMMENT "Writing the LV2 bundle's .ttl")

# ---- Control (milestone 5): the JSON protocol, MIDI, OBS ----
FetchContent_Declare(nlohmann_json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
FetchContent_GetProperties(nlohmann_json)
if(NOT nlohmann_json_POPULATED)
    FetchContent_Populate(nlohmann_json)
endif()
add_library(json_headers INTERFACE)
target_include_directories(json_headers INTERFACE "${nlohmann_json_SOURCE_DIR}/include")

add_library(faider_control STATIC
    control/src/Crypto.cpp
    control/src/WebSocket.cpp
    control/src/Controller.cpp
    control/src/Obs.cpp
    control/src/Midi.cpp
    control/src/Plugins.cpp)
target_include_directories(faider_control PUBLIC control/include)
target_link_libraries(faider_control PUBLIC faider_core faider_hosts json_headers PRIVATE ws2_32)
faider_warnings(faider_control)

# ---- The console (milestone 7): JUCE 8 (AGPLv3, as Faider) for the window only ----
FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.12 GIT_SHALLOW ON)
FetchContent_MakeAvailable(juce)
# OpenVR (Valve, BSD-3-Clause): the SteamVR overlay. Its header, import library and DLL, fetched at a
# pinned version and checked; the DLL is delay-loaded, so it's only touched while SteamVR runs.
set(_openvr "${CMAKE_BINARY_DIR}/_deps/openvr-2.18.4")
set(_openvr_base "https://raw.githubusercontent.com/ValveSoftware/openvr/v2.18.4")
foreach(_f "headers/openvr.h|8A60C7FCA0541B5819DA9B0ECDBAEC9CB99A471887B652B62F034B96746B5FA9"
           "lib/win64/openvr_api.lib|A0BF57C5920F569E8D21AB3E5BC95BAC4B73E2016217F8B5B93495A2A7197BBB"
           "bin/win64/openvr_api.dll|5D2AB20DB40A68D5042AE52B1CAAEABE55E9DF09FFE9445AE07E1A3969EF7135"
           "LICENSE|F56FF606104D4EF18E617921A75C73AD73B5A1A1D70C69590C29DE16919E04AD")
    string(REPLACE "|" ";" _parts "${_f}")
    list(GET _parts 0 _path)
    list(GET _parts 1 _hash)
    if(NOT EXISTS "${_openvr}/${_path}")
        file(DOWNLOAD "${_openvr_base}/${_path}" "${_openvr}/${_path}" EXPECTED_HASH SHA256=${_hash} STATUS _status)
        list(GET _status 0 _code)
        if(NOT _code EQUAL 0)
            message(FATAL_ERROR "OpenVR: ${_path} couldn't be fetched (${_status})")
        endif()
    endif()
endforeach()
add_library(openvr INTERFACE)
target_include_directories(openvr INTERFACE "${_openvr}/headers")
target_link_libraries(openvr INTERFACE "${_openvr}/lib/win64/openvr_api.lib" delayimp)
target_link_options(openvr INTERFACE "/DELAYLOAD:openvr_api.dll")
set(OPENVR_DLL "${_openvr}/bin/win64/openvr_api.dll")
set(FAIDER_UI_SOURCES ui/src/Model.cpp ui/src/Views.cpp ui/src/Frames.cpp ui/src/Language.cpp ui/src/Settings.cpp ui/src/Hotkeys.cpp ui/src/SessionStore.cpp ui/src/EventLog.cpp
    ui/src/SteamVr.cpp ui/src/Encode.cpp ui/src/Update.cpp)
# The interface's translations (ui/i18n/<code>.txt), built in.
file(GLOB FAIDER_TRANSLATIONS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/ui/i18n/*.txt")
juce_add_binary_data(FaiderTranslations HEADER_NAME FaiderTranslations.h NAMESPACE FaiderTranslations SOURCES ${FAIDER_TRANSLATIONS})
set(FAIDER_JUCE_SETTINGS JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_STANDALONE_APPLICATION=1)

# The console's icon (the tray's too).
juce_add_binary_data(FaiderAssets HEADER_NAME FaiderAssets.h NAMESPACE FaiderAssets SOURCES ui/assets/faider.png)

juce_add_gui_app(FaiderConsole PRODUCT_NAME "Faider Console" VERSION ${PROJECT_VERSION} COMPANY_NAME "Faider"
    ICON_BIG "${CMAKE_SOURCE_DIR}/ui/assets/faider.png")
target_sources(FaiderConsole PRIVATE ${FAIDER_UI_SOURCES} ui/src/Main.cpp)
target_compile_definitions(FaiderConsole PRIVATE ${FAIDER_JUCE_SETTINGS})
target_link_libraries(FaiderConsole PRIVATE faider_control faider_windows openvr FaiderTranslations FaiderAssets juce::juce_gui_basics juce::juce_gui_extra juce::juce_audio_formats
    juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)
# Windows audio boost: the part that runs as administrator (Windows asks first), and only that.
add_executable(faider-boost WIN32 tools/faider-boost/main.cpp)
target_link_libraries(faider-boost PRIVATE faider_windows shell32)
faider_warnings(faider-boost)

add_dependencies(FaiderConsole faider-scan faider-boost)
# The console scans plugins (and checks extensions) with faider-scan.exe from its own folder, and
# starts faider-boost.exe from there.
add_custom_command(TARGET FaiderConsole POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:faider-scan>" "$<TARGET_FILE_DIR:FaiderConsole>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:faider-boost>" "$<TARGET_FILE_DIR:FaiderConsole>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OPENVR_DLL}" "$<TARGET_FILE_DIR:FaiderConsole>"
    COMMENT "faider-scan.exe, faider-boost.exe and openvr_api.dll beside the console")


enable_testing()
foreach(test GraphTest DeviceControlTest ModifierTest StripTest EngineTest DriftFifoTest PlayersTest WindowsDevicesTest AudioHostTest)
    add_executable(${test} tests/${test}.cpp)
    target_link_libraries(${test} PRIVATE faider_core)
    faider_warnings(${test})
    add_test(NAME ${test} COMMAND ${test})
endforeach()
target_sources(ModifierTest PRIVATE tests/c_modifier.c)
# Reads this machine's devices; its only writes set a device to what it already is.
target_link_libraries(WindowsDevicesTest PRIVATE faider_windows)
# Plays silence on the default playback device and loops it back into a counter for 2 s; skips
# without a device.
target_link_libraries(AudioHostTest PRIVATE faider_windows)

# Plugin hosting: Faider's own plugins in each format, real VST3 plugins found on the machine,
# and a plugin that crashes while scanned (crash_plugin.clap).
add_library(crash_plugin MODULE tests/crash_plugin.cpp)
set_target_properties(crash_plugin PROPERTIES SUFFIX ".clap")
target_link_libraries(crash_plugin PRIVATE clap_headers)
# The SDK's example extension, and one made for a later API (to be refused).
add_library(example_tremolo SHARED examples/tremolo/tremolo.c)
set_target_properties(example_tremolo PROPERTIES OUTPUT_NAME "tremolo")
target_link_libraries(example_tremolo PRIVATE faider_sdk)
faider_warnings(example_tremolo)
add_library(bad_extension SHARED tests/bad_extension.c)
target_link_libraries(bad_extension PRIVATE faider_sdk)
add_executable(PluginHostTest tests/PluginHostTest.cpp)
target_link_libraries(PluginHostTest PRIVATE faider_hosts faider_control)
target_compile_definitions(PluginHostTest PRIVATE
    FAIDER_VST3_BUNDLE="${CMAKE_BINARY_DIR}/vst3/$<CONFIG>/Faider.vst3"
    FAIDER_LV2_BUNDLE="${CMAKE_BINARY_DIR}/lv2/$<CONFIG>/Faider.lv2")
add_dependencies(PluginHostTest faider_clap faider_vst3 faider_lv2 faider-scan crash_plugin example_tremolo bad_extension)
faider_warnings(PluginHostTest)
add_test(NAME PluginHostTest COMMAND PluginHostTest)

# The control protocol, and OBS (a stand-in).
add_executable(ControlTest tests/ControlTest.cpp)
target_link_libraries(ControlTest PRIVATE faider_control)
faider_warnings(ControlTest)
add_test(NAME ControlTest COMMAND ControlTest)

# Real files through Media Foundation, and pads and tape through the controller.
add_executable(MediaTest tests/MediaTest.cpp)
target_link_libraries(MediaTest PRIVATE faider_control faider_windows)
faider_warnings(MediaTest)
add_test(NAME MediaTest COMMAND MediaTest)

# The console, headless (offscreen components; no window is shown).
juce_add_console_app(ConsoleTest)
target_sources(ConsoleTest PRIVATE ${FAIDER_UI_SOURCES} tests/ConsoleTest.cpp)
target_compile_definitions(ConsoleTest PRIVATE ${FAIDER_JUCE_SETTINGS} JUCE_STANDALONE_APPLICATION=0)
target_link_libraries(ConsoleTest PRIVATE faider_control faider_windows openvr FaiderTranslations juce::juce_gui_basics juce::juce_gui_extra juce::juce_audio_formats juce::juce_recommended_config_flags)
# (a plugin file dropped on a strip: Faider's own VST3, scanned with faider-scan)
target_compile_definitions(ConsoleTest PRIVATE FAIDER_SCAN_TOOL="$<TARGET_FILE:faider-scan>"
    FAIDER_VST3_BUNDLE="${CMAKE_BINARY_DIR}/vst3/$<CONFIG>/Faider.vst3")
# (a section with its own window: shown as a placeholder with a button to it)
add_library(editor_extension SHARED tests/editor_extension.c)
target_link_libraries(editor_extension PRIVATE faider_sdk)
target_compile_definitions(ConsoleTest PRIVATE FAIDER_EDITOR_EXTENSION="$<TARGET_FILE:editor_extension>")
add_dependencies(ConsoleTest faider-scan faider_vst3 editor_extension)
add_test(NAME ConsoleTest COMMAND ConsoleTest)

# Every language's table against the keys in the code.
juce_add_console_app(TranslationTest)
target_sources(TranslationTest PRIVATE tests/TranslationTest.cpp ui/src/Language.cpp ui/src/Settings.cpp)
target_compile_definitions(TranslationTest PRIVATE ${FAIDER_JUCE_SETTINGS} JUCE_STANDALONE_APPLICATION=0
    FAIDER_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(TranslationTest PRIVATE faider_core FaiderTranslations juce::juce_core juce::juce_recommended_config_flags)
add_test(NAME TranslationTest COMMAND TranslationTest)
