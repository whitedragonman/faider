// The strip's built-in modifiers: each one measured on test signals at 48 kHz.

#include "Check.h"
#include "faider/modifiers/Builtins.h"
#include "faider/modifiers/Stack.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace faider;
using modifiers::LoadError;
using modifiers::Modifier;
using modifiers::Stack;

namespace {

constexpr double kRate = 48000.0;
constexpr uint32_t kBlock = 512;
constexpr double kTwoPi = 6.283185307179586;

float toGain(float db) { return std::pow(10.0f, db / 20.0f); }
float toDb(float g) { return g <= 1e-9f ? -180.0f : 20.0f * std::log10(g); }
bool within(float value, float expected, float tolerance) { return std::fabs(value - expected) <= tolerance; }

struct Buffer {
    std::vector<std::vector<float>> data;
    std::vector<float*> ptrs;
    Buffer(uint32_t channels, uint32_t frames) : data(channels, std::vector<float>(frames, 0.0f)) {
        for (auto& d : data) ptrs.push_back(d.data());
    }
    float* const* channels() { return ptrs.data(); }
};

std::unique_ptr<Modifier> make(const faider_modifier_descriptor* d, uint32_t channels = 2) {
    LoadError error = LoadError::None;
    auto m = Modifier::create(d, kRate, kBlock, channels, &error);
    CHECK(m != nullptr);
    CHECK(error == LoadError::None);
    return m;
}

// Feeds a sine (peak level in dB) for `seconds`; returns the output's peak (dB) over the last
// `measure` seconds. `keyDb`: a 1 kHz key at that level, or none.
float runSine(Modifier& m, double hz, float peakDb, double seconds, double measure = 0.1, uint32_t channels = 2,
              const float* keyDb = nullptr) {
    const auto total = static_cast<uint64_t>(seconds * kRate);
    const auto from = total - static_cast<uint64_t>(measure * kRate);
    const float a = toGain(peakDb);
    Buffer buffer(channels, kBlock), key(2, kBlock);
    float most = 0.0f;
    for (uint64_t start = 0; start < total; start += kBlock) {
        const auto frames = static_cast<uint32_t>(std::min<uint64_t>(kBlock, total - start));
        for (uint32_t i = 0; i < frames; ++i) {
            const double t = static_cast<double>(start + i) / kRate;
            const float s = a * static_cast<float>(std::sin(kTwoPi * hz * t));
            for (uint32_t c = 0; c < channels; ++c) buffer.data[c][i] = s;
            if (keyDb) key.data[0][i] = key.data[1][i] = toGain(*keyDb) * static_cast<float>(std::sin(kTwoPi * 1000.0 * t));
        }
        m.process(buffer.channels(), channels, frames, keyDb ? key.channels() : nullptr, 2);
        for (uint32_t i = 0; i < frames; ++i)
            if (start + i >= from)
                for (uint32_t c = 0; c < channels; ++c) most = std::max(most, std::fabs(buffer.data[c][i]));
    }
    return toDb(most);
}

// Feeds a steady level (dB) for `seconds`; returns the last output sample's level (dB).
float runSteady(Modifier& m, float db, double seconds) {
    Buffer buffer(2, kBlock);
    for (double done = 0.0; done < seconds; done += kBlock / kRate) {
        for (auto& ch : buffer.data) std::fill(ch.begin(), ch.end(), toGain(db));
        m.process(buffer.channels(), 2, kBlock);
    }
    return toDb(std::fabs(buffer.data[0][kBlock - 1]));
}

// Deterministic noise in [-a, a].
struct Noise {
    uint32_t state = 12345;
    float next(float a) {
        state = state * 1664525u + 1013904223u;
        return a * (static_cast<float>(state >> 8) / 8388608.0f - 1.0f);
    }
};

uint32_t paramId(const faider_modifier_descriptor* d, const char* name) {
    auto m = make(d);
    for (uint32_t i = 0; i < m->paramCount(); ++i) {
        faider_param_info info{};
        m->paramInfo(i, info);
        if (std::string(info.name) == name) return info.id;
    }
    std::printf("no parameter %s on %s\n", name, d->id);
    ++g_failures;
    return 0;
}

void set(Modifier& m, const char* name, float value) {
    for (uint32_t i = 0; i < m.paramCount(); ++i) {
        faider_param_info info{};
        m.paramInfo(i, info);
        if (std::string(info.name) == name) {
            CHECK(m.setParam(info.id, value));
            return;
        }
    }
    std::printf("no parameter %s on %s\n", name, m.id());
    ++g_failures;
}

float get(Modifier& m, const char* name) { return m.param(paramId(builtin::find(m.id()), name)); }

// Echo cancel: the mic hears the speakers (the key) 40 ms late and 6 dB down, plus a voice of its
// own. After a few seconds to find the echo, most of it is gone and the voice is still there.
void echoCancel() {
    auto m = make(builtin::echoCancel(), 1);
    CHECK(m && m->latencyFrames() == 480);
    if (!m) return;
    const uint32_t delay = 1920;  // 40 ms
    std::vector<float> played(static_cast<size_t>(kRate) * 12, 0.0f);
    Noise noise;
    float smooth = 0.0f;
    for (size_t i = 0; i < played.size(); ++i) {  // (speech-like: noise through a low-pass, in bursts)
        smooth += 0.2f * (noise.next(1.0f) - smooth);
        played[i] = (i / 9600) % 3 != 2 ? 0.5f * smooth : 0.0f;
    }
    auto voiceAt = [](size_t i) { return (i / 24000) % 2 == 0 ? 0.1f * static_cast<float>(std::sin(kTwoPi * 300.0 * static_cast<double>(i) / kRate)) : 0.0f; };
    Buffer mic(1, kBlock), key(1, kBlock);
    double echoIn = 0.0, echoOut = 0.0;
    size_t at = 0;
    for (; at + kBlock <= played.size(); at += kBlock) {
        double blockIn = 0.0;
        for (uint32_t i = 0; i < kBlock; ++i) {
            const size_t n = at + i;
            key.data[0][i] = played[n];
            const float echo = n >= delay ? 0.5f * played[n - delay] : 0.0f;
            mic.data[0][i] = echo;  // (no voice: what's left is echo)
            blockIn += echo * echo;
        }
        m->process(mic.channels(), 1, kBlock, key.channels(), 1);
        if (at >= static_cast<size_t>(kRate) * 8) {  // (the last 4 s)
            echoIn += blockIn;
            for (float v : mic.data[0]) echoOut += v * v;
        }
    }
    const float removed = 10.0f * std::log10(static_cast<float>(echoIn / std::max(echoOut, 1e-12)));
    std::printf("echo cancel: %.1f dB of echo removed, reading %.1f dB, delay %.0f ms\n", removed, get(*m, "Removed"), get(*m, "Delay"));
    CHECK(removed > 20.0f);

    // A voice with no echo passes (10 ms late): nothing is taken out with nothing playing.
    auto clean = make(builtin::echoCancel(), 1);
    double in = 0.0, out = 0.0;
    for (size_t a = 0; a < static_cast<size_t>(kRate) * 4; a += kBlock) {
        double blockIn = 0.0;
        for (uint32_t i = 0; i < kBlock; ++i) {
            mic.data[0][i] = voiceAt(a + i);
            key.data[0][i] = 0.0f;
            blockIn += mic.data[0][i] * mic.data[0][i];
        }
        clean->process(mic.channels(), 1, kBlock, key.channels(), 1);
        if (a >= static_cast<size_t>(kRate) * 2) {
            in += blockIn;
            for (float v : mic.data[0]) out += v * v;
        }
    }
    const float kept = 10.0f * std::log10(static_cast<float>(out / std::max(in, 1e-12)));
    std::printf("echo cancel: a voice alone comes out at %.1f dB\n", kept);
    CHECK(kept > -3.0f);
}
void everyBuiltinLoadsAndBehaves() {
    std::set<std::string> ids;
    const auto list = builtin::all();
    CHECK(list.size() == 15);
    for (uint32_t i = 0; i < list.size(); ++i) CHECK(faider_builtin(i) == list[i]);
    CHECK(faider_builtin(static_cast<uint32_t>(list.size())) == nullptr);

    for (const auto* d : list) {
        CHECK(modifiers::checkDescriptor(d) == LoadError::None);
        CHECK(ids.insert(d->id).second);
        CHECK(builtin::find(d->id) == d);
        for (uint32_t channels : {1u, 2u, 8u}) {
            auto m = make(d, channels);
            if (!m) continue;
            for (uint32_t p = 0; p < m->paramCount(); ++p) {
                faider_param_info info{};
                CHECK(m->paramInfo(p, info) && info.id == p);
            }
            // Silence in, silence out; noise in, finite and bounded out.
            Buffer b(channels, kBlock);
            bool silent = true, sane = true;
            for (int block = 0; block < 50; ++block) {
                m->process(b.channels(), channels, kBlock);
                for (auto& ch : b.data)
                    for (float v : ch) silent = silent && std::fabs(v) < 1e-6f;
            }
            Noise noise;
            for (int block = 0; block < 100; ++block) {
                for (auto& ch : b.data)
                    for (float& v : ch) v = noise.next(0.5f);
                m->process(b.channels(), channels, kBlock);
                for (auto& ch : b.data)
                    for (float v : ch) sane = sane && std::isfinite(v) && std::fabs(v) < 100.0f;
            }
            if (!silent || !sane) std::printf("  %s with %u channels: silent %d, sane %d\n", d->id, channels, silent, sane);
            CHECK(silent);
            CHECK(sane);
        }
    }
    CHECK(builtin::find("dev.faider.nothing") == nullptr);
}

void hostKeepsParameterRules() {
    auto comp = make(builtin::compressor());
    CHECK(!comp->setParam(paramId(builtin::compressor(), "Gain reduction"), -3.0f));  // read-only
    auto gate = make(builtin::gate());
    set(*gate, "Expander", 0.7f);
    CHECK(get(*gate, "Expander") == 1.0f);
    auto bus = make(builtin::busCompressor());
    set(*bus, "Ratio", 1.6f);
    CHECK(get(*bus, "Ratio") == 2.0f);

    // A modifier whose default lies outside its range is refused on load.
    static faider_modifier_vtable broken = *faider_builtin_gain()->vtable;
    broken.param_info = [](const void*, uint32_t index, faider_param_info* out) -> int {
        if (index != 0) return 0;
        *out = {0, "Gain", "dB", -60.0f, 24.0f, 30.0f, 0};
        return 1;
    };
    faider_modifier_descriptor d = *faider_builtin_gain();
    d.vtable = &broken;
    LoadError error = LoadError::None;
    CHECK(Modifier::create(&d, kRate, kBlock, 2, &error) == nullptr);
    CHECK(error == LoadError::BadParams);
}

void trim() {
    auto m = make(builtin::trim());
    set(*m, "Trim", 6.0206f);
    CHECK(within(runSine(*m, 1000.0, -6.0f, 0.2), 0.0f, 0.05f));

    auto flip = make(builtin::trim());
    set(*flip, "Polarity invert", 1.0f);
    Buffer b(2, kBlock);
    for (int block = 0; block < 2; ++block) {
        for (auto& ch : b.data) std::fill(ch.begin(), ch.end(), 0.5f);
        flip->process(b.channels(), 2, kBlock);
    }
    CHECK(within(b.data[0][100], -0.5f, 1e-6f));

    auto delay = make(builtin::trim());
    set(*delay, "Delay", 10.0f);  // 480 samples
    Buffer d(2, kBlock);
    d.data[0][0] = 1.0f;
    delay->process(d.channels(), 2, kBlock);
    CHECK(d.data[0][0] == 0.0f);
    CHECK(d.data[0][480] == 1.0f);

    auto stereo = make(builtin::trim());
    set(*stereo, "Stereo source", 1.0f);  // L to both
    Buffer s(2, kBlock);
    s.data[0][5] = 0.25f;
    stereo->process(s.channels(), 2, kBlock);
    CHECK(s.data[1][5] == 0.25f);

    auto ms = make(builtin::trim());
    set(*ms, "M/S decode", 1.0f);
    Buffer m2(2, kBlock);
    m2.data[0][5] = 1.0f;  // mid only
    ms->process(m2.channels(), 2, kBlock);
    CHECK(within(m2.data[0][5], 0.7071f, 1e-4f) && within(m2.data[1][5], 0.7071f, 1e-4f));
}

void filters() {
    auto normal = make(builtin::filters());  // HPF 80 Hz, 12 dB/oct
    const float n20 = runSine(*normal, 20.0, -6.0f, 1.0, 0.2);
    CHECK(n20 < -25.0f);
    CHECK(within(runSine(*make(builtin::filters()), 1000.0, -6.0f, 0.3), -6.0f, 0.3f));

    auto steep = make(builtin::filters());
    set(*steep, "HPF 24 dB/oct", 1.0f);
    const float s20 = runSine(*steep, 20.0, -6.0f, 1.0, 0.2);
    CHECK(s20 < n20 - 15.0f);

    auto classic = make(builtin::filters());
    set(*classic, "Classic curve", 1.0f);
    const float c20 = runSine(*classic, 20.0, -6.0f, 1.0, 0.2);
    CHECK(c20 < n20 - 6.0f && c20 > s20 + 6.0f);

    auto lpf = make(builtin::filters());
    set(*lpf, "LPF", 1.0f);
    set(*lpf, "LPF frequency", 1000.0f);
    CHECK(runSine(*lpf, 8000.0, -6.0f, 0.3) < -35.0f);
}

void gate() {
    auto quiet = make(builtin::gate());
    CHECK(runSine(*quiet, 1000.0, -70.0f, 1.5) < -150.0f);  // RANGE all the way down: silent
    CHECK(get(*quiet, "Open") == 0.0f);

    auto loud = make(builtin::gate());
    CHECK(within(runSine(*loud, 1000.0, -20.0f, 0.5), -20.0f, 0.1f));
    CHECK(get(*loud, "Open") > 0.99f);

    auto range = make(builtin::gate());
    set(*range, "Range", -20.0f);
    CHECK(within(runSine(*range, 1000.0, -70.0f, 1.5), -90.0f, 0.5f));

    auto expander = make(builtin::gate());
    set(*expander, "Expander", 1.0f);
    CHECK(within(runSine(*expander, 1000.0, -60.0f, 1.5), -70.0f, 1.5f));

    // KEY: a loud key opens the gate on a quiet channel; LISTEN plays the key.
    const float keyDb = -10.0f;
    auto keyed = make(builtin::gate());
    set(*keyed, "Sidechain", 1.0f);
    CHECK(within(runSine(*keyed, 1000.0, -70.0f, 1.0, 0.1, 2, &keyDb), -70.0f, 0.5f));
    auto unkeyed = make(builtin::gate());
    CHECK(runSine(*unkeyed, 1000.0, -70.0f, 1.5, 0.1, 2, &keyDb) < -150.0f);  // key given but not chosen
    auto listen = make(builtin::gate());
    set(*listen, "Sidechain", 1.0f);
    set(*listen, "Key listen", 1.0f);
    CHECK(within(runSine(*listen, 1000.0, -70.0f, 1.0, 0.1, 2, &keyDb), keyDb, 0.1f));

    // Through a Stack: the key reaches the gate, and survives the split into maxFrames chunks.
    Stack stack(kRate, 64, 2);
    CHECK(stack.insert(0, builtin::gate()) == LoadError::None);
    stack.at(0).setParam(paramId(builtin::gate(), "Sidechain"), 1.0f);
    Buffer in(2, kBlock), key(2, kBlock);
    float most = 0.0f;
    for (int block = 0; block < 100; ++block) {
        for (uint32_t i = 0; i < kBlock; ++i) {
            const double t = static_cast<double>(block * kBlock + i) / kRate;
            in.data[0][i] = in.data[1][i] = 0.001f * static_cast<float>(std::sin(kTwoPi * 1000.0 * t));
            key.data[0][i] = key.data[1][i] = 0.5f * static_cast<float>(std::sin(kTwoPi * 1000.0 * t));
        }
        stack.process(in.channels(), kBlock, key.channels(), 2);
        if (block > 90)
            for (float v : in.data[0]) most = std::max(most, std::fabs(v));
    }
    CHECK(within(toDb(most), -60.0f, 0.5f));
}

void compressor() {
    auto make0 = [] {
        auto m = make(builtin::compressor());
        set(*m, "Knee", 0.0f);
        set(*m, "Makeup", 0.0f);
        set(*m, "Ratio", 4.0f);
        set(*m, "Threshold", -20.0f);
        return m;
    };
    // The gain law on a steady level (the detector settles on it exactly).
    auto c = make0();
    CHECK(within(runSteady(*c, -10.0f, 1.0), -17.5f, 0.05f));
    CHECK(within(get(*c, "Gain reduction"), -7.5f, 0.05f));

    auto below = make0();
    CHECK(within(runSteady(*below, -30.0f, 1.0), -30.0f, 0.01f));

    auto inf = make0();
    set(*inf, "Ratio", 20.0f);
    CHECK(within(runSteady(*inf, -10.0f, 1.0), -20.0f, 0.05f));

    auto dry = make0();
    set(*dry, "Mix", 0.0f);
    CHECK(within(runSteady(*dry, -10.0f, 1.0), -10.0f, 0.01f));

    auto autoMakeup = make0();
    set(*autoMakeup, "Threshold", -30.0f);
    set(*autoMakeup, "Automatic make-up", 1.0f);
    CHECK(within(runSteady(*autoMakeup, -18.0f, 1.0), -18.0f, 0.05f));

    auto knee = make0();
    set(*knee, "Knee", 12.0f);  // at the threshold, half the knee's way: a quarter of the full reduction
    CHECK(within(runSteady(*knee, -20.0f, 1.0), -20.0f + -0.75f * 6.0f * 6.0f / 24.0f, 0.05f));

    // On a sine the 5 ms attack settles a little under the peaks: less reduction, never more.
    auto sine = make0();
    const float s = runSine(*sine, 1000.0, -10.0f, 1.0);
    CHECK(s > -17.5f && s < -14.0f);

    auto rms = make0();
    set(*rms, "Peak detection", 0.0f);  // a sine's average is 3 dB under its peak: less reduction
    CHECK(within(runSine(*rms, 1000.0, -10.0f, 1.0), -15.25f, 0.75f));
}

void eq() {
    CHECK(within(runSine(*make(builtin::eq()), 1000.0, -20.0f, 0.3), -20.0f, 0.05f));  // flat as it starts

    auto mid = make(builtin::eq());
    set(*mid, "Mid", 12.0f);
    CHECK(within(runSine(*mid, 1000.0, -20.0f, 0.3), -8.0f, 0.3f));
    auto mid100 = make(builtin::eq());
    set(*mid100, "Mid", 12.0f);
    CHECK(within(runSine(*mid100, 100.0, -20.0f, 0.5), -20.0f, 1.0f));

    auto low = make(builtin::eq());
    set(*low, "Low", 6.0f);
    CHECK(within(runSine(*low, 30.0, -20.0f, 1.0, 0.2), -14.0f, 1.0f));

    auto high = make(builtin::eq());
    set(*high, "High", -6.0f);
    const float h = runSine(*high, 16000.0, -20.0f, 0.3);
    CHECK(h < -24.0f && h > -26.5f);

    auto bell = make(builtin::eq());
    set(*bell, "Low", 6.0f);
    set(*bell, "Low bell", 1.0f);  // a bell at 100 Hz: 30 Hz well under it barely moves
    CHECK(runSine(*bell, 30.0, -20.0f, 1.0, 0.2) < -18.0f);
}

void deEsser() {
    auto lows = make(builtin::deEsser());
    CHECK(within(runSine(*lows, 200.0, -6.0f, 0.5), -6.0f, 0.3f));  // crossover sums flat
    CHECK(get(*lows, "Reduction") > -0.5f);

    auto ess = make(builtin::deEsser());
    CHECK(runSine(*ess, 7000.0, -6.0f, 0.5) < -12.0f);
    CHECK(get(*ess, "Reduction") <= -6.0f);
}

void autoLevel() {
    // A quiet voice (RMS -30, target -18) is brought up by about the range (12 dB) over seconds.
    auto m = make(builtin::autoLevel());
    const float rmsToPeak = 3.0103f;
    runSine(*m, 300.0, -30.0f + rmsToPeak, 10.0);
    const float up = get(*m, "Gain");
    CHECK(up > 9.0f && up <= 12.0f);
    // Through a pause it holds still.
    runSine(*m, 300.0, -200.0f, 5.0);
    CHECK(within(get(*m, "Gain"), up, 0.5f));

    auto loud = make(builtin::autoLevel());
    runSine(*loud, 300.0, -3.0f + rmsToPeak, 10.0);
    CHECK(get(*loud, "Gain") < -9.0f);
}

// The controls added to the first ones: each does what it says, and as it comes changes nothing.
void moreControls() {
    auto comp = make(builtin::compressor());
    for (auto [p, v] : {std::pair{"Threshold", -30.0f}, {"Ratio", 20.0f}, {"Makeup", 0.0f}, {"Range", 6.0f}}) set(*comp, p, v);
    CHECK(within(runSine(*comp, 1000.0, -6.0f, 1.0), -12.0f, 0.3f));
    auto limit = make(builtin::limiter());
    set(*limit, "Input", 12.0f);
    CHECK(within(runSine(*limit, 1000.0, -30.0f, 1.0), -18.0f, 0.2f));
    CHECK(runSine(*limit, 1000.0, -6.0f, 1.0) <= -1.0f + 0.001f);
    auto eq = make(builtin::eq());
    CHECK(within(runSine(*eq, 1000.0, -20.0f, 0.5), -20.0f, 0.05f));
    set(*eq, "Output", -6.0f);
    CHECK(within(runSine(*eq, 1000.0, -20.0f, 0.5), -26.0f, 0.1f));
    auto drive = make(builtin::drive());
    set(*drive, "Drive", 24.0f);
    set(*drive, "Mix", 0.0f);
    set(*drive, "Output", -6.0f);
    CHECK(within(runSine(*drive, 1000.0, -6.0f, 0.5), -12.0f, 0.2f));
    auto low = make(builtin::filters());
    for (auto [p, v] : {std::pair{"LPF", 1.0f}, {"LPF frequency", 2000.0f}}) set(*low, p, v);
    const float gentle = runSine(*low, 8000.0, -20.0f, 0.5);
    set(*low, "LPF 24 dB/oct", 1.0f);
    CHECK(runSine(*low, 8000.0, -20.0f, 0.5) < gentle - 18.0f);
    auto bus = make(builtin::busCompressor());
    for (auto [p, v] : {std::pair{"Threshold", -30.0f}, {"Ratio", 2.0f}}) set(*bus, p, v);
    const float squeezed = runSine(*bus, 50.0, -10.0f, 1.0);
    set(*bus, "Key HPF", 500.0f);
    CHECK(runSine(*bus, 50.0, -10.0f, 2.0) > squeezed + 6.0f);
}

void limiter() {
    auto m = make(builtin::limiter());
    set(*m, "Ceiling", -6.0f);
    CHECK(runSine(*m, 1000.0, 0.0f, 1.0, 1.0) <= -6.0f + 0.001f);  // over the whole run: nothing passes
    CHECK(within(get(*m, "Reduction"), -6.0f, 0.5f));
}

void busCompressor() {
    auto m = make(builtin::busCompressor());
    set(*m, "Attack", 0.0f);
    set(*m, "Release", 0.0f);
    const float out = runSine(*m, 1000.0, 0.0f, 1.0);  // 10 dB over at 4:1
    CHECK(within(out, -7.5f, 1.0f));
    CHECK(get(*m, "Gain reduction") < -6.0f);
}

void width() {
    auto m = make(builtin::width(), 2);
    Buffer b(2, kBlock);
    auto run = [&](float percent) {
        set(*m, "Width", percent);
        for (int pass = 0; pass < 2; ++pass) {  // (the second block is at the new setting throughout)
            for (uint32_t i = 0; i < kBlock; ++i) {
                b.data[0][i] = 0.8f;
                b.data[1][i] = 0.2f;
            }
            m->process(b.channels(), 2, kBlock);
        }
    };
    run(100.0f);
    CHECK(within(b.data[0][100], 0.8f, 1e-5f) && within(b.data[1][100], 0.2f, 1e-5f));
    run(0.0f);
    CHECK(within(b.data[0][100], 0.5f, 1e-5f) && within(b.data[1][100], 0.5f, 1e-5f));
    run(200.0f);
    CHECK(within(b.data[0][100], 1.1f, 1e-5f) && within(b.data[1][100], -0.1f, 1e-5f));
    auto mono = make(builtin::width(), 1);
    Buffer one(1, kBlock);
    one.data[0].assign(kBlock, 0.3f);
    set(*mono, "Width", 0.0f);
    mono->process(one.channels(), 1, kBlock);
    CHECK(within(one.data[0][10], 0.3f, 1e-6f));

    Stack stack(kRate, kBlock, 2);
    const auto slots = builtin::outputStrip();
    CHECK(builtin::buildStrip(stack, slots) == LoadError::None && stack.size() == 4);
    CHECK(std::string(stack.at(0).id()) == "dev.faider.buscomp" && stack.at(0).bypassed);
    CHECK(std::string(stack.at(1).id()) == "dev.faider.eq" && stack.at(1).bypassed);
    CHECK(std::string(stack.at(2).id()) == "dev.faider.width" && !stack.at(2).bypassed);
    CHECK(std::string(stack.at(3).id()) == "dev.faider.limiter" && !stack.at(3).bypassed);
}
// Headphone EQ: the preamp turns everything down; a bell at 1 kHz lifts 1 kHz by its gain and
// leaves 100 Hz alone; a band that's off does nothing.
void headphone() {
    auto eq = make(builtin::headphoneEq(), 2);
    CHECK(within(runSine(*eq, 1000.0, -12.0f, 0.5), -12.0f, 0.1f));
    set(*eq, "Preamp", -6.0f);
    CHECK(within(runSine(*eq, 1000.0, -12.0f, 0.5), -18.0f, 0.1f));
    set(*eq, "Band 1", 6.0f);  // (still off)
    set(*eq, "Band 1 frequency", 1000.0f);
    set(*eq, "Band 1 Q", 1.0f);
    CHECK(within(runSine(*eq, 1000.0, -12.0f, 0.5), -18.0f, 0.1f));
    set(*eq, "Band 1 type", 1.0f);  // bell
    CHECK(within(runSine(*eq, 1000.0, -12.0f, 0.5), -12.0f, 0.2f));
    CHECK(within(runSine(*eq, 100.0, -12.0f, 0.5), -18.0f, 0.5f));
    set(*eq, "Band 1 type", 2.0f);  // low shelf at 1 kHz: 100 Hz up by 6
    CHECK(within(runSine(*eq, 100.0, -12.0f, 0.5), -12.0f, 0.3f));

}
void defaultStrip() {
    Stack stack(kRate, kBlock, 2);
    const auto slots = builtin::defaultStrip();
    CHECK(slots.size() == 10);
    CHECK(builtin::buildStrip(stack, slots) == LoadError::None);
    CHECK(stack.size() == 10);
    CHECK(std::string(stack.at(0).id()) == "dev.faider.trim" && !stack.at(0).bypassed);
    for (size_t i = 1; i < stack.size(); ++i) CHECK(stack.at(i).bypassed);
    CHECK(std::string(stack.at(9).id()) == "dev.faider.limiter");
    CHECK(stack.latencyFrames() == 0);
    stack.setBypassed(1, false);  // drive
    stack.setBypassed(3, false);  // noise reduction (neural at 48 kHz)
    CHECK(stack.latencyFrames() == 23 + 1440);

    // Every section in, loud noise: the limiter at the end holds the ceiling (-1 dB).
    for (size_t i = 0; i < stack.size(); ++i) stack.setBypassed(i, false);
    Buffer b(2, kBlock);
    Noise noise;
    float most = 0.0f;
    bool finite = true;
    for (int block = 0; block < 200; ++block) {
        for (auto& ch : b.data)
            for (float& v : ch) v = noise.next(1.0f);
        stack.process(b.channels(), kBlock);
        for (auto& ch : b.data)
            for (float v : ch) {
                finite = finite && std::isfinite(v);
                most = std::max(most, std::fabs(v));
            }
    }
    CHECK(finite);
    CHECK(most <= toGain(-1.0f) * 1.0001f);
}

// Single-bin DFT magnitude (Goertzel) of x at hz, as a peak level.
float bin(const std::vector<float>& x, double hz) {
    const double w = kTwoPi * hz / kRate, k = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (float v : x) {
        const double s = v + k * s1 - s2;
        s2 = s1;
        s1 = s;
    }
    const double power = s1 * s1 + s2 * s2 - k * s1 * s2;
    return static_cast<float>(2.0 * std::sqrt(std::max(0.0, power)) / static_cast<double>(x.size()));
}

void drive() {
    // Latency: an impulse comes out 23 samples later (clean at 0 dB of drive).
    auto clean = make(builtin::drive());
    CHECK(clean->latencyFrames() == 23);
    Buffer b(2, kBlock);
    b.data[0][0] = 1.0f;
    clean->process(b.channels(), 2, kBlock);
    uint32_t at = 0;
    for (uint32_t i = 0; i < kBlock; ++i)
        if (std::fabs(b.data[0][i]) > std::fabs(b.data[0][at])) at = i;
    CHECK(at == 23);
    CHECK(b.data[0][at] > 0.9f);
    CHECK(within(runSine(*make(builtin::drive()), 1000.0, -6.0f, 0.3), -6.0f, 0.05f));  // passband flat

    // Level-matched: quiet sound passes level however hard it's driven.
    auto quiet = make(builtin::drive());
    set(*quiet, "Drive", 18.0f);
    CHECK(within(runSine(*quiet, 1000.0, -40.0f, 0.5), -40.0f, 0.3f));

    // Driven 10 kHz: its third harmonic (30 kHz) would fold back to 18 kHz at 48 kHz. At twice the
    // rate it's filtered out instead. (The same curve run at 48 kHz shows the fold, so the check
    // can tell.)
    auto hot = make(builtin::drive(), 1);
    set(*hot, "Drive", 6.0f);
    std::vector<float> out, naive;
    Buffer s(1, kBlock);
    const float g = toGain(6.0f), bias = 0.03f, t0 = std::tanh(g * bias), slope = 1.0f - t0 * t0;
    for (int block = 0; block < 40; ++block) {
        for (uint32_t i = 0; i < kBlock; ++i)
            s.data[0][i] = 0.5f * static_cast<float>(std::sin(kTwoPi * 10000.0 * (block * kBlock + i) / kRate));
        if (block >= 8)
            for (float v : s.data[0]) naive.push_back((std::tanh(g * (v + bias)) - t0) / (g * slope));
        hot->process(s.channels(), 1, kBlock);
        if (block >= 8) out.insert(out.end(), s.data[0].begin(), s.data[0].end());
    }
    const float fundamental = toDb(bin(out, 10000.0));
    CHECK(fundamental > -10.0f);
    CHECK(toDb(bin(naive, 18000.0)) > toDb(bin(naive, 10000.0)) - 40.0f);
    CHECK(toDb(bin(out, 18000.0)) < fundamental - 60.0f);

    auto bent = make(builtin::drive(), 1);
    set(*bent, "Drive", 24.0f);
    std::vector<float> low;
    for (int block = 0; block < 40; ++block) {
        for (uint32_t i = 0; i < kBlock; ++i)
            s.data[0][i] = 0.5f * static_cast<float>(std::sin(kTwoPi * 1000.0 * (block * kBlock + i) / kRate));
        bent->process(s.channels(), 1, kBlock);
        if (block >= 8) low.insert(low.end(), s.data[0].begin(), s.data[0].end());
    }
    CHECK(toDb(bin(low, 3000.0)) > toDb(bin(low, 1000.0)) - 30.0f);  // a strong third harmonic
}

void denoise() {
    // Steady noise is pulled down by both kinds; the reported latency follows the kind running.
    auto noiseOut = [](Modifier& m, double seconds) {
        Noise noise;
        Buffer b(2, kBlock);
        double in = 0.0, out = 0.0;
        const auto blocks = static_cast<int>(seconds * kRate / kBlock);
        for (int block = 0; block < blocks; ++block) {
            for (uint32_t i = 0; i < kBlock; ++i) b.data[0][i] = b.data[1][i] = noise.next(0.03f);
            if (block >= blocks / 2)
                for (float v : b.data[0]) in += v * v;
            m.process(b.channels(), 2, kBlock);
            if (block >= blocks / 2)
                for (float v : b.data[0]) out += v * v;
        }
        return 10.0f * static_cast<float>(std::log10(out / in));
    };

    auto neural = make(builtin::denoise());
    CHECK(neural->latencyFrames() == 1440);
    const float neuralDb = noiseOut(*neural, 4.0);
    CHECK(neuralDb < -10.0f);
    const float voice = get(*neural, "Voice");
    CHECK(voice >= 0.0f && voice <= 1.0f);

    auto spectral = make(builtin::denoise());
    set(*spectral, "Type", 1.0f);
    CHECK(spectral->latencyFrames() == 512);
    CHECK(noiseOut(*spectral, 6.0) < -6.0f);
    CHECK(get(*spectral, "Voice") == -1.0f);

    // A tone well above a learnt noise floor comes through.
    auto tone = make(builtin::denoise());
    set(*tone, "Type", 1.0f);
    runSine(*tone, 1000.0, -70.0f, 3.0);
    CHECK(within(runSine(*tone, 1000.0, -10.0f, 0.5, 0.2), -10.0f, 1.0f));

    // NEURAL is 48 kHz only: elsewhere the spectral reducer runs.
    auto at44 = Modifier::create(builtin::denoise(), 44100.0, kBlock, 2);
    CHECK(at44 && at44->latencyFrames() == 512);
}

void presets() {
    for (auto p : {builtin::Preset::Broadcast, builtin::Preset::Calls, builtin::Preset::Clean}) {
        Stack stack(kRate, kBlock, 2);
        CHECK(builtin::buildStrip(stack, builtin::presetStrip(p)) == LoadError::None);
        CHECK(stack.size() == 10);
    }
    Stack broadcast(kRate, kBlock, 2);
    builtin::buildStrip(broadcast, builtin::presetStrip(builtin::Preset::Broadcast));
    CHECK(!broadcast.at(4).bypassed);                         // gate in
    CHECK(broadcast.at(5).param(1) == 4.0f);                 // compressor ratio
    CHECK(broadcast.at(6).param(4) == 3500.0f);              // EQ mid frequency
    Stack clean(kRate, kBlock, 2);
    builtin::buildStrip(clean, builtin::presetStrip(builtin::Preset::Clean));
    CHECK(clean.at(4).bypassed);                             // gate out
    CHECK(clean.at(2).param(1) == 70.0f);                    // HPF frequency
    CHECK(std::string(builtin::toString(builtin::Preset::Calls)) == "CALLS");

    // All or nothing: a bad setting leaves the stack as it was.
    Stack stack(kRate, kBlock, 2);
    stack.insert(0, faider_builtin_gain());
    auto slots = builtin::presetStrip(builtin::Preset::Calls);
    slots[7].settings.push_back({"No such knob", 1.0f});
    CHECK(builtin::buildStrip(stack, slots) == LoadError::BadParams);
    CHECK(stack.size() == 1);
    slots = builtin::presetStrip(builtin::Preset::Calls);
    slots[5].settings.push_back({"Ratio", 50.0f});  // out of range
    CHECK(builtin::buildStrip(stack, slots) == LoadError::BadParams);
    CHECK(stack.size() == 1);
}

void meters() {
    Stack stack(kRate, kBlock, 2);
    stack.insert(0, faider_builtin_gain());
    stack.insert(1, faider_builtin_gain());
    stack.at(0).setParam(0, 6.0206f);  // x2
    stack.setBypassed(1, true);
    Buffer b(2, kBlock);
    for (auto& ch : b.data) std::fill(ch.begin(), ch.end(), 0.25f);
    stack.process(b.channels(), kBlock);
    CHECK(within(stack.inputLevel(), 0.25f, 1e-4f));
    CHECK(within(stack.at(0).level(), 0.5f, 1e-4f));
    CHECK(within(stack.at(1).level(), 0.5f, 1e-4f));  // bypassed: the point before it

    std::vector<float> scope(Stack::kScopeSize);
    stack.copyScope(scope.data());
    CHECK(within(scope.back(), 0.5f, 1e-4f));
    CHECK(scope.front() == 0.0f);  // older than anything played

    // A second of silence: the meters fall about 26 dB.
    for (int block = 0; block < 94; ++block) {  // 94 x 512 = 1.003 s
        for (auto& ch : b.data) std::fill(ch.begin(), ch.end(), 0.0f);
        stack.process(b.channels(), kBlock);
    }
    CHECK(within(toDb(stack.at(0).level()), toDb(0.5f) - 26.0f, 0.5f));
}

}  // namespace

int main() {
    everyBuiltinLoadsAndBehaves();
    hostKeepsParameterRules();
    trim();
    filters();
    gate();
    compressor();
    eq();
    deEsser();
    autoLevel();
    limiter();
    moreControls();
    busCompressor();
    defaultStrip();
    width();
    headphone();
    drive();
    denoise();
    echoCancel();
    presets();
    meters();
    return finish("StripTest");
}
