// Width: a stereo pair's side (L - R) turned down or up against its middle (L + R). 0%: mono;
// 100%: as it is; 200%: twice as wide. On a mono strip it does nothing; with more than two channels,
// the first two are the pair. Moves are smoothed across a block, so they don't click.
// MONO BELOW: the lows under it to the middle (all the way down: off).

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

namespace faider::builtin {
namespace {

class Width : public Section<2> {
public:
    enum : uint32_t { Amount, MonoBelow };
    static constexpr const char* kId = "dev.faider.width";
    static constexpr const char* kName = "Width";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 2> kParams{{
        param(Amount, "Width", "%", 0.0f, 200.0f, 100.0f),
        param(MonoBelow, "Mono below", "Hz", 20.0f, 500.0f, 20.0f),
    }};

    Width(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}
    void reset() {
        now_ = value(Amount) / 100.0f;
        lows_.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const float target = value(Amount) / 100.0f;
        if (channels < 2 || frames == 0) {
            now_ = target;
            return;
        }
        if (takeChanged()) lows_.set(dsp::design::highPass(rate_, value(MonoBelow), 0.7071));
        const bool mono = value(MonoBelow) > 21.0f;
        const float step = (target - now_) / static_cast<float>(frames);
        for (uint32_t i = 0; i < frames; ++i) {
            now_ += step;
            const float mid = 0.5f * (ch[0][i] + ch[1][i]), apart = 0.5f * (ch[0][i] - ch[1][i]);
            const float side = (mono ? lows_.process(apart) : apart) * now_;
            ch[0][i] = mid + side;
            ch[1][i] = mid - side;
        }
        now_ = target;
    }

private:
    double rate_;
    dsp::Biquad lows_;  // (the side without its lows)
    float now_ = 1.0f;
};

}  // namespace

const faider_modifier_descriptor* width() { return describe<Width>(); }

}  // namespace faider::builtin
