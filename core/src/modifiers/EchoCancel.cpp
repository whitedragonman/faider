// Echo cancel: takes out of a microphone what Faider is playing to the speakers (the key: an output,
// or whatever feeds the speakers), so the far end of a call doesn't hear itself. WebRTC's echo
// canceller (AEC3, in its audio processing module), which finds the delay between the two by
// itself, on 10 ms frames: that is its latency here.

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

#pragma warning(push, 0)  // (WebRTC's headers: not held to this project's warnings)
#include "api/audio/audio_processing.h"
#pragma warning(pop)

#include <algorithm>
#include <cmath>
#include <vector>

namespace faider::builtin {
namespace {

class EchoCancel : public Section<2> {
public:
    static constexpr const char* kId = "dev.faider.aec";
    static constexpr const char* kName = "Echo cancel";
    static constexpr bool kTakesKey = true;
    enum : uint32_t { kRemoved, kDelay };
    static constexpr std::array<faider_param_info, 2> kParams = {
        reading(kRemoved, "Removed", "dB", 0.0f, 60.0f, 0.0f),   // echo return loss enhancement
        reading(kDelay, "Delay", "ms", 0.0f, 1000.0f, 0.0f),     // the echo's delay as found
    };

    EchoCancel(double rate, uint32_t, uint32_t channels)
        : Section(kParams), rate_(static_cast<int>(std::lround(rate))), channels_(channels), frame_(static_cast<uint32_t>(rate_ / 100)) {
        if (rate_ < 8000 || rate_ > 384000 || frame_ == 0) throw std::bad_alloc();
        for (uint32_t c = 0; c < channels_; ++c) {
            in_[c].assign(frame_, 0.0f);
            out_[c].assign(frame_, 0.0f);
            inPtr_[c] = in_[c].data();
            outPtr_[c] = out_[c].data();
        }
        for (uint32_t c = 0; c < kMaxChannels; ++c) {
            ref_[c].assign(frame_, 0.0f);
            refPtr_[c] = ref_[c].data();
        }
        webrtc::AudioProcessing::Config config;
        config.echo_canceller.enabled = true;
        config.echo_canceller.mobile_mode = false;
        apm_ = webrtc::AudioProcessingBuilder().SetConfig(config).Create();
        // Set up here for this strip's channels and a stereo key (the usual), so the first frames
        // on the audio thread don't make it allocate (a key of another width still reconfigures it once).
        if (apm_) {
            const webrtc::StreamConfig capture(rate_, channels_), render(rate_, std::min<uint32_t>(2, kMaxChannels));
            apm_->Initialize(webrtc::ProcessingConfig{{capture, capture, render, render}});
        }
    }

    uint32_t latency() const { return frame_; }

    void setKey(const float* const* key, uint32_t channels, uint32_t frames) {
        key_ = key;
        keyChannels_ = std::min(channels, kMaxChannels);
        keyFrames_ = frames;
    }

    void reset() {
        for (uint32_t c = 0; c < channels_; ++c) {
            std::fill(in_[c].begin(), in_[c].end(), 0.0f);
            std::fill(out_[c].begin(), out_[c].end(), 0.0f);
        }
        for (auto& r : ref_) std::fill(r.begin(), r.end(), 0.0f);
        pos_ = 0;  // (the canceller itself isn't reinitialised here, on the audio thread: it adapts)
    }

    void process(float* const* ch, uint32_t numChannels, uint32_t frames) {
        const uint32_t channels = std::min(numChannels, channels_);
        const bool keyed = key_ && keyChannels_ > 0;
        for (uint32_t i = 0; i < frames; ++i) {
            for (uint32_t c = 0; c < channels; ++c) {
                in_[c][pos_] = ch[c][i];
                ch[c][i] = out_[c][pos_];
            }
            if (keyed)
                for (uint32_t c = 0; c < keyChannels_; ++c) ref_[c][pos_] = i < keyFrames_ ? key_[c][i] : 0.0f;
            if (++pos_ == frame_) {
                pos_ = 0;
                runFrame(channels, keyed);
            }
        }
    }

private:
    void runFrame(uint32_t channels, bool keyed) {
        if (!apm_ || !keyed) {  // (nothing to cancel: the sound passes, as late as with)
            for (uint32_t c = 0; c < channels; ++c) std::copy(in_[c].begin(), in_[c].end(), out_[c].begin());
            return;
        }
        const webrtc::StreamConfig capture(rate_, channels), render(rate_, keyChannels_);
        apm_->ProcessReverseStream(refPtr_.data(), render, render, refPtr_.data());
        apm_->set_stream_delay_ms(0);  // (AEC3 finds it)
        if (apm_->ProcessStream(inPtr_.data(), capture, capture, outPtr_.data()) != 0)
            for (uint32_t c = 0; c < channels; ++c) std::copy(in_[c].begin(), in_[c].end(), out_[c].begin());
        if (++frames_ % 50 == 0) {  // (twice a second)
            const auto stats = apm_->GetStatistics();
            report(kRemoved, stats.echo_return_loss_enhancement ? std::clamp(static_cast<float>(*stats.echo_return_loss_enhancement), 0.0f, 60.0f) : 0.0f);
            report(kDelay, stats.delay_ms ? std::clamp(static_cast<float>(*stats.delay_ms), 0.0f, 1000.0f) : 0.0f);
        }
    }

    int rate_;
    uint32_t channels_, frame_, pos_ = 0, frames_ = 0;
    rtc::scoped_refptr<webrtc::AudioProcessing> apm_;
    std::array<std::vector<float>, kMaxChannels> in_, out_, ref_;
    std::array<float*, kMaxChannels> inPtr_{}, outPtr_{}, refPtr_{};
    const float* const* key_ = nullptr;
    uint32_t keyChannels_ = 0, keyFrames_ = 0;
};

}  // namespace

const faider_modifier_descriptor* echoCancel() { return describe<EchoCancel>(); }

}  // namespace faider::builtin
