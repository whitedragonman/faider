// Headphone EQ: a preamp and ten bands (off, bell, low shelf or high shelf), as AutoEq's
// ParametricEQ.txt gives them for a pair of headphones (filled in by the "headphoneEq" command).

#include "Builtin.h"
#include "Dsp.h"
#include "faider/modifiers/Builtins.h"

#include <cmath>

namespace faider::builtin {
namespace {

using namespace faider::dsp;

class HeadphoneEq : public Section<41> {
public:
    enum : uint32_t { Preamp,
                      Band1Type, Band1Freq, Band1Gain, Band1Q,
                      Band2Type, Band2Freq, Band2Gain, Band2Q,
                      Band3Type, Band3Freq, Band3Gain, Band3Q,
                      Band4Type, Band4Freq, Band4Gain, Band4Q,
                      Band5Type, Band5Freq, Band5Gain, Band5Q,
                      Band6Type, Band6Freq, Band6Gain, Band6Q,
                      Band7Type, Band7Freq, Band7Gain, Band7Q,
                      Band8Type, Band8Freq, Band8Gain, Band8Q,
                      Band9Type, Band9Freq, Band9Gain, Band9Q,
                      Band10Type, Band10Freq, Band10Gain, Band10Q };
    static constexpr uint32_t kBands = 10;
    static constexpr const char* kId = "dev.faider.headphone";
    static constexpr const char* kName = "Headphone EQ";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 41> kParams{{
        param(Preamp, "Preamp", "dB", -30.0f, 0.0f, 0.0f),
        choice(Band1Type, "Band 1 type", 3.0f, 0.0f),
        param(Band1Freq, "Band 1 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band1Gain, "Band 1", "dB", -20.0f, 20.0f, 0.0f),
        param(Band1Q, "Band 1 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band2Type, "Band 2 type", 3.0f, 0.0f),
        param(Band2Freq, "Band 2 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band2Gain, "Band 2", "dB", -20.0f, 20.0f, 0.0f),
        param(Band2Q, "Band 2 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band3Type, "Band 3 type", 3.0f, 0.0f),
        param(Band3Freq, "Band 3 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band3Gain, "Band 3", "dB", -20.0f, 20.0f, 0.0f),
        param(Band3Q, "Band 3 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band4Type, "Band 4 type", 3.0f, 0.0f),
        param(Band4Freq, "Band 4 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band4Gain, "Band 4", "dB", -20.0f, 20.0f, 0.0f),
        param(Band4Q, "Band 4 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band5Type, "Band 5 type", 3.0f, 0.0f),
        param(Band5Freq, "Band 5 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band5Gain, "Band 5", "dB", -20.0f, 20.0f, 0.0f),
        param(Band5Q, "Band 5 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band6Type, "Band 6 type", 3.0f, 0.0f),
        param(Band6Freq, "Band 6 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band6Gain, "Band 6", "dB", -20.0f, 20.0f, 0.0f),
        param(Band6Q, "Band 6 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band7Type, "Band 7 type", 3.0f, 0.0f),
        param(Band7Freq, "Band 7 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band7Gain, "Band 7", "dB", -20.0f, 20.0f, 0.0f),
        param(Band7Q, "Band 7 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band8Type, "Band 8 type", 3.0f, 0.0f),
        param(Band8Freq, "Band 8 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band8Gain, "Band 8", "dB", -20.0f, 20.0f, 0.0f),
        param(Band8Q, "Band 8 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band9Type, "Band 9 type", 3.0f, 0.0f),
        param(Band9Freq, "Band 9 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band9Gain, "Band 9", "dB", -20.0f, 20.0f, 0.0f),
        param(Band9Q, "Band 9 Q", "", 0.1f, 10.0f, 0.7f),
        choice(Band10Type, "Band 10 type", 3.0f, 0.0f),
        param(Band10Freq, "Band 10 frequency", "Hz", 20.0f, 20000.0f, 1000.0f),
        param(Band10Gain, "Band 10", "dB", -20.0f, 20.0f, 0.0f),
        param(Band10Q, "Band 10 Q", "", 0.1f, 10.0f, 0.7f),
    }};
    static const char* choiceText(uint32_t id, int v) {
        if (id == Preamp || (id - 1) % 4 != 0) return nullptr;
        return v == 0 ? "Off" : v == 1 ? "Bell" : v == 2 ? "Low shelf" : v == 3 ? "High shelf" : nullptr;
    }

    HeadphoneEq(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() {
        for (auto& bank : filters_)
            for (auto& f : bank) f.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        if (takeChanged()) update();
        const float pre = dbToGain(value(Preamp));
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < frames; ++i) {
                float x = ch[c][i] * pre;
                for (uint32_t b = 0; b < kBands; ++b)
                    if (on_[b]) x = filters_[b][c].process(x);
                ch[c][i] = x;
            }
    }

private:
    void update() {
        const double top = rate_ * 0.45;
        for (uint32_t b = 0; b < kBands; ++b) {
            const uint32_t at = 1 + 4 * b;
            const int type = static_cast<int>(value(at) + 0.5f);
            const double hz = std::min<double>(value(at + 1), top), gain = value(at + 2), q = value(at + 3);
            on_[b] = type != 0 && gain != 0.0;
            if (!on_[b]) continue;
            const auto k = type == 1 ? design::peak(rate_, hz, q, gain) : type == 2 ? design::lowShelf(rate_, hz, q, gain)
                                                                                    : design::highShelf(rate_, hz, q, gain);
            for (auto& f : filters_[b]) f.set(k);
        }
    }

    double rate_;
    std::array<bool, kBands> on_{};
    std::array<std::array<Biquad, kMaxChannels>, kBands> filters_;
};

}  // namespace

const faider_modifier_descriptor* headphoneEq() { return describe<HeadphoneEq>(); }

}  // namespace faider::builtin