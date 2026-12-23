#include "faider/control/Midi.h"

#include "faider/engine/Engine.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace faider::control {

bool MidiSource::matches(const MidiMessage& m) const {
    if (!device.empty() && device != m.device) return false;
    if (channel != 0 && channel != m.channel()) return false;
    if (note) return m.isNote() && m.data1 == number;
    return m.isCc() && m.data1 == number;
}

nlohmann::json toJson(const MidiMapping& m) {
    nlohmann::json source = {{"channel", m.source.channel}, {"kind", m.source.note ? "note" : "cc"}, {"number", m.source.number}};
    if (!m.source.device.empty()) source["device"] = m.source.device;
    nlohmann::json target = {{"action", m.target.action}};
    if (m.target.action == "scene") target["scene"] = m.target.scene;
    else target["node"] = m.target.node;
    if (m.target.action == "param" || m.target.action == "bypass") target["slot"] = m.target.slot;
    if (m.target.action == "param" || m.target.action == "pad" || m.target.action == "send") target["param"] = m.target.param;  // (which pad, or mix)
    return {{"source", source}, {"target", target}};
}

MidiTarget targetFromJson(const nlohmann::json& j) {
    if (!j.is_object()) throw std::runtime_error("the target isn't an object");
    MidiTarget t;
    t.action = j.value("action", "");
    static const char* actions[] = {"fader", "pan", "param", "mute", "solo", "bypass", "send", "pad", "scene", "tape", "tapeNext", "record"};
    if (std::none_of(std::begin(actions), std::end(actions), [&](const char* a) { return t.action == a; }))
        throw std::runtime_error("unknown action \"" + t.action + "\" (fader, pan, param, mute, solo, bypass, send, pad, scene, tape, tapeNext or record)");
    if (t.action == "scene") {
        t.scene = j.value("scene", "");
        if (t.scene.empty()) throw std::runtime_error("the target has no scene");
        return t;
    }
    t.node = j.value("node", 0u);
    if (t.node == 0) throw std::runtime_error("the target has no node");
    t.slot = j.value("slot", 0u);
    t.param = j.value("param", 0u);
    return t;
}

MidiMapping mappingFromJson(const nlohmann::json& j) {
    if (!j.is_object() || !j.contains("source") || !j.contains("target")) throw std::runtime_error("a mapping needs a source and a target");
    const nlohmann::json& s = j["source"];
    MidiMapping m;
    m.source.device = s.value("device", "");
    m.source.channel = s.value("channel", 0);
    const std::string kind = s.value("kind", "cc");
    if (kind != "cc" && kind != "note") throw std::runtime_error("the source's kind is cc or note");
    m.source.note = kind == "note";
    m.source.number = s.value("number", -1);
    if (m.source.channel < 0 || m.source.channel > 16) throw std::runtime_error("channel is 0 (any) or 1..16");
    if (m.source.number < 0 || m.source.number > 127) throw std::runtime_error("number is 0..127");
    m.target = targetFromJson(j["target"]);
    return m;
}

float faderDbFor(int value) {
    if (value <= 0) return engine::kFaderMin;
    // 1..127 over -60..+12 dB (about 106 is 0 dB): a CC's travel spent where faders are used.
    return -60.0f + 72.0f * static_cast<float>(std::min(value, 127)) / 127.0f;
}

}  // namespace faider::control
