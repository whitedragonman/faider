// Faider Console: the engine on this machine's devices, with the console window, and the same
// control protocol (ws://127.0.0.1:7290, OSC on 7291) and session file as the faider program.

#include "Encode.h"
#include "EventLog.h"
#include "Hotkeys.h"
#include "Language.h"
#include "Model.h"
#include "SessionStore.h"
#include "Settings.h"
#include "SteamVr.h"
#include "Views.h"

#include "faider/Version.h"
#include "faider/control/Osc.h"
#include "faider/control/Plugins.h"
#include "faider/control/WebSocket.h"
#include "faider/windows/AudioBoost.h"
#include "faider/windows/AppCapture.h"
#include "faider/windows/AsioDevice.h"
#include "faider/windows/Binder.h"
#include "faider/windows/Cable.h"
#include "faider/windows/MediaFile.h"
#include "faider/windows/MidiInputs.h"
#include "faider/windows/Unelevated.h"
#include "faider/windows/WindowsDevices.h"
#include "faider/hosts/Extensions.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include "FaiderAssets.h"

#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <climits>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <fstream>
#include <set>
#include <sstream>

namespace {

using namespace faider;
using namespace juce;

File sessionFile() {
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Faider-next").getChildFile("session.json");
}

// The plugins Faider knows, kept between runs.
File pluginsFile() {
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Faider-next").getChildFile("plugins.json");
}

// What the Audio tool works on here: the host (its clock), the binder (its streams), VB-CABLE.
struct WindowsAudio : ui::AudioSystem {
    windows::AudioHost& host;
    windows::WindowsDevices& devices;
    std::function<windows::Binder*()> binder;
    std::function<void()> restartNow;
    WindowsAudio(windows::AudioHost& h, windows::WindowsDevices& d) : host(h), devices(d) {}

    std::vector<Clock> clocks() override {
        std::vector<Clock> out{{"default", TRANS("Default device").toStdString()}};
        for (const auto& d : devices.list())
            if (d.present && d.flow == faider::devices::Flow::Render) out.push_back({"device:" + d.id, d.name});
        if (windows::AsioDevice::available())
            for (const auto& a : windows::asioDrivers()) out.push_back({"asio:" + a.name, a.name + "  (ASIO)"});
        out.push_back({"builtin", TRANS("Built-in clock").toStdString()});
        return out;
    }
    std::string clockKeyNow() override {
        switch (host.clock()) {
            case windows::AudioHost::Clock::Device: return host.masterId().empty() ? "default" : "device:" + host.masterId();
            case windows::AudioHost::Clock::Asio: return "asio:" + host.asioDriver();
            default: return "builtin";
        }
    }
    std::string clockNow() override {
        if (!host.running()) return TRANS("Not running").toStdString();
        String what;
        switch (host.clock()) {
            case windows::AudioHost::Clock::Device: {
                what = TRANS("Default device");
                for (const auto& d : devices.list())
                    if (d.id == host.masterId()) what = String::fromUTF8(d.name.c_str());
                break;
            }
            case windows::AudioHost::Clock::Asio: what = String::fromUTF8(host.asioDriver().c_str()) + " (ASIO)"; break;
            default: what = TRANS("built-in clock"); break;
        }
        return TRANS("%1, %2 Hz, %3 samples")
            .replace("%1", what)
            .replace("%2", String(static_cast<int>(host.engine().sampleRate())))
            .replace("%3", String(static_cast<int>(host.engine().maxFrames())))
            .toStdString();
    }
    std::vector<uint32_t> asioBufferSizes() override { return host.asioBufferSizes(); }
    uint32_t asioBufferNow() override { return host.clock() == windows::AudioHost::Clock::Asio ? host.engine().maxFrames() : 0; }
    bool asioControlPanel() override { return host.asioControlPanel(); }
    std::vector<Stream> streams() override {
        std::vector<Stream> out;
        if (auto* b = binder ? binder() : nullptr)
            for (const auto& s : b->streams())
                out.push_back({s.name, s.device, s.input, s.open, s.direct, s.health.lost, s.error, s.health.underruns, s.health.overruns,
                               s.health.resyncs, s.health.correctionPpm});
        return out;
    }
    Cable cable() override {
        const auto c = windows::readCable();
        return {c.installed, c.sampleRate, c.latency};
    }
    bool applyCable(int rate, int latency, bool& restarted, std::string& error) override { return windows::applyCable(rate, latency, restarted, error); }
    void restart() override {
        if (restartNow) restartNow();
    }
};

class ConsoleApp : public JUCEApplication, private Timer {
public:
    // Started as administrator: again with ordinary rights, through the desktop's shell (the overlay
    // can't reach an elevated program), and this copy goes. Not a copy that's itself a restart (no
    // loop), nor with --allow-admin, nor when the shell is elevated too (it would come back the same).
    ConsoleApp() {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        std::wstring args;
        bool skip = false;
        for (int i = 1; argv && i < argc; ++i) {
            const std::wstring a = argv[i];
            if (a == L"--restarted" || a == L"--allow-admin") skip = true;
            args += (args.empty() ? L"" : L" ") + (a.find(L' ') != std::wstring::npos ? L"\"" + a + L"\"" : a);
        }
        LocalFree(argv);
        if (skip || !windows::unelevated::isElevated() || windows::unelevated::shellIsElevated()) return;
        args += (args.empty() ? L"" : L" ") + std::wstring(L"--restarted ") + std::to_wstring(GetCurrentProcessId());
        AllowSetForegroundWindow(ASFW_ANY);  // (the new copy may take the foreground this one was given)
        const String exe = File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
        if (windows::unelevated::launchAsShell(exe.toWideCharPointer(), args)) ExitProcess(0);
    }
    const String getApplicationName() override { return "Faider Console"; }
    const String getApplicationVersion() override { return FAIDER_VERSION; }
    // One at a time; but a restart starts the new one while this is closing (it waits for it).
    bool moreThanOneInstanceAllowed() override { return String(GetCommandLineW()).contains("--restarted"); }

    // The ASIO driver for the hardware Windows' default playback device is on, or empty.
    std::string defaultAsioDriver() {
        if (!windows::AsioDevice::available()) return {};
        std::string adapter;
        for (const auto& d : backend_.list())
            if (d.present && d.flow == devices::Flow::Render)
                if (const auto s = backend_.state(d.id); s && s->defaultFor[0]) adapter = d.adapter;
        if (adapter.empty()) return {};
        for (const auto& a : windows::asioDrivers())
            if (windows::asioMatchesAdapter(a.name, adapter)) return a.name;
        return {};
    }

    // What runs the audio: the clock chosen in the Audio tool (settings), else Windows' default
    // playback device (its ASIO driver if it has one); if that can't start, the built-in clock.
    bool startAudio(std::string& info) {
        std::string error;
        const String chosen = ui::settings::get("clock", "default");
        bool started = false;
        if (chosen.startsWith("asio:"))
            started = host_.startAsio(chosen.fromFirstOccurrenceOf("asio:", false, false).toStdString(), error,
                                      static_cast<uint32_t>(ui::settings::getInt("asioBuffer", 0)));
        else if (chosen.startsWith("device:"))
            started = host_.start(chosen.fromFirstOccurrenceOf("device:", false, false).toStdString(), error);
        else if (chosen == "builtin")
            started = host_.startBuiltIn(ui::settings::getInt("builtinRate", 48000), static_cast<uint32_t>(ui::settings::getInt("builtinBlock", 480)), error);
        else {
            // As the earlier Faider: the ASIO driver of the hardware Windows plays through, if it
            // has one (its own channels then go straight through it), else that device.
            const std::string asio = defaultAsioDriver();
            started = !asio.empty() && host_.startAsio(asio, error, static_cast<uint32_t>(ui::settings::getInt("asioBuffer", 0)));
            if (!started) started = host_.start("", error);
        }
        if (started) {
            info = audio_.clockNow();
            return true;
        }
        const std::string why = error;
        if (chosen != "default" && chosen != "builtin" && host_.start("", error)) {
            info = TRANS("%1 unavailable, using default (%2)").replace("%1", chosen).replace("%2", String(why)).toStdString();
            return true;
        }
        if (host_.startBuiltIn(48000.0, 480, error)) {
            info = TRANS("No playback device, using built-in clock (%1)").replace("%1", String(why)).toStdString();
            return true;
        }
        AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon, "Faider", TRANS("Audio failed: %1").replace("%1", String(error)));
        return false;
    }

    void initialise(const String& commandLine) override {
        // Restarted: the copy before has to have closed (and saved the session) first.
        if (commandLine.contains("--restarted")) {
            const auto pid = static_cast<DWORD>(commandLine.fromFirstOccurrenceOf("--restarted", false, false).trim().getLargeIntValue());
            if (HANDLE before = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
                WaitForSingleObject(before, 15000);
                CloseHandle(before);
            }
        }
        ui::language::apply(ui::language::chosen());  // (before any text is made)
        ui::colours::useTheme(ui::settings::get("theme", "dark"));  // (before any window is made)
        look_.applyColours();
        LookAndFeel::setDefaultLookAndFeel(&look_);
        ui::SettingsView::applyZoom();
        startInTray_ = commandLine.contains("--tray");  // (started with Windows: the tray only)
        std::string info;
        if (!startAudio(info)) {
            quit();
            return;
        }
        devices_ = std::make_unique<devices::DeviceControl>(backend_);
        const String scanTool = File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("faider-scan.exe").getFullPathName();
        const size_t extensions = extensions_.loadFolder(hosts::Extensions::folder(), scanTool.toStdString());
        if (extensions) info += "  |  " + std::to_string(extensions) + " extensions";
        controller_ = std::make_unique<control::Controller>(host_.engine(), devices_.get(), &catalog_, &extensions_);
        controller_->setAudioOpener(windows::openAudioFile);
        // The apps playing sound: listed on a thread of their own every 2 s (a listing waits on
        // Windows' audio service for about a third of a second, which froze this thread); the
        // controller and the Apps page read the latest list.
        appsThread_ = std::thread([this] {
            while (!appsStop_) {
                control::Json list = control::Json::array();
                for (const auto& a : windows::listAudioApps()) list.push_back({{"exe", a.exe}, {"name", a.name}, {"pid", a.processId}});
                std::unique_lock lock(appsMutex_);
                appsNow_ = std::move(list);
                appsWake_.wait_for(lock, std::chrono::seconds(2), [this] { return appsStop_.load(); });
            }
        });
        controller_->setAppLister([this] {
            const std::lock_guard lock(appsMutex_);
            return appsNow_;
        });
        // OSC recordings: where the record buttons put theirs.
        const File recordings = File::getSpecialLocation(File::userMusicDirectory).getChildFile("Faider");
        recordings.createDirectory();
        controller_->setRecordFolder(recordings.getFullPathName().toStdString());
        binder_ = std::make_unique<windows::Binder>(host_);
        binder_->log = [this](const std::string& text) { log_.add(String::fromUTF8(text.c_str()), text.find("couldn't") != std::string::npos || text.find(" took ") != std::string::npos); };
        for (const auto& d : backend_.list())
            if (d.present) presentDevices_.insert(d.name);
        devicesKnown_ = true;
        controller_->onGraphChanged = [this] { binder_->sync(); };
        // A finished recording: into the format chosen (Settings > General), the WAV kept if that fails.
        controller_->onRecorded = [this](uint32_t, const std::string& path) {
            const String format = ui::settings::get("recordFormat", "wav");
            if (format == "wav") return;
            encoder_.convert(File(String::fromUTF8(path.c_str())), format, [this](File, String error) {
                if (error.isNotEmpty() && main_) main_->notices().add("recording", TRANS("Recording kept as WAV") + ": " + error, true);
            });
        };

        // The plugins found before (any whose file has gone left out), then the last session.
        const size_t gone = control::loadPlugins(catalog_, pluginsFile().getFullPathName().toStdString());
        if (gone) info += "  |  " + TRANS("%1 plugins removed").replace("%1", String(static_cast<int>(gone))).toStdString();
        // The last mix. One that won't load is set aside (never written over), and Faider starts empty.
        std::string unread;
        auto json = store_.load(unread);
        firstRun_ = !json && unread.empty();  // (no mix yet: the manual's Getting started opens once the window's up)
        if (json) {
            if (const std::string why = controller_->loadSession(*json); !why.empty()) {
                const File aside = store_.setAside();
                unread = why + " (" + aside.getFileName().toStdString() + ")";
            } else {
                store_.keepVersion(controller_->session());  // (where this run starts: a version to go back to)
            }
        }
        {
            if (!unread.empty()) info += "  |  " + TRANS("Session not loaded: %1").replace("%1", String(unread)).toStdString();
            if (!controller_->loadWarnings().empty()) {
                String names;
                for (const auto& w : controller_->loadWarnings()) names << (names.isEmpty() ? "" : ", ") << String::fromUTF8(w.c_str());
                info += "  |  " + TRANS("Missing: %1").replace("%1", names).toStdString();
            }
        }
        // Crashed last time: said once (the dump's in crashes\). From now on a crash writes one.
        const File crashes = sessionFile().getParentDirectory().getChildFile("crashes");
        if (const File last = ui::crash::newest(crashes); last.existsAsFile() && ui::settings::get("crashSeen") != last.getFileName()) {
            info += "  |  " + TRANS("Crashed last time: %1").replace("%1", last.getFileName()).toStdString();
            ui::settings::set("crashSeen", last.getFileName());
        }
        ui::crash::install(crashes);
        savePlugins();
        std::string error;
        if (ws_.start(7290, error)) info += "  |  control ws://127.0.0.1:7290";
        oscPort_ = ui::settings::getInt("oscPort", 7291);
        oscNetwork_ = ui::settings::getInt("oscNetwork", 0) != 0;
        oscOn_ = ui::settings::getInt("oscOn", 1) != 0;
        if (oscOn_ && osc_.start(static_cast<uint16_t>(oscPort_), error, oscNetwork_)) info += "  |  OSC " + std::to_string(oscPort_);

        openMidi();
        model_ = std::make_unique<ui::Model>(*controller_, &catalog_);
        // The event log: what the start said, every error and note, and what happened.
        log_.add("Faider " + String(FAIDER_VERSION));
        for (const auto& part : StringArray::fromTokens(String(info), "|", ""))
            if (part.trim().isNotEmpty()) log_.add(part.trim());
        model_->onMessage = [this](const std::string& text, bool problem) { log_.add(String::fromUTF8(text.c_str()), problem); };
        controller_->onEvent = [this](const control::Json& e) {
            const std::string kind = e.value("event", "");
            auto nameOf = [&] {
                const auto* n = e.contains("node") ? host_.engine().graph().find(graph::NodeId{e["node"].get<uint32_t>()}) : nullptr;
                return n ? String::fromUTF8(n->name.c_str()) : String();
            };
            auto text = [&](const char* key) { return String::fromUTF8(e.value(key, std::string()).c_str()); };
            auto notice = [&](const char* what, const String& s, bool problem = false) {
                if (main_) main_->notices().add(what, s, problem);
            };
            if (kind == "light") {
                light_ = ui::Light::of(e);
                showTrayLight(false);
                sendLightMidi(false);
            } else if (kind == "devices") {
                log_.add("Devices changed");
                // The mix following them (Devices > Auto): strips added and deleted.
                for (const auto& n : e.value("added", control::Json::array())) {
                    log_.add("Strip added for " + String::fromUTF8(n.get<std::string>().c_str()));
                    notice("devices", TRANS("%1 added").replace("%1", String::fromUTF8(n.get<std::string>().c_str())));
                }
                for (const auto& n : e.value("removed", control::Json::array())) {
                    log_.add("Strip deleted: " + String::fromUTF8(n.get<std::string>().c_str()) + " (its device has gone)");
                    notice("devices", TRANS("%1 removed").replace("%1", String::fromUTF8(n.get<std::string>().c_str())), true);
                }
            }
            else if (kind == "talkingMuted" && ui::settings::getInt("warnMutedTalk", 1) != 0) {
                log_.add(text("name") + " is muted, but you're talking", true);
                if (tray_) tray_->showInfoBubble(TRANS("Your mic is muted"), text("name"));  // (the window may be behind a game)
            } else if (kind == "rateSynced") log_.add(text("device") + " set to " + String(e.value("rate", 0)) + " Hz");
            else if (kind == "rateSyncFailed") log_.add(text("device") + ": not synced (" + text("error") + ")", true);
            else if (kind == "scene") {
                log_.add("Scene " + text("name"));
                notice("scenes", TRANS("Scene") + ": " + text("name"));
            } else if (kind == "macro") {
                log_.add("Macro " + text("name"));
                notice("macros", TRANS("Macro") + ": " + text("name"));
            } else if (kind == "undo" || kind == "redo") {
                notice("undo", (kind == "undo" ? TRANS("Undo") : TRANS("Redo")) + ": " + text("label"));
            } else if (kind == "clip") {
                log_.add(text("name") + " clipped", true);
                notice("clip", TRANS("Clipping") + ": " + text("name"), true);
            } else if (kind == "recording") log_.add((e.value("recording", false) ? "Recording " : "Stopped recording ") + nameOf());
        };
        model_->onPluginsChanged = [this] { savePlugins(); };
        const String tool = File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("faider-scan.exe").getFullPathName();
        auto* content = new ui::MainComponent(*model_, tool.toStdString(), info);
        audio_.binder = [this] { return binder_.get(); };
        audio_.restartNow = [this] {
            // A new copy (told to wait for this one), then this one closes as usual.
            const File exe = File::getSpecialLocation(File::currentExecutableFile);
            if (exe.startAsProcess("--restarted " + String(static_cast<int>(GetCurrentProcessId())))) systemRequestedQuit();
            else if (model_) model_->report(TRANS("Restart failed").toStdString());
        };
        content->setAudioSystem(&audio_);
        content->mix().setStore(&store_);
        content->automation().oscNetwork = [this] { return oscNetwork_; };
        content->automation().oscOn = [this] { return oscOn_; };
        content->automation().setOscOn = [this](bool on) -> std::string {
            osc_.stop();
            if (on) {
                std::string why;
                if (!osc_.start(static_cast<uint16_t>(oscPort_), why, oscNetwork_)) return why;
            }
            oscOn_ = on;
            ui::settings::set("oscOn", on ? 1 : 0);
            log_.add(on ? "OSC: on" : "OSC: off");
            return {};
        };
        content->settings().restartNow = audio_.restartNow;
        content->lightPage().midiOutputs = [] { return windows::MidiOutput::devices(); };
        content->lightPage().onScreen = [this](bool on) { showLight(on); };
        content->lightPage().onTray = [this] { showTrayLight(true); };
        content->lightPage().onVr = [this] {
            if (steamVr_) steamVr_->setShowLight(ui::lightSettings::vr());
        };
        content->lightPage().onMidi = [this] { openLightMidi(); };
        content->automation().setOscNetwork = [this](bool on) -> std::string {
            // The same port, for this PC only or for other devices too (Windows may ask to allow it).
            if (!oscOn_) {  // (off: kept for when it's on again)
                oscNetwork_ = on;
                ui::settings::set("oscNetwork", on ? 1 : 0);
                return {};
            }
            osc_.stop();
            std::string why;
            if (!osc_.start(static_cast<uint16_t>(oscPort_), why, on)) {
                std::string ignored;
                osc_.start(static_cast<uint16_t>(oscPort_), ignored, oscNetwork_);
                return why;
            }
            oscNetwork_ = on;
            ui::settings::set("oscNetwork", on ? 1 : 0);
            log_.add(on ? "OSC from other devices: on" : "OSC from other devices: off");
            return {};
        };
        content->automation().oscPort = [this] { return oscPort_; };
        content->automation().setOscPort = [this](int port) -> std::string {
            // Listening on the new port, or (if it can't) on the old one again.
            if (!oscOn_) {
                oscPort_ = port;
                ui::settings::set("oscPort", port);
                return {};
            }
            osc_.stop();
            std::string why;
            if (!osc_.start(static_cast<uint16_t>(port), why, oscNetwork_)) {
                std::string ignored;
                osc_.start(static_cast<uint16_t>(oscPort_), ignored, oscNetwork_);
                return TRANS("Port %1: %2").replace("%1", String(port)).replace("%2", String(why)).toStdString();
            }
            oscPort_ = port;
            ui::settings::set("oscPort", port);
            return {};
        };
        main_ = content;
        main_->settings().onNewVersion = [this](const String& version) {
            if (main_) main_->notices().add("updates", TRANS("Faider %1 is out").replace("%1", version));
            log_.add("Faider " + version + " is out");
        };
        content->hotkeys().statusOf = [this](size_t i) { return hotkeysRefused_.count(i) ? TRANS("In use") : String(); };
        content->midi().inputs = [this] {
            // Every input on this PC: on (asked for), and open (on, and not busy elsewhere).
            std::vector<ui::MidiView::Input> out;
            const auto off = midiOff();
            const auto open = controller_->handle(control::Json{{"cmd", "midiDevices"}}).value("devices", control::Json::array());
            for (const auto& name : windows::MidiInputs::devices()) {
                const bool on = std::find(off.begin(), off.end(), name) == off.end();
                out.push_back({name, on, std::find(open.begin(), open.end(), name) != open.end()});
            }
            return out;
        };
        content->midi().setInput = [this](const std::string& name, bool on) {
            auto off = midiOff();
            std::erase(off, name);
            if (!on) off.push_back(name);
            StringArray list;
            for (const auto& n : off) list.add(String::fromUTF8(n.c_str()));
            ui::settings::set("midiOff", list.joinIntoString("\n"));
            openMidi();
        };
        content->midi().reopenInputs = [this] { openMidi(); };
        content->onWindow = [this](const String& which) { which == "mini" ? toggleMini() : toggleOverlay(); };
        content->preflight().moreChecks = [] {
            // The boost asked for, gone (Windows restarted its audio).
            control::Json checks = control::Json::array();
            const auto s = windows::boost::read();
            if (ui::settings::getInt("boostWanted", 0) != 0 && s.pid != 0 && s.priority != windows::boost::Priority::unknown) {
                const bool on = windows::boost::isBoosted(s.priority);
                checks.push_back({{"id", "boost"}, {"ok", on},
                                  {"text", on ? "Windows audio is boosted" : "Windows audio is back at Normal priority: the boost is off"},
                                  {"fix", on ? "" : "Boost"},
                                  {"commands", on ? control::Json::array() : control::Json::array({{{"open", "general"}}})}});
            }
            return checks;
        };
        window_ = std::make_unique<Window>(content, !startInTray_);
        makeTray();
        steamVr_ = std::make_unique<ui::SteamVr>(*model_);
        steamVr_->onRunning = [this](bool running) {
            log_.add(running ? "SteamVR overlay on" : "SteamVR closed");
            if (controller_) controller_->steamVrChanged(running);
            if (main_) main_->notices().add("devices", running ? TRANS("SteamVR overlay on") : TRANS("SteamVR closed"));
        };
        steamVr_->setShowLight(ui::lightSettings::vr());
        if (ui::settings::getInt("overlay", 0) != 0) toggleOverlay();
        if (ui::lightSettings::screen()) showLight(true);
        openLightMidi();
        showTrayLight(true);
        startTimer(5);
    }

    void shutdown() override {
        stopTimer();
        {
            const std::lock_guard lock(appsMutex_);
            appsStop_ = true;
        }
        appsWake_.notify_all();
        if (appsThread_.joinable()) appsThread_.join();
        if (controller_) {
            const control::Json last = controller_->session();
            store_.save(last);
            store_.keepVersion(last);  // (where this run ended)
            log_.add("Closed");
        }
        hotkeys_.clear();
        if (steamVr_) steamVr_->onRunning = nullptr;  // (closing: no SteamVR triggers)
        steamVr_.reset();
        tray_.reset();
        mini_.reset();
        miniView_.reset();
        overlay_.reset();
        lightDot_.reset();
        lightOut_.close();
        main_ = nullptr;
        window_.reset();
        model_.reset();
        midi_.close();
        ws_.stop();
        osc_.stop();
        host_.stop();
        LookAndFeel::setDefaultLookAndFeel(nullptr);
        LocalisedStrings::setCurrentMappings(nullptr);
    }

    void systemRequestedQuit() override { quit(); }

    // The hotkeys, registered with Windows again whenever the list changes (one Windows refuses:
    // another app owns that combination, said on the Hotkeys page).
    void syncHotkeys() {
        const auto list = controller_->handle(control::Json{{"cmd", "hotkeys"}}).value("hotkeys", control::Json::array());
        const std::string shape = list.dump();
        if (shape == hotkeysShape_) return;
        hotkeysShape_ = shape;
        hotkeys_.clear();
        hotkeysRefused_.clear();
        for (size_t i = 0; i < list.size(); ++i) {
            const std::string key = list[i].value("key", ""), action = list[i].value("action", "");
            if (key.empty()) continue;
            auto press = [this, i, action] {
                if (action == "overlay") return toggleOverlay();
                if (action == "mini") return toggleMini();
                controller_->handle(control::Json{{"cmd", "hotkeyPress"}, {"index", i}});
                model_->sync();
            };
            auto release = [this, i] {
                controller_->handle(control::Json{{"cmd", "hotkeyRelease"}, {"index", i}});
                model_->sync();
            };
            if (!hotkeys_.add(static_cast<int>(i) + 1, KeyPress::createFromDescription(key), press, release)) hotkeysRefused_.insert(i);
        }
        if (main_) main_->hotkeys().refresh();
    }
    // The tray icon: a click shows or hides the mini mixer; its menu has the rest.
    void makeTray() {
        tray_ = std::make_unique<Tray>();
        const Image icon = ImageCache::getFromMemory(FaiderAssets::faider_png, FaiderAssets::faider_pngSize);
        tray_->setIconImage(icon, icon);
        tray_->setIconTooltip("Faider");
        tray_->onClick = [this] { toggleMini(); };
        tray_->onMenu = [this] {
            PopupMenu menu;
            menu.addItem(1, TRANS("Open"));
            menu.addItem(2, TRANS("Mini mixer"), true, mini_ && mini_->isVisible());
            menu.addItem(3, TRANS("Overlay"), true, overlay_ && overlay_->isOnDesktop());
            menu.addSeparator();
            menu.addItem(4, TRANS("Quit"));
            Process::makeForegroundProcess();  // (so the menu closes when clicked away from)
            menu.showMenuAsync(PopupMenu::Options(), [this](int r) {
                if (r == 1) showMain();
                if (r == 2) toggleMini();
                if (r == 3) toggleOverlay();
                if (r == 4) systemRequestedQuit();
            });
        };
    }

    void showMain() {
        if (!window_) return;
        window_->setVisible(true);
        window_->setMinimised(false);
        window_->toFront(true);
    }

    void toggleMini() {
        if (!model_) return;
        const bool pinned = ui::settings::getInt("miniPinned", 0) != 0;
        if (!mini_) {
            miniView_ = std::make_unique<ui::MiniMixer>(*model_);
            miniView_->onOpen = [this] { showMain(); };
            miniView_->onPin = [this](bool on) {
                ui::settings::set("miniPinned", on ? 1 : 0);
                if (mini_) mini_->setAlwaysOnTop(on);
            };
            miniView_->setPinned(pinned);
            mini_ = std::make_unique<MiniWindow>(miniView_.get());
            // Bottom right, above the taskbar.
            if (const auto* d = Desktop::getInstance().getDisplays().getPrimaryDisplay())
                mini_->setTopLeftPosition(d->userArea.getRight() - mini_->getWidth() - 16, d->userArea.getBottom() - mini_->getHeight() - 16);
        }
        const bool show = !mini_->isVisible();
        mini_->setAlwaysOnTop(pinned);
        mini_->setVisible(show);
        if (show) mini_->toFront(true);
    }

    // The overlay: on top, never activated (so a game keeps the keyboard), where it was left.
    void toggleOverlay() {
        if (!model_) return;
        if (!overlay_) {
            overlay_ = std::make_unique<ui::Overlay>(*model_);
            overlay_->onMoved = [](Point<int> p) {
                ui::settings::set("overlayX", p.x);
                ui::settings::set("overlayY", p.y);
            };
        }
        if (overlay_->isOnDesktop()) {
            overlay_->removeFromDesktop();
            overlay_->setVisible(false);
            ui::settings::set("overlay", 0);
            return;
        }
        overlay_->refresh();
        const auto& displays = Desktop::getInstance().getDisplays();
        Point<int> at{ui::settings::getInt("overlayX", INT_MIN), ui::settings::getInt("overlayY", INT_MIN)};
        if (at.x == INT_MIN || displays.getDisplayForPoint(at) == nullptr)  // (never saved, or that screen is gone)
            if (const auto* d = displays.getPrimaryDisplay()) at = d->userArea.getTopLeft() + Point<int>(24, 24);
        overlay_->setTopLeftPosition(at);
        overlay_->setVisible(true);
        overlay_->addToDesktop(ComponentPeer::windowIsTemporary | ComponentPeer::windowIgnoresKeyPresses | ComponentPeer::windowIsSemiTransparent);
        if (auto* peer = overlay_->getPeer()) {
            // Drawn in software: a see-through window drawn by the GPU is read back and copied on
            // every repaint, on this thread, which held up the mouse.
            if (const int software = peer->getAvailableRenderingEngines().indexOf("Software Renderer"); software >= 0)
                peer->setCurrentRenderingEngine(software);
            const auto hwnd = static_cast<HWND>(peer->getNativeHandle());
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        ui::settings::set("overlay", 1);
    }

    // The activation light on screen: a dot on top of everything (as the overlay: no keyboard).
    void showLight(bool on) {
        if (!model_) return;
        if (!on) {
            lightDot_.reset();
            return;
        }
        if (lightDot_) return;
        lightDot_ = std::make_unique<ui::LightDot>(*model_);
        lightDot_->onMoved = [](Point<int> p) {
            ui::settings::set("lightX", p.x);
            ui::settings::set("lightY", p.y);
        };
        const auto& displays = Desktop::getInstance().getDisplays();
        Point<int> at{ui::settings::getInt("lightX", INT_MIN), ui::settings::getInt("lightY", INT_MIN)};
        if (at.x == INT_MIN || displays.getDisplayForPoint(at) == nullptr)
            if (const auto* d = displays.getPrimaryDisplay()) at = d->userArea.getTopRight() + Point<int>(-24 - ui::LightDot::kSize, 24);
        lightDot_->setTopLeftPosition(at);
        lightDot_->setVisible(true);
        lightDot_->addToDesktop(ComponentPeer::windowIsTemporary | ComponentPeer::windowIgnoresKeyPresses | ComponentPeer::windowIsSemiTransparent);
        if (auto* peer = lightDot_->getPeer()) {
            if (const int software = peer->getAvailableRenderingEngines().indexOf("Software Renderer"); software >= 0)
                peer->setCurrentRenderingEngine(software);
            const auto hwnd = static_cast<HWND>(peer->getNativeHandle());
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }

    // The tray icon with the light in its corner (or plain, with Tray icon off).
    void showTrayLight(bool always) {
        if (!tray_) return;
        const bool on = ui::lightSettings::tray();
        const ui::Light shown = on ? light_ : ui::Light{};
        if (!always && shown == trayShown_) return;
        trayShown_ = shown;
        Image icon = ImageCache::getFromMemory(FaiderAssets::faider_png, FaiderAssets::faider_pngSize);
        if (on) {
            icon = icon.createCopy();
            Graphics g(icon);
            const float s = static_cast<float>(icon.getWidth());
            const juce::Rectangle<float> corner(s * 0.5f, s * 0.5f, s * 0.5f, s * 0.5f);
            g.setColour(Colours::black.withAlpha(0.6f));
            g.fillEllipse(corner);
            ui::paintLight(g, corner.reduced(s * 0.02f), shown);
        }
        tray_->setIconImage(icon, icon);
        String tip = "Faider";
        if (on) tip << " - " << (shown.talking ? TRANS("Talking") : shown.live ? TRANS("Live") : TRANS("Off")) << (shown.recording ? ", " + TRANS("Recording") : String());
        tray_->setIconTooltip(tip);
    }

    // A controller's LEDs: a note each signal (Settings > Light), on at full velocity, off at 0.
    void openLightMidi() {
        const String name = ui::lightSettings::midiDevice();
        if (lightOut_.isOpen()) {
            lightMidiSent_ = {};
            sendLightMidi(true, true);  // (what was lit goes out before it closes)
        }
        lightOut_.close();
        if (name.isNotEmpty() && !lightOut_.open(name.toStdString())) log_.add("Light: MIDI output " + name + " not opened", true);
        sendLightMidi(true);
    }
    void sendLightMidi(bool all, bool dark = false) {
        if (!lightOut_.isOpen()) return;
        const bool now[] = {light_.live, light_.talking, light_.recording, light_.held};
        const bool was[] = {lightMidiSent_.live, lightMidiSent_.talking, lightMidiSent_.recording, lightMidiSent_.held};
        const char* signals[] = {"live", "talking", "recording", "held"};
        for (size_t i = 0; i < 4; ++i) {
            const int note = ui::lightSettings::note(signals[i]);
            const bool lit = now[i] && !dark;
            if (note < 0 || (!all && lit == was[i])) continue;
            lightOut_.send(0x90, static_cast<uint8_t>(note), lit ? 127 : 0);
        }
        lightMidiSent_ = dark ? ui::Light{} : light_;
    }

    void savePlugins() {
        std::string why;
        if (!control::savePlugins(catalog_, pluginsFile().getFullPathName().toStdString(), why) && model_) model_->report(why);
    }

private:
    struct Window : DocumentWindow {
        Window(Component* content, bool shown)
            : DocumentWindow("Faider Console", ui::colours::background, DocumentWindow::allButtons) {
            setUsingNativeTitleBar(true);
            setContentOwned(content, true);
            setResizable(true, true);
            setResizeLimits(900, 560, 4000, 3000);
            centreWithSize(getWidth(), getHeight());
            setVisible(shown);
        }
        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    struct MiniWindow : DocumentWindow {
        explicit MiniWindow(Component* content) : DocumentWindow(TRANS("Mini mixer"), ui::colours::background, DocumentWindow::closeButton) {
            setUsingNativeTitleBar(true);
            setContentNonOwned(content, true);  // (fitted to it, and again when its strips change)
            setResizable(false, false);
        }
        void closeButtonPressed() override { setVisible(false); }
    };
    struct Tray : SystemTrayIconComponent {
        std::function<void()> onClick, onMenu;
        void mouseDown(const MouseEvent& e) override {
            if (e.mods.isPopupMenu()) {
                if (onMenu) onMenu();
            } else if (onClick) {
                onClick();
            }
        }
    };

    void timerCallback() override {
        // A few seconds after start: the manual's Getting started the first time; else pre-flight, shown only if something's wrong.
        // Every 5 s: the boost asked for, undone (Windows restarted its audio): said once.
        if (++boostTicks_ == 1000) {
            boostTicks_ = 0;
            const auto news = boostWatch_.update(ui::settings::getInt("boostWanted", 0) != 0, windows::boost::read());
            if (news != windows::boost::Watch::News::none) {
                log_.add("Windows audio is back at Normal priority: the boost is off", true);
                if (main_) main_->notices().add("devices", TRANS("Windows audio boost is off"), true);
            }
        }
        if (startTicks_ <= 800 && ++startTicks_ == 800 && main_) {
            if (ui::update::due()) main_->settings().checkUpdates(true);  // (once a day at most, quietly)
            if (window_ && window_->isVisible()) main_->tip().offer("mixer");  // (the desk's tip, once)
            if (firstRun_) {
                URL(String(ui::kManualUrl) + "#getting-started").launchInDefaultBrowser();
            } else if (ui::PreflightView::atStart() && main_->preflight().run() > 0) {
                main_->openTool("preflight");
                log_.add("Pre-flight found something", true);
            }
        }
        const auto messages = midi_.take();
        for (const auto& m : messages) controller_->midi({m.device, m.status, m.data1, m.data2});
        if (!messages.empty()) model_->sync();
        controller_->serve(&ws_, &osc_);
        if (ticks_ % 50 == 0) syncHotkeys();
        if (ticks_ % 200 == 0) store_.save(controller_->session());  // (about once a second: only if it changed)
        // Devices: at once when Windows says something changed; every 2 s anyway.
        const bool changed = watcher_.take();
        if (changed || ++ticks_ % 400 == 0) {
            // (and anything that couldn't be opened before, such as a headset switched on since)
            const auto clockBefore = std::make_pair(host_.clock(), host_.masterId());
            // (on this thread: a device that's slow to open holds up the mouse, so each is timed)
            const double t0 = Time::getMillisecondCounterHiRes();
            const size_t maintained = host_.maintain();
            const double t1 = Time::getMillisecondCounterHiRes();
            const bool reopened = maintained + binder_->sync(changed) > 0;
            if (t1 - t0 > 50.0) log_.add("Device check took " + String(roundToInt(t1 - t0)) + " ms (streams lost and reopened)", true);
            if (std::make_pair(host_.clock(), host_.masterId()) != clockBefore)
                log_.add("Clock: " + String::fromUTF8(audio_.clockNow().c_str()), host_.handedOver() || host_.clock() == windows::AudioHost::Clock::BuiltIn);
            if (changed) {
                controller_->devicesChanged();
                // Connected or gone, by name (a notice each).
                std::set<std::string> now;
                for (const auto& d : backend_.list())
                    if (d.present) now.insert(d.name);
                if (devicesKnown_ && main_) {
                    for (const auto& n : now)
                        if (!presentDevices_.count(n)) main_->notices().add("devices", TRANS("Connected") + ": " + String::fromUTF8(n.c_str()));
                    for (const auto& n : presentDevices_)
                        if (!now.count(n)) main_->notices().add("devices", TRANS("Disconnected") + ": " + String::fromUTF8(n.c_str()), true);
                }
                presentDevices_ = std::move(now);
                devicesKnown_ = true;
            }
            if (changed || reopened) model_->devicesChanged();
        }
    }

    // MIDI inputs switched off on the MIDI page (kept in this PC's settings, by name).
    static std::vector<std::string> midiOff() {
        std::vector<std::string> out;
        for (const auto& n : StringArray::fromLines(ui::settings::get("midiOff")))
            if (n.isNotEmpty()) out.push_back(n.toStdString());
        return out;
    }
    void openMidi() { controller_->setMidiDevices(midi_.openAll(midiOff())); }

    ui::Look look_;
    windows::AudioHost host_;
    windows::WindowsDevices backend_;
    WindowsAudio audio_{host_, backend_};
    hosts::Catalog catalog_;
    hosts::Extensions extensions_;
    std::unique_ptr<devices::DeviceControl> devices_;
    std::unique_ptr<control::Controller> controller_;
    std::unique_ptr<windows::Binder> binder_;
    control::WebSocketServer ws_;
    control::OscServer osc_;
    windows::MidiInputs midi_;
    windows::DeviceWatcher watcher_;
    ui::GlobalHotkeys hotkeys_;
    std::set<size_t> hotkeysRefused_;
    std::string hotkeysShape_;
    ui::MainComponent* main_ = nullptr;
    bool firstRun_ = false, startInTray_ = false;
    int startTicks_ = 0, boostTicks_ = 0;
    windows::boost::Watch boostWatch_;
    std::set<std::string> presentDevices_;  // (for the connected / gone notices)
    ui::encode::Queue encoder_;                 // recordings into the format chosen
    bool devicesKnown_ = false;
    std::unique_ptr<ui::Model> model_;
    std::unique_ptr<Window> window_;
    std::unique_ptr<Tray> tray_;
    std::unique_ptr<ui::MiniMixer> miniView_;
    std::unique_ptr<ui::SteamVr> steamVr_;  // (made after the window; gone before the model)
    std::unique_ptr<MiniWindow> mini_;
    std::unique_ptr<ui::Overlay> overlay_;
    std::unique_ptr<ui::LightDot> lightDot_;  // the activation light on screen
    windows::MidiOutput lightOut_;
    ui::Light light_, trayShown_, lightMidiSent_;
    uint64_t ticks_ = 0;
    ui::SessionStore store_{sessionFile().getParentDirectory()};
    ui::EventLog log_{sessionFile().getParentDirectory().getChildFile("logs")};
    int oscPort_ = 7291;
    std::thread appsThread_;  // (the apps playing sound, listed off this thread)
    std::mutex appsMutex_;
    std::condition_variable appsWake_;
    std::atomic<bool> appsStop_{false};
    control::Json appsNow_ = control::Json::array();
    bool oscNetwork_ = false;
    bool oscOn_ = true;  // OSC listening at all (Settings > Automation)
};

}  // namespace

START_JUCE_APPLICATION(ConsoleApp)
