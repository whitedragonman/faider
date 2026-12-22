#pragma once

// Runs the engine on real devices. What drives it (its clock) is one of:
//   - a WASAPI playback device (the master): its render thread runs the engine a block at a time,
//     and the master output writes straight into that device's buffer;
//   - the built-in clock (no device): a high-resolution timer;
//   - an ASIO driver: its buffer switch runs the engine, its channels are direct ports.
// Every other device is reached through a DriftFifo, so devices on their own clocks and rates stay
// in step.
//
// As in the earlier Faider: the clock's own hardware is never opened a second time. Under ASIO,
// the Windows endpoints of the interface it drives ("Analogue 1 + 2 (Focusrite USB Audio)") are
// its ASIO channels; on a Windows device clock, an output to that device is the clock's own
// buffer. Any other device is opened once however many nodes use it: inputs are read once a block
// for all of them, outputs mixed together and handed over once.
//
// Control thread: everything here. Ports go to the engine (attachSource / attachOutput); a port
// closes its device when the last reference to it goes. Call maintain() regularly: it reopens
// devices that went away and came back, and if the master device goes, the built-in clock takes
// over (same engine, same rate) until it's back. An ASIO driver that asks to be reset (its own
// settings changed) is reopened there too.

#include "faider/devices/DeviceControl.h"
#include "faider/engine/Engine.h"
#include "faider/windows/AsioDevice.h"
#include "faider/windows/WasapiStream.h"

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace faider::windows {

class AudioHost {
public:
    enum class Clock { None, Device, BuiltIn, Asio };

    ~AudioHost() { stop(); }

    // masterId empty: Windows' default playback device. The engine runs at its rate.
    bool start(const std::string& masterId, std::string& error);
    // No device: the built-in clock at this rate and block size.
    bool startBuiltIn(double rate, uint32_t block, std::string& error);
    // An ASIO driver (asioDrivers() lists them), at a buffer size it takes (0: its own preferred).
    bool startAsio(const std::string& driverName, std::string& error, uint32_t bufferFrames = 0);
    // ASIO, while it's the clock: the buffer sizes its driver takes, and its own settings window.
    std::vector<uint32_t> asioBufferSizes() const { return clock_ == Clock::Asio ? asio_.bufferSizes() : std::vector<uint32_t>{}; }
    uint32_t asioPreferredFrames() const { return clock_ == Clock::Asio ? asio_.preferredFrames() : 0; }
    bool asioControlPanel() { return clock_ == Clock::Asio && asio_.controlPanel(); }
    const std::string& asioDriver() const { return asioDriver_; }
    // The playback device the engine runs on (empty: Windows' default, or not a device clock).
    const std::string& masterId() const { return masterId_; }
    void stop();

    bool running() const { return engine_ != nullptr; }
    Clock clock() const { return clock_; }
    engine::Engine& engine() { return *engine_; }
    uint64_t blocks() const { return blocks_.load(); }

    // The master device as an output (direct into its buffer). Null for the built-in clock.
    std::shared_ptr<engine::OutputPort> masterOutput() const;
    uint32_t masterChannels() const { return masterChannels_; }

    // A device's input (loopback: what a playback device is playing) as a source of `channels`.
    std::shared_ptr<engine::SourcePort> openInput(const std::string& deviceId, bool loopback, uint32_t channels,
                                                  std::string& error);
    // Another playback device as an output of `channels`.
    std::shared_ptr<engine::OutputPort> openOutput(const std::string& deviceId, uint32_t channels, std::string& error);
    // One app's sound (and its children's), stereo.
    std::shared_ptr<engine::SourcePort> openApp(uint32_t processId, std::string& error);
    // ASIO channels [first, first + channels) as a source / an output (the ASIO clock only).
    std::shared_ptr<engine::SourcePort> asioInput(uint32_t first, uint32_t channels, std::string& error);
    std::shared_ptr<engine::OutputPort> asioOutput(uint32_t first, uint32_t channels, std::string& error);

    // Reopens what went away and came back (devices by id, or by name if the id changed). If the
    // master device goes, another playback device at the same rate takes the clock (Windows'
    // default first), else the built-in clock; when the master returns, it takes the clock back.
    // Returns how many things it reopened or switched.
    size_t maintain();
    // As if the master device went away: the built-in clock takes over. (maintain() does this
    // itself; it's public so the hand-over can be checked.)
    void fallBackToBuiltIn();
    // Another playback device (not the master) takes the clock: Windows' default first, then any
    // present one whose rate is the engine's and whose buffer fits. False (nothing changed) if
    // none can. (maintain() does this itself; public so it can be checked.)
    bool handOver();
    // The clock is on a stand-in while the master device is away.
    bool handedOver() const { return clock_ == Clock::Device && standIn_; }

    struct Health {
        uint32_t underruns = 0, overruns = 0, resyncs = 0;
        double correctionPpm = 0.0;
        uint64_t deviceFrames = 0;
        bool lost = false;
        bool direct = false;  // the clock's own channels (no stream, no drift buffer of its own)
    };
    static Health health(const engine::SourcePort& port);
    static Health health(const engine::OutputPort& port);

    // How many device streams are open (each device once, however many nodes use it).
    size_t openStreams() const;

private:
    class MasterOutput;
    class SharedInput;
    class SharedOutput;
    class DeviceOutput;
    class DeviceInput;
    class AsioPorts;
    struct AsioFrame;

    void runEngine(uint32_t frames) noexcept;
    bool openMaster(std::string& error);
    void startClockThread();
    void stopClockThread();
    bool startAsioStream(std::string& error);
    // A Windows endpoint that is the clock's own hardware: a port straight onto it (null: not).
    std::shared_ptr<engine::SourcePort> clockInput(const std::string& deviceId, uint32_t channels);
    std::shared_ptr<engine::OutputPort> clockOutput(const std::string& deviceId, uint32_t channels);

    Clock clock_ = Clock::None;
    std::unique_ptr<engine::Engine> engine_;
    std::atomic<uint64_t> blocks_{0};

    // Device clock
    std::string masterId_;
    devices::DeviceKey masterKey_;
    WasapiStream masterStream_;
    std::shared_ptr<MasterOutput> master_;
    uint32_t masterChannels_ = 0;
    bool standIn_ = false;              // masterId_ is a stand-in for masterKey_'s device
    std::vector<std::string> refused_;  // stand-ins that didn't fit (tried again when devices change)
    std::string presentSeen_;           // the playback devices present when they were refused
    std::string masterRefusedAt_;       // the devices (and formats) when the master last came back unusable
    bool tryMaster(const std::string& id);  // opens id as the master if it fits the engine; else nothing changes

    // Built-in clock
    double clockRate_ = 0.0;
    uint32_t clockBlock_ = 0;
    std::thread clockThread_;
    std::atomic<bool> clockStop_{false};

    // ASIO
    AsioDevice asio_;
    std::string asioDriver_;
    uint32_t asioFrames_ = 0;  // the buffer asked for (0: the driver's own)
    bool asioDown_ = false;    // its reset failed: on the built-in clock, tried again by maintain()
    double asioRetryAt_ = 0.0; // (steady seconds: every 10 s at most, as opening a driver takes a while)
    std::shared_ptr<AsioFrame> asioFrame_;

    // Devices by direction and id ("in:<id>", "loop:<id>", "app:<pid>", "out:<id>").
    std::map<std::string, std::weak_ptr<SharedInput>> inputs_;
    std::map<std::string, std::weak_ptr<SharedOutput>> outputs_;
};

}  // namespace faider::windows
