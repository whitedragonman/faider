#include "faider/modifiers/Builtins.h"

#include <string_view>

namespace faider::builtin {

std::vector<const faider_modifier_descriptor*> all() {
    return {faider_builtin_gain(), trim(),          drive(),   filters(),    denoise(), gate(),  compressor(), eq(),
            deEsser(),             autoLevel(),     busCompressor(), limiter(), echoCancel(), width(), headphoneEq()};
}

std::vector<const faider_modifier_descriptor*> forPlugins() {
    auto list = all();
    std::erase(list, echoCancel());
    return list;
}

const faider_modifier_descriptor* find(const char* id) {
    if (!id) return nullptr;
    for (const auto* d : all())
        if (std::string_view(d->id) == id) return d;
    return nullptr;
}

std::vector<StripSlot> defaultStrip() {
    // As the old channel strip: in the old order, every section out but the input stage.
    return {{trim(), false},    {drive(), true},   {filters(), true}, {denoise(), true},   {gate(), true},
            {compressor(), true}, {eq(), true},    {deEsser(), true}, {autoLevel(), true}, {limiter(), true}};
}

std::vector<StripSlot> outputStrip() {
    // As the old output strip: bus compressor and mix EQ ready but out, width as it is, the limiter in.
    return {{busCompressor(), true}, {eq(), true}, {width(), false}, {limiter(), false}};
}

const char* toString(Preset preset) {
    switch (preset) {
        case Preset::Broadcast: return "BROADCAST";
        case Preset::Calls: return "CALLS";
        case Preset::Clean: return "CLEAN";
    }
    return "?";
}

std::vector<StripSlot> presetStrip(Preset preset) {
    struct Values { float hpf, gate, compThreshold, ratio, makeup, low, mid, midFreq, high, deess, ceiling; bool gateOn; };
    static constexpr Values table[] = {
        {80.0f, -50.0f, -20.0f, 4.0f, 6.0f, 1.0f, 3.0f, 3500.0f, 2.0f, -30.0f, -1.0f, true},    // BROADCAST
        {100.0f, -45.0f, -18.0f, 3.0f, 4.0f, -2.0f, 2.0f, 3000.0f, 0.0f, -28.0f, -1.0f, true},  // CALLS
        {70.0f, -80.0f, -24.0f, 2.0f, 2.0f, 0.0f, 0.0f, 1000.0f, 0.0f, -35.0f, -1.0f, false},  // CLEAN
    };
    const Values& v = table[static_cast<int>(preset)];
    return {
        {trim(), false},
        {drive(), true},
        {filters(), false, {{"HPF", 1.0f}, {"HPF frequency", v.hpf}}},
        {denoise(), true},
        {gate(), !v.gateOn, {{"Threshold", v.gate}}},
        {compressor(), false, {{"Threshold", v.compThreshold}, {"Ratio", v.ratio}, {"Makeup", v.makeup}}},
        {eq(), false, {{"Low", v.low}, {"Mid", v.mid}, {"Mid frequency", v.midFreq}, {"Mid Q", 1.0f}, {"High", v.high}}},
        {deEsser(), false, {{"Threshold", v.deess}}},
        {autoLevel(), true},
        {limiter(), false, {{"Ceiling", v.ceiling}}},
    };
}

namespace {

bool apply(modifiers::Modifier& m, const Setting& s) {
    for (uint32_t i = 0; i < m.paramCount(); ++i) {
        faider_param_info info{};
        if (m.paramInfo(i, info) && std::string_view(info.name) == s.parameter) {
            // Out of range counts as wrong, not clamped: a template should say what it means.
            if (!(s.value >= info.min_value && s.value <= info.max_value)) return false;
            return m.setParam(info.id, s.value);
        }
    }
    return false;
}

}  // namespace

modifiers::LoadError buildStrip(modifiers::Stack& stack, const std::vector<StripSlot>& slots) {
    const size_t start = stack.size();
    auto undo = [&](modifiers::LoadError error) {
        while (stack.size() > start) stack.remove(stack.size() - 1);
        return error;
    };
    for (const StripSlot& slot : slots) {
        if (auto error = stack.insert(stack.size(), slot.modifier); error != modifiers::LoadError::None)
            return undo(error);
        auto& m = stack.at(stack.size() - 1);
        for (const Setting& s : slot.settings)
            if (!apply(m, s)) return undo(modifiers::LoadError::BadParams);
        stack.setBypassed(stack.size() - 1, slot.bypassed);
    }
    return modifiers::LoadError::None;
}

}  // namespace faider::builtin

extern "C" const faider_modifier_descriptor* faider_builtin(uint32_t index) {
    static const auto list = faider::builtin::all();
    return index < list.size() ? list[index] : nullptr;
}
