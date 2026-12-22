#pragma once

// A channel's modifier stack: modifiers (sdk/include/faider/modifier.h) run in order, each one
// removable, reorderable and bypassable. The console strip is just a default stack.
//
// A Stack's shape (insert, remove, move) is edited only while no block is running on it; the engine
// swaps whole stacks in (Engine::setStack) rather than reshaping one the audio thread is using, and
// queues parameter and bypass changes for the audio thread. latencyFrames() may be read from the
// control thread while the audio thread runs (the engine's refreshLatency does).

#include "faider/modifier.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <memory>
#include <string>
#include <vector>

namespace faider::modifiers {

inline constexpr uint32_t kMaxChannels = 8;

enum class LoadError : uint8_t {
    None,
    Null,
    ApiVersion,
    StructSize,
    MissingFunction,
    EmptyId,
    BadFormat,  // channel count or block size the host can't give
    CreateFailed,
    BadParams,  // a parameter table that contradicts itself (ids repeated, default out of range...)
};

const char* toString(LoadError error);
LoadError checkDescriptor(const faider_modifier_descriptor* descriptor);

class Modifier {
public:
    static std::unique_ptr<Modifier> create(const faider_modifier_descriptor* descriptor, double sampleRate,
                                            uint32_t maxFrames, uint32_t channels, LoadError* error = nullptr);
    ~Modifier();
    Modifier(const Modifier&) = delete;
    Modifier& operator=(const Modifier&) = delete;

    const char* id() const { return descriptor_->id; }
    const char* name() const { return descriptor_->name; }
    uint32_t latencyFrames() const { return vtable_->latency_frames(self_); }
    uint32_t paramCount() const { return vtable_->param_count(self_); }
    bool paramInfo(uint32_t index, faider_param_info& out) const;
    float param(uint32_t id) const { return vtable_->get_param(self_, id); }
    // Clamped to the parameter's range; a switch or choice is rounded. False for an unknown id, a
    // read-only (output) parameter, or a value that isn't a number.
    bool setParam(uint32_t id, float value);
    // The value setParam would set (control thread: it asks the parameter's info), or none.
    std::optional<float> checkParam(uint32_t id, float value) const;
    // A value already checked (audio thread: no info asked, so a plugin's param_info isn't called there).
    void setParamChecked(uint32_t id, float value) { vtable_->set_param(self_, id, value); }
    void reset() { vtable_->reset(self_); }
    bool takesKey() const { return vtable_->set_key != nullptr; }
    void process(float* const* channels, uint32_t numChannels, uint32_t numFrames,
                 const float* const* key = nullptr, uint32_t keyChannels = 0) {
        if (vtable_->set_key) vtable_->set_key(self_, key, key ? keyChannels : 0, key ? numFrames : 0);
        vtable_->process(self_, channels, numChannels, numFrames);
    }

    // Optional abilities (FAIDER_VTABLE_HAS): its own state, value text, its own editor. Control thread.
    bool hasState() const { return FAIDER_VTABLE_HAS(vtable_, save_state) && FAIDER_VTABLE_HAS(vtable_, load_state); }
    bool saveState(std::vector<uint8_t>& out) const;
    bool loadState(const uint8_t* data, size_t size);
    bool paramText(uint32_t id, float value, std::string& out) const;
    bool hasEditor() const { return FAIDER_VTABLE_HAS(vtable_, editor_open) && FAIDER_VTABLE_HAS(vtable_, editor_close); }
    bool openEditor(void* parent, uint32_t& width, uint32_t& height);
    void closeEditor();
    bool editorOpen() const { return editorOpen_; }
    void idle() {
        if (FAIDER_VTABLE_HAS(vtable_, idle)) vtable_->idle(self_);
    }

    // Written by whoever runs the stack (the engine's audio thread); readable from any thread.
    std::atomic<bool> bypassed{false};

    // Which section this is, to whoever built the stack (the controller): kept when the section is
    // carried into a rebuilt stack, so a plugin window can follow it. 0: none given.
    uint64_t tag = 0;

    // The peak (as gain) just after this modifier, falling about 26 dB a second. Written by the
    // audio thread (Stack::process), read from any thread.
    float level() const { return level_.load(std::memory_order_relaxed); }

private:
    friend class Stack;
    std::atomic<float> level_{0.0f};
    bool editorOpen_ = false;

    Modifier(const faider_modifier_descriptor* d, void* self) : descriptor_(d), vtable_(d->vtable), self_(self) {}
    bool paramsConsistent() const;

    const faider_modifier_descriptor* descriptor_;
    const faider_modifier_vtable* vtable_;
    void* self_;
};

class Stack {
public:
    Stack(double sampleRate, uint32_t maxFrames, uint32_t channels)
        : sampleRate_(sampleRate), maxFrames_(maxFrames), channels_(channels) {}

    LoadError insert(size_t position, const faider_modifier_descriptor* descriptor);
    bool remove(size_t position);
    bool move(size_t from, size_t to);
    bool setBypassed(size_t position, bool bypassed);

    size_t size() const { return modifiers_.size(); }
    uint32_t channels() const { return channels_; }
    double sampleRate() const { return sampleRate_; }
    uint32_t maxFrames() const { return maxFrames_; }
    Modifier& at(size_t position) { return *modifiers_.at(position); }
    const Modifier& at(size_t position) const { return *modifiers_.at(position); }

    // In place, in order, skipping bypassed modifiers. A block longer than maxFrames is split.
    // key: the sidechain (numFrames long, keyChannels channels) for the modifiers that take one.
    void process(float* const* channels, uint32_t numFrames, const float* const* key = nullptr,
                 uint32_t keyChannels = 0);
    // What the stack adds now (bypassed modifiers add nothing). Feeds the graph's SetLatency.
    uint32_t latencyFrames() const;

    // Meters: the peak (as gain) going in, falling about 26 dB a second; each modifier's own
    // level() is the point after it (a bypassed one reads as the point before). Any thread.
    float inputLevel() const { return inputLevel_.load(std::memory_order_relaxed); }

    // The last kScopeSize samples out (channels averaged), oldest first, for a spectrum on screen.
    // Any thread; a few torn samples at the seam while the audio thread writes don't show.
    static constexpr uint32_t kScopeSize = 2048;
    void copyScope(float* into) const;

private:
    void meter(std::atomic<float>& level, float* const* channels, uint32_t frames, float fall) const;

    double sampleRate_;
    uint32_t maxFrames_;
    uint32_t channels_;
    std::vector<std::unique_ptr<Modifier>> modifiers_;
    std::atomic<float> inputLevel_{0.0f};
    std::array<std::atomic<float>, kScopeSize> scope_{};
    std::atomic<uint32_t> scopePos_{0};
};

}  // namespace faider::modifiers
