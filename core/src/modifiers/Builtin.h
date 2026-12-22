#pragma once

// The framework for Faider's own modifiers: a C++ class becomes a faider_modifier_descriptor.
//
// A built-in T derives from Section<N> and has:
//   static constexpr const char* kId, kName;
//   static constexpr std::array<faider_param_info, N> kParams;  // id == index, checked below
//   static constexpr bool kTakesKey;
//   T(double rate, uint32_t maxFrames, uint32_t channels);
//   void reset();
//   void process(float* const* channels, uint32_t numChannels, uint32_t numFrames);
// and may override latency() and setKey().

#include "Dsp.h"
#include "faider/Version.h"
#include "faider/modifier.h"
#include "faider/modifiers/Stack.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <new>

namespace faider::builtin {

using modifiers::kMaxChannels;

template <size_t N>
constexpr bool idsInOrder(const std::array<faider_param_info, N>& params) {
    for (size_t i = 0; i < N; ++i)
        if (params[i].id != i) return false;
    return true;
}

constexpr faider_param_info param(uint32_t id, const char* name, const char* unit, float lo, float hi, float def) {
    return {id, name, unit, lo, hi, def, 0};
}
constexpr faider_param_info toggle(uint32_t id, const char* name, bool def) {
    return {id, name, "", 0.0f, 1.0f, def ? 1.0f : 0.0f, FAIDER_PARAM_BOOLEAN};
}
constexpr faider_param_info choice(uint32_t id, const char* name, float last, float def) {
    return {id, name, "", 0.0f, last, def, FAIDER_PARAM_STEPPED};
}
constexpr faider_param_info reading(uint32_t id, const char* name, const char* unit, float lo, float hi, float def) {
    return {id, name, unit, lo, hi, def, FAIDER_PARAM_OUTPUT};
}

template <size_t N>
class Section {
public:
    // Values are read by the control thread (meters, the stack view) while the audio thread runs:
    // atomics, relaxed (one value at a time is all either side needs).
    explicit Section(const std::array<faider_param_info, N>& params) {
        for (size_t i = 0; i < N; ++i) values_[i].store(params[i].default_value, std::memory_order_relaxed);
    }
    float get(uint32_t id) const { return id < N ? values_[id].load(std::memory_order_relaxed) : 0.0f; }
    void set(uint32_t id, float value) {
        if (id < N) {
            values_[id].store(value, std::memory_order_relaxed);
            changed_.store(true, std::memory_order_release);
        }
    }
    uint32_t latency() const { return 0; }
    void setKey(const float* const*, uint32_t, uint32_t) {}

protected:
    float value(uint32_t id) const { return values_[id].load(std::memory_order_relaxed); }
    bool flag(uint32_t id) const { return value(id) >= 0.5f; }
    int step(uint32_t id) const { return static_cast<int>(value(id) + 0.5f); }
    void report(uint32_t id, float v) { values_[id].store(v, std::memory_order_relaxed); }
    // True once after any parameter changed (and the first time): recompute coefficients then.
    bool takeChanged() { return changed_.exchange(false, std::memory_order_acq_rel); }

private:
    std::array<std::atomic<float>, N> values_{};
    std::atomic<bool> changed_{true};
};

// The sidechain detector the gate and compressor share: an external key or the modifier's own
// sound, through a high- and low-pass (all the way out: off).
class Sidechain {
public:
    explicit Sidechain(double rate) : rate_(rate) {}

    void setKey(const float* const* key, uint32_t channels, uint32_t frames) {
        key_ = key;
        keyChannels_ = channels;
        keyFrames_ = frames;
    }
    // Once a block, before level().
    void configure(bool external, float hpHz, float lpHz) {
        external_ = external && key_ && keyChannels_ > 0;
        hpOn_ = hpHz > 21.0f;
        lpOn_ = lpHz < 19900.0f;
        if (hpHz != lastHp_ || lpHz != lastLp_) {
            for (auto& f : hp_) f.set(dsp::design::highPass(rate_, hpHz, 0.7071));
            for (auto& f : lp_) f.set(dsp::design::lowPass(rate_, lpHz, 0.7071));
            lastHp_ = hpHz;
            lastLp_ = lpHz;
        }
    }
    bool shaping() const { return external_ || hpOn_ || lpOn_; }
    // The key's peak at frame i across the channels; heard[c] keeps what the detector hears.
    float level(const float* x, uint32_t channels, uint32_t i, float* heard) {
        float most = 0.0f;
        for (uint32_t c = 0; c < channels; ++c) {
            float k = x[c];
            if (external_ && i < keyFrames_) k = key_[std::min(c, keyChannels_ - 1)][i];
            if (hpOn_) k = hp_[c].process(k);
            if (lpOn_) k = lp_[c].process(k);
            heard[c] = k;
            most = std::max(most, std::fabs(k));
        }
        return most;
    }
    void reset() {
        for (auto& f : hp_) f.reset();
        for (auto& f : lp_) f.reset();
    }

private:
    double rate_;
    const float* const* key_ = nullptr;
    uint32_t keyChannels_ = 0, keyFrames_ = 0;
    bool external_ = false, hpOn_ = false, lpOn_ = false;
    float lastHp_ = -1.0f, lastLp_ = -1.0f;
    std::array<dsp::Biquad, kMaxChannels> hp_, lp_;
};

template <class T>
struct Adapter {
    static void* create(const faider_modifier_descriptor*, double rate, uint32_t maxFrames, uint32_t channels) {
        try {
            return new T(rate, maxFrames, channels);
        } catch (...) {
            return nullptr;
        }
    }
    static void destroy(void* self) { delete static_cast<T*>(self); }
    static void reset(void* self) { static_cast<T*>(self)->reset(); }
    static void process(void* self, float* const* channels, uint32_t numChannels, uint32_t numFrames) {
        static_cast<T*>(self)->process(channels, numChannels, numFrames);
    }
    static uint32_t latency(const void* self) { return static_cast<const T*>(self)->latency(); }
    static uint32_t count(const void*) { return static_cast<uint32_t>(T::kParams.size()); }
    static int info(const void*, uint32_t index, faider_param_info* out) {
        if (index >= T::kParams.size() || !out) return 0;
        *out = T::kParams[index];
        return 1;
    }
    static float get(const void* self, uint32_t id) { return static_cast<const T*>(self)->get(id); }
    static void set(void* self, uint32_t id, float value) { static_cast<T*>(self)->set(id, value); }
    static void key(void* self, const float* const* k, uint32_t channels, uint32_t frames) {
        static_cast<T*>(self)->setKey(k, channels, frames);
    }
    // A choice's name, for the built-ins that have choices (T::choiceText(id, value)).
    static int text(const void*, uint32_t id, float value, char* out, uint32_t size) {
        if constexpr (requires { T::choiceText(0u, 0); }) {
            if (const char* t = T::choiceText(id, static_cast<int>(value + 0.5f))) {
                std::snprintf(out, size, "%s", t);
                return 1;
            }
        }
        return 0;
    }
};

template <class T>
const faider_modifier_descriptor* describe() {
    static_assert(idsInOrder(T::kParams), "parameter ids must equal their index");
    using A = Adapter<T>;
    static const faider_modifier_vtable vtable = {
        sizeof(faider_modifier_vtable), A::create, A::destroy, A::reset, A::process, A::latency,
        A::count, A::info, A::get, A::set, T::kTakesKey ? A::key : nullptr,
        nullptr, nullptr, A::text, nullptr, nullptr,
    };
    static const faider_modifier_descriptor descriptor = {
        FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor), T::kId, T::kName, "Faider", FAIDER_VERSION, &vtable, nullptr,
    };
    return &descriptor;
}

}  // namespace faider::builtin
