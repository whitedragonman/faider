#include "faider/windows/AudioHost.h"

#include "faider/engine/DriftFifo.h"
#include "faider/windows/WindowsDevices.h"

#define NOMINMAX
#include <windows.h>
#include <avrt.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <vector>

namespace faider::windows {

using engine::DriftFifo;

namespace {
constexpr uint32_t kMaxChannels = graph::kMaxChannels;

// Planar scratch for one side of a port.
struct Planar {
    std::vector<float> data;
    std::array<float*, kMaxChannels> ptrs{};
    uint32_t frames = 0;
    void size(uint32_t channels, uint32_t f) {
        frames = f;
        data.assign(static_cast<size_t>(channels) * f, 0.0f);
        for (uint32_t c = 0; c < channels; ++c) ptrs[c] = data.data() + static_cast<size_t>(c) * f;
    }
};

double steadySeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// How a device was asked for, to find it again (its id, or its name if the id changed).
devices::DeviceKey keyFor(const std::string& id, devices::Flow flow) {
    WindowsDevices backend;
    devices::DeviceKey key{id, {}, flow};
    std::string wanted = id;
    if (wanted.empty()) {  // the default: remember which one it is now
        for (const auto& d : backend.list())
            if (d.flow == flow && d.present) {
                auto s = backend.state(d.id);
                if (s && s->defaultFor[0]) wanted = d.id;
            }
        key.id = wanted;
    }
    for (const auto& d : backend.list())
        if (d.id == wanted) key.name = d.name;
    return key;
}

std::optional<std::string> presentId(const devices::DeviceKey& key) {
    WindowsDevices backend;
    devices::DeviceControl control(backend);
    auto d = control.resolve(key);
    return d ? std::optional<std::string>(d->id) : std::nullopt;
}

// The devices present and their formats, as one string: whether anything changed since.
std::string presentSignature() {
    WindowsDevices backend;
    std::string s;
    for (const auto& d : backend.list())
        if (d.present) {
            s += d.id + ";";
            if (const auto f = backend.format(d.id)) s += std::to_string(f->sampleRate) + "/" + std::to_string(f->channels) + ";";
        }
    return s;
}

std::optional<devices::DeviceInfo> deviceInfo(const std::string& id) {
    if (id.empty()) return std::nullopt;
    WindowsDevices backend;
    for (auto& d : backend.list())
        if (d.id == id) return d;
    return std::nullopt;
}
}  // namespace

// The master device's own output: written straight into its render buffer during the block.
class AudioHost::MasterOutput : public engine::OutputPort {
public:
    explicit MasterOutput(uint32_t channels) : channels_(channels) {}

    void begin(float* interleaved, uint32_t frames, uint32_t deviceChannels) noexcept {
        buffer_ = interleaved;
        frames_ = frames;
        deviceChannels_ = deviceChannels;
        std::fill_n(interleaved, static_cast<size_t>(frames) * deviceChannels, 0.0f);
    }
    void end() noexcept { buffer_ = nullptr; }

    // (The engine gives the block whole: its maxFrames is the device's period.) Several Output
    // nodes on the master add up.
    void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
        if (!buffer_) return;  // on the built-in clock while the device is gone
        frames = std::min(frames, frames_);
        for (uint32_t i = 0; i < frames; ++i)
            for (uint32_t d = 0; d < deviceChannels_; ++d)
                buffer_[i * deviceChannels_ + d] += numChannels == 1 ? ch[0][i] : d < numChannels ? ch[d][i] : 0.0f;
    }

private:
    uint32_t channels_;
    float* buffer_ = nullptr;
    uint32_t frames_ = 0, deviceChannels_ = 0;
};

// A device (or an app) on its own clock, opened once for every node taking sound from it. Its
// thread pushes all its channels; the engine pulls a block once, whichever node asks first, and
// every node takes its channels from that block.
class AudioHost::SharedInput {
public:
    explicit SharedInput(uint32_t maxFrames) : maxFrames_(maxFrames) {}
    ~SharedInput() { stream.close(); }

    bool open(const std::string& id, double engineRate, std::string& error) {
        if (!openStream(id, error)) return false;
        format = stream.format();
        channels = std::clamp(format.channels, 1u, kMaxChannels);
        fifo.prepare(channels, format.rate, engineRate, format.periodFrames, maxFrames_);
        scratch_.size(channels, format.bufferFrames);
        block_.size(channels, maxFrames_);
        stream.start();
        return true;
    }
    bool reopen(const std::string& id, std::string& error) {
        if (!openStream(id, error)) return false;
        const auto& f = stream.format();
        if (f.rate != format.rate || f.channels != format.channels || f.bufferFrames > scratch_.frames) {
            stream.close();  // a different format: its nodes have to be opened again
            dead = true;
            error = "the device came back with another format";
            return false;
        }
        stream.start();
        return true;
    }

    // Device thread.
    void capture(const float* interleaved, uint32_t frames, uint32_t deviceChannels) noexcept {
        frames = std::min(frames, scratch_.frames);
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < frames; ++i) scratch_.ptrs[c][i] = c < deviceChannels ? interleaved[i * deviceChannels + c] : 0.0f;
        fifo.push(scratch_.ptrs.data(), channels, frames);
    }

    // Engine thread: this block (pulled by the first node to ask; `seen` is the node's own count).
    const float* const* read(uint64_t& seen, uint32_t frames) noexcept {
        frames = std::min(frames, maxFrames_);
        if (seen == generation_ || frames != blockFrames_) {
            fifo.pull(block_.ptrs.data(), channels, frames);
            blockFrames_ = frames;
            ++generation_;
        }
        seen = generation_;
        return block_.ptrs.data();
    }

    WasapiStream stream;
    // Came back in another format: closed for good; the next node to open it builds a new one.
    std::atomic<bool> dead{false};
    WasapiStream::Format format;
    devices::DeviceKey key;
    WasapiStream::Mode mode = WasapiStream::Mode::Capture;
    uint32_t processId = 0;  // an app capture
    uint32_t channels = 0;
    DriftFifo fifo;

private:
    bool openStream(const std::string& id, std::string& error) {
        SharedInput* self = this;
        auto callback = [self](float* b, uint32_t f, uint32_t c) { self->capture(b, f, c); };
        return processId ? stream.openApp(processId, callback, error) : stream.open(id, mode, callback, error);
    }

    uint32_t maxFrames_;
    Planar scratch_, block_;
    uint64_t generation_ = 0;
    uint32_t blockFrames_ = 0;
};

// A playback device on its own clock, opened once for every node playing on it: their sound is
// mixed and handed over once a block (as soon as every node has written).
class AudioHost::SharedOutput {
public:
    explicit SharedOutput(uint32_t maxFrames) : maxFrames_(maxFrames) {}
    ~SharedOutput() { stream.close(); }

    bool open(const std::string& id, double engineRate, std::string& error) {
        if (!openStream(id, error)) return false;
        format = stream.format();
        channels = std::clamp(format.channels, 1u, kMaxChannels);
        fifo.prepare(channels, engineRate, format.rate, maxFrames_, format.periodFrames);
        scratch_.size(channels, format.bufferFrames);
        mix_.size(channels, maxFrames_);
        stream.start();
        return true;
    }
    bool reopen(const std::string& id, std::string& error) {
        if (!openStream(id, error)) return false;
        const auto& f = stream.format();
        if (f.rate != format.rate || f.channels != format.channels || f.bufferFrames > scratch_.frames) {
            stream.close();
            dead = true;
            error = "the device came back with another format";
            return false;
        }
        stream.start();
        return true;
    }

    // Engine thread: one node's sound into this block's mix (a mono node on every channel).
    void add(const float* const* ch, uint32_t numChannels, uint32_t frames, uint64_t& seen) noexcept {
        frames = std::min(frames, maxFrames_);
        if (pending_ && (seen == generation_ || frames != mixFrames_)) flush();  // (a node not heard from: on without it)
        if (!pending_) {
            for (uint32_t c = 0; c < channels; ++c) std::fill_n(mix_.ptrs[c], frames, 0.0f);
            mixFrames_ = frames;
            pending_ = true;
            wrote_ = 0;
        }
        for (uint32_t d = 0; d < channels; ++d) {
            const float* src = numChannels == 1 ? ch[0] : d < numChannels ? ch[d] : nullptr;
            if (src)
                for (uint32_t i = 0; i < frames; ++i) mix_.ptrs[d][i] += src[i];
        }
        seen = generation_;
        if (++wrote_ >= writers.load(std::memory_order_relaxed)) flush();
    }

    // Device thread.
    void render(float* interleaved, uint32_t frames, uint32_t deviceChannels) noexcept {
        frames = std::min(frames, scratch_.frames);
        fifo.pull(scratch_.ptrs.data(), channels, frames);
        for (uint32_t i = 0; i < frames; ++i)
            for (uint32_t d = 0; d < deviceChannels; ++d) interleaved[i * deviceChannels + d] = d < channels ? scratch_.ptrs[d][i] : 0.0f;
    }

    WasapiStream stream;
    // Came back in another format: closed for good; the next node to open it builds a new one.
    std::atomic<bool> dead{false};
    WasapiStream::Format format;
    devices::DeviceKey key;
    uint32_t channels = 0;
    DriftFifo fifo;
    std::atomic<uint32_t> writers{0};  // the nodes playing here

private:
    bool openStream(const std::string& id, std::string& error) {
        SharedOutput* self = this;
        return stream.open(id, WasapiStream::Mode::Render, [self](float* b, uint32_t f, uint32_t c) { self->render(b, f, c); }, error);
    }
    void flush() noexcept {
        fifo.push(mix_.ptrs.data(), channels, mixFrames_);
        pending_ = false;
        ++generation_;
    }

    uint32_t maxFrames_;
    Planar scratch_, mix_;
    bool pending_ = false;
    uint32_t mixFrames_ = 0, wrote_ = 0;
    uint64_t generation_ = 0;
};

// One node's sound from a shared device.
class AudioHost::DeviceInput : public engine::SourcePort {
public:
    explicit DeviceInput(std::shared_ptr<SharedInput> d) : device(std::move(d)) {}
    void read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
        const float* const* src = device->read(seen_, frames);
        const uint32_t have = device->channels;
        for (uint32_t c = 0; c < numChannels; ++c) {
            if (numChannels == 1 && have > 1) {  // a mono node: the device's channels averaged
                const float scale = 1.0f / static_cast<float>(have);
                for (uint32_t i = 0; i < frames; ++i) {
                    float sum = 0.0f;
                    for (uint32_t d = 0; d < have; ++d) sum += src[d][i];
                    ch[0][i] = sum * scale;
                }
            } else if (c < have || have == 1) {  // (a mono device: on every channel)
                std::copy_n(src[have == 1 ? 0 : c], frames, ch[c]);
            }
        }
    }
    std::shared_ptr<SharedInput> device;

private:
    uint64_t seen_ = 0;
};

// One node's sound to a shared device.
class AudioHost::DeviceOutput : public engine::OutputPort {
public:
    explicit DeviceOutput(std::shared_ptr<SharedOutput> d) : device(std::move(d)) { device->writers.fetch_add(1); }
    ~DeviceOutput() override { device->writers.fetch_sub(1); }
    void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
        device->add(ch, numChannels, frames, seen_);
    }
    std::shared_ptr<SharedOutput> device;

private:
    uint64_t seen_ = 0;
};

// ASIO: this block's channels, set by the buffer switch before the engine runs (a buffer bigger
// than the engine's block runs as several blocks, `offset` into it).
struct AudioHost::AsioFrame {
    const float* const* in = nullptr;
    float* const* out = nullptr;
    uint32_t inputs = 0, outputs = 0, frames = 0, offset = 0;
};

class AudioHost::AsioPorts {
public:
    class Input : public engine::SourcePort {
    public:
        Input(std::shared_ptr<AsioFrame> f, uint32_t first) : frame_(std::move(f)), first_(first) {}
        void read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
            const AsioFrame& f = *frame_;
            if (!f.in || f.offset >= f.frames) return;
            const uint32_t n = std::min(frames, f.frames - f.offset);
            for (uint32_t c = 0; c < numChannels && first_ + c < f.inputs; ++c) std::copy_n(f.in[first_ + c] + f.offset, n, ch[c]);
        }

    private:
        std::shared_ptr<AsioFrame> frame_;
        uint32_t first_;
    };
    // `width`: the channels it covers; a mono node is put on all of them (a Windows endpoint of
    // the interface is a pair).
    class Output : public engine::OutputPort {
    public:
        Output(std::shared_ptr<AsioFrame> f, uint32_t first, uint32_t width = 0) : frame_(std::move(f)), first_(first), width_(width) {}
        void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
            const AsioFrame& f = *frame_;
            if (!f.out || f.offset >= f.frames) return;
            const uint32_t n = std::min(frames, f.frames - f.offset);
            const uint32_t spread = numChannels == 1 ? std::max(1u, width_) : numChannels;
            for (uint32_t c = 0; c < spread && first_ + c < f.outputs; ++c) {
                const float* src = ch[numChannels == 1 ? 0 : c];
                float* dst = f.out[first_ + c] + f.offset;
                for (uint32_t i = 0; i < n; ++i) dst[i] += src[i];
            }
        }

    private:
        std::shared_ptr<AsioFrame> frame_;
        uint32_t first_, width_;
    };
};

void AudioHost::runEngine(uint32_t frames) noexcept {
    engine_->process(frames);
    ++blocks_;
}

bool AudioHost::openMaster(std::string& error) {
    auto callback = [this](float* interleaved, uint32_t frames, uint32_t channels) {
        master_->begin(interleaved, frames, channels);
        runEngine(frames);
        master_->end();
    };
    return masterStream_.open(masterId_, WasapiStream::Mode::Render, callback, error);
}

bool AudioHost::start(const std::string& masterId, std::string& error) {
    stop();
    masterId_ = masterId;
    masterKey_ = keyFor(masterId, devices::Flow::Render);
    if (!openMaster(error)) return false;
    const auto& f = masterStream_.format();
    masterChannels_ = std::min(f.channels, kMaxChannels);
    engine_ = std::make_unique<engine::Engine>(f.rate, f.periodFrames);
    master_ = std::make_shared<MasterOutput>(masterChannels_);
    clockRate_ = f.rate;
    clockBlock_ = std::max(1u, static_cast<uint32_t>(f.rate / 100));  // 10 ms, should the clock take over
    clock_ = Clock::Device;
    masterStream_.start();
    return true;
}

bool AudioHost::startBuiltIn(double rate, uint32_t block, std::string& error) {
    stop();
    if (!(rate >= 8000.0 && rate <= 384000.0) || block == 0) {
        error = "rate or block size out of range";
        return false;
    }
    engine_ = std::make_unique<engine::Engine>(rate, block);
    clockRate_ = rate;
    clockBlock_ = block;
    clock_ = Clock::BuiltIn;
    startClockThread();
    return true;
}

bool AudioHost::startAsioStream(std::string& error) {
    auto frame = asioFrame_;
    const uint32_t most = engine_->maxFrames();
    auto callback = [this, frame, most](const float* const* in, uint32_t ni, float* const* out, uint32_t no, uint32_t frames) {
        for (uint32_t done = 0; done < frames; done += most) {
            *frame = {in, out, ni, no, frames, done};
            runEngine(std::min(most, frames - done));
        }
        frame->in = nullptr;
        frame->out = nullptr;
    };
    clock_ = Clock::Asio;
    return asio_.start(callback, error);
}

bool AudioHost::startAsio(const std::string& driverName, std::string& error, uint32_t bufferFrames) {
    stop();
    if (!asio_.open(driverName, error, bufferFrames)) return false;
    asioDriver_ = driverName;
    asioFrames_ = bufferFrames;
    engine_ = std::make_unique<engine::Engine>(asio_.sampleRate(), asio_.bufferFrames());
    clockRate_ = asio_.sampleRate();
    clockBlock_ = std::max(1u, static_cast<uint32_t>(clockRate_ / 100));  // (should the driver fail and the clock take over)
    asioFrame_ = std::make_shared<AsioFrame>();
    if (!startAsioStream(error)) {
        stop();
        return false;
    }
    return true;
}

void AudioHost::startClockThread() {
    clockStop_ = false;
    clockThread_ = std::thread([this] {
        // As Windows' own audio threads (and the earlier Faider's clock): the Pro Audio class, at
        // the highest priority, so a busy game doesn't hold it up.
        DWORD taskIndex = 0;
        HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        // A high-resolution waitable timer (Windows 10 1803+), else an ordinary one.
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        using clock = std::chrono::steady_clock;
        const auto period = std::chrono::duration<double>(clockBlock_ / clockRate_);
        auto next = clock::now();
        while (!clockStop_.load()) {
            const auto now = clock::now();
            if (now < next) {
                LARGE_INTEGER due;
                due.QuadPart = -std::max<LONGLONG>(1, std::chrono::duration_cast<std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>>(next - now).count());
                SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject(timer, 100);
                continue;
            }
            runEngine(clockBlock_);
            next += std::chrono::duration_cast<clock::duration>(period);
            if (clock::now() - next > period * 8) next = clock::now();  // far behind (a stall): don't race to catch up
        }
        if (timer) CloseHandle(timer);
        if (task) AvRevertMmThreadCharacteristics(task);
    });
}

void AudioHost::stopClockThread() {
    clockStop_ = true;
    if (clockThread_.joinable()) clockThread_.join();
}

void AudioHost::stop() {
    masterStream_.close();
    stopClockThread();
    asio_.close();
    if (engine_) engine_->collectStopped();
    master_.reset();
    asioFrame_.reset();
    asioDown_ = false;
    engine_.reset();
    clock_ = Clock::None;
    inputs_.clear();
    outputs_.clear();
}

std::shared_ptr<engine::OutputPort> AudioHost::masterOutput() const { return master_; }

std::shared_ptr<engine::SourcePort> AudioHost::clockInput(const std::string& deviceId, uint32_t channels) {
    if (clock_ != Clock::Asio || !asioFrame_) return nullptr;
    const auto d = deviceInfo(deviceId);
    if (!d || !asioMatchesAdapter(asioDriver_, d->adapter) || channels > asio_.inputs()) return nullptr;
    uint32_t first = asioFirstChannel(d->name);
    if (first + channels > asio_.inputs()) first = 0;
    return std::make_shared<AsioPorts::Input>(asioFrame_, first);
}

std::shared_ptr<engine::OutputPort> AudioHost::clockOutput(const std::string& deviceId, uint32_t channels) {
    if (deviceId.empty()) return nullptr;
    if (clock_ == Clock::Device && master_ && deviceId == masterKey_.id) return master_;  // the clock's own device
    if (clock_ != Clock::Asio || !asioFrame_) return nullptr;
    const auto d = deviceInfo(deviceId);
    const uint32_t width = std::max(channels, 2u);
    if (!d || !asioMatchesAdapter(asioDriver_, d->adapter) || std::min(width, channels) > asio_.outputs()) return nullptr;
    uint32_t first = asioFirstChannel(d->name);
    if (first + width > asio_.outputs()) first = 0;
    return std::make_shared<AsioPorts::Output>(asioFrame_, first, width);
}

std::shared_ptr<engine::SourcePort> AudioHost::openInput(const std::string& deviceId, bool loopback, uint32_t channels,
                                                         std::string& error) {
    if (!engine_) {
        error = "the host isn't running";
        return nullptr;
    }
    channels = std::clamp(channels, 1u, kMaxChannels);
    const auto key = keyFor(deviceId, loopback ? devices::Flow::Render : devices::Flow::Capture);
    const std::string id = key.id.empty() ? deviceId : key.id;
    if (!loopback)
        if (auto direct = clockInput(id, channels)) return direct;
    const std::string name = (loopback ? "loop:" : "in:") + id;
    auto device = inputs_[name].lock();
    if (!device || device->dead) {
        device = std::make_shared<SharedInput>(engine_->maxFrames());
        device->mode = loopback ? WasapiStream::Mode::Loopback : WasapiStream::Mode::Capture;
        device->key = key;
        if (!device->open(id, engine_->sampleRate(), error)) {
            inputs_.erase(name);
            return nullptr;
        }
        inputs_[name] = device;
    }
    return std::make_shared<DeviceInput>(device);
}

std::shared_ptr<engine::SourcePort> AudioHost::openApp(uint32_t processId, std::string& error) {
    if (!engine_) {
        error = "the host isn't running";
        return nullptr;
    }
    const std::string name = "app:" + std::to_string(processId);
    auto device = inputs_[name].lock();
    if (!device || device->dead) {
        device = std::make_shared<SharedInput>(engine_->maxFrames());
        device->mode = WasapiStream::Mode::App;
        device->processId = processId;
        if (!device->open({}, engine_->sampleRate(), error)) {
            inputs_.erase(name);
            return nullptr;
        }
        inputs_[name] = device;
    }
    return std::make_shared<DeviceInput>(device);
}

std::shared_ptr<engine::OutputPort> AudioHost::openOutput(const std::string& deviceId, uint32_t channels, std::string& error) {
    if (!engine_) {
        error = "the host isn't running";
        return nullptr;
    }
    channels = std::clamp(channels, 1u, kMaxChannels);
    const auto key = keyFor(deviceId, devices::Flow::Render);
    const std::string id = key.id.empty() ? deviceId : key.id;
    if (auto direct = clockOutput(id, channels)) return direct;
    const std::string name = "out:" + id;
    auto device = outputs_[name].lock();
    if (!device || device->dead) {
        device = std::make_shared<SharedOutput>(engine_->maxFrames());
        device->key = key;
        if (!device->open(id, engine_->sampleRate(), error)) {
            outputs_.erase(name);
            return nullptr;
        }
        outputs_[name] = device;
    }
    return std::make_shared<DeviceOutput>(device);
}

std::shared_ptr<engine::SourcePort> AudioHost::asioInput(uint32_t first, uint32_t channels, std::string& error) {
    if (clock_ != Clock::Asio || !asioFrame_) {
        error = "ASIO isn't running";
        return nullptr;
    }
    if (channels == 0 || first + channels > asio_.inputs()) {
        error = "the driver hasn't those inputs";
        return nullptr;
    }
    return std::make_shared<AsioPorts::Input>(asioFrame_, first);
}

std::shared_ptr<engine::OutputPort> AudioHost::asioOutput(uint32_t first, uint32_t channels, std::string& error) {
    if (clock_ != Clock::Asio || !asioFrame_) {
        error = "ASIO isn't running";
        return nullptr;
    }
    if (channels == 0 || first + channels > asio_.outputs()) {
        error = "the driver hasn't those outputs";
        return nullptr;
    }
    return std::make_shared<AsioPorts::Output>(asioFrame_, first);
}

void AudioHost::fallBackToBuiltIn() {
    if (clock_ != Clock::Device) return;
    masterStream_.close();  // its thread has stopped calling the engine once this returns
    clock_ = Clock::BuiltIn;
    startClockThread();
}

bool AudioHost::tryMaster(const std::string& id) {
    // (the caller has stopped whatever ran the engine)
    std::string error;
    const std::string previous = masterId_;
    masterId_ = id;
    if (openMaster(error) && masterStream_.format().rate == clockRate_ && masterStream_.format().periodFrames <= engine_->maxFrames()) {
        clock_ = Clock::Device;
        masterStream_.start();
        return true;
    }
    masterStream_.close();
    masterId_ = previous;
    return false;
}

bool AudioHost::handOver() {
    if (!engine_ || !master_ || clock_ == Clock::Asio) return false;
    WindowsDevices backend;
    std::vector<std::string> candidates;
    std::string present;
    for (const auto& d : backend.list()) {
        if (d.flow != devices::Flow::Render || !d.present) continue;
        present += d.id + ";";
        if (d.id == masterKey_.id || (masterKey_.id.empty() && d.name == masterKey_.name)) continue;  // (the master itself)
        const auto s = backend.state(d.id);
        if (s && s->defaultFor[0]) candidates.insert(candidates.begin(), d.id);
        else candidates.push_back(d.id);
    }
    if (present != presentSeen_) refused_.clear();  // devices changed: worth trying again
    presentSeen_ = present;
    const bool wasDevice = clock_ == Clock::Device;
    for (const auto& id : candidates) {
        if (std::find(refused_.begin(), refused_.end(), id) != refused_.end()) continue;
        if (wasDevice) masterStream_.close();
        else stopClockThread();
        if (tryMaster(id)) {
            standIn_ = true;
            return true;
        }
        refused_.push_back(id);  // another rate, or a bigger period: not now
        if (wasDevice) {
            std::string error;
            if (openMaster(error)) masterStream_.start();  // (what ran before, as it was)
        } else {
            startClockThread();
        }
    }
    return false;
}

size_t AudioHost::maintain() {
    size_t changed = 0;
    if (engine_) engine_->collect();

    // ASIO: a driver that asked to be reset (its control panel changed its buffer or clock) is
    // reopened as it is now. If it won't open, or comes back at another rate, the built-in clock
    // runs the engine and the driver is tried again now and then.
    const bool asioReset = clock_ == Clock::Asio && asio_.resetRequested();
    const bool asioRetry = asioDown_ && clock_ == Clock::BuiltIn && steadySeconds() >= asioRetryAt_;
    if (asioReset || asioRetry) {
        if (asioReset) asio_.close();  // (its thread has stopped calling the engine once this returns)
        std::string error;
        // (a retry: the driver opened and its rate checked while the built-in clock still runs, so
        // a driver that's still unusable doesn't stop the engine every 10 s)
        const bool usable = asio_.open(asioDriver_, error, asioFrames_) && asio_.sampleRate() == clockRate_;
        if (usable && asioRetry) stopClockThread();
        if (usable && startAsioStream(error)) {
            asioDown_ = false;
            ++changed;
        } else if (asioRetry && usable) {  // (it wouldn't start: back on the built-in clock)
            asio_.close();
            asioRetryAt_ = steadySeconds() + 10.0;
            clock_ = Clock::BuiltIn;
            startClockThread();
        } else if (asioRetry) {
            asio_.close();
            asioRetryAt_ = steadySeconds() + 10.0;
        } else {
            asio_.close();
            if (asioReset) ++changed;
            asioDown_ = true;
            asioRetryAt_ = steadySeconds() + 10.0;
            clock_ = Clock::BuiltIn;
            startClockThread();
        }
    }

    // The master: gone -> a stand-in playback device, else the built-in clock; back -> the master
    // again.
    if (clock_ == Clock::Device && masterStream_.lost()) {
        if (standIn_) refused_.push_back(masterId_);  // (the stand-in went too)
        standIn_ = false;
        fallBackToBuiltIn();  // (at once, so nothing stops while a stand-in is looked for)
        handOver();
        ++changed;
    } else if (master_ && (clock_ == Clock::BuiltIn || handedOver())) {
        auto id = presentId(masterKey_);
        // (refused before, and nothing has changed since: not tried again, so the engine isn't
        // stopped every few seconds for a device that still won't do)
        std::string seen;
        if (id && !masterRefusedAt_.empty()) {
            seen = presentSignature();
            if (seen == masterRefusedAt_) id.reset();
        }
        if (id) {
            if (clock_ == Clock::BuiltIn) stopClockThread();
            else masterStream_.close();
            const std::string standIn = masterId_;
            const bool took = tryMaster(*id);
            if (!took) masterRefusedAt_ = seen.empty() ? presentSignature() : seen;
            if (took) {
                standIn_ = false;
                masterRefusedAt_.clear();
                ++changed;
            } else if (clock_ == Clock::BuiltIn) {
                startClockThread();  // not usable yet (or changed format): stay on the clock
            } else if (!tryMaster(standIn)) {
                standIn_ = false;
                fallBackToBuiltIn();
                ++changed;
            }
        } else if (clock_ == Clock::BuiltIn && handOver()) {
            ++changed;  // a playback device plugged in since takes over from the built-in clock
        }
    }

    // Other devices: reopen the ones that went away, once they're back.
    for (auto it = inputs_.begin(); it != inputs_.end();) {
        auto device = it->second.lock();
        if (!device) {
            it = inputs_.erase(it);
            continue;
        }
        if (device->stream.lost() && !device->dead) {
            std::string error;
            if (device->processId) changed += device->reopen({}, error) ? 1 : 0;
            else if (auto id = presentId(device->key)) changed += device->reopen(*id, error) ? 1 : 0;
        }
        ++it;
    }
    for (auto it = outputs_.begin(); it != outputs_.end();) {
        auto device = it->second.lock();
        if (!device) {
            it = outputs_.erase(it);
            continue;
        }
        if (device->stream.lost() && !device->dead)
            if (auto id = presentId(device->key)) {
                std::string error;
                changed += device->reopen(*id, error) ? 1 : 0;
            }
        ++it;
    }
    return changed;
}

size_t AudioHost::openStreams() const {
    size_t n = 0;
    for (const auto& [name, w] : inputs_) n += w.expired() ? 0 : 1;
    for (const auto& [name, w] : outputs_) n += w.expired() ? 0 : 1;
    return n;
}

AudioHost::Health AudioHost::health(const engine::SourcePort& port) {
    if (const auto* p = dynamic_cast<const DeviceInput*>(&port)) {
        const SharedInput& d = *p->device;
        return {d.fifo.underruns(), d.fifo.overruns(), d.fifo.resyncs(), d.fifo.correctionPpm(), d.stream.frames(), d.stream.lost() || d.dead.load(), false};
    }
    Health h;
    h.direct = dynamic_cast<const AsioPorts::Input*>(&port) != nullptr;
    return h;
}

AudioHost::Health AudioHost::health(const engine::OutputPort& port) {
    if (const auto* p = dynamic_cast<const DeviceOutput*>(&port)) {
        const SharedOutput& d = *p->device;
        return {d.fifo.underruns(), d.fifo.overruns(), d.fifo.resyncs(), d.fifo.correctionPpm(), d.stream.frames(), d.stream.lost() || d.dead.load(), false};
    }
    Health h;
    h.direct = dynamic_cast<const AsioPorts::Output*>(&port) != nullptr || dynamic_cast<const MasterOutput*>(&port) != nullptr;
    return h;
}

}  // namespace faider::windows
