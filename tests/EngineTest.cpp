// The engine: routing, mixing, latency compensation, queued changes and live edits while an audio
// thread runs.

#include "Check.h"
#include "faider/engine/Engine.h"
#include "faider/modifiers/Builtins.h"

#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

using namespace faider;
using namespace faider::engine;
using graph::AddNode;
using graph::Connect;
using graph::Disconnect;
using graph::Node;
using graph::NodeKind;
using graph::RemoveNode;

namespace {

constexpr double kRate = 48000.0;
constexpr uint32_t kBlock = 256;

Node node(uint32_t id, NodeKind kind, uint32_t channels = 2) {
    return Node{NodeId{id}, kind, "n" + std::to_string(id), channels, 0, {}};
}

// A source that plays a script: `next` per frame (an impulse, a constant...).
struct ScriptSource : SourcePort {
    std::vector<float> samples;  // played once, then silence
    size_t pos = 0;
    float constant = 0.0f;
    void read(float* const* ch, uint32_t channels, uint32_t frames) noexcept override {
        for (uint32_t i = 0; i < frames; ++i, ++pos) {
            const float v = pos < samples.size() ? samples[pos] : constant;
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] = v * static_cast<float>(c + 1);  // channel c: (c+1) x
        }
    }
};

struct Capture : OutputPort {
    std::vector<std::vector<float>> channels;
    void write(const float* const* ch, uint32_t numChannels, uint32_t frames) noexcept override {
        channels.resize(numChannels);
        for (uint32_t c = 0; c < numChannels; ++c) channels[c].insert(channels[c].end(), ch[c], ch[c] + frames);
    }
};

// A pure delay of 100 frames that reports it: the stand-in for a plugin with latency.
struct PureDelay {
    std::vector<float> line = std::vector<float>(8 * 101, 0.0f);
    uint32_t pos = 0;
};
const faider_modifier_descriptor* pureDelay() {
    static const faider_modifier_vtable vtable = {
        sizeof(faider_modifier_vtable),
        [](const faider_modifier_descriptor*, double, uint32_t, uint32_t) -> void* { return new PureDelay; },
        [](void* self) { delete static_cast<PureDelay*>(self); },
        [](void*) {},
        [](void* self, float* const* ch, uint32_t channels, uint32_t frames) {
            auto* d = static_cast<PureDelay*>(self);
            for (uint32_t i = 0; i < frames; ++i) {
                for (uint32_t c = 0; c < channels; ++c) {
                    float* line = d->line.data() + c * 101;
                    line[d->pos] = ch[c][i];
                    ch[c][i] = line[(d->pos + 1) % 101];
                }
                d->pos = (d->pos + 1) % 101;
            }
        },
        [](const void*) -> uint32_t { return 100; },
        [](const void*) -> uint32_t { return 0; },
        [](const void*, uint32_t, faider_param_info*) -> int { return 0; },
        [](const void*, uint32_t) -> float { return 0.0f; },
        [](void*, uint32_t, float) {},
        nullptr,
    };
    static const faider_modifier_descriptor d = {FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor),
                                                 "test.delay100", "Delay 100", "Test", "1", &vtable, nullptr};
    return &d;
}

std::shared_ptr<modifiers::Stack> stackOf(std::initializer_list<const faider_modifier_descriptor*> mods, uint32_t channels = 2) {
    auto s = std::make_shared<modifiers::Stack>(kRate, kBlock, channels);
    for (auto* m : mods) CHECK(s->insert(s->size(), m) == modifiers::LoadError::None);
    return s;
}

bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

void routesAndMixes() {
    Engine e(kRate, kBlock);
    CHECK(!e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(20, NodeKind::Bus)},
                    AddNode{node(30, NodeKind::Output)}, Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{20}},
                    Connect{NodeId{20}, NodeId{30}}}));
    auto src = std::make_shared<ScriptSource>();
    src->constant = 0.25f;
    auto out = std::make_shared<Capture>();
    CHECK(e.attachSource(NodeId{1}, src) == EngineError::None);
    CHECK(e.attachOutput(NodeId{30}, out) == EngineError::None);
    CHECK(e.attachOutput(NodeId{10}, out) == EngineError::WrongKind);
    CHECK(e.attachSource(NodeId{99}, src) == EngineError::UnknownNode);

    // The channel's stack: +6 dB.
    auto gain = stackOf({faider_builtin_gain()});
    gain->at(0).setParam(0, 6.0206f);
    CHECK(e.setStack(NodeId{10}, gain) == EngineError::None);
    CHECK(e.setStack(NodeId{1}, stackOf({})) == EngineError::WrongKind);
    CHECK(e.setStack(NodeId{10}, stackOf({}, 1)) == EngineError::StackMismatch);

    e.process(kBlock);
    CHECK(out->channels.size() == 2);
    CHECK(near(out->channels[0][10], 0.5f) && near(out->channels[1][10], 1.0f));

    // A second channel into the same bus: summed. Mono source into a stereo channel: spread.
    auto mono = std::make_shared<ScriptSource>();
    mono->constant = 0.1f;
    CHECK(!e.apply({AddNode{node(2, NodeKind::Source, 1)}, AddNode{node(11, NodeKind::Channel)}, Connect{NodeId{2}, NodeId{11}},
                    Connect{NodeId{11}, NodeId{20}}}));
    e.attachSource(NodeId{2}, mono);
    out->channels.clear();
    e.process(kBlock);
    CHECK(near(out->channels[0][10], 0.6f) && near(out->channels[1][10], 1.1f));

    // A stereo bus into a mono output: averaged.
    auto monoOut = std::make_shared<Capture>();
    CHECK(!e.apply({AddNode{node(31, NodeKind::Output, 1)}, Connect{NodeId{20}, NodeId{31}}}));
    e.attachOutput(NodeId{31}, monoOut);
    e.process(kBlock);
    CHECK(monoOut->channels.size() == 1 && near(monoOut->channels[0][10], (0.6f + 1.1f) / 2.0f));

    // Disconnected: silence. Blocks longer than maxFrames are split.
    CHECK(!e.apply({Disconnect{NodeId{20}, NodeId{30}}}));
    out->channels.clear();
    e.process(kBlock * 3 + 17);
    CHECK(out->channels[0].size() == kBlock * 3 + 17);
    float most = 0.0f;
    for (float v : out->channels[0]) most = std::max(most, std::fabs(v));
    CHECK(most == 0.0f);
    e.collect();
}

void latencyCompensation() {
    // Two paths from one source idea: channel A has 100 frames of latency, channel B none. At the
    // bus, B is delayed by 100 so both impulses land together.
    Engine e(kRate, kBlock);
    CHECK(!e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(2, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)},
                    AddNode{node(11, NodeKind::Channel)}, AddNode{node(20, NodeKind::Bus)}, AddNode{node(30, NodeKind::Output)},
                    Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{2}, NodeId{11}}, Connect{NodeId{10}, NodeId{20}},
                    Connect{NodeId{11}, NodeId{20}}, Connect{NodeId{20}, NodeId{30}}}));
    auto a = std::make_shared<ScriptSource>();
    auto b = std::make_shared<ScriptSource>();
    a->samples = {1.0f};
    b->samples = {1.0f};
    auto out = std::make_shared<Capture>();
    e.attachSource(NodeId{1}, a);
    e.attachSource(NodeId{2}, b);
    e.attachOutput(NodeId{30}, out);
    CHECK(e.setStack(NodeId{10}, stackOf({pureDelay()})) == EngineError::None);
    CHECK(e.graph().find(NodeId{10})->latencyFrames == 100);
    e.process(kBlock);
    CHECK(near(out->channels[0][100], 2.0f));
    float elsewhere = 0.0f;
    for (size_t i = 0; i < out->channels[0].size(); ++i)
        if (i != 100) elsewhere = std::max(elsewhere, std::fabs(out->channels[0][i]));
    CHECK(elsewhere == 0.0f);

    // Bypass the delay (queued, applied by the next block): refreshLatency then drops the
    // compensation, and both arrive at once.
    CHECK(e.setBypassed(NodeId{10}, 0, true) == EngineError::None);
    CHECK(e.setBypassed(NodeId{10}, 5, true) == EngineError::UnknownNode);
    e.process(kBlock);
    CHECK(e.refreshLatency());
    CHECK(!e.refreshLatency());
    CHECK(e.graph().find(NodeId{10})->latencyFrames == 0);
    a->samples.assign(a->pos + 1, 0.0f);
    a->samples.back() = 1.0f;
    b->samples.assign(b->pos + 1, 0.0f);
    b->samples.back() = 1.0f;
    out->channels.clear();
    e.process(kBlock);
    CHECK(near(out->channels[0][0], 2.0f));
    e.collect();
}

void queuedParams() {
    Engine e(kRate, kBlock);
    e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
             Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}});
    auto src = std::make_shared<ScriptSource>();
    src->constant = 0.5f;
    auto out = std::make_shared<Capture>();
    e.attachSource(NodeId{1}, src);
    e.attachOutput(NodeId{30}, out);
    e.setStack(NodeId{10}, stackOf({faider_builtin_gain()}));
    CHECK(e.setParam(NodeId{10}, 0, 0, -6.0206f) == EngineError::None);
    CHECK(e.stack(NodeId{10})->at(0).param(0) == 0.0f);  // not yet: the audio thread applies it
    e.process(kBlock);
    CHECK(near(e.stack(NodeId{10})->at(0).param(0), -6.0206f));
    CHECK(near(out->channels[0][5], 0.25f));
    CHECK(e.setParam(NodeId{99}, 0, 0, 1.0f) == EngineError::UnknownNode);

    // The queue holds kQueueSize; past that it refuses rather than block or drop.
    EngineError last = EngineError::None;
    int accepted = 0;
    for (int i = 0; i < 2000 && last == EngineError::None; ++i)
        if ((last = e.setParam(NodeId{10}, 0, 0, -1.0f)) == EngineError::None) ++accepted;
    CHECK(accepted == 1024);
    CHECK(last == EngineError::QueueFull);
    e.process(kBlock);
    CHECK(e.setParam(NodeId{10}, 0, 0, 0.0f) == EngineError::None);
}

void editsKeepState() {
    // An impulse goes into channel 10's 100-frame delay; before it comes out, unrelated nodes are
    // added and removed. It still comes out on time: the stack carried over.
    Engine e(kRate, 64);
    e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
             Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}});
    auto src = std::make_shared<ScriptSource>();
    src->samples = {1.0f};
    auto out = std::make_shared<Capture>();
    e.attachSource(NodeId{1}, src);
    e.attachOutput(NodeId{30}, out);
    e.setStack(NodeId{10}, stackOf({pureDelay()}));
    e.process(64);
    CHECK(!e.apply({AddNode{node(2, NodeKind::Source)}, AddNode{node(11, NodeKind::Channel)}, Connect{NodeId{2}, NodeId{11}}}));
    e.process(64);
    CHECK(!e.apply({RemoveNode{NodeId{11}}}));
    CHECK(e.stack(NodeId{11}) == nullptr);
    e.process(64);
    CHECK(out->channels[0].size() == 192);
    CHECK(near(out->channels[0][100], 1.0f));
    CHECK(e.collect() > 0);
}

void keyedGate() {
    // Channel 11 (a quiet source, -60 dB) has a gate keyed from channel 10 (a loud one): open while
    // the key is there, shut when it's taken away.
    Engine e(kRate, kBlock);
    CHECK(!e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(2, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)},
                    AddNode{node(11, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)}, Connect{NodeId{1}, NodeId{10}},
                    Connect{NodeId{2}, NodeId{11}}, Connect{NodeId{11}, NodeId{30}}, graph::ConnectKey{NodeId{10}, NodeId{11}}}));
    auto loud = std::make_shared<ScriptSource>();
    loud->constant = 0.5f;
    auto quiet = std::make_shared<ScriptSource>();
    quiet->constant = 0.001f;
    auto out = std::make_shared<Capture>();
    e.attachSource(NodeId{1}, loud);
    e.attachSource(NodeId{2}, quiet);
    e.attachOutput(NodeId{30}, out);
    auto gate = stackOf({builtin::gate()});
    gate->at(0).setParam(7, 1.0f);  // Sidechain
    CHECK(e.setStack(NodeId{11}, gate) == EngineError::None);
    for (int i = 0; i < 200; ++i) e.process(kBlock);
    CHECK(near(out->channels[0].back(), 0.001f));

    CHECK(!e.apply({graph::DisconnectKey{NodeId{10}, NodeId{11}}}));
    out->channels.clear();
    for (int i = 0; i < 400; ++i) e.process(kBlock);  // the gate's own sound (-60 dB) is under its threshold
    CHECK(out->channels[0].back() == 0.0f);
}

void fadersAndMutes() {
    Engine e(kRate, kBlock);
    e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
             Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}});
    auto src = std::make_shared<ScriptSource>();
    src->constant = 0.5f;
    auto out = std::make_shared<Capture>();
    e.attachSource(NodeId{1}, src);
    e.attachOutput(NodeId{30}, out);
    e.process(kBlock);
    CHECK(near(out->channels[0].back(), 0.5f));
    CHECK(near(e.level(NodeId{10}), 1.0f));  // (channel 1 of the script is 2x: the peak is 1.0)
    CHECK(near(e.level(NodeId{1}), 1.0f));   // a source's level: what it plays (it has no fader)
    // Each side (the script's channel 2 is twice channel 1), a source's too.
    CHECK(near(e.levels(NodeId{10}).first, 0.5f) && near(e.levels(NodeId{10}).second, 1.0f));
    CHECK(near(e.levels(NodeId{1}).first, 0.5f) && near(e.levels(NodeId{1}).second, 1.0f));
    // Panned hard left: the right side falls away (the meters fall about 26 dB a second).
    CHECK(e.setPan(NodeId{10}, -1.0f) == EngineError::None);
    for (int i = 0; i < 600; ++i) e.process(kBlock);
    CHECK(e.levels(NodeId{10}).second < 0.01f && e.levels(NodeId{10}).first > 0.4f);
    e.setPan(NodeId{10}, 0.0f);
    for (int i = 0; i < 600; ++i) e.process(kBlock);

    // -6.02 dB: the next block ramps from 1 to 0.5 (no step), the one after holds 0.5.
    CHECK(e.setFader(NodeId{10}, -6.0206f) == EngineError::None);
    CHECK(near(e.fader(NodeId{10}), -6.0206f));
    out->channels.clear();
    e.process(kBlock);
    CHECK(out->channels[0][0] < 0.5f && out->channels[0][0] > 0.49f);  // the first sample has barely moved
    CHECK(near(out->channels[0].back(), 0.25f));
    e.process(kBlock);
    CHECK(near(out->channels[0].back(), 0.25f));

    CHECK(e.setMuted(NodeId{10}, true) == EngineError::None);
    e.process(kBlock);
    e.process(kBlock);
    CHECK(out->channels[0].back() == 0.0f);
    CHECK(e.muted(NodeId{10}));
    e.setMuted(NodeId{10}, false);
    CHECK(e.setFader(NodeId{10}, 99.0f) == EngineError::None);
    CHECK(e.fader(NodeId{10}) == kFaderMax);  // clamped
    CHECK(e.setFader(NodeId{1}, 0.0f) == EngineError::WrongKind);  // a source has no fader
    CHECK(e.setFader(NodeId{99}, 0.0f) == EngineError::UnknownNode);
    e.setFader(NodeId{10}, kFaderMin);
    e.process(kBlock);
    e.process(kBlock);
    CHECK(out->channels[0].back() == 0.0f);  // all the way down: silence

    // Ducking: on top of the fader, which keeps its value; a source has none.
    e.setFader(NodeId{10}, 0.0f);
    CHECK(e.setDuck(NodeId{10}, -6.0206f) == EngineError::None);
    e.process(kBlock);
    e.process(kBlock);
    CHECK(near(out->channels[0].back(), 0.25f) && e.fader(NodeId{10}) == 0.0f && near(e.duck(NodeId{10}), -6.0206f));
    CHECK(e.setDuck(NodeId{1}, -6.0f) == EngineError::WrongKind);
    e.setDuck(NodeId{10}, 0.0f);

    // Cut by solo, and switched off: silent; the mute and fader as they were.
    CHECK(e.setSoloCut(NodeId{10}, true) == EngineError::None && e.soloCut(NodeId{10}));
    e.process(kBlock);
    e.process(kBlock);
    CHECK(out->channels[0].back() == 0.0f && !e.muted(NodeId{10}));
    e.setSoloCut(NodeId{10}, false);
    CHECK(e.setActive(NodeId{10}, false) == EngineError::None && !e.active(NodeId{10}));
    e.process(kBlock);
    e.process(kBlock);
    CHECK(out->channels[0].back() == 0.0f);
    e.setActive(NodeId{10}, true);
    CHECK(e.setActive(NodeId{1}, false) == EngineError::WrongKind && e.active(NodeId{1}));

    // A fader survives edits elsewhere (it's carried over like the stack).
    e.setFader(NodeId{10}, -6.0206f);
    e.apply({AddNode{node(11, NodeKind::Channel)}});
    e.process(kBlock);
    e.process(kBlock);
    CHECK(near(out->channels[0].back(), 0.25f));
}

// A route's own level: one input quieter in one mix and as it was in the other; ramped, not stepped;
// kept while the route's off; gone with its node; a channel's input has none.
void mixLevels() {
    Engine e(kRate, kBlock);
    CHECK(!e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
                    AddNode{node(31, NodeKind::Output)}, Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}, Connect{NodeId{10}, NodeId{31}}}));
    auto src = std::make_shared<ScriptSource>();
    src->constant = 0.5f;
    auto a = std::make_shared<Capture>(), b = std::make_shared<Capture>();
    e.attachSource(NodeId{1}, src);
    e.attachOutput(NodeId{30}, a);
    e.attachOutput(NodeId{31}, b);
    e.process(kBlock);
    CHECK(near(a->channels[0].back(), 0.5f) && near(b->channels[0].back(), 0.5f));
    CHECK(e.setSend(NodeId{10}, NodeId{31}, -6.0206f) == EngineError::None && near(e.send(NodeId{10}, NodeId{31}), -6.0206f));
    e.process(kBlock);
    CHECK(near(a->channels[0].back(), 0.5f) && near(b->channels[0].back(), 0.25f));
    float step = 0.0f;
    for (size_t i = kBlock; i < 2 * kBlock; ++i) step = std::max(step, std::fabs(b->channels[0][i] - b->channels[0][i - 1]));
    CHECK(step < 0.01f);
    e.setSend(NodeId{10}, NodeId{31}, kFaderMin);
    e.process(2 * kBlock);
    CHECK(b->channels[0].back() == 0.0f && near(a->channels[0].back(), 0.5f));
    CHECK(e.setSend(NodeId{1}, NodeId{10}, -6.0f) == EngineError::UnknownNode && e.setSend(NodeId{1}, NodeId{30}, -6.0f) == EngineError::UnknownNode);
    e.setSend(NodeId{10}, NodeId{31}, -12.0f);
    CHECK(!e.apply({Disconnect{NodeId{10}, NodeId{31}}}) && !e.apply({Connect{NodeId{10}, NodeId{31}}}));
    CHECK(e.send(NodeId{10}, NodeId{31}) == -12.0f);
    CHECK(!e.apply({RemoveNode{NodeId{31}}, AddNode{node(31, NodeKind::Output)}, Connect{NodeId{10}, NodeId{31}}}));
    CHECK(e.send(NodeId{10}, NodeId{31}) == 0.0f);
    e.collectStopped();
}

void panning() {
    Engine e(kRate, kBlock);
    e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
             AddNode{node(2, NodeKind::Source, 1)}, AddNode{node(11, NodeKind::Channel, 1)}, AddNode{node(31, NodeKind::Output, 1)},
             Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}, Connect{NodeId{2}, NodeId{11}}, Connect{NodeId{11}, NodeId{31}}});
    auto src = std::make_shared<ScriptSource>();
    src->constant = 0.25f;  // left 0.25, right 0.5
    auto mono = std::make_shared<ScriptSource>();
    mono->constant = 0.25f;
    auto out = std::make_shared<Capture>(), monoOut = std::make_shared<Capture>();
    e.attachSource(NodeId{1}, src);
    e.attachSource(NodeId{2}, mono);
    e.attachOutput(NodeId{30}, out);
    e.attachOutput(NodeId{31}, monoOut);
    // Centred: nothing changes.
    e.process(kBlock);
    CHECK(near(out->channels[0].back(), 0.25f) && near(out->channels[1].back(), 0.5f));
    // Hard left: the right side goes (ramped over a block, not stepped), the left stays.
    CHECK(e.setPan(NodeId{10}, -1.0f) == EngineError::None);
    out->channels.clear();
    e.process(kBlock);
    CHECK(out->channels[1][0] > 0.49f && near(out->channels[1].back(), 0.0f));
    e.process(kBlock);
    CHECK(near(out->channels[0].back(), 0.25f) && out->channels[1].back() == 0.0f);
    // Half right: the right at full, the left at sqrt(2) cos(3 pi / 8) (equal power).
    e.setPan(NodeId{10}, 0.5f);
    e.process(kBlock);
    e.process(kBlock);
    CHECK(std::fabs(out->channels[0].back() - 0.25f * 1.41421356f * std::cos(3.0f * 3.14159265f / 8.0f)) < 1e-4f);
    CHECK(near(out->channels[1].back(), 0.5f));
    float l = 0, r = 0;
    panGains(0.0f, l, r);
    CHECK(near(l, 1.0f) && near(r, 1.0f));
    // Clamped; a mono node keeps it but isn't changed by it; a source has none.
    e.setPan(NodeId{10}, 7.0f);
    CHECK(e.pan(NodeId{10}) == 1.0f);
    CHECK(e.setPan(NodeId{11}, -1.0f) == EngineError::None);
    e.process(kBlock);
    e.process(kBlock);
    CHECK(near(monoOut->channels[0].back(), 0.25f));
    CHECK(e.setPan(NodeId{1}, 0.0f) == EngineError::WrongKind);
}

// EBU R128 / BS.1770: a 1 kHz sine at -20 dBFS on both channels of a stereo output reads -20 LUFS
// (BS.1770's K-weighting is 0 dB at 997 Hz, give or take 0.0x); silence after it is gated out of
// the integrated reading.
void loudness() {
    Engine e(kRate, kBlock);
    e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(30, NodeKind::Output)},
             Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{30}}});
    struct Sine : SourcePort {
        double phase = 0.0;
        bool on = true;
        void read(float* const* ch, uint32_t channels, uint32_t frames) noexcept override {
            for (uint32_t i = 0; i < frames; ++i) {
                const float v = on ? 0.1f * static_cast<float>(std::sin(phase)) : 0.0f;
                phase += 2.0 * 3.14159265358979 * 997.0 / kRate;
                for (uint32_t c = 0; c < channels; ++c) ch[c][i] = v;
            }
        }
    };
    auto sine = std::make_shared<Sine>();
    e.attachSource(NodeId{1}, sine);
    CHECK(e.loudness(NodeId{10}) == nullptr);  // (outputs only)
    const Loudness* l = e.loudness(NodeId{30});
    CHECK(l != nullptr);
    if (!l) return;
    CHECK(l->integrated() == Loudness::kSilence);
    for (int i = 0; i < static_cast<int>(kRate * 5 / kBlock); ++i) e.process(kBlock);
    std::printf("loudness of -20 dBFS at 997 Hz: M %.2f S %.2f I %.2f\n", l->momentary(), l->shortTerm(), l->integrated());
    CHECK(std::fabs(l->momentary() + 20.0f) < 0.1f);
    CHECK(std::fabs(l->shortTerm() + 20.0f) < 0.1f);
    CHECK(std::fabs(l->integrated() + 20.0f) < 0.1f);
    // 5 s of silence: momentary and short-term fall away, integrated stays (silence is gated out;
    // the three blocks that straddle the stop are partly sound, rightly counted, about -0.1 LU).
    sine->on = false;
    for (int i = 0; i < static_cast<int>(kRate * 5 / kBlock); ++i) e.process(kBlock);
    std::printf("after 5 s of silence: M %.2f S %.2f I %.2f\n", l->momentary(), l->shortTerm(), l->integrated());
    CHECK(l->momentary() < -100.0f && l->shortTerm() < -100.0f);
    CHECK(std::fabs(l->integrated() + 20.0f) < 0.2f);
    // A quieter passage 15 LU down: more than 10 LU under, so it's gated out too.
    sine->on = true;
    e.setFader(NodeId{10}, -15.0f);
    for (int i = 0; i < static_cast<int>(kRate * 5 / kBlock); ++i) e.process(kBlock);
    CHECK(std::fabs(l->shortTerm() + 35.0f) < 0.2f);
    CHECK(std::fabs(l->integrated() + 20.0f) < 0.2f);
    // Reset: the integrated reading starts again.
    e.resetLoudness(NodeId{30});
    for (int i = 0; i < static_cast<int>(kRate * 2 / kBlock); ++i) e.process(kBlock);
    CHECK(std::fabs(l->integrated() + 35.0f) < 0.2f);
}

void liveEditsUnderLoad() {
    // An audio thread runs blocks flat out while the control thread rewires, swaps stacks and
    // queues parameters. Nothing may crash, every sample must be finite, and once things settle
    // the output is what the final graph says.
    Engine e(kRate, kBlock);
    e.apply({AddNode{node(1, NodeKind::Source)}, AddNode{node(10, NodeKind::Channel)}, AddNode{node(20, NodeKind::Bus)},
             AddNode{node(30, NodeKind::Output)}, Connect{NodeId{1}, NodeId{10}}, Connect{NodeId{10}, NodeId{20}},
             Connect{NodeId{20}, NodeId{30}}});
    auto src = std::make_shared<ScriptSource>();
    src->constant = 0.5f;
    struct Watch : OutputPort {
        std::atomic<bool> finite{true};
        std::atomic<float> last{0.0f};
        void write(const float* const* ch, uint32_t, uint32_t frames) noexcept override {
            for (uint32_t i = 0; i < frames; ++i)
                if (!std::isfinite(ch[0][i])) finite = false;
            last = ch[0][frames - 1];
        }
    };
    auto watch = std::make_shared<Watch>();
    e.attachSource(NodeId{1}, src);
    e.attachOutput(NodeId{30}, watch);
    e.setStack(NodeId{10}, stackOf({faider_builtin_gain()}));

    std::atomic<bool> stop{false};
    std::atomic<int> blocks{0};
    std::thread audio([&] {
        while (!stop) {
            e.process(kBlock);
            ++blocks;
        }
    });
    for (int round = 0; round < 300; ++round) {
        const uint32_t ch = 100 + static_cast<uint32_t>(round % 5);
        e.apply({AddNode{node(ch, NodeKind::Channel)}, Connect{NodeId{1}, NodeId{ch}}, Connect{NodeId{ch}, NodeId{20}}});
        e.setStack(NodeId{ch}, stackOf({builtin::eq(), round % 2 ? pureDelay() : builtin::limiter()}));
        e.setParam(NodeId{ch}, 0, 3, static_cast<float>(round % 12));
        e.setBypassed(NodeId{10}, 0, round % 3 == 0);
        e.refreshLatency();
        e.apply({RemoveNode{NodeId{ch}}});
        e.collect();
    }
    e.setStack(NodeId{10}, stackOf({faider_builtin_gain()}));
    const int before = blocks.load();
    while (blocks.load() < before + 5) std::this_thread::yield();
    stop = true;
    audio.join();
    e.collect();
    CHECK(watch->finite.load());
    CHECK(near(watch->last.load(), 0.5f));
    CHECK(e.graph().nodes().size() == 4);
    e.collectStopped();
}

}  // namespace

int main() {
    routesAndMixes();
    latencyCompensation();
    queuedParams();
    editsKeepState();
    keyedGate();
    fadersAndMutes();
    mixLevels();
    panning();
    loudness();
    liveEditsUnderLoad();
    return finish("EngineTest");
}
