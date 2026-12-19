#pragma once

// Small VST3 pieces both sides need: a memory stream, parameter change lists, UTF-16 strings.

#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string>
#include <vector>

namespace faider::vst3 {

using namespace Steinberg;

inline std::string utf8(const Vst::TChar* s) {
    std::string out;
    for (; s && *s; ++s) {
        const char32_t c = static_cast<char16_t>(*s);
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

inline void utf16(const char* s, Vst::TChar* out, size_t capacity) {
    size_t n = 0;
    for (; s && *s && n + 1 < capacity; ++s) out[n++] = static_cast<Vst::TChar>(static_cast<unsigned char>(*s));
    out[n] = 0;
}

// A growable in-memory IBStream.
class MemoryStream : public IBStream {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, IBStream)
        QUERY_INTERFACE(queried, obj, IBStream::iid, IBStream)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return ++refs_; }
    uint32 PLUGIN_API release() override {
        const uint32 r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    tresult PLUGIN_API read(void* buffer, int32 bytes, int32* done) override {
        const int32 n = std::max<int32>(0, std::min<int32>(bytes, static_cast<int32>(data.size()) - pos_));
        if (n > 0) std::memcpy(buffer, data.data() + pos_, static_cast<size_t>(n));
        pos_ += n;
        if (done) *done = n;
        return kResultOk;
    }
    tresult PLUGIN_API write(void* buffer, int32 bytes, int32* done) override {
        if (bytes < 0) return kInvalidArgument;
        if (static_cast<size_t>(pos_ + bytes) > data.size()) data.resize(static_cast<size_t>(pos_ + bytes));
        std::memcpy(data.data() + pos_, buffer, static_cast<size_t>(bytes));
        pos_ += bytes;
        if (done) *done = bytes;
        return kResultOk;
    }
    tresult PLUGIN_API seek(int64 pos, int32 mode, int64* result) override {
        int64 to = mode == kIBSeekSet ? pos : mode == kIBSeekCur ? pos_ + pos : static_cast<int64>(data.size()) + pos;
        if (to < 0) return kInvalidArgument;
        pos_ = static_cast<int32>(to);
        if (result) *result = pos_;
        return kResultOk;
    }
    tresult PLUGIN_API tell(int64* pos) override {
        if (pos) *pos = pos_;
        return kResultOk;
    }
    std::vector<char> data;

private:
    std::atomic<uint32> refs_{1};
    int32 pos_ = 0;
};

// One point per parameter per block (what a host needs to hand over a changed value).
class ParamQueue : public Vst::IParamValueQueue {
public:
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IParamValueQueue)
        QUERY_INTERFACE(queried, obj, Vst::IParamValueQueue::iid, Vst::IParamValueQueue)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }  // (owned by its ParamChanges)
    uint32 PLUGIN_API release() override { return 1; }
    Vst::ParamID PLUGIN_API getParameterId() override { return id; }
    int32 PLUGIN_API getPointCount() override { return hasPoint ? 1 : 0; }
    tresult PLUGIN_API getPoint(int32 index, int32& offset, Vst::ParamValue& v) override {
        if (index != 0 || !hasPoint) return kResultFalse;
        offset = 0;
        v = value;
        return kResultOk;
    }
    tresult PLUGIN_API addPoint(int32, Vst::ParamValue v, int32& index) override {
        value = v;
        hasPoint = true;
        index = 0;
        return kResultOk;
    }
    Vst::ParamID id = 0;
    Vst::ParamValue value = 0.0;
    bool hasPoint = false;
};

class ParamChanges : public Vst::IParameterChanges {
public:
    // Room for this many parameters a block (sized once, before the audio starts: never grown
    // on the audio thread).
    explicit ParamChanges(size_t capacity = 256) : queues(capacity) {}
    void setCapacity(size_t capacity) { queues.assign(std::max<size_t>(capacity, 1), ParamQueue{}); count = 0; }
    tresult PLUGIN_API queryInterface(const TUID queried, void** obj) override {
        QUERY_INTERFACE(queried, obj, FUnknown::iid, Vst::IParameterChanges)
        QUERY_INTERFACE(queried, obj, Vst::IParameterChanges::iid, Vst::IParameterChanges)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    int32 PLUGIN_API getParameterCount() override { return count; }
    Vst::IParamValueQueue* PLUGIN_API getParameterData(int32 index) override {
        return index >= 0 && index < count ? &queues[static_cast<size_t>(index)] : nullptr;
    }
    Vst::IParamValueQueue* PLUGIN_API addParameterData(const Vst::ParamID& id, int32& index) override {
        for (int32 i = 0; i < count; ++i)
            if (queues[static_cast<size_t>(i)].id == id) {
                index = i;
                return &queues[static_cast<size_t>(i)];
            }
        if (count == static_cast<int32>(queues.size())) return nullptr;
        index = count;
        ParamQueue& q = queues[static_cast<size_t>(count++)];
        q.id = id;
        q.hasPoint = false;
        return &q;
    }
    void clear() { count = 0; }
    std::vector<ParamQueue> queues;
    int32 count = 0;
};

}  // namespace faider::vst3
