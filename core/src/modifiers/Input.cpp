// Trim and Filters: the start of a strip.

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

#include <vector>

namespace faider::builtin {
namespace {

using namespace faider::dsp;

// TRIM (ramped across the block so turning it doesn't click), POLARITY, a DELAY (asked for, to line
// up with video, so not reported as latency), and on a stereo channel the stereo module's input:
// each side's polarity, M/S decoding and a mono source (STEREO, L, R, L+R).
class Trim : public Section<7> {
public:
    enum : uint32_t { Gain, Polarity, Delay, PolarityL, PolarityR, MsDecode, StereoSource };
    static constexpr const char* kId = "dev.faider.trim";
    static constexpr const char* kName = "Trim";
    static constexpr bool kTakesKey = false;
    static constexpr float kMaxDelayMs = 500.0f;
    static constexpr std::array<faider_param_info, 7> kParams{{
        param(Gain, "Trim", "dB", -24.0f, 24.0f, 0.0f),
        toggle(Polarity, "Polarity invert", false),
        param(Delay, "Delay", "ms", 0.0f, kMaxDelayMs, 0.0f),
        toggle(PolarityL, "Polarity left", false),
        toggle(PolarityR, "Polarity right", false),
        toggle(MsDecode, "M/S decode", false),
        choice(StereoSource, "Stereo source", 3.0f, 0.0f),
    }};
    static const char* choiceText(uint32_t id, int v) {
        static const char* sources[] = {"Stereo", "Left", "Right", "L+R"};
        return id == StereoSource && v >= 0 && v < 4 ? sources[v] : nullptr;
    }

    Trim(double rate, uint32_t, uint32_t channels)
        : Section(kParams), rate_(rate), length_(static_cast<uint32_t>(rate * kMaxDelayMs * 0.001) + 1),
          line_(static_cast<size_t>(channels) * length_, 0.0f) {}

    void reset() {
        std::fill(line_.begin(), line_.end(), 0.0f);
        pos_ = 0;
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const float to = dbToGain(value(Gain)) * (flag(Polarity) ? -1.0f : 1.0f);
        if (to != gain_ || to != 1.0f) {
            for (uint32_t c = 0; c < channels; ++c)
                for (uint32_t i = 0; i < frames; ++i)
                    ch[c][i] *= gain_ + (to - gain_) * static_cast<float>(i) / static_cast<float>(frames);
            gain_ = to;
        }

        if (channels == 2) {
            const bool flipL = flag(PolarityL), flipR = flag(PolarityR), ms = flag(MsDecode);
            const int source = step(StereoSource);
            if (flipL || flipR || ms || source != 0)
                for (uint32_t i = 0; i < frames; ++i) {
                    float a = flipL ? -ch[0][i] : ch[0][i], b = flipR ? -ch[1][i] : ch[1][i];
                    if (ms) {
                        const float m = a, s = b;
                        a = (m + s) * 0.7071f;
                        b = (m - s) * 0.7071f;
                    }
                    if (source == 1) b = a;
                    else if (source == 2) a = b;
                    else if (source == 3) a = b = 0.5f * (a + b);
                    ch[0][i] = a;
                    ch[1][i] = b;
                }
        }

        // The line is kept filled at 0 delay too, so turning DELAY up never plays old sound.
        const uint32_t delay = std::min(length_ - 1, static_cast<uint32_t>(value(Delay) * 0.001 * rate_));
        for (uint32_t i = 0; i < frames; ++i) {
            const uint32_t read = (pos_ + length_ - delay) % length_;
            for (uint32_t c = 0; c < channels; ++c) {
                float* line = line_.data() + static_cast<size_t>(c) * length_;
                line[pos_] = ch[c][i];
                ch[c][i] = line[read];
            }
            pos_ = (pos_ + 1) % length_;
        }
    }

private:
    double rate_;
    uint32_t length_;
    std::vector<float> line_;
    uint32_t pos_ = 0;
    float gain_ = 1.0f;
};

// HPF (12 dB/oct, 24 with STEEP, CLASSIC: 18 as a British console's) and LPF (the same, 12 or 24).
class Filters : public Section<7> {
public:
    enum : uint32_t { HpfOn, Hpf, HpfSteep, Classic, LpfOn, Lpf, LpfSteep };
    static constexpr const char* kId = "dev.faider.filters";
    static constexpr const char* kName = "Filters";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 7> kParams{{
        toggle(HpfOn, "HPF", true),
        param(Hpf, "HPF frequency", "Hz", 20.0f, 350.0f, 80.0f),
        toggle(HpfSteep, "HPF 24 dB/oct", false),
        toggle(Classic, "Classic curve", false),
        toggle(LpfOn, "LPF", false),
        param(Lpf, "LPF frequency", "Hz", 1000.0f, 20000.0f, 20000.0f),
        toggle(LpfSteep, "LPF 24 dB/oct", false),
    }};

    Filters(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() {
        for (auto* bank : {&hp1_, &hp2_, &lp_, &lp2_})
            for (auto& f : *bank) f.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        if (takeChanged()) update();
        const bool hpf = flag(HpfOn), lpf = flag(LpfOn);
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < frames; ++i) {
                float x = ch[c][i];
                if (hpf) {
                    x = hp1_[c].process(x);
                    if (second_) x = hp2_[c].process(x);
                }
                if (lpf) {
                    x = lp_[c].process(x);
                    if (steepLow_) x = lp2_[c].process(x);
                }
                ch[c][i] = x;
            }
    }

private:
    void update() {
        const double hz = value(Hpf);
        const bool classic = flag(Classic);
        const bool second = classic || flag(HpfSteep);
        if (classic) {
            for (auto& f : hp1_) f.set(design::highPass(rate_, hz, 1.0));
            for (auto& f : hp2_) f.set(design::highPass1(rate_, hz));
        } else {
            for (auto& f : hp1_) f.set(design::highPass(rate_, hz, second ? 0.5412 : 0.7071));
            for (auto& f : hp2_) f.set(design::highPass(rate_, hz, 1.3066));
        }
        if (second && !second_)
            for (auto& f : hp2_) f.reset();
        second_ = second;
        const bool steepLow = flag(LpfSteep);
        const double top = std::min<double>(value(Lpf), rate_ * 0.45);
        for (auto& f : lp_) f.set(design::lowPass(rate_, top, steepLow ? 0.5412 : 0.7071));
        for (auto& f : lp2_) f.set(design::lowPass(rate_, top, 1.3066));
        if (steepLow && !steepLow_)
            for (auto& f : lp2_) f.reset();
        steepLow_ = steepLow;
    }

    double rate_;
    bool second_ = false, steepLow_ = false;
    std::array<Biquad, kMaxChannels> hp1_, hp2_, lp_, lp2_;
};

// A 2x halfband interpolator / decimator pair: linear-phase FIR (windowed sinc, Blackman), so the
// latency is fixed and whole: kTaps - 1 samples at the high rate, (kTaps - 1) / 2 at the base rate.
class Oversampler {
public:
    static constexpr uint32_t kTaps = 47;
    static constexpr uint32_t kLatency = (kTaps - 1) / 2;

    Oversampler() {
        const double centre = (kTaps - 1) / 2.0;
        double sum = 0.0;
        for (uint32_t n = 0; n < kTaps; ++n) {
            const double x = (n - centre) / 2.0;
            const double sinc = x == 0.0 ? 1.0 : std::sin(kPi * x) / (kPi * x);
            const double w = 0.42 - 0.5 * std::cos(2.0 * kPi * n / (kTaps - 1)) + 0.08 * std::cos(4.0 * kPi * n / (kTaps - 1));
            coeffs_[n] = 0.5 * sinc * w;
            sum += coeffs_[n];
        }
        for (double& c : coeffs_) c /= sum;  // unity at DC
    }

    struct Line {
        std::array<double, 2 * kTaps> history{};
        uint32_t pos = 0;
        void push(double v) {
            pos = (pos + 1) % kTaps;
            history[pos] = history[pos + kTaps] = v;
        }
        void clear() { history.fill(0.0); }
    };

    // One base-rate sample up to two high-rate samples.
    void up(Line& line, float x, float& a, float& b) const {
        line.push(2.0 * x);
        a = static_cast<float>(convolve(line));
        line.push(0.0);
        b = static_cast<float>(convolve(line));
    }
    // Two high-rate samples down to one base-rate sample (taken at the first, so the pair's delay
    // is a whole number of base-rate samples).
    float down(Line& line, float a, float b) const {
        line.push(a);
        const double y = convolve(line);
        line.push(b);
        return static_cast<float>(y);
    }

private:
    double convolve(const Line& line) const {
        double sum = 0.0;
        for (uint32_t k = 0; k < kTaps; ++k) sum += coeffs_[k] * line.history[line.pos + kTaps - k];
        return sum;
    }

    std::array<double, kTaps> coeffs_{};
};

// DRIVE: a transformer-style preamp saturation, level-matched (quiet sound passes level, loud sound
// bends), with a small offset for the even harmonics a transformer adds. Run at twice the rate so
// its harmonics don't fold back, then a DC blocker (the offset). At 0 the sound passes clean,
// through the same filters, so the latency doesn't change. MIX: how much of
// it; OUTPUT: gain after it.
class Drive : public Section<3> {
public:
    enum : uint32_t { Amount, Mix, Output };
    static constexpr const char* kId = "dev.faider.drive";
    static constexpr const char* kName = "Drive";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 3> kParams{{
        param(Amount, "Drive", "dB", 0.0f, 24.0f, 0.0f),
        param(Mix, "Mix", "%", 0.0f, 100.0f, 100.0f),
        param(Output, "Output", "dB", -24.0f, 12.0f, 0.0f),
    }};
    static constexpr float kBias = 0.03f;

    static float saturate(float x, float g) {
        const float t0 = std::tanh(g * kBias), slope = 1.0f - t0 * t0;
        return (std::tanh(g * (x + kBias)) - t0) / (g * slope);
    }

    Drive(double rate, uint32_t, uint32_t)
        : Section(kParams), dcCoeff_(static_cast<float>(std::exp(-2.0 * kPi * 5.0 / rate))) {}

    uint32_t latency() const { return Oversampler::kLatency; }

    void reset() {
        for (auto& l : upLines_) l.clear();
        for (auto& l : downLines_) l.clear();
        dcIn_.fill(0.0f);
        dcOut_.fill(0.0f);
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const bool driving = value(Amount) > 0.05f;
        if (driving != driving_) {
            dcIn_.fill(0.0f);
            dcOut_.fill(0.0f);
            driving_ = driving;
        }
        const float g = dbToGain(value(Amount)), mix = value(Mix) * 0.01f;
        const float to = dbToGain(value(Output)), step = (to - out_) / static_cast<float>(std::max(1u, frames));
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < frames; ++i) {
                float a, b;
                os_.up(upLines_[c], ch[c][i], a, b);
                if (driving) {
                    a += (saturate(a, g) - a) * mix;
                    b += (saturate(b, g) - b) * mix;
                }
                float y = os_.down(downLines_[c], a, b);
                if (driving) {
                    const float out = y - dcIn_[c] + dcCoeff_ * dcOut_[c];
                    dcIn_[c] = y;
                    dcOut_[c] = out;
                    y = out;
                }
                ch[c][i] = y * (out_ + step * static_cast<float>(i + 1));
            }
        out_ = to;
    }

private:
    Oversampler os_;
    std::array<Oversampler::Line, kMaxChannels> upLines_, downLines_;
    std::array<float, kMaxChannels> dcIn_{}, dcOut_{};
    float dcCoeff_;
    float out_ = 1.0f;
    bool driving_ = false;
};

}  // namespace

const faider_modifier_descriptor* drive() { return describe<Drive>(); }
const faider_modifier_descriptor* trim() { return describe<Trim>(); }
const faider_modifier_descriptor* filters() { return describe<Filters>(); }

}  // namespace faider::builtin
