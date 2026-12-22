#include "faider/modifiers/Stack.h"

#include "Dsp.h"

#include <algorithm>
#include <cmath>

namespace faider::modifiers {

const char* toString(LoadError error) {
    switch (error) {
        case LoadError::None: return "loaded";
        case LoadError::Null: return "no descriptor";
        case LoadError::ApiVersion: return "made for another version of the modifier API";
        case LoadError::StructSize: return "descriptor or table is too small";
        case LoadError::MissingFunction: return "a required function is missing";
        case LoadError::EmptyId: return "the modifier has no id";
        case LoadError::BadFormat: return "channel count or block size not supported";
        case LoadError::CreateFailed: return "the modifier failed to start";
        case LoadError::BadParams: return "the modifier's parameter list is inconsistent";
    }
    return "?";
}

LoadError checkDescriptor(const faider_modifier_descriptor* d) {
    if (!d) return LoadError::Null;
    if (d->api_version != FAIDER_MODIFIER_API_VERSION) return LoadError::ApiVersion;
    if (d->struct_size < sizeof(faider_modifier_descriptor)) return LoadError::StructSize;
    if (!d->id || !*d->id) return LoadError::EmptyId;
    const faider_modifier_vtable* v = d->vtable;
    if (!v) return LoadError::MissingFunction;
    if (v->struct_size < FAIDER_VTABLE_MIN_SIZE) return LoadError::StructSize;
    if (!v->create || !v->destroy || !v->reset || !v->process || !v->latency_frames || !v->param_count ||
        !v->param_info || !v->get_param || !v->set_param)
        return LoadError::MissingFunction;
    return LoadError::None;
}

std::unique_ptr<Modifier> Modifier::create(const faider_modifier_descriptor* d, double sampleRate,
                                           uint32_t maxFrames, uint32_t channels, LoadError* error) {
    auto fail = [error](LoadError e) {
        if (error) *error = e;
        return std::unique_ptr<Modifier>{};
    };
    if (LoadError e = checkDescriptor(d); e != LoadError::None) return fail(e);
    if (channels < 1 || channels > kMaxChannels || maxFrames == 0 || !(sampleRate > 0.0))
        return fail(LoadError::BadFormat);
    void* self = d->vtable->create(d, sampleRate, maxFrames, channels);
    if (!self) return fail(LoadError::CreateFailed);
    auto modifier = std::unique_ptr<Modifier>(new Modifier(d, self));
    if (!modifier->paramsConsistent()) return fail(LoadError::BadParams);
    if (error) *error = LoadError::None;
    return modifier;
}

bool Modifier::paramsConsistent() const {
    const uint32_t count = paramCount();
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < count; ++i) {
        faider_param_info info{};
        if (!paramInfo(i, info) || !info.name || !info.unit) return false;
        if (std::find(ids.begin(), ids.end(), info.id) != ids.end()) return false;
        ids.push_back(info.id);
        if (!(info.min_value <= info.max_value)) return false;
        if (!(info.default_value >= info.min_value && info.default_value <= info.max_value)) return false;
        if ((info.flags & FAIDER_PARAM_BOOLEAN) && (info.min_value != 0.0f || info.max_value != 1.0f)) return false;
    }
    return true;
}

Modifier::~Modifier() {
    closeEditor();
    vtable_->destroy(self_);
}

bool Modifier::saveState(std::vector<uint8_t>& out) const {
    out.clear();
    if (!hasState()) return false;
    auto write = [](void* ctx, const void* data, uint32_t size) {
        auto* v = static_cast<std::vector<uint8_t>*>(ctx);
        const auto* b = static_cast<const uint8_t*>(data);
        if (b && size) v->insert(v->end(), b, b + size);
    };
    return vtable_->save_state(self_, write, &out) != 0;
}

bool Modifier::loadState(const uint8_t* data, size_t size) {
    if (!hasState() || size > 0xFFFFFFFFu) return false;
    return vtable_->load_state(self_, data, static_cast<uint32_t>(size)) != 0;
}

bool Modifier::paramText(uint32_t id, float value, std::string& out) const {
    if (!FAIDER_VTABLE_HAS(vtable_, param_text)) return false;
    char text[128] = {};
    if (!vtable_->param_text(self_, id, value, text, sizeof text)) return false;
    text[sizeof text - 1] = 0;
    out = text;
    return true;
}

bool Modifier::openEditor(void* parent, uint32_t& width, uint32_t& height) {
    if (!hasEditor() || editorOpen_) return editorOpen_;
    width = height = 0;
    editorOpen_ = vtable_->editor_open(self_, parent, &width, &height) != 0;
    return editorOpen_;
}

void Modifier::closeEditor() {
    if (!editorOpen_) return;
    vtable_->editor_close(self_);
    editorOpen_ = false;
}

bool Modifier::paramInfo(uint32_t index, faider_param_info& out) const {
    return vtable_->param_info(self_, index, &out) != 0;
}

std::optional<float> Modifier::checkParam(uint32_t id, float value) const {
    if (std::isnan(value)) return std::nullopt;
    const uint32_t count = paramCount();
    for (uint32_t i = 0; i < count; ++i) {
        faider_param_info info{};
        if (!paramInfo(i, info) || info.id != id) continue;
        if (info.flags & FAIDER_PARAM_OUTPUT) return std::nullopt;
        float v = std::clamp(value, info.min_value, info.max_value);
        if (info.flags & FAIDER_PARAM_BOOLEAN) v = v >= 0.5f ? 1.0f : 0.0f;
        else if (info.flags & FAIDER_PARAM_STEPPED) v = std::round(v);
        return v;
    }
    return std::nullopt;
}

bool Modifier::setParam(uint32_t id, float value) {
    const auto v = checkParam(id, value);
    if (v) vtable_->set_param(self_, id, *v);
    return v.has_value();
}

LoadError Stack::insert(size_t position, const faider_modifier_descriptor* descriptor) {
    if (position > modifiers_.size()) position = modifiers_.size();
    LoadError error = LoadError::None;
    auto modifier = Modifier::create(descriptor, sampleRate_, maxFrames_, channels_, &error);
    if (!modifier) return error;
    modifiers_.insert(modifiers_.begin() + static_cast<std::ptrdiff_t>(position), std::move(modifier));
    return LoadError::None;
}

bool Stack::remove(size_t position) {
    if (position >= modifiers_.size()) return false;
    modifiers_.erase(modifiers_.begin() + static_cast<std::ptrdiff_t>(position));
    return true;
}

bool Stack::move(size_t from, size_t to) {
    if (from >= modifiers_.size() || to >= modifiers_.size()) return false;
    auto moving = std::move(modifiers_[from]);
    modifiers_.erase(modifiers_.begin() + static_cast<std::ptrdiff_t>(from));
    modifiers_.insert(modifiers_.begin() + static_cast<std::ptrdiff_t>(to), std::move(moving));
    return true;
}

bool Stack::setBypassed(size_t position, bool bypassed) {
    if (position >= modifiers_.size()) return false;
    modifiers_[position]->bypassed = bypassed;
    return true;
}

void Stack::meter(std::atomic<float>& level, float* const* channels, uint32_t frames, float fall) const {
    float peak = 0.0f;
    for (uint32_t c = 0; c < channels_; ++c)
        for (uint32_t i = 0; i < frames; ++i) peak = std::max(peak, std::fabs(channels[c][i]));
    level.store(std::max(peak, level.load(std::memory_order_relaxed) * fall), std::memory_order_relaxed);
}

void Stack::process(float* const* channels, uint32_t numFrames, const float* const* key, uint32_t keyChannels) {
    float* chunk[kMaxChannels]{};
    const float* keyChunk[kMaxChannels]{};
    keyChannels = key ? std::min(keyChannels, kMaxChannels) : 0;
    for (uint32_t offset = 0; offset < numFrames; offset += maxFrames_) {
        const uint32_t frames = std::min(maxFrames_, numFrames - offset);
        const float fall = dsp::dbToGain(-26.0f * static_cast<float>(frames / sampleRate_));
        for (uint32_t c = 0; c < channels_; ++c) chunk[c] = channels[c] + offset;
        for (uint32_t c = 0; c < keyChannels; ++c) keyChunk[c] = key[c] + offset;
        meter(inputLevel_, chunk, frames, fall);
        for (auto& m : modifiers_) {
            if (!m->bypassed) m->process(chunk, channels_, frames, keyChannels ? keyChunk : nullptr, keyChannels);
            meter(m->level_, chunk, frames, fall);
        }
        uint32_t pos = scopePos_.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < frames; ++i) {
            float sum = 0.0f;
            for (uint32_t c = 0; c < channels_; ++c) sum += chunk[c][i];
            scope_[pos].store(sum / static_cast<float>(channels_), std::memory_order_relaxed);
            pos = (pos + 1) % kScopeSize;
        }
        scopePos_.store(pos, std::memory_order_release);
    }
}

void Stack::copyScope(float* into) const {
    const uint32_t end = scopePos_.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < kScopeSize; ++i) into[i] = scope_[(end + i) % kScopeSize].load(std::memory_order_relaxed);
}

uint32_t Stack::latencyFrames() const {
    uint32_t total = 0;
    for (const auto& m : modifiers_)
        if (!m->bypassed) total += m->latencyFrames();
    return total;
}

}  // namespace faider::modifiers
