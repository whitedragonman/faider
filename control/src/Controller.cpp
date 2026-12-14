#include "faider/control/Controller.h"

#include "faider/Version.h"
#include "faider/control/Crypto.h"
#include "faider/control/Plugins.h"
#include "faider/control/Obs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <sstream>
#include <string_view>
#include <algorithm>
#include <cctype>
#include <chrono>

#include "faider/hosts/Catalog.h"
#include "faider/hosts/Extensions.h"
#include "faider/modifiers/Builtins.h"

namespace faider::control {

namespace {

using graph::NodeId;
using graph::NodeKind;

const char* kindName(NodeKind k) {
    switch (k) {
        case NodeKind::Source: return "source";
        case NodeKind::Channel: return "channel";
        case NodeKind::Bus: return "bus";
        case NodeKind::Output: return "output";
    }
    return "?";
}

std::optional<NodeKind> kindOf(const std::string& s) {
    if (s == "source") return NodeKind::Source;
    if (s == "channel") return NodeKind::Channel;
    if (s == "bus") return NodeKind::Bus;
    if (s == "output") return NodeKind::Output;
    return std::nullopt;
}

Json fail(const std::string& why) { return {{"ok", false}, {"error", why}}; }

// A JSON field, checked: throws with a readable message (caught by handle).
template <class T>
T field(const Json& j, const char* name) {
    if (!j.is_object() || !j.contains(name)) throw std::runtime_error(std::string("missing \"") + name + "\"");
    try {
        return j.at(name).get<T>();
    } catch (const Json::exception&) {
        throw std::runtime_error(std::string("\"") + name + "\" has the wrong type");
    }
}

uint32_t nodeIdField(const Json& j, const char* name) {
    const auto v = field<int64_t>(j, name);
    if (v <= 0 || v > 0xFFFFFFFFLL) throw std::runtime_error(std::string("\"") + name + "\" isn't a node id");
    return static_cast<uint32_t>(v);
}

graph::Edit editOf(const Json& e) {
    const auto op = field<std::string>(e, "op");
    if (op == "addNode") {
        graph::Node n;
        n.id = NodeId{nodeIdField(e, "id")};
        auto kind = kindOf(field<std::string>(e, "kind"));
        if (!kind) throw std::runtime_error("unknown node kind");
        n.kind = *kind;
        n.name = field<std::string>(e, "name");
        n.channels = e.contains("channels") ? field<uint32_t>(e, "channels") : 2;
        if (e.contains("device")) n.deviceKey = field<std::string>(e, "device");
        return graph::AddNode{n};
    }
    if (op == "removeNode") return graph::RemoveNode{NodeId{nodeIdField(e, "id")}};
    if (op == "rename") return graph::Rename{NodeId{nodeIdField(e, "id")}, field<std::string>(e, "name")};
    const NodeId from{nodeIdField(e, "from")}, to{nodeIdField(e, "to")};
    if (op == "connect") return graph::Connect{from, to};
    if (op == "disconnect") return graph::Disconnect{from, to};
    if (op == "connectKey") return graph::ConnectKey{from, to};
    if (op == "disconnectKey") return graph::DisconnectKey{from, to};
    throw std::runtime_error("unknown edit \"" + op + "\"");
}

Json paramsOf(const modifiers::Modifier& m) {
    Json params = Json::array();
    for (uint32_t i = 0; i < m.paramCount(); ++i) {
        faider_param_info p{};
        if (!m.paramInfo(i, p)) continue;
        const float value = m.param(p.id);
        Json j = {{"id", p.id}, {"name", p.name}, {"unit", p.unit}, {"min", p.min_value}, {"max", p.max_value},
                  {"default", p.default_value}, {"value", value},
                  {"switch", (p.flags & FAIDER_PARAM_BOOLEAN) != 0}, {"stepped", (p.flags & FAIDER_PARAM_STEPPED) != 0},
                  {"readOnly", (p.flags & FAIDER_PARAM_OUTPUT) != 0}};
        std::string text;
        if (m.paramText(p.id, value, text)) j["text"] = text;
        // A choice: each of its (up to 32) values by name, if the modifier names them all.
        if ((p.flags & FAIDER_PARAM_STEPPED) && p.max_value - p.min_value < 32.0f) {
            Json choices = Json::array();
            for (float v = p.min_value; v <= p.max_value + 0.5f; v += 1.0f) {
                std::string label;
                if (!m.paramText(p.id, v, label)) {
                    choices = nullptr;
                    break;
                }
                choices.push_back(label);
            }
            if (!choices.is_null()) j["choices"] = choices;
        }
        params.push_back(j);
    }
    return params;
}

// A pad's settings as JSON, and back (keys left out keep what's there).
Json padOptionsJson(const engine::PadOptions& o) {
    static const char* modes[] = {"oneShot", "hold", "loop"};
    return {{"mode", modes[o.mode]}, {"choke", o.choke}, {"db", o.db}, {"start", o.start}, {"end", o.end}, {"fadeIn", o.fadeIn}, {"fadeOut", o.fadeOut}};
}

engine::PadOptions padOptionsOf(const Json& j, engine::PadOptions o) {
    if (j.contains("mode")) {
        const auto m = j.at("mode").get<std::string>();
        if (m == "oneShot") o.mode = engine::PadOptions::OneShot;
        else if (m == "hold") o.mode = engine::PadOptions::Hold;
        else if (m == "loop") o.mode = engine::PadOptions::Loop;
        else throw std::runtime_error("mode: oneShot, hold or loop");
    }
    if (j.contains("choke")) o.choke = static_cast<uint8_t>(std::clamp(j.at("choke").get<int>(), 0, 8));
    if (j.contains("db")) o.db = j.at("db").get<float>();
    if (j.contains("start")) o.start = j.at("start").get<double>();
    if (j.contains("end")) o.end = j.at("end").get<double>();
    if (j.contains("fadeIn")) o.fadeIn = j.at("fadeIn").get<double>();
    if (j.contains("fadeOut")) o.fadeOut = j.at("fadeOut").get<double>();
    return o;
}

// AutoEq's ParametricEQ.txt ("Preamp: -6.2 dB", "Filter 1: ON PK Fc 105 Hz Gain 3.5 dB Q 0.70") as
// the Headphone EQ section's parameters (by id), clamped to its ranges; or why not.
std::string headphoneParams(const std::string& text, Json& params) {
    params = Json::object();
    params["0"] = 0.0f;
    for (uint32_t b = 0; b < 10; ++b) params[std::to_string(1 + 4 * b)] = 0.0f;  // (every band off first)
    std::istringstream lines(text);
    std::string line;
    uint32_t band = 0;
    bool any = false;
    while (std::getline(lines, line)) {
        std::istringstream words(line);
        std::string first;
        words >> first;
        if (first == "Preamp:") {
            float db = 0.0f;
            if (!(words >> db)) return "the preamp line can't be read";
            params["0"] = std::clamp(db, -30.0f, 0.0f);
            any = true;
            continue;
        }
        if (first != "Filter") continue;
        std::string number, state, type, word;
        words >> number >> state >> type;
        if (state != "ON") continue;
        int kind = type == "PK" || type == "PEQ" ? 1 : type == "LSC" || type == "LS" || type == "LSQ" ? 2
                 : type == "HSC" || type == "HS" || type == "HSQ" ? 3 : 0;
        if (kind == 0) return "filter " + number + " is " + type + " (bell and shelves only)";
        float fc = 1000.0f, gain = 0.0f, q = 0.7f;
        while (words >> word) {
            if (word == "Fc") words >> fc;
            else if (word == "Gain") words >> gain;
            else if (word == "Q") words >> q;
        }
        if (band == 10) return "more than 10 filters";
        const uint32_t at = 1 + 4 * band++;
        params[std::to_string(at)] = static_cast<float>(kind);
        params[std::to_string(at + 1)] = std::clamp(fc, 20.0f, 20000.0f);
        params[std::to_string(at + 2)] = std::clamp(gain, -20.0f, 20.0f);
        params[std::to_string(at + 3)] = std::clamp(q, 0.1f, 10.0f);
        any = true;
    }
    return any ? std::string() : "no preamp or filters in it (AutoEq's ParametricEQ.txt)";
}

}  // namespace
Controller::Controller(engine::Engine& engine, devices::DeviceControl* devices, hosts::Catalog* catalog,
                       hosts::Extensions* extensions)
    : engine_(engine), devices_(devices), catalog_(catalog), extensions_(extensions), obs_(std::make_unique<ObsClient>()),
      obsBridge_(std::make_unique<ObsBridge>(*obs_, *this)) {}

Controller::~Controller() = default;

void Controller::bindPlayers() {
    for (const auto& n : engine_.graph().nodes()) {
        if (n.kind != NodeKind::Source) continue;
        if (n.deviceKey == "pads" && !pads_.count(n.id.value)) {
            pads_[n.id.value] = std::make_shared<engine::PadPlayer>(opener_, engine_.sampleRate());
            engine_.attachSource(n.id, pads_[n.id.value]);
        }
        if (n.deviceKey == "tape" && !tapes_.count(n.id.value)) {
            tapes_[n.id.value] = std::make_shared<engine::TapePlayer>(opener_, engine_.sampleRate());
            engine_.attachSource(n.id, tapes_[n.id.value]);
        }
    }
    std::erase_if(pads_, [&](const auto& p) { return !engine_.graph().find(NodeId{p.first}); });
    std::erase_if(tapes_, [&](const auto& p) { return !engine_.graph().find(NodeId{p.first}); });
}

engine::PadPlayer* Controller::padsOf(const Json& request) {
    auto it = pads_.find(nodeIdField(request, "node"));
    if (it == pads_.end()) throw std::runtime_error("that node isn't pads (a source whose device is \"pads\")");
    return it->second.get();
}

engine::TapePlayer* Controller::tapeOf(const Json& request) {
    auto it = tapes_.find(nodeIdField(request, "node"));
    if (it == tapes_.end()) throw std::runtime_error("that node isn't a tape (a source whose device is \"tape\")");
    return it->second.get();
}

std::string Controller::oscName(uint32_t node) const {
    const graph::Node* n = engine_.graph().find(NodeId{node});
    if (!n) return std::to_string(node);
    std::string out = n->name;
    for (char& ch : out)  // (what an OSC address can't hold; incoming names ignore _ anyway)
        if (std::string_view(" #*,/?[]{}").find(ch) != std::string_view::npos) ch = '_';
    return out.empty() ? std::to_string(node) : out;
}

std::vector<OscMessage> Controller::namedOsc(const Json& event) const {
    std::vector<OscMessage> out;
    const std::string kind = event.value("event", "");
    if (!event.contains("node")) return out;
    const uint32_t node = event["node"].get<uint32_t>();
    const std::string at = "/faider/strip/" + oscName(node);
    if (kind == "fader") {
        const float db = event["db"].get<float>();
        out.push_back({at + "/fader", {db}});
        out.push_back({at + "/volume", {static_cast<float>(dbToVolume(db))}});
    } else if (kind == "pan") {
        out.push_back({at + "/pan", {event["pan"].get<float>()}});
    } else if (kind == "mute") {
        const bool muted = event["muted"].get<bool>();
        out.push_back({at + "/mute", {muted}});
        out.push_back({at + "/on", {!muted}});
    } else if (kind == "solo") {
        out.push_back({at + "/solo", {event["solo"].get<bool>()}});
    } else if (kind == "bypass") {
        out.push_back({at + "/section/" + std::to_string(event["slot"].get<uint32_t>() + 1) + "/in", {!event["bypassed"].get<bool>()}});
    } else if (kind == "param") {
        out.push_back({at + "/section/" + std::to_string(event["slot"].get<uint32_t>() + 1) + "/" + std::to_string(event["param"].get<uint32_t>() + 1),
                       {event["value"].get<float>()}});
    }
    return out;
}

// Every strip's state, by name, to every target (a surface just started asks for it).
void Controller::oscSync() {
    if (oscTargets_.empty()) return;
    for (const auto& n : engine_.graph().nodes()) {
        if (n.kind == NodeKind::Source) continue;
        std::vector<OscMessage> all;
        for (const Json& e : {Json{{"event", "fader"}, {"node", n.id.value}, {"db", engine_.fader(n.id)}},
                              Json{{"event", "pan"}, {"node", n.id.value}, {"pan", engine_.pan(n.id)}},
                              Json{{"event", "mute"}, {"node", n.id.value}, {"muted", engine_.muted(n.id)}}})
            for (auto& m : namedOsc(e)) all.push_back(std::move(m));
        for (const auto& t : oscTargets_)
            for (const auto& m : all) sendOsc(t.host, t.port, m);
    }
}

// Levels and what each node is doing, to the targets that asked, at their rate.
void Controller::sendMeters() {
    const auto now = std::chrono::steady_clock::now();
    std::vector<OscMessage> all;
    bool built = false;
    for (auto& t : oscTargets_) {
        if (t.meters <= 0 || now < t.next) continue;
        t.next = now + std::chrono::milliseconds(1000 / t.meters);
        if (!built) {
            built = true;
            for (const auto& n : engine_.graph().nodes()) {
                const float level = engine_.level(n.id);
                const bool source = n.kind == NodeKind::Source;
                const std::string at = (source ? "/faider/source/" : "/faider/strip/") + oscName(n.id.value);
                const char* activity = !source && engine_.muted(n.id) ? "off" : level > 0.001f ? "playing" : "silent";
                all.push_back({at + "/level", {std::min(level, 1.0f)}});
                all.push_back({at + "/activity", {std::string(activity)}});
            }
        }
        for (const auto& m : all) sendOsc(t.host, t.port, m);
    }
}

void Controller::emit(Json event) {
    // OSC targets at once (UDP: nothing to wait for).
    std::optional<OscMessage> osc;
    const std::string kind = event.value("event", "");
    if (kind == "fader") osc = OscMessage{"/faider/fader", {static_cast<int32_t>(event["node"].get<uint32_t>()), event["db"].get<float>()}};
    else if (kind == "pan") osc = OscMessage{"/faider/pan", {static_cast<int32_t>(event["node"].get<uint32_t>()), event["pan"].get<float>()}};
    else if (kind == "mute") osc = OscMessage{"/faider/mute", {static_cast<int32_t>(event["node"].get<uint32_t>()), event["muted"].get<bool>()}};
    else if (kind == "param")
        osc = OscMessage{"/faider/param", {static_cast<int32_t>(event["node"].get<uint32_t>()), static_cast<int32_t>(event["slot"].get<uint32_t>()),
                                          static_cast<int32_t>(event["param"].get<uint32_t>()), event["value"].get<float>()}};
    else if (kind == "bypass")
        osc = OscMessage{"/faider/bypass", {static_cast<int32_t>(event["node"].get<uint32_t>()), static_cast<int32_t>(event["slot"].get<uint32_t>()),
                                           event["bypassed"].get<bool>()}};
    if (kind == "scene") fire("scene", [&](const Json& t) { return t.value("name", "") == event.value("name", ""); });
    if (kind == "devices") devicesDirty_ = rateDirty_ = true;
    if (!oscTargets_.empty()) {
        const auto named = namedOsc(event);
        for (const auto& t : oscTargets_) {
            if (osc) sendOsc(t.host, t.port, *osc);
            for (const auto& m : named) sendOsc(t.host, t.port, m);
        }
    }
    if (onEvent) onEvent(event);
    pending_.push_back(std::move(event));
}

const faider_modifier_descriptor* Controller::findModifier(const std::string& id) const {
    if (auto* d = builtin::find(id.c_str())) return d;
    if (extensions_)
        if (auto* d = extensions_->find(id)) return d;
    return catalog_ ? catalog_->find(id) : nullptr;
}

Json Controller::graphJson() const {
    Json nodes = Json::array(), edges = Json::array();
    for (const auto& n : engine_.graph().nodes()) {
        Json j = {{"id", n.id.value}, {"kind", kindName(n.kind)}, {"name", n.name}, {"channels", n.channels}, {"latency", n.latencyFrames}};
        if (!n.deviceKey.empty()) j["device"] = n.deviceKey;
        if (n.kind != NodeKind::Source) {
            j["fader"] = engine_.fader(n.id);
            j["muted"] = engine_.muted(n.id);
            j["pan"] = engine_.pan(n.id);
            j["active"] = engine_.active(n.id);
            j["solo"] = solo_.count(n.id.value) > 0;
            if (spacers_.count(n.id.value)) j["spacer"] = true;
        }
        if (auto it = colours_.find(n.id.value); it != colours_.end()) j["colour"] = it->second;
        nodes.push_back(j);
    }
    for (const auto& e : engine_.graph().edges()) edges.push_back({{"from", e.from.value}, {"to", e.to.value}, {"key", e.key}});
    // The order the desk shows nodes in: the chosen one, then the rest (sources, channels, buses,
    // outputs, as added).
    Json order = Json::array();
    std::vector<uint32_t> placed;
    for (uint32_t id : order_) {
        const graph::Node* n = engine_.graph().find(NodeId{id});
        if (n && std::find(placed.begin(), placed.end(), id) == placed.end()) placed.push_back(id);
    }
    for (NodeKind kind : {NodeKind::Source, NodeKind::Channel, NodeKind::Bus, NodeKind::Output})
        for (const auto& n : engine_.graph().nodes())
            if (n.kind == kind && std::find(placed.begin(), placed.end(), n.id.value) == placed.end()) placed.push_back(n.id.value);
    for (uint32_t id : placed) order.push_back(id);
    return {{"nodes", nodes}, {"edges", edges}, {"order", order}};
}

Json Controller::slotsJson(const modifiers::Stack& stack) const {
    Json slots = Json::array();
    for (size_t i = 0; i < stack.size(); ++i) {
        const auto& m = stack.at(i);
        Json params = Json::object();
        for (uint32_t k = 0; k < m.paramCount(); ++k) {
            faider_param_info p{};
            if (m.paramInfo(k, p) && !(p.flags & FAIDER_PARAM_OUTPUT)) params[std::to_string(p.id)] = m.param(p.id);
        }
        Json slot = {{"modifier", m.id()}, {"name", m.name()}, {"bypassed", m.bypassed.load()}, {"params", params}};
        std::vector<uint8_t> state;
        if (m.saveState(state) && !state.empty()) slot["state"] = base64(state.data(), state.size());
        slots.push_back(slot);
    }
    return slots;
}

Json Controller::stackJson(uint32_t node) const {
    auto stack = engine_.stack(NodeId{node});
    Json slots = Json::array();
    if (!stack) return slots;
    for (size_t i = 0; i < stack->size(); ++i) {
        const auto& m = stack->at(i);
        Json slot = {{"modifier", m.id()}, {"name", m.name()}, {"bypassed", m.bypassed.load()}, {"latency", m.latencyFrames()},
                     {"editor", m.hasEditor()}, {"level", m.level()}, {"params", paramsOf(m)}};
        if (const auto* d = findModifier(m.id())) slot["vendor"] = d->vendor ? d->vendor : "";
        slots.push_back(slot);
    }
    return slots;
}

std::string Controller::buildStack(const graph::Node& node, const Json& slots, std::shared_ptr<modifiers::Stack>& out,
                                   std::vector<std::string>* leftOut) const {
    if (!slots.is_array()) return "\"slots\" isn't a list";
    auto stack = std::make_shared<modifiers::Stack>(engine_.sampleRate(), engine_.maxFrames(), node.channels);
    for (size_t i = 0; i < slots.size(); ++i) {
        const Json& s = slots[i];
        const std::string id = field<std::string>(s, "modifier");
        const auto* d = findModifier(id);
        // A plugin that has gone: left out (and said), so the rest of the session still loads.
        const bool plugin = id.rfind("clap:", 0) == 0 || id.rfind("vst3:", 0) == 0 || id.rfind("lv2:", 0) == 0;
        if (!d && plugin && leftOut) {
            leftOut->push_back(node.name + ": " + s.value("name", id.substr(id.find(':') + 1)));
            continue;
        }
        if (!d) return "slot " + std::to_string(i) + ": no modifier \"" + id + "\"";
        if (auto e = stack->insert(stack->size(), d); e != modifiers::LoadError::None)
            return "slot " + std::to_string(i) + " (" + id + "): " + modifiers::toString(e);
        auto& m = stack->at(stack->size() - 1);
        // Its own state first (a plugin's), then the parameters over it.
        if (s.contains("state")) {
            std::vector<uint8_t> state;
            if (!s["state"].is_string() || !unbase64(s["state"].get<std::string>(), state))
                return "slot " + std::to_string(i) + ": \"state\" isn't base64";
            if (!m.loadState(state.data(), state.size())) return "slot " + std::to_string(i) + " ("+ id + "): its state was refused";
        }
        if (s.contains("params")) {
            if (!s["params"].is_object()) return "slot " + std::to_string(i) + ": \"params\" isn't an object";
            for (const auto& [key, value] : s["params"].items()) {
                uint32_t param = 0;
                try {
                    param = static_cast<uint32_t>(std::stoul(key));
                } catch (...) {
                    return "slot " + std::to_string(i) + ": parameter \"" + key + "\" isn't a number";
                }
                if (!value.is_number() || !m.setParam(param, value.get<float>()))
                    return "slot " + std::to_string(i) + ": parameter " + key + " can't be set to " + value.dump();
            }
        }
        if (s.contains("bypassed")) stack->setBypassed(stack->size() - 1, field<bool>(s, "bypassed"));
    }
    out = std::move(stack);
    return {};
}

Json Controller::handle(const Json& request) {
    std::optional<Pending> pending;
    if (!replaying_) {
        try {
            pending = prepareUndo(request);
        } catch (const std::exception&) {
            pending.reset();  // (a malformed request: handleOne says why)
        }
    }
    Json reply = handleOne(request);
    if (pending && reply.value("ok", false)) {
        if (pending->finish) pending->finish(pending->step);
        if (!pending->step.undo.empty()) record(std::move(pending->step));
    }
    return reply;
}

namespace {
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

std::optional<Controller::Pending> Controller::prepareUndo(const Json& request) {
    const std::string cmd = request.value("cmd", "");
    Pending p;
    p.step.redo = {request};
    p.step.at = seconds();
    auto nodeOf = [&] { return nodeIdField(request, "node"); };
    if (cmd == "setFader") {
        const uint32_t n = nodeOf();
        p.step.label = "fader";
        p.step.undo = {{{"cmd", "setFader"}, {"node", n}, {"db", engine_.fader(NodeId{n})}}};
        p.step.merge = "fader:" + std::to_string(n);
    } else if (cmd == "setPan") {
        const uint32_t n = nodeOf();
        p.step.label = "pan";
        p.step.undo = {{{"cmd", "setPan"}, {"node", n}, {"pan", engine_.pan(NodeId{n})}}};
        p.step.merge = "pan:" + std::to_string(n);
    } else if (cmd == "setMute") {
        const uint32_t n = nodeOf();
        p.step.label = "mute";
        p.step.undo = {{{"cmd", "setMute"}, {"node", n}, {"muted", engine_.muted(NodeId{n})}}};
    } else if (cmd == "setParam" || cmd == "setBypassed") {
        const uint32_t n = nodeOf();
        const auto slot = field<uint32_t>(request, "slot");
        auto stack = engine_.stack(NodeId{n});
        if (!stack || slot >= stack->size()) return std::nullopt;
        if (cmd == "setParam") {
            const auto param = field<uint32_t>(request, "param");
            p.step.label = std::string(stack->at(slot).name()) + " setting";
            p.step.undo = {{{"cmd", "setParam"}, {"node", n}, {"slot", slot}, {"param", param}, {"value", stack->at(slot).param(param)}}};
            p.step.merge = "param:" + std::to_string(n) + ":" + std::to_string(slot) + ":" + std::to_string(param);
        } else {
            p.step.label = std::string(stack->at(slot).name()) + " in/out";
            p.step.undo = {{{"cmd", "setBypassed"}, {"node", n}, {"slot", slot}, {"bypassed", stack->at(slot).bypassed.load()}}};
        }
    } else if (cmd == "setStack") {
        const uint32_t n = nodeOf();
        auto stack = engine_.stack(NodeId{n});
        if (!stack) return std::nullopt;
        p.step.label = "sections";
        p.step.undo = {{{"cmd", "setStack"}, {"node", n}, {"slots", slotsJson(*stack)}}};
    } else if (cmd == "setColour") {
        const uint32_t n = nodeOf();
        auto it = colours_.find(n);
        p.step.label = "colour";
        p.step.undo = {{{"cmd", "setColour"}, {"node", n}, {"colour", it == colours_.end() ? std::string() : it->second}}};
    } else if (cmd == "setActive") {
        const uint32_t n = nodeOf();
        p.step.label = "switch";
        p.step.undo = {{{"cmd", "setActive"}, {"node", n}, {"active", engine_.active(NodeId{n})}}};
    } else if (cmd == "setSpacer") {
        const uint32_t n = nodeOf();
        p.step.label = "spacer";
        p.step.undo = {{{"cmd", "setSpacer"}, {"node", n}, {"spacer", spacers_.count(n) > 0}}};
    } else if (cmd == "setOrder") {
        p.step.label = "strip order";
        p.step.undo = {{{"cmd", "setOrder"}, {"nodes", graphJson()["order"]}}};
    } else if (cmd == "apply") {
        // What the graph was, and everything a node takes with it if it goes (its stack, fader,
        // pan, mute, colour). The commands that put it back are worked out once the edit is done.
        struct Before {
            graph::Graph graph;
            std::map<uint32_t, std::shared_ptr<const modifiers::Stack>> stacks;
            std::map<uint32_t, Json> settings;
        };
        auto before = std::make_shared<Before>();
        before->graph = engine_.graph();
        for (const auto& n : before->graph.nodes()) {
            if (auto s = engine_.stack(n.id)) before->stacks[n.id.value] = s;
            Json j = Json::object();
            if (n.kind != NodeKind::Source)
                j = {{"fader", engine_.fader(n.id)}, {"pan", engine_.pan(n.id)}, {"muted", engine_.muted(n.id)}, {"active", engine_.active(n.id)},
                     {"spacer", spacers_.count(n.id.value) > 0}};
            if (auto it = colours_.find(n.id.value); it != colours_.end()) j["colour"] = it->second;
            before->settings[n.id.value] = j;
        }
        p.step.label = "routing";
        p.finish = [this, before](Step& step) {
            const graph::Graph& now = engine_.graph();
            const graph::Graph& was = before->graph;
            Json edits = Json::array();
            for (const auto& e : now.edges())
                if (std::find(was.edges().begin(), was.edges().end(), e) == was.edges().end() && was.find(e.from) && was.find(e.to))
                    edits.push_back({{"op", e.key ? "disconnectKey" : "disconnect"}, {"from", e.from.value}, {"to", e.to.value}});
            for (const auto& n : now.nodes())
                if (!was.find(n.id)) edits.push_back({{"op", "removeNode"}, {"id", n.id.value}});
            std::vector<const graph::Node*> added;
            for (const auto& n : was.nodes()) {
                const graph::Node* there = now.find(n.id);
                if (!there) {
                    Json add = {{"op", "addNode"}, {"id", n.id.value}, {"kind", kindName(n.kind)}, {"name", n.name}, {"channels", n.channels}};
                    if (!n.deviceKey.empty()) add["device"] = n.deviceKey;
                    edits.push_back(add);
                    added.push_back(&n);
                } else if (there->name != n.name) {
                    edits.push_back({{"op", "rename"}, {"id", n.id.value}, {"name", n.name}});
                }
            }
            for (const auto& e : was.edges())
                if (std::find(now.edges().begin(), now.edges().end(), e) == now.edges().end())
                    edits.push_back({{"op", e.key ? "connectKey" : "connect"}, {"from", e.from.value}, {"to", e.to.value}});
            if (edits.empty()) return;
            step.undo.push_back({{"cmd", "apply"}, {"edits", edits}});
            // The nodes that came back: as they were.
            for (const graph::Node* n : added) {
                const uint32_t id = n->id.value;
                if (auto it = before->stacks.find(id); it != before->stacks.end() && it->second->size())
                    step.undo.push_back({{"cmd", "setStack"}, {"node", id}, {"slots", slotsJson(*it->second)}});
                const Json& s = before->settings[id];
                if (s.contains("fader")) {
                    step.undo.push_back({{"cmd", "setFader"}, {"node", id}, {"db", s["fader"]}});
                    step.undo.push_back({{"cmd", "setPan"}, {"node", id}, {"pan", s["pan"]}});
                    step.undo.push_back({{"cmd", "setMute"}, {"node", id}, {"muted", s["muted"]}});
                    step.undo.push_back({{"cmd", "setActive"}, {"node", id}, {"active", s["active"]}});
                    step.undo.push_back({{"cmd", "setSpacer"}, {"node", id}, {"spacer", s["spacer"]}});
                }
                if (s.contains("colour")) step.undo.push_back({{"cmd", "setColour"}, {"node", id}, {"colour", s["colour"]}});
            }
        };
    } else {
        return std::nullopt;
    }
    return p;
}

void Controller::record(Step step) {
    redo_.clear();
    // A control moved again soon after: still the one step (its first undo kept).
    if (!step.merge.empty() && !undo_.empty() && undo_.back().merge == step.merge && step.at - undo_.back().at < 2.0) {
        undo_.back().redo = std::move(step.redo);
        undo_.back().at = step.at;
    } else {
        undo_.push_back(std::move(step));
        if (undo_.size() > 200) undo_.erase(undo_.begin());
    }
}

std::string Controller::replay(const std::vector<Json>& commands) {
    replaying_ = true;
    std::string why;
    for (const Json& c : commands) {
        Json reply = handleOne(c);
        if (!reply.value("ok", false)) {
            why = reply.value("error", std::string("refused"));
            break;
        }
    }
    replaying_ = false;
    return why;
}

Json Controller::hotkeyJson(const Hotkey& h) {
    Json j = {{"key", h.key}, {"action", h.action}};
    if (h.action == "mute" || h.action == "talk" || h.action == "cut" || h.action == "pad") j["node"] = h.node;
    if (h.action == "pad") j["pad"] = h.pad;
    if (h.action == "scene") j["scene"] = h.scene;
    if (h.action == "macro") j["macro"] = h.macro;
    return j;
}

Controller::Hotkey Controller::hotkeyOf(const Json& j) const {
    Hotkey h;
    h.key = field<std::string>(j, "key");
    h.action = field<std::string>(j, "action");
    static const char* actions[] = {"mute", "talk", "cut", "scene", "pad", "macro", "overlay", "mini", "replay"};
    if (std::none_of(std::begin(actions), std::end(actions), [&](const char* a) { return h.action == a; }))
        throw std::runtime_error("unknown action \"" + h.action + "\"");
    if (h.action == "mute" || h.action == "talk" || h.action == "cut" || h.action == "pad") {
        h.node = nodeIdField(j, "node");
        const graph::Node* n = engine_.graph().find(NodeId{h.node});
        if (!n) throw std::runtime_error("no such node");
        if (h.action != "pad" && n->kind == NodeKind::Source) throw std::runtime_error("a source has no mute");
    }
    if (h.action == "pad") h.pad = field<uint32_t>(j, "pad");
    if (h.action == "scene") h.scene = field<std::string>(j, "scene");
    if (h.action == "macro") h.macro = field<std::string>(j, "macro");
    return h;
}

Json Controller::handleOne(const Json& request) {
    Json reply;
    try {
        const auto cmd = field<std::string>(request, "cmd");
        if (cmd == "graph") {
            reply = graphJson();
        } else if (cmd == "hotkeys") {
            Json list = Json::array();
            for (const auto& h : hotkeys_) list.push_back(hotkeyJson(h));
            reply["hotkeys"] = list;
        } else if (cmd == "hotkeyAdd" || cmd == "hotkeySet") {
            const Hotkey h = hotkeyOf(request.at("hotkey"));
            if (cmd == "hotkeyAdd") {
                hotkeys_.push_back(h);
                reply["index"] = hotkeys_.size() - 1;
            } else {
                const auto index = field<size_t>(request, "index");
                if (index >= hotkeys_.size()) return fail("no such hotkey");
                hotkeys_[index] = h;
            }
            emit({{"event", "hotkeys"}});
        } else if (cmd == "hotkeyRemove") {
            const auto index = field<size_t>(request, "index");
            if (index >= hotkeys_.size()) return fail("no such hotkey");
            hotkeys_.erase(hotkeys_.begin() + static_cast<std::ptrdiff_t>(index));
            talkHeld_.clear();  // (the indices moved)
            emit({{"event", "hotkeys"}});
        } else if (cmd == "hotkeyPress" || cmd == "hotkeyRelease") {
            const auto index = field<size_t>(request, "index");
            if (index >= hotkeys_.size()) return fail("no such hotkey");
            const Hotkey h = hotkeys_[index];
            const bool press = cmd == "hotkeyPress";
            if (h.action == "talk") {
                if (press) talkHeld_.insert(index);
                else talkHeld_.erase(index);
            }
            const NodeId node{h.node};
            // Each through its own command, so it's checked, announced and undoable as any other.
            if (h.action == "mute" && press) return handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", !engine_.muted(node)}});
            if (h.action == "talk") return handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", !press}});
            if (h.action == "cut") return handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", press}});
            if (h.action == "scene" && press) return handle(Json{{"cmd", "sceneRecall"}, {"name", h.scene}});
            if (h.action == "pad") return handle(Json{{"cmd", press ? "padTrigger" : "padRelease"}, {"node", h.node}, {"pad", h.pad}});
            if (h.action == "macro") return handle(Json{{"cmd", press ? "macroRun" : "macroRelease"}, {"name", h.macro}});
            if (h.action == "replay" && press) return handle(Json{{"cmd", "replaySave"}});
            if (press) emit({{"event", "hotkey"}, {"action", h.action}});  // (the console's own: overlay, mini mixer)
        } else if (cmd == "setSolo" || cmd == "setActive" || cmd == "setSpacer") {
            const uint32_t node = nodeIdField(request, "node");
            const graph::Node* n = engine_.graph().find(NodeId{node});
            if (!n) return fail("no such node");
            if (n->kind == NodeKind::Source) return fail("a source has no strip");
            if (cmd == "setSolo") {
                if (n->kind == NodeKind::Output) return fail("an output isn't soloed (it's what you hear)");
                if (field<bool>(request, "solo")) solo_.insert(node);
                else solo_.erase(node);
                applySolo();
                emit({{"event", "solo"}, {"node", node}, {"solo", solo_.count(node) > 0}});
            } else if (cmd == "setActive") {
                engine_.setActive(NodeId{node}, field<bool>(request, "active"));
                emit({{"event", "active"}, {"node", node}, {"active", engine_.active(NodeId{node})}});
            } else {
                if (field<bool>(request, "spacer")) spacers_.insert(node);
                else spacers_.erase(node);
                emit({{"event", "graph"}});
            }
        } else if (cmd == "ducks") {
            Json list = Json::array();
            for (const auto& d : ducks_) list.push_back(duckJson(d));
            reply["ducks"] = list;
        } else if (cmd == "duckAdd") {
            ducks_.push_back(duckOf(request.at("duck")));
            reply["index"] = ducks_.size() - 1;
            emit({{"event", "ducks"}});
        } else if (cmd == "duckRemove") {
            const auto index = field<size_t>(request, "index");
            if (index >= ducks_.size()) return fail("no such duck");
            engine_.setDuck(NodeId{ducks_[index].target}, 0.0f);  // (up again; any other duck on it takes over)
            ducks_.erase(ducks_.begin() + static_cast<std::ptrdiff_t>(index));
            runDucks();
            emit({{"event", "ducks"}});
        } else if (cmd == "preflight") {
            reply["checks"] = preflight();
        } else if (cmd == "setup") {
            return setup(request);
        } else if (cmd == "appRules") {
            Json list = Json::array();
            for (const auto& r : appRules_) list.push_back({{"exe", r.exe}, {"to", r.to}});
            reply["rules"] = list;
        } else if (cmd == "appRuleAdd") {
            const AppRule r = appRuleOf(request.at("rule"));
            std::erase_if(appRules_, [&](const AppRule& o) { return o.exe == r.exe; });  // (one per program)
            appRules_.push_back(r);
            nextAppCheck_ = {};  // (looked at straight away)
            emit({{"event", "appRules"}});
        } else if (cmd == "appRuleRemove") {
            const auto index = field<size_t>(request, "index");
            if (index >= appRules_.size()) return fail("no such app rule");
            appRules_.erase(appRules_.begin() + static_cast<std::ptrdiff_t>(index));
            emit({{"event", "appRules"}});
        } else if (cmd == "mixMinus") {
            // A feed per guest: an output with what feeds the main mix, but the guest (and whatever the
            // guest feeds); and a stem output per kind, fed by the strips given. Outputs on no device
            // yet (pick theirs). One step.
            const auto& g = engine_.graph();
            const uint32_t main = nodeIdField(request, "main");
            const graph::Node* mainNode = g.find(NodeId{main});
            if (!mainNode || (mainNode->kind != NodeKind::Output && mainNode->kind != NodeKind::Bus)) return fail("main: an output or bus");
            uint32_t next = 1;
            for (const auto& n : g.nodes()) next = std::max(next, n.id.value + 1);
            Json edits = Json::array(), made = Json::array();
            auto nameOf = [&](uint32_t id) { const auto* n = g.find(NodeId{id}); return n ? n->name : std::string(); };
            for (const Json& guest : request.value("minus", Json::array())) {
                const uint32_t gid = guest.get<uint32_t>();
                if (!g.find(NodeId{gid})) return fail("no such strip");
                std::set<uint32_t> fedByGuest{gid};  // (the guest, and anything with the guest in it)
                std::vector<uint32_t> stack{gid};
                while (!stack.empty()) {
                    const uint32_t at = stack.back();
                    stack.pop_back();
                    for (const auto& e : g.edges())
                        if (!e.key && e.from.value == at && fedByGuest.insert(e.to.value).second) stack.push_back(e.to.value);
                }
                const uint32_t out = next++;
                edits.push_back({{"op", "addNode"}, {"id", out}, {"kind", "output"}, {"name", "Minus " + nameOf(gid)}, {"channels", mainNode->channels}});
                for (const auto& e : g.edges())
                    if (!e.key && e.to.value == main && !fedByGuest.count(e.from.value)) edits.push_back({{"op", "connect"}, {"from", e.from.value}, {"to", out}});
                made.push_back(out);
            }
            for (const char* kind : {"voice", "music", "game"}) {
                const Json strips = request.value("stems", Json::object()).value(kind, Json::array());
                if (strips.empty()) continue;
                const uint32_t out = next++;
                std::string title = kind;
                title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
                edits.push_back({{"op", "addNode"}, {"id", out}, {"kind", "output"}, {"name", "Stem " + title}, {"channels", 2}});
                for (const Json& s : strips) edits.push_back({{"op", "connect"}, {"from", s}, {"to", out}});
                made.push_back(out);
            }
            if (made.empty()) return fail("nothing chosen");
            Json r = handle(Json{{"cmd", "apply"}, {"edits", edits}});
            if (!r.value("ok", false)) return r;
            reply["made"] = made;
        } else if (cmd == "headphoneEq") {
            // AutoEq's ParametricEQ.txt into the node's Headphone EQ (added at the end if it has none). One step.
            const uint32_t node = nodeIdField(request, "node");
            if (!engine_.graph().find(NodeId{node})) return fail("no such node");
            Json params;
            if (auto why = headphoneParams(field<std::string>(request, "text"), params); !why.empty()) return fail(why);
            auto stack = engine_.stack(NodeId{node});
            Json slots = stack ? slotsJson(*stack) : Json::array();
            bool found = false;
            for (Json& s : slots)
                if (s.value("modifier", "") == "dev.faider.headphone") {
                    s["params"] = params;
                    s["bypassed"] = false;
                    found = true;
                }
            if (!found) {
                // Before a limiter at the end, if there is one; otherwise last.
                const bool limiterLast = !slots.empty() && slots.back().value("modifier", "") == "dev.faider.limiter";
                slots.insert(limiterLast ? slots.end() - 1 : slots.end(), Json{{"modifier", "dev.faider.headphone"}, {"bypassed", false}, {"params", params}});
            }
            Json r = handle(Json{{"cmd", "setStack"}, {"node", node}, {"slots", slots}});
            if (!r.value("ok", false)) return r;
        } else if (cmd == "combinators") {
            Json list = Json::array();
            for (const auto& [sum, paths] : combinators_) {
                const graph::Node* n = engine_.graph().find(NodeId{sum});
                if (!n) continue;
                Json live = Json::array();
                for (uint32_t p : paths)
                    if (engine_.graph().find(NodeId{p})) live.push_back(p);
                list.push_back({{"node", sum}, {"name", n->name}, {"paths", live}});
            }
            reply["combinators"] = list;
        } else if (cmd == "combinatorAdd" || cmd == "combinatorPath") {
            // A bus (the sum, with the fader) fed by parallel path buses, each with its own sections;
            // or one more path on one. One step (undo takes it back).
            uint32_t next = 1;
            for (const auto& n : engine_.graph().nodes()) next = std::max(next, n.id.value + 1);
            Json edits = Json::array();
            uint32_t sum = 0, channels = 2;
            std::string name;
            size_t count = 1;
            if (cmd == "combinatorAdd") {
                name = request.value("name", "Combinator");
                channels = request.value("channels", 2u);
                count = request.value("paths", static_cast<size_t>(2));
                if (name.empty() || count < 1 || count > 8) return fail("1 to 8 paths, and a name");
                sum = next++;
                edits.push_back({{"op", "addNode"}, {"id", sum}, {"kind", "bus"}, {"name", name}, {"channels", channels}});
            } else {
                sum = nodeIdField(request, "node");
                const graph::Node* n = engine_.graph().find(NodeId{sum});
                if (!n || !combinators_.count(sum)) return fail("not a combinator");
                name = n->name;
                channels = n->channels;
            }
            std::vector<uint32_t> added;
            const size_t have = combinators_.count(sum) ? combinators_[sum].size() : 0;
            for (size_t i = 0; i < count; ++i) {
                const uint32_t path = next++;
                edits.push_back({{"op", "addNode"}, {"id", path}, {"kind", "bus"}, {"name", name + " " + std::to_string(have + i + 1)}, {"channels", channels}});
                edits.push_back({{"op", "connect"}, {"from", path}, {"to", sum}});
                added.push_back(path);
            }
            Json r = handle(Json{{"cmd", "apply"}, {"edits", edits}});
            if (!r.value("ok", false)) return r;
            auto& paths = combinators_[sum];
            paths.insert(paths.end(), added.begin(), added.end());
            reply["node"] = sum;
            reply["paths"] = paths;
            emit({{"event", "combinators"}});
        } else if (cmd == "light") {
            reply = light_;
        } else if (cmd == "macros") {
            Json list = Json::array();
            for (const auto& [name, steps] : macros_) list.push_back({{"name", name}, {"steps", steps}, {"momentary", momentary_.count(name) > 0}});
            reply["macros"] = list;
        } else if (cmd == "macroSet") {
            const auto name = field<std::string>(request, "name");
            if (name.empty() || name.size() > 64) return fail("a macro's name is 1..64 characters");
            macros_[name] = macroStepsOf(request.at("steps"));
            if (request.contains("momentary")) {
                if (field<bool>(request, "momentary")) momentary_.insert(name);
                else momentary_.erase(name);
            }
            emit({{"event", "macros"}});
        } else if (cmd == "macroRename") {
            const auto name = field<std::string>(request, "name");
            const auto to = field<std::string>(request, "to");
            if (!macros_.count(name)) return fail("no macro called " + name);
            if (to.empty() || to.size() > 64) return fail("a macro's name is 1..64 characters");
            if (to == name) return Json{{"ok", true}};
            if (macros_.count(to)) return fail("there is a macro called " + to);
            macros_[to] = std::move(macros_[name]);
            macros_.erase(name);
            if (momentary_.erase(name)) momentary_.insert(to);
            undoOnRelease_.erase(name);
            for (Json& t : triggers_)
                if (t.value("macro", "") == name) t["macro"] = to;
            for (Hotkey& h : hotkeys_)
                if (h.action == "macro" && h.macro == name) h.macro = to;
            for (auto& [other, steps] : macros_)
                for (Json& s : steps)
                    if (s.value("cmd", "") == "macroRun" && s.value("name", "") == name) s["name"] = to;
            for (MacroRun& run : runs_)
                if (run.name == name) run.name = to;
            emit({{"event", "macros"}});
            emit({{"event", "hotkeys"}});
        } else if (cmd == "macroRelease") {
            const auto name = field<std::string>(request, "name");
            auto it = undoOnRelease_.find(name);
            if (it == undoOnRelease_.end()) return Json{{"ok", true}};  // (not momentary, or not pressed)
            const Json undo = std::move(it->second);
            undoOnRelease_.erase(it);
            std::erase_if(runs_, [&](const MacroRun& run) { return run.name == name; });  // (its waits end too)
            for (const Json& c : undo) handle(c);
        } else if (cmd == "macroRemove") {
            const auto name = field<std::string>(request, "name");
            if (!macros_.erase(name)) return fail("no macro called " + name);
            momentary_.erase(name);
            undoOnRelease_.erase(name);
            for (size_t i = triggers_.size(); i-- > 0;)  // (its triggers go with it)
                if (triggers_[i].value("macro", "") == name) {
                    triggers_.erase(triggers_.begin() + static_cast<std::ptrdiff_t>(i));
                    triggerStates_.erase(triggerStates_.begin() + static_cast<std::ptrdiff_t>(i));
                }
            emit({{"event", "macros"}});
        } else if (cmd == "macroRun") {
            if (auto why = startMacro(field<std::string>(request, "name")); !why.empty()) return fail(why);
            runMacros();
        } else if (cmd == "triggers") {
            reply["triggers"] = Json(triggers_);
        } else if (cmd == "triggerAdd") {
            triggers_.push_back(triggerOf(request.at("trigger")));
            triggerStates_.emplace_back();
            reply["index"] = triggers_.size() - 1;
            emit({{"event", "macros"}});
        } else if (cmd == "triggerRemove") {
            const auto index = field<size_t>(request, "index");
            if (index >= triggers_.size()) return fail("no such trigger");
            triggers_.erase(triggers_.begin() + static_cast<std::ptrdiff_t>(index));
            triggerStates_.erase(triggerStates_.begin() + static_cast<std::ptrdiff_t>(index));
            emit({{"event", "macros"}});
        } else if (cmd == "apps") {
            // One entry per program (an app with several processes once), by name.
            Json list = Json::array();
            if (appLister_) {
                std::map<std::string, Json> byExe;
                for (const Json& a : appLister_()) {
                    std::string key = a.value("exe", "");
                    for (char& ch : key) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (!key.empty() && !byExe.count(key)) byExe[key] = a;
                }
                std::vector<Json> sorted;
                for (auto& [k, a] : byExe) sorted.push_back(a);
                std::sort(sorted.begin(), sorted.end(), [](const Json& x, const Json& y) {
                    std::string a = x.value("name", ""), b = y.value("name", "");
                    for (char& ch : a) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    for (char& ch : b) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    return a < b;
                });
                for (auto& a : sorted) list.push_back(a);
            }
            reply["apps"] = list;
        } else if (cmd == "version") {
            reply = {{"version", FAIDER_VERSION}, {"protocol", FAIDER_PROTOCOL_VERSION}};
        } else if (cmd == "apply") {
            const Json& list = request.at("edits");
            if (!list.is_array()) throw std::runtime_error("\"edits\" isn't a list");
            std::vector<graph::Edit> edits;
            for (const Json& e : list) edits.push_back(editOf(e));
            auto appSources = [this] {
                std::set<std::string> exes;
                for (const auto& n : engine_.graph().nodes())
                    if (n.kind == NodeKind::Source && n.deviceKey.rfind("app:", 0) == 0) exes.insert(lower(n.deviceKey.substr(4)));
                return exes;
            };
            const auto appsBefore = appSources();
            if (auto rejection = engine_.apply(edits))
                return fail(std::string("edit ") + std::to_string(rejection->editIndex) + ": " + graph::toString(rejection->error));
            // A program's source removed: its app rule goes too (else it would come straight back).
            const auto appsNow = appSources();
            const size_t rulesBefore = appRules_.size();
            std::erase_if(appRules_, [&](const AppRule& r) {
                return (appsBefore.count(r.exe) && !appsNow.count(r.exe)) || !engine_.graph().find(NodeId{r.to});
            });
            if (appRules_.size() != rulesBefore) emit({{"event", "appRules"}});
            std::erase_if(colours_, [&](const auto& c) { return !engine_.graph().find(NodeId{c.first}); });
            std::erase_if(solo_, [&](uint32_t id) { return !engine_.graph().find(NodeId{id}); });
            std::erase_if(spacers_, [&](uint32_t id) { return !engine_.graph().find(NodeId{id}); });
            applySolo();
            // (a node gone leaves the order too: a new node given its id later starts afresh)
            std::erase_if(order_, [&](uint32_t id) { return !engine_.graph().find(NodeId{id}); });
            std::erase_if(hotkeys_, [&](const Hotkey& h) { return h.node && !engine_.graph().find(NodeId{h.node}); });
            std::erase_if(ducks_, [&](const Duck& d) { return !engine_.graph().find(NodeId{d.key}) || !engine_.graph().find(NodeId{d.target}); });
            bindPlayers();
            if (onGraphChanged) onGraphChanged();
            emit({{"event", "graph"}});
        } else if (cmd == "undo" || cmd == "redo") {
            auto& from = cmd == "undo" ? undo_ : redo_;
            auto& to = cmd == "undo" ? redo_ : undo_;
            if (from.empty()) return fail(std::string("nothing to ") + cmd);
            Step step = std::move(from.back());
            from.pop_back();
            if (auto why = replay(cmd == "undo" ? step.undo : step.redo); !why.empty()) {
                undo_.clear();
                redo_.clear();
                return fail("couldn't " + cmd + " the " + step.label + " (" + why + "); the history is cleared");
            }
            reply["done"] = step.label;
            emit({{"event", cmd}, {"label", step.label}});
            step.merge.clear();  // (a step undone and redone isn't merged into again)
            to.push_back(std::move(step));
        } else if (cmd == "history") {
            Json u = Json::array(), r = Json::array();
            for (auto it = undo_.rbegin(); it != undo_.rend(); ++it) u.push_back(it->label);
            for (auto it = redo_.rbegin(); it != redo_.rend(); ++it) r.push_back(it->label);
            reply["undo"] = u;
            reply["redo"] = r;
        } else if (cmd == "setColour") {
            const uint32_t node = nodeIdField(request, "node");
            if (!engine_.graph().find(NodeId{node})) return fail("no such node");
            const auto colour = field<std::string>(request, "colour");
            const bool valid = colour.size() == 7 && colour[0] == '#' &&
                               std::all_of(colour.begin() + 1, colour.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
            if (!colour.empty() && !valid) return fail("a colour is #rrggbb");
            if (colour.empty()) colours_.erase(node);
            else colours_[node] = colour;
            emit({{"event", "graph"}});
        } else if (cmd == "setOrder") {
            const Json& list = request.at("nodes");
            if (!list.is_array()) return fail("\"nodes\" isn't a list");
            std::vector<uint32_t> order;
            for (const Json& id : list) {
                if (!id.is_number_integer() || id.get<int64_t>() <= 0 || !engine_.graph().find(NodeId{id.get<uint32_t>()}))
                    return fail("no such node: " + id.dump());
                order.push_back(id.get<uint32_t>());
            }
            order_ = std::move(order);
            emit({{"event", "graph"}});
        } else if (cmd == "loudnessReset") {
            const uint32_t node = nodeIdField(request, "node");
            if (!engine_.loudness(NodeId{node})) return fail("only an output measures loudness");
            engine_.resetLoudness(NodeId{node});
        } else if (cmd == "stack") {
            const uint32_t node = nodeIdField(request, "node");
            if (!engine_.graph().find(NodeId{node})) return fail("no such node");
            auto stack = engine_.stack(NodeId{node});
            reply = {{"node", node}, {"slots", stackJson(node)}, {"input", stack ? stack->inputLevel() : 0.0f}};
        } else if (cmd == "setStack") {
            const uint32_t node = nodeIdField(request, "node");
            const graph::Node* n = engine_.graph().find(NodeId{node});
            if (!n) return fail("no such node");
            if (n->kind == NodeKind::Source) return fail("a source has no stack");
            std::shared_ptr<modifiers::Stack> stack;
            Json slots = request.at("slots");
            if (slots == "output") {  // (a new output's sections: builtin::outputStrip)
                slots = Json::array();
                for (const auto& slot : builtin::outputStrip()) slots.push_back({{"modifier", slot.modifier->id}, {"bypassed", slot.bypassed}});
            }
            if (auto why = buildStack(*n, slots, stack); !why.empty()) return fail(why);
            if (engine_.setStack(NodeId{node}, stack) != engine::EngineError::None) return fail("the stack doesn't fit the node");
            emit({{"event", "stack"}, {"node", node}});
            // Echo cancel with no key: what the speakers play (the first output that isn't the mic
            // cable and that this strip doesn't feed), as its reference.
            bool aec = false;
            for (size_t i = 0; i < stack->size(); ++i) aec = aec || std::string(stack->at(i).id()) == "dev.faider.aec";
            if (aec && !engine_.graph().keyOf(NodeId{node})) {
                auto isCable = [&](const std::string& deviceKey) {
                    if (devices_)
                        for (const auto& d : devices_->backend().list())
                            if (d.id == deviceKey) return lower(d.name).find("cable") != std::string::npos;
                    return false;
                };
                std::vector<uint32_t> outputs;
                for (const auto& o : engine_.graph().nodes())
                    if (o.kind == NodeKind::Output && !isCable(o.deviceKey)) outputs.push_back(o.id.value);
                for (uint32_t out : outputs) {
                    const Json r = handle(Json{{"cmd", "apply"}, {"edits", {{{"op", "connectKey"}, {"from", out}, {"to", node}}}}});
                    if (r.value("ok", false)) {
                        reply["key"] = out;
                        break;
                    }
                }
            }
        } else if (cmd == "setParam" || cmd == "setBypassed") {
            const uint32_t node = nodeIdField(request, "node");
            const auto slot = field<uint32_t>(request, "slot");
            auto stack = engine_.stack(NodeId{node});
            if (!stack || slot >= stack->size()) return fail("no such slot");
            engine::EngineError e;
            if (cmd == "setParam") {
                const auto param = field<uint32_t>(request, "param");
                const auto value = field<float>(request, "value");
                // Checked here so a bad request is refused now, not dropped on the audio thread.
                faider_param_info info{};
                bool found = false;
                for (uint32_t i = 0; i < stack->at(slot).paramCount() && !found; ++i)
                    found = stack->at(slot).paramInfo(i, info) && info.id == param;
                if (!found) return fail("no such parameter");
                if (info.flags & FAIDER_PARAM_OUTPUT) return fail("that parameter is read-only");
                if (!(value == value)) return fail("not a number");
                e = engine_.setParam(NodeId{node}, slot, param, value);
                if (e == engine::EngineError::None)
                    emit({{"event", "param"}, {"node", node}, {"slot", slot}, {"param", param}, {"value", value}});
            } else {
                const bool bypassed = field<bool>(request, "bypassed");
                e = engine_.setBypassed(NodeId{node}, slot, bypassed);
                if (e == engine::EngineError::None) emit({{"event", "bypass"}, {"node", node}, {"slot", slot}, {"bypassed", bypassed}});
            }
            if (e == engine::EngineError::QueueFull) return fail("busy: try again");
            if (e != engine::EngineError::None) return fail("no such slot");
        } else if (cmd == "setFader" || cmd == "setMute" || cmd == "setPan") {
            const uint32_t node = nodeIdField(request, "node");
            const engine::EngineError e = cmd == "setFader" ? engine_.setFader(NodeId{node}, field<float>(request, "db"))
                                          : cmd == "setPan" ? engine_.setPan(NodeId{node}, field<float>(request, "pan"))
                                                            : engine_.setMuted(NodeId{node}, field<bool>(request, "muted"));
            if (e == engine::EngineError::UnknownNode) return fail("no such node");
            if (e != engine::EngineError::None) return fail("a source has no fader");
            if (cmd == "setFader") emit({{"event", "fader"}, {"node", node}, {"db", engine_.fader(NodeId{node})}});
            else if (cmd == "setPan") emit({{"event", "pan"}, {"node", node}, {"pan", engine_.pan(NodeId{node})}});
            else emit({{"event", "mute"}, {"node", node}, {"muted", engine_.muted(NodeId{node})}});
        } else if (cmd == "modifiers") {
            Json list = Json::array();
            for (const auto* d : builtin::all()) list.push_back({{"id", d->id}, {"name", d->name}, {"vendor", d->vendor}, {"builtin", true}});
            if (extensions_)
                for (const auto* d : extensions_->all())
                    list.push_back({{"id", d->id}, {"name", d->name}, {"vendor", d->vendor}, {"builtin", false}, {"format", "extension"}});
            if (catalog_)
                for (const auto* d : catalog_->all())
                    list.push_back({{"id", d->id}, {"name", d->name}, {"vendor", d->vendor}, {"builtin", false},
                                    {"format", hosts::toString(hosts::infoOf(d)->format)}});
            reply["modifiers"] = list;
        } else if (cmd == "meters") {
            Json nodes = Json::object();
            for (const auto& n : engine_.graph().nodes()) {
                auto stack = engine_.stack(n.id);
                const auto [left, right] = engine_.levels(n.id);
                if (!stack) {  // a source: what it plays now
                    nodes[std::to_string(n.id.value)] = {{"level", engine_.level(n.id)}, {"left", left}, {"right", right}};
                    continue;
                }
                Json slots = Json::array();
                for (size_t i = 0; i < stack->size(); ++i) slots.push_back(stack->at(i).level());
                Json m = {{"input", stack->inputLevel()}, {"level", engine_.level(n.id)}, {"left", left}, {"right", right},
                          {"output", stack->size() ? stack->at(stack->size() - 1).level() : stack->inputLevel()}, {"slots", slots}};
                if (const auto* l = engine_.loudness(n.id))
                    m["loudness"] = {{"momentary", l->momentary()}, {"shortTerm", l->shortTerm()}, {"integrated", l->integrated()}};
                nodes[std::to_string(n.id.value)] = m;
            }
            reply["meters"] = nodes;
        } else if (cmd == "devices" || cmd == "setVolume" || cmd == "setMuted" || cmd == "setDefault" || cmd == "deviceFormats" ||
                   cmd == "setFormat" || cmd == "setEnabled") {
            if (!devices_) return fail("device control isn't available");
            auto formatJson = [](const devices::DeviceFormat& f) {
                return Json{{"rate", f.sampleRate}, {"bits", f.bits}, {"channels", f.channels}, {"float", f.floating}};
            };
            if (cmd == "devices") {
                Json list = Json::array();
                for (const auto& d : devices_->backend().list()) {
                    Json j = {{"id", d.id}, {"name", d.name}, {"flow", d.flow == devices::Flow::Render ? "playback" : "recording"},
                              {"present", d.present}, {"enabled", d.enabled}};
                    if (auto s = devices_->backend().state(d.id)) {
                        j["volume"] = s->volume;
                        j["muted"] = s->muted;
                        j["default"] = {{"console", s->defaultFor[0]}, {"multimedia", s->defaultFor[1]}, {"communications", s->defaultFor[2]}};
                    }
                    if (d.present)
                        if (auto f = devices_->backend().format(d.id)) j["format"] = formatJson(*f);
                    list.push_back(j);
                }
                reply["devices"] = list;
            } else if (cmd == "deviceFormats") {
                Json list = Json::array();
                for (const auto& f : devices_->backend().formats(field<std::string>(request, "device"))) list.push_back(formatJson(f));
                reply["formats"] = list;
            } else {
                const auto id = field<std::string>(request, "device");
                devices::DeviceError e = devices::DeviceError::None;
                if (cmd == "setVolume") e = devices_->setVolume(id, field<float>(request, "value"));
                else if (cmd == "setMuted") e = devices_->setMuted(id, field<bool>(request, "muted"));
                else if (cmd == "setEnabled") e = devices_->setEnabled(id, field<bool>(request, "enabled"));
                else if (cmd == "setFormat") {
                    const Json& f = request.at("format");
                    e = devices_->setFormat(id, {field<uint32_t>(f, "rate"), field<uint32_t>(f, "bits"), field<uint32_t>(f, "channels"),
                                                 f.value("float", false)});
                } else {
                    const auto role = field<std::string>(request, "role");
                    const int r = role == "console" ? 0 : role == "multimedia" ? 1 : role == "communications" ? 2 : -1;
                    if (r < 0) return fail("unknown role");
                    e = devices_->setDefault(id, static_cast<devices::Role>(r));
                }
                if (e != devices::DeviceError::None) return fail(devices::toString(e));
                if (cmd == "setMuted") emit({{"event", "deviceMuted"}, {"device", id}, {"muted", field<bool>(request, "muted")}});
                if (cmd == "setEnabled" || cmd == "setFormat") emit({{"event", "devices"}});
            }
        } else if (cmd == "rateSync") {
            // Which devices are kept at the clock's rate (ids of those present), and why any can't be.
            Json list = Json::array(), errors = Json::object();
            if (devices_)
                for (const auto& k : rateSync_)
                    if (auto d = devices_->resolve(k)) list.push_back(d->id);
            for (const auto& [id, why] : rateSyncErrors_) errors[id] = why;
            reply["all"] = rateSyncAll_;
            reply["devices"] = list;
            reply["errors"] = errors;
            reply["rate"] = static_cast<uint32_t>(std::lround(engine_.sampleRate()));
        } else if (cmd == "autoDevices") {
            reply["on"] = autoDevices_;
        } else if (cmd == "setAutoDevices") {
            autoDevices_ = field<bool>(request, "on");
            deviceGoneSince_.clear();
            devicePresentKnown_ = false;  // (from now: what's connected next)
            followPending_ = true;
            reply["on"] = autoDevices_;
        } else if (cmd == "setRateSync") {
            if (!devices_) return fail("device control isn't available");
            if (request.contains("all")) {
                rateSyncAll_ = field<bool>(request, "all");
            } else {
                const auto id = field<std::string>(request, "device");
                const bool on = field<bool>(request, "on");
                std::optional<devices::DeviceInfo> found;
                for (const auto& d : devices_->backend().list())
                    if (d.id == id) found = d;
                if (!found) return fail("no such device");
                std::erase_if(rateSync_, [&](const devices::DeviceKey& k) { return k.id == id || (k.flow == found->flow && k.name == found->name); });
                if (on) rateSync_.push_back({found->id, found->name, found->flow});
            }
            syncRates();
            emit({{"event", "rateSync"}});
        } else if (cmd == "midiMappings") {
            Json list = Json::array();
            const double at = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            for (const auto& m : midi_) {
                Json j = toJson(m);
                j["moved"] = m.movedAt > 0.0 && at - m.movedAt < 0.4;  // (its control moved just now)
                list.push_back(std::move(j));
            }
            reply["mappings"] = list;
            reply["learning"] = learning_.has_value();
            if (learning_) reply["learningTarget"] = toJson(MidiMapping{{}, *learning_})["target"];
            if (!lastMidi_.is_null()) reply["last"] = lastMidi_;
        } else if (cmd == "midiMap") {
            MidiMapping m = mappingFromJson(request.at("mapping"));
            if (!engine_.graph().find(NodeId{m.target.node})) return fail("no such node");
            midi_.push_back(m);
            reply["index"] = midi_.size() - 1;
        } else if (cmd == "midiUnmap") {
            const auto index = field<size_t>(request, "index");
            if (index >= midi_.size()) return fail("no such mapping");
            midi_.erase(midi_.begin() + static_cast<std::ptrdiff_t>(index));
        } else if (cmd == "midiLearn") {
            MidiTarget t = targetFromJson(request.at("target"));
            if (!engine_.graph().find(NodeId{t.node})) return fail("no such node");
            learning_ = t;
        } else if (cmd == "midiCancelLearn") {
            learning_.reset();
        } else if (cmd == "midiClear") {
            midi_.clear();
            learning_.reset();
        } else if (cmd == "midiDevices") {
            reply["devices"] = midiDevices_;
        } else if (cmd == "scenes") {
            Json names = Json::array();
            for (const auto& [name, scene] : scenes_) names.push_back(name);
            reply["scenes"] = names;
            reply["gliding"] = !glides_.empty();
        } else if (cmd == "sceneSave") {
            const auto name = field<std::string>(request, "name");
            if (name.empty()) return fail("a scene needs a name");
            scenes_[name] = snapshot();
        } else if (cmd == "sceneRecall") {
            const auto name = field<std::string>(request, "name");
            auto it = scenes_.find(name);
            if (it == scenes_.end()) return fail("no scene called " + name);
            const double glide = request.value("glide", 0.0);
            if (!(glide >= 0.0 && glide <= 60.0)) return fail("glide is 0..60 seconds");
            if (auto why = recall(it->second, glide); !why.empty()) return fail(why);
            emit({{"event", "scene"}, {"name", name}});
        } else if (cmd == "sceneDelete") {
            if (!scenes_.erase(field<std::string>(request, "name"))) return fail("no such scene");
        } else if (cmd == "record") {
            const uint32_t node = nodeIdField(request, "node");
            const graph::Node* n = engine_.graph().find(NodeId{node});
            if (!n) return fail("no such node");
            if (recordings_.count(node) && recordings_[node]->recording()) return fail("already recording that");
            auto recorder = std::make_shared<engine::Recorder>();
            std::string why;
            std::string path = request.value("path", std::string());
            if (path.empty()) path = recordPath(node);
            if (path.empty()) return fail("no path (and no record folder)");
            if (!recorder->start(path, n->channels, engine_.sampleRate(), why)) return fail(why);
            engine_.setTap(NodeId{node}, recorder);
            recordings_[node] = recorder;
            emit({{"event", "recording"}, {"node", node}, {"recording", true}});
        } else if (cmd == "recordStop") {
            const uint32_t node = nodeIdField(request, "node");
            auto it = recordings_.find(node);
            if (it == recordings_.end()) return fail("not recording that");
            engine_.setTap(NodeId{node}, nullptr);
            it->second->stop();  // (the audio thread may still hold it a block longer: its writes are ignored)
            reply["path"] = it->second->path();
            reply["seconds"] = it->second->seconds();
            reply["dropped"] = it->second->framesDropped();
            const std::string path = it->second->path();
            recordings_.erase(it);
            emit({{"event", "recording"}, {"node", node}, {"recording", false}});
            if (onRecorded) onRecorded(node, path);
        } else if (cmd == "recordAll") {
            // Every strip at once (a file each), from the same moment.
            if (recordFolder_.empty()) return fail("no record folder");
            Json started = Json::array();
            for (const auto& n : engine_.graph().nodes()) {
                if (n.kind == NodeKind::Source || (recordings_.count(n.id.value) && recordings_[n.id.value]->recording())) continue;
                Json r = handle(Json{{"cmd", "record"}, {"node", n.id.value}});
                if (!r.value("ok", false)) return r;
                started.push_back(n.id.value);
            }
            reply["nodes"] = started;
        } else if (cmd == "recordAllStop") {
            std::vector<uint32_t> nodes;
            for (const auto& [node, r] : recordings_) nodes.push_back(node);
            Json stopped = Json::array();
            for (uint32_t node : nodes) {
                handle(Json{{"cmd", "recordStop"}, {"node", node}});
                stopped.push_back(node);
            }
            reply["nodes"] = stopped;
        } else if (cmd == "recordings") {
            Json list = Json::array();
            for (const auto& [node, r] : recordings_)
                list.push_back({{"node", node}, {"path", r->path()}, {"seconds", r->seconds()}, {"dropped", r->framesDropped()},
                                {"recording", r->recording()}});
            reply["recordings"] = list;
        } else if (cmd == "replayArm") {
            const uint32_t node = nodeIdField(request, "node");
            const graph::Node* n = engine_.graph().find(NodeId{node});
            if (!n) return fail("no such node");
            const double seconds = request.value("seconds", 60.0);
            if (!(seconds >= 5.0 && seconds <= 600.0)) return fail("seconds: 5 to 600");
            if (replay_ && engine_.graph().find(NodeId{replayNode_})) engine_.setTap(NodeId{replayNode_}, nullptr, 1);
            replay_ = std::make_shared<engine::ReplayBuffer>(n->channels, engine_.sampleRate(), seconds);
            replayNode_ = node;
            engine_.setTap(NodeId{node}, replay_, 1);
            emit({{"event", "replay"}, {"node", node}, {"armed", true}});
        } else if (cmd == "replayDisarm") {
            if (replay_ && engine_.graph().find(NodeId{replayNode_})) engine_.setTap(NodeId{replayNode_}, nullptr, 1);
            replay_.reset();
            emit({{"event", "replay"}, {"node", replayNode_}, {"armed", false}});
            replayNode_ = 0;
        } else if (cmd == "replay") {
            if (replay_ && !engine_.graph().find(NodeId{replayNode_})) replay_.reset();  // (its strip has gone)
            reply["armed"] = replay_ != nullptr;
            if (replay_) {
                reply["node"] = replayNode_;
                reply["seconds"] = replay_->seconds();
                reply["filled"] = replay_->filled();
            }
        } else if (cmd == "replaySave" || cmd == "replayToPad") {
            if (!replay_ || !engine_.graph().find(NodeId{replayNode_})) return fail("instant replay isn't on");
            const graph::Node* n = engine_.graph().find(NodeId{replayNode_});
            std::string path = request.value("path", std::string());
            if (path.empty()) {
                std::string folder = recordFolder_;
                if (folder.empty()) return fail("no path (and no record folder)");
                std::string name = "Replay " + n->name;
                for (char& ch : name)
                    if (std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) ch = '_';
                const std::time_t now = std::time(nullptr);
                std::tm local{};
                localtime_s(&local, &now);
                char stamp[32];
                std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", &local);
                path = folder + "\\" + name + " " + stamp + ".wav";
            }
            std::string why;
            double seconds = 0.0;
            if (!replay_->save(path, seconds, why)) return fail(why);
            reply["path"] = path;
            reply["seconds"] = seconds;
            if (cmd == "replayToPad") {
                // (kept as a WAV: the pad reads it now, and the session finds it again)
                Json r = handle(Json{{"cmd", "padLoad"}, {"node", request.at("node")}, {"pad", request.at("pad")}, {"path", path}});
                if (!r.value("ok", false)) return r;
            } else {
                emit({{"event", "replaySaved"}, {"path", path}, {"seconds", seconds}});
                if (onRecorded) onRecorded(replayNode_, path);
            }
        } else if (cmd == "padLoad") {            auto* p = padsOf(request);
            if (!opener_) return fail("there's no file decoder here");
            std::string why;
            if (!p->load(field<uint32_t>(request, "pad"), field<std::string>(request, "path"), why)) return fail(why);
        } else if (cmd == "padTrigger") {
            const auto pad = field<uint32_t>(request, "pad");
            if (!padsOf(request)->trigger(pad, request.value("gain", 1.0f))) return fail("pad " + std::to_string(pad) + " is empty");
            emit({{"event", "pad"}, {"node", request["node"]}, {"pad", pad}});
        } else if (cmd == "padRelease") {
            padsOf(request)->release(field<uint32_t>(request, "pad"));
        } else if (cmd == "padOptions") {
            auto* p = padsOf(request);
            const auto pad = field<uint32_t>(request, "pad");
            if (pad >= engine::PadPlayer::kPads) return fail("no such pad");
            if (!p->setOptions(pad, padOptionsOf(request, p->options(pad)))) return fail("busy: try again");
            reply["options"] = padOptionsJson(p->options(pad));
            emit({{"event", "padOptions"}, {"node", request["node"]}, {"pad", pad}});
        } else if (cmd == "padStop") {
            padsOf(request)->stop(request.value("pad", engine::PadPlayer::kPads));
        } else if (cmd == "pads") {
            auto* p = padsOf(request);
            Json list = Json::array();
            for (uint32_t i = 0; i < engine::PadPlayer::kPads; ++i)
                if (!p->path(i).empty()) list.push_back({{"pad", i}, {"path", p->path(i)}, {"seconds", p->seconds(i)}, {"options", padOptionsJson(p->options(i))}});
            reply["pads"] = list;
            reply["voices"] = p->voices();
        } else if (cmd == "tapeAdd") {
            if (!opener_) return fail("there's no file decoder here");
            tapeOf(request)->add(field<std::string>(request, "path"));
        } else if (cmd == "tapeClear") {
            tapeOf(request)->clear();
        } else if (cmd == "tapePlay" || cmd == "tapePause") {
            tapeOf(request)->play(cmd == "tapePlay");
            emit({{"event", "tape"}, {"node", request["node"]}, {"playing", cmd == "tapePlay"}});
        } else if (cmd == "tapeNext") {
            tapeOf(request)->next();
        } else if (cmd == "tape") {
            auto* t = tapeOf(request);
            reply["playlist"] = t->playlist();
            reply["playing"] = t->playing();
            reply["current"] = t->current();
            reply["position"] = t->position();
            if (auto e = t->lastError(); !e.empty()) reply["warning"] = e;
        } else if (cmd == "oscTargets") {
            Json list = Json::array();
            for (const auto& t : oscTargets_) list.push_back({{"host", t.host}, {"port", t.port}, {"meters", t.meters}});
            reply["targets"] = list;
        } else if (cmd == "oscTargetAdd") {
            const auto host = field<std::string>(request, "host");
            const auto port = field<int>(request, "port");
            if (host.empty() || port <= 0 || port > 65535) return fail("a target is a host and a port (1..65535)");
            const int meters = request.value("meters", 0);
            if (meters < 0 || meters > 30) return fail("meters: 0..30 a second");
            oscTargets_.push_back({host, static_cast<uint16_t>(port), meters});
        } else if (cmd == "oscSync") {
            oscSync();
        } else if (cmd == "oscLog") {
            Json messages = Json::array();
            for (const Json& m : oscLog_) messages.push_back(m);
            reply["messages"] = messages;
        } else if (cmd == "oscTargetRemove") {
            const auto index = field<size_t>(request, "index");
            if (index >= oscTargets_.size()) return fail("no such target");
            oscTargets_.erase(oscTargets_.begin() + static_cast<std::ptrdiff_t>(index));
        } else if (cmd == "obsConnect") {
            obsHost_ = request.value("host", obsHost_);
            obsPort_ = static_cast<uint16_t>(request.value("port", static_cast<int>(obsPort_)));
            std::string why;
            if (!obs_->connect(obsHost_, obsPort_, request.value("password", ""), why, 2000)) return fail(why);
        } else if (cmd == "obsStatus") {
            reply["connected"] = obs_->connected();
            reply["host"] = obsHost_;
            reply["port"] = obsPort_;
        } else if (cmd == "obsRules") {
            Json in = Json::array(), out = Json::array();
            for (const auto& r : obsBridge_->rules()) in.push_back({{"event", r.event}, {"match", r.match}, {"command", r.command}});
            for (const auto& r : obsBridge_->outRules()) out.push_back({{"match", r.match}, {"request", r.request}, {"data", r.data}});
            reply["fromObs"] = in;
            reply["fromFaider"] = out;
        } else if (cmd == "obsRuleAdd") {
            const auto from = field<std::string>(request, "from");
            if (from == "obs") {
                const Json match = request.value("match", Json::object()), command = request.at("command");
                if (!match.is_object() || !command.is_object()) return fail("match and command are objects");
                obsBridge_->add(ObsRule{field<std::string>(request, "event"), match, command});
            } else if (from == "faider") {
                const Json match = request.value("match", Json::object()), data = request.value("data", Json::object());
                if (!match.is_object() || !data.is_object()) return fail("match and data are objects");
                obsBridge_->add(ObsOutRule{match, field<std::string>(request, "request"), data});
            } else {
                return fail("\"from\" is obs or faider");
            }
        } else if (cmd == "obsRuleRemove") {
            const auto from = field<std::string>(request, "from");
            const auto index = field<size_t>(request, "index");
            const size_t count = from == "obs" ? obsBridge_->rules().size() : obsBridge_->outRules().size();
            if (index >= count) return fail("no such rule");
            if (from == "obs") obsBridge_->removeRule(index);
            else obsBridge_->removeOutRule(index);
        } else if (cmd == "session") {
            reply["session"] = session();
        } else if (cmd == "loadSession") {
            if (auto why = loadSession(request.at("session")); !why.empty()) return fail(why);
        } else {
            return fail("unknown command \"" + cmd + "\"");
        }
    } catch (const std::exception& e) {
        return fail(e.what());
    }
    reply["ok"] = true;
    return reply;
}

std::string Controller::handle(const std::string& request) {
    Json parsed = Json::parse(request, nullptr, false);
    Json reply = parsed.is_discarded() ? fail("not JSON") : handle(parsed);
    if (!parsed.is_discarded() && parsed.is_object() && parsed.contains("id")) reply["id"] = parsed["id"];
    return reply.dump();
}

std::optional<Json> Controller::fromOsc(const OscMessage& m) {
    auto num = [&](size_t i) -> std::optional<double> {
        if (i >= m.args.size()) return std::nullopt;
        if (auto* v = std::get_if<int32_t>(&m.args[i])) return *v;
        if (auto* v = std::get_if<float>(&m.args[i])) return *v;
        return std::nullopt;
    };
    auto flag = [&](size_t i) -> std::optional<bool> {
        if (i >= m.args.size()) return std::nullopt;
        if (auto* v = std::get_if<bool>(&m.args[i])) return *v;
        if (auto n = num(i)) return *n >= 0.5;
        return std::nullopt;
    };
    auto text = [&](size_t i) -> std::optional<std::string> {
        if (i < m.args.size())
            if (auto* v = std::get_if<std::string>(&m.args[i])) return *v;
        return std::nullopt;
    };
    if (m.address == "/faider/param" && num(0) && num(1) && num(2) && num(3))
        return Json{{"cmd", "setParam"}, {"node", static_cast<int64_t>(*num(0))}, {"slot", static_cast<int64_t>(*num(1))},
                    {"param", static_cast<int64_t>(*num(2))}, {"value", *num(3)}};
    if (m.address == "/faider/bypass" && num(0) && num(1) && flag(2))
        return Json{{"cmd", "setBypassed"}, {"node", static_cast<int64_t>(*num(0))}, {"slot", static_cast<int64_t>(*num(1))}, {"bypassed", *flag(2)}};
    if (m.address == "/faider/fader" && num(0) && num(1))
        return Json{{"cmd", "setFader"}, {"node", static_cast<int64_t>(*num(0))}, {"db", *num(1)}};
    if (m.address == "/faider/pan" && num(0) && num(1))
        return Json{{"cmd", "setPan"}, {"node", static_cast<int64_t>(*num(0))}, {"pan", *num(1)}};
    if (m.address == "/faider/volume" && text(0) && num(1)) return Json{{"cmd", "setVolume"}, {"device", *text(0)}, {"value", *num(1)}};
    if (m.address == "/faider/mute" && text(0) && flag(1)) return Json{{"cmd", "setMuted"}, {"device", *text(0)}, {"muted", *flag(1)}};
    return std::nullopt;
}

namespace {
// An OSC address segment or a name, as matched: letters and digits only, lower case.
std::string oscKey(const std::string& s) {
    std::string out;
    for (unsigned char ch : s)
        if (std::isalnum(ch)) out += static_cast<char>(std::tolower(ch));
        else if (ch >= 0x80) out += static_cast<char>(ch);  // (other scripts kept as they are)
    return out;
}
// "3" -> 3; anything else -> -1.
long oscNumber(const std::string& s) {
    if (s.empty() || s.size() > 9 || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); })) return -1;
    return std::stol(s);
}
// JUCE's skew for a fader whose middle is -12 dB (as the console's faders are drawn).
double faderSkew() {
    return std::log(0.5) / std::log((-12.0 - engine::kFaderMin) / (engine::kFaderMax - engine::kFaderMin));
}
}  // namespace

float Controller::volumeToDb(double volume) {
    if (!(volume > 0.0)) return engine::kFaderMin;
    const double p = std::exp(std::log(std::min(volume, 1.0)) / faderSkew());
    return static_cast<float>(engine::kFaderMin + (engine::kFaderMax - engine::kFaderMin) * p);
}

double Controller::dbToVolume(float db) {
    const double n = (std::clamp(db, engine::kFaderMin, engine::kFaderMax) - engine::kFaderMin) / (engine::kFaderMax - engine::kFaderMin);
    return n <= 0.0 ? 0.0 : std::pow(n, faderSkew());
}

std::optional<uint32_t> Controller::oscNode(const std::string& segment, bool strips, bool sources) const {
    if (const long id = oscNumber(segment); id >= 0) {
        const graph::Node* n = engine_.graph().find(NodeId{static_cast<uint32_t>(id)});
        if (n && (n->kind == NodeKind::Source ? sources : strips)) return n->id.value;
    }
    const std::string key = oscKey(segment);
    if (key.empty()) return std::nullopt;
    for (bool wantSource : {false, true}) {
        if (wantSource ? !sources : !strips) continue;
        for (const auto& n : engine_.graph().nodes())
            if ((n.kind == NodeKind::Source) == wantSource && oscKey(n.name) == key) return n.id.value;
    }
    return std::nullopt;
}

std::optional<Json> Controller::oscCommand(const OscMessage& m) const {
    std::vector<std::string> p;
    for (size_t at = 0; at <= m.address.size();) {
        const size_t slash = std::min(m.address.find('/', at), m.address.size());
        if (slash > at) p.push_back(m.address.substr(at, slash - at));
        at = slash + 1;
    }
    if (p.size() < 2 || p[0] != "faider") return std::nullopt;
    auto num = [&](size_t i) -> std::optional<double> {
        if (i >= m.args.size()) return std::nullopt;
        if (auto* v = std::get_if<int32_t>(&m.args[i])) return *v;
        if (auto* v = std::get_if<float>(&m.args[i])) return *v;
        return std::nullopt;
    };
    auto flag = [&](size_t i) -> std::optional<bool> {
        if (i >= m.args.size()) return std::nullopt;
        if (auto* v = std::get_if<bool>(&m.args[i])) return *v;
        if (auto n = num(i)) return *n >= 0.5;
        return std::nullopt;
    };
    auto text = [&](size_t i) -> std::optional<std::string> {
        if (i < m.args.size())
            if (auto* v = std::get_if<std::string>(&m.args[i])) return *v;
        return std::nullopt;
    };
    const bool letGo = flag(0).has_value() && !*flag(0);  // (a button's release: one-shots ignore it)
    const std::string& what = p[1];

    if (what == "cmd" && p.size() == 2 && text(0)) {
        Json j = Json::parse(*text(0), nullptr, false);
        if (j.is_object()) return j;
        return std::nullopt;
    }
    if (what == "sync" && p.size() == 2) {
        if (letGo) return std::nullopt;
        return Json{{"cmd", "oscSync"}};
    }
    if ((what == "undo" || what == "redo") && p.size() == 2) {
        if (letGo) return std::nullopt;
        return Json{{"cmd", what}};
    }
    if (what == "strip" && p.size() >= 4) {
        const auto node = oscNode(p[2], true, false);
        if (!node) return std::nullopt;
        const std::string& f = p[3];
        if (p.size() == 4) {
            if (f == "fader" && num(0)) return Json{{"cmd", "setFader"}, {"node", *node}, {"db", *num(0)}};
            if (f == "volume" && num(0)) return Json{{"cmd", "setFader"}, {"node", *node}, {"db", volumeToDb(*num(0))}};
            if (f == "mute" && flag(0)) return Json{{"cmd", "setMute"}, {"node", *node}, {"muted", *flag(0)}};
            if (f == "on" && flag(0)) return Json{{"cmd", "setMute"}, {"node", *node}, {"muted", !*flag(0)}};
            if (f == "solo" && flag(0)) return Json{{"cmd", "setSolo"}, {"node", *node}, {"solo", *flag(0)}};
            if (f == "pan" && num(0)) return Json{{"cmd", "setPan"}, {"node", *node}, {"pan", *num(0)}};
            if (f == "record" && flag(0)) {
                if (!*flag(0)) return Json{{"cmd", "recordStop"}, {"node", *node}};
                if (recordFolder_.empty()) return std::nullopt;
                return Json{{"cmd", "record"}, {"node", *node}, {"path", recordPath(*node)}};
            }
            return std::nullopt;
        }
        if (p.size() == 6 && f == "section") {
            const long slot = oscNumber(p[4]);
            if (slot < 1) return std::nullopt;
            if (p[5] == "in" && flag(0))
                return Json{{"cmd", "setBypassed"}, {"node", *node}, {"slot", slot - 1}, {"bypassed", !*flag(0)}};
            const long param = oscNumber(p[5]);
            if (param >= 1 && num(0))
                return Json{{"cmd", "setParam"}, {"node", *node}, {"slot", slot - 1}, {"param", param - 1}, {"value", *num(0)}};
        }
        return std::nullopt;
    }
    if (what == "macro" && p.size() == 3) {
        if (letGo) return std::nullopt;
        for (const auto& [name, steps] : macros_)
            if (oscKey(name) == oscKey(p[2])) return Json{{"cmd", "macroRun"}, {"name", name}};
        return std::nullopt;
    }
    if (what == "scene" && p.size() == 3) {
        if (letGo) return std::nullopt;
        for (const auto& [name, scene] : scenes_)
            if (oscKey(name) == oscKey(p[2])) {
                Json c = {{"cmd", "sceneRecall"}, {"name", name}};
                if (num(0) && *num(0) > 1.0) c["glide"] = *num(0);  // (1: a button's press, not a glide)
                return c;
            }
        return std::nullopt;
    }
    if (what == "pad" && p.size() == 4) {
        if (letGo) return std::nullopt;
        const auto node = oscNode(p[2], false, true);
        if (!node) return std::nullopt;
        if (p[3] == "stop") return Json{{"cmd", "padStop"}, {"node", *node}};
        const long pad = oscNumber(p[3]);
        if (pad >= 1) return Json{{"cmd", "padTrigger"}, {"node", *node}, {"pad", pad - 1}};
        return std::nullopt;
    }
    if (what == "tape" && p.size() == 4) {
        if (letGo) return std::nullopt;
        const auto node = oscNode(p[2], false, true);
        if (!node) return std::nullopt;
        if (p[3] == "play") return Json{{"cmd", "tapePlay"}, {"node", *node}};
        if (p[3] == "pause") return Json{{"cmd", "tapePause"}, {"node", *node}};
        if (p[3] == "next") return Json{{"cmd", "tapeNext"}, {"node", *node}};
        return std::nullopt;
    }
    if (what == "route" && p.size() == 4) {
        const auto from = oscNode(p[2], true, true), to = oscNode(p[3], true, false);
        if (!from || !to) return std::nullopt;
        const bool want = flag(0).value_or(true);
        if (want == engine_.graph().hasEdge(NodeId{*from}, NodeId{*to})) return std::nullopt;  // (as it is already)
        return Json{{"cmd", "apply"}, {"edits", {{{"op", want ? "connect" : "disconnect"}, {"from", *from}, {"to", *to}}}}};
    }
    return fromOsc(m);  // (the addresses by id)
}

// ---- solo

// While anything's soloed: a channel or bus is cut unless it's soloed, feeds a soloed one (on any
// path), or is fed by one. Outputs are never cut.
void Controller::applySolo() {
    const graph::Graph& g = engine_.graph();
    std::set<uint32_t> keep(solo_.begin(), solo_.end());
    if (!solo_.empty()) {
        auto walk = [&](bool down) {
            std::vector<uint32_t> todo(solo_.begin(), solo_.end());
            std::set<uint32_t> seen(solo_.begin(), solo_.end());
            while (!todo.empty()) {
                const uint32_t at = todo.back();
                todo.pop_back();
                for (const auto& e : g.edges()) {
                    if (e.key) continue;  // (a sidechain carries no sound onward)
                    const uint32_t next = down ? (e.from.value == at ? e.to.value : 0) : (e.to.value == at ? e.from.value : 0);
                    if (next && seen.insert(next).second) {
                        keep.insert(next);
                        todo.push_back(next);
                    }
                }
            }
        };
        walk(true);
        walk(false);
    }
    for (const auto& n : g.nodes()) {
        if (n.kind == NodeKind::Source) continue;
        const bool cut = !solo_.empty() && n.kind != NodeKind::Output && !keep.count(n.id.value);
        if (engine_.soloCut(n.id) != cut) engine_.setSoloCut(n.id, cut);
    }
}

// ---- ducking

Controller::Duck Controller::duckOf(const Json& j) const {
    if (!j.is_object()) throw std::runtime_error("a duck is {key, target, db?, hold?, release?}");
    Duck d;
    d.key = nodeIdField(j, "key");
    d.target = nodeIdField(j, "target");
    const graph::Node* key = engine_.graph().find(NodeId{d.key});
    const graph::Node* target = engine_.graph().find(NodeId{d.target});
    if (!key || !target) throw std::runtime_error("no such node");
    if (target->kind == NodeKind::Source) throw std::runtime_error("a source can't be ducked (it has no fader)");
    if (d.key == d.target) throw std::runtime_error("a strip can't duck itself");
    d.db = j.value("db", -12.0f);
    d.hold = j.value("hold", 0.3);
    d.release = j.value("release", 1.0);
    if (!(d.db >= -60.0f && d.db <= 0.0f)) throw std::runtime_error("db: -60..0");
    if (!(d.hold >= 0.0 && d.hold <= 5.0)) throw std::runtime_error("hold: 0..5 seconds");
    if (!(d.release >= 0.0 && d.release <= 10.0)) throw std::runtime_error("release: 0..10 seconds");
    return d;
}

Json Controller::duckJson(const Duck& d) {
    return {{"key", d.key}, {"target", d.target}, {"db", d.db}, {"hold", d.hold}, {"release", d.release}};
}

// Each duck follows its key; a target ducked by several goes down by the most.
void Controller::runDucks() {
    if (ducks_.empty()) return;
    const auto now = std::chrono::steady_clock::now();
    std::map<uint32_t, float> down;
    for (auto& d : ducks_) {
        const double dt = d.last == std::chrono::steady_clock::time_point{} ? 0.0 : std::chrono::duration<double>(now - d.last).count();
        d.last = now;
        if (engine_.level(NodeId{d.key}) > 0.01f) {  // (over -40 dB: down at once)
            d.quietSince = {};
            d.now = d.db;
        } else if (d.now < 0.0f) {
            if (d.quietSince == std::chrono::steady_clock::time_point{}) d.quietSince = now;
            if (std::chrono::duration<double>(now - d.quietSince).count() >= d.hold)
                d.now = d.release <= 0.0 ? 0.0f : std::min(0.0f, d.now + static_cast<float>(-d.db * dt / d.release));
        }
        auto [it, added] = down.try_emplace(d.target, d.now);
        if (!added) it->second = std::min(it->second, d.now);
    }
    for (const auto& [target, db] : down)
        if (engine_.duck(NodeId{target}) != db) engine_.setDuck(NodeId{target}, db);
}

// ---- macros and triggers

Json Controller::macroStepsOf(const Json& j) {
    if (!j.is_array() || j.size() > 200) throw std::runtime_error("steps: a list of up to 200");
    for (const Json& s : j) {
        if (!s.is_object()) throw std::runtime_error("a step is a command or {\"wait\": seconds}");
        if (s.contains("wait")) {
            if (!s["wait"].is_number() || !(s["wait"].get<double>() >= 0.0 && s["wait"].get<double>() <= 3600.0))
                throw std::runtime_error("wait: 0..3600 seconds");
        } else if (!s.contains("cmd") || !s["cmd"].is_string()) {
            throw std::runtime_error("a step is a command or {\"wait\": seconds}");
        }
    }
    return j;
}

Json Controller::triggerOf(const Json& j) const {
    if (!j.is_object()) throw std::runtime_error("a trigger is {on, macro, ...}");
    const std::string on = field<std::string>(j, "on"), macro = field<std::string>(j, "macro");
    if (macro.empty()) throw std::runtime_error("a trigger runs a macro");
    Json t = {{"on", on}, {"macro", macro}};
    auto text = [&](const char* key) {
        const std::string v = field<std::string>(j, key);
        if (v.empty()) throw std::runtime_error(std::string(key) + " is empty");
        t[key] = v;
    };
    if (on == "appStart" || on == "appStop") text("exe");
    else if (on == "deviceOn" || on == "deviceOff") text("device");
    else if (on == "scene") text("name");
    else if (on == "time") {
        text("at");
        const std::string at = t["at"];
        if (at.size() != 5 || at[2] != ':' || !std::isdigit(static_cast<unsigned char>(at[0])) || !std::isdigit(static_cast<unsigned char>(at[1])) ||
            !std::isdigit(static_cast<unsigned char>(at[3])) || !std::isdigit(static_cast<unsigned char>(at[4])) || std::stoi(at.substr(0, 2)) > 23 ||
            std::stoi(at.substr(3, 2)) > 59)
            throw std::runtime_error("at: HH:MM");
    } else if (on == "loud" || on == "silent") {
        const uint32_t node = nodeIdField(j, "node");
        if (!engine_.graph().find(NodeId{node})) throw std::runtime_error("no such node");
        const double seconds = j.value("seconds", 1.0);
        if (!(seconds >= 0.0 && seconds <= 3600.0)) throw std::runtime_error("seconds: 0..3600");
        t["node"] = node;
        t["seconds"] = seconds;
    } else if (on != "steamvrStart" && on != "steamvrStop") {
        throw std::runtime_error("unknown trigger \"" + on + "\"");
    }
    return t;
}

std::string Controller::startMacro(const std::string& name) {
    if (!macros_.count(name)) return "no macro called " + name;
    if (macroDepth_ >= 8) return "macros run within each other too deep";
    if (momentary_.count(name) && !undoOnRelease_.count(name)) {
        // How its mutes and faders are now, to put back on release (first press only).
        Json undo = Json::array();
        std::set<std::pair<std::string, uint32_t>> seen;
        for (const Json& s : macros_[name]) {
            const std::string c = s.value("cmd", "");
            if ((c != "setMute" && c != "setFader") || !s.contains("node") || !s["node"].is_number_integer() || s["node"].get<int64_t>() < 0) continue;
            const auto node = static_cast<uint32_t>(s["node"].get<int64_t>());
            if (!engine_.graph().find(NodeId{node}) ||!seen.insert({c, node}).second) continue;
            if (c == "setMute") undo.push_back({{"cmd", "setMute"}, {"node", node}, {"muted", engine_.muted(NodeId{node})}});
            else undo.push_back({{"cmd", "setFader"}, {"node", node}, {"db", engine_.fader(NodeId{node})}});
        }
        undoOnRelease_[name] = undo;
    }
    runs_.push_back({name, 0, {}, macroDepth_});
    emit({{"event", "macro"}, {"name", name}});
    return {};
}

// Each run's next steps, up to a wait not yet over. A step that fails is passed over.
void Controller::runMacros() {
    if (runningMacros_) return;  // (a macro started by a step: the loop below gets to it)
    runningMacros_ = true;
    const auto now = std::chrono::steady_clock::now();
    for (size_t r = 0; r < runs_.size(); ++r) {
        while (true) {
            auto it = macros_.find(runs_[r].name);
            if (it == macros_.end() || runs_[r].step >= it->second.size() || now < runs_[r].due) break;
            const Json step = it->second[runs_[r].step++];
            if (step.contains("wait")) {
                runs_[r].due = now + std::chrono::milliseconds(static_cast<int64_t>(step["wait"].get<double>() * 1000.0));
                break;
            }
            macroDepth_ = runs_[r].depth + 1;
            handle(step);  // (may add runs: runs_ is indexed, not iterated)
            macroDepth_ = 0;
        }
    }
    std::erase_if(runs_, [&](const MacroRun& run) {
        auto it = macros_.find(run.name);
        return it == macros_.end() || run.step >= it->second.size();
    });
    runningMacros_ = false;
}

void Controller::steamVrChanged(bool running) {
    emit({{"event", "steamvr"}, {"running", running}});
    fire(running ? "steamvrStart" : "steamvrStop", [](const Json&) { return true; });
}

void Controller::fire(const std::string& on, const std::function<bool(const Json&)>& matches) {
    for (const Json& t : triggers_)
        if (t.value("on", "") == on && matches(t)) startMacro(t.value("macro", ""));
}

namespace {
// A source that's a microphone (a recording device, or Windows' default one).
bool isMicNode(const graph::Node& n) {
    const auto& k = n.deviceKey;
    return n.kind == NodeKind::Source && !k.empty() && k != "pads" && k != "tape" && k.rfind("loopback:", 0) != 0 && k.rfind("app:", 0) != 0;
}
bool isCable(const std::string& name, bool playback) {
    return lower(name).rfind(playback ? "cable input" : "cable output", 0) == 0;
}
// A VR headset's sound or mic, by its name or its hardware's: there only while its software runs
// (SteamVR, the Oculus app), so not to be taken for gone.
bool isVr(const std::string& text) {
    const std::string t = lower(text);
    for (const char* w : {"valve", "hmd", "oculus", "rift", "quest", "vive", "htc vr", "pimax", "varjo", "bigscreen", "mixed reality",
                          "hp reverb", "pico", "steamvr"})
        if (t.find(w) != std::string::npos) return true;
    return false;
}
}  // namespace

// What could stop the mix from working, each with what fixes it (commands this protocol runs).
Json Controller::preflight() const {
    Json checks = Json::array();
    auto check = [&](const char* id, bool ok, const std::string& text, const std::string& fix = {}, Json commands = Json::array()) {
        checks.push_back({{"id", id}, {"ok", ok}, {"text", text}, {"fix", ok ? std::string() : fix}, {"commands", ok ? Json::array() : commands}});
    };
    const auto& g = engine_.graph();
    std::optional<devices::DeviceInfo> cable, cableOut;
    std::vector<devices::DeviceInfo> present;
    if (devices_)
        for (const auto& d : devices_->backend().list()) {
            if (!d.present) continue;
            present.push_back(d);
            if (!cable && d.flow == devices::Flow::Render && isCable(d.name, true)) cable = d;
            if (!cableOut && d.flow == devices::Flow::Capture && isCable(d.name, false)) cableOut = d;
        }

    // The mic cable, and an output playing into it.
    if (devices_)
        check("cable", cable.has_value(), cable ? "VB-CABLE is installed" : "No VB-CABLE: apps can't hear your mix as a microphone", "Get VB-CABLE",
              Json::array({{{"open", "https://vb-audio.com/Cable/"}}}));
    const graph::Node* micOutput = nullptr;
    if (cable)
        for (const auto& n : g.nodes())
            if (n.kind == NodeKind::Output && n.deviceKey == cable->id) micOutput = &n;
    if (cable) check("micOutput", micOutput != nullptr, micOutput ? "An output plays into the mic cable" : "No output plays into the mic cable", "Manual",
                     Json::array({{{"open", "https://whitedragonman.github.io/faider/#getting-started"}}}));

    // Something muted or switched off between a microphone and the mic cable.
    if (micOutput) {
        std::set<uint32_t> fromMics, toOutput;
        std::vector<uint32_t> stack;
        for (const auto& n : g.nodes())
            if (isMicNode(n)) stack.push_back(n.id.value);
        while (!stack.empty()) {
            const uint32_t at = stack.back();
            stack.pop_back();
            if (!fromMics.insert(at).second) continue;
            for (const auto& e : g.edges())
                if (!e.key && e.from.value == at) stack.push_back(e.to.value);
        }
        stack = {micOutput->id.value};
        while (!stack.empty()) {
            const uint32_t at = stack.back();
            stack.pop_back();
            if (!toOutput.insert(at).second) continue;
            for (const auto& e : g.edges())
                if (!e.key && e.to.value == at) stack.push_back(e.from.value);
        }
        Json fixes = Json::array();
        std::string names;
        for (const auto& n : g.nodes()) {
            if (n.kind == NodeKind::Source || !fromMics.count(n.id.value) || !toOutput.count(n.id.value)) continue;
            if (engine_.muted(n.id)) fixes.push_back({{"cmd", "setMute"}, {"node", n.id.value}, {"muted", false}});
            if (!engine_.active(n.id)) fixes.push_back({{"cmd", "setActive"}, {"node", n.id.value}, {"active", true}});
            if (engine_.muted(n.id) || !engine_.active(n.id)) names += (names.empty() ? "" : ", ") + n.name;
        }
        check("micChannels", fixes.empty(), fixes.empty() ? "Nothing on the way to the mic cable is muted" : "Muted or off on the way to the mic cable: " + names,
              "Unmute", fixes);
    }

    // Windows' defaults on the cable (everything would play into the mic, or hear the mix as the mic).
    if (devices_) {
        std::vector<std::string> wrong;
        Json fixes = Json::array();
        auto realOne = [&](devices::Flow flow) -> std::string {
            if (flow == devices::Flow::Render)  // (where the mix plays: an output that isn't the cable)
                for (const auto& n : g.nodes())
                    if (n.kind == NodeKind::Output)
                        for (const auto& d : present)
                            if (d.id == n.deviceKey && d.flow == flow && !isCable(d.name, true)) return d.id;
            if (flow == devices::Flow::Capture)
                for (const auto& n : g.nodes())
                    if (isMicNode(n))
                        for (const auto& d : present)
                            if (d.id == n.deviceKey && d.flow == flow && !isCable(d.name, false)) return d.id;
            for (const auto& d : present)
                if (d.flow == flow && !isCable(d.name, flow == devices::Flow::Render) && lower(d.name).find("cable") == std::string::npos) return d.id;
            return {};
        };
        for (const auto& d : present) {
            if (!isCable(d.name, d.flow == devices::Flow::Render)) continue;
            const auto s = devices_->backend().state(d.id);
            if (!s || !(s->defaultFor[0] || s->defaultFor[2])) continue;
            wrong.push_back(d.name);
            const std::string to = realOne(d.flow);
            if (!to.empty())
                for (const char* role : {"console", "multimedia", "communications"}) fixes.push_back({{"cmd", "setDefault"}, {"device", to}, {"role", role}});
        }
        std::string list;
        for (const auto& w : wrong) list += (list.empty() ? "" : ", ") + w;
        check("defaults", wrong.empty(), wrong.empty() ? "Windows' defaults aren't the cable" : "Windows' default is the virtual cable: " + list, "Set my defaults", fixes);
    }

    // What a last session can leave set: solos, muted outputs.
    {
        Json fixes = Json::array();
        for (uint32_t id : solo_) fixes.push_back({{"cmd", "setSolo"}, {"node", id}, {"solo", false}});
        check("solo", fixes.empty(), fixes.empty() ? "Nothing is soloed" : "Something is soloed: everything else is silent", "Clear solos", fixes);
    }
    {
        Json fixes = Json::array();
        std::string names;
        for (const auto& n : g.nodes())
            if (n.kind == NodeKind::Output && (engine_.muted(n.id) || !engine_.active(n.id))) {
                fixes.push_back({{"cmd", "setMute"}, {"node", n.id.value}, {"muted", false}});
                fixes.push_back({{"cmd", "setActive"}, {"node", n.id.value}, {"active", true}});
                names += (names.empty() ? "" : ", ") + n.name;
            }
        check("outputs", fixes.empty(), fixes.empty() ? "Every output is on" : "Muted or off: " + names, "Turn on", fixes);
    }
    return checks;
}

// A mix from four answers: where you listen (playback ids), your microphones (recording ids), the
// cable apps hear you on (a playback id, or none), and programs (exe, name). Added to the mix as
// one step (undo takes it back).
Json Controller::setup(const Json& request) {
    const auto& g = engine_.graph();
    uint32_t next = 1;
    for (const auto& n : g.nodes()) next = std::max(next, n.id.value + 1);
    auto deviceName = [&](const std::string& id) {
        if (devices_)
            for (const auto& d : devices_->backend().list())
                if (d.id == id) return d.name;
        return id;
    };
    Json edits = Json::array();
    std::vector<uint32_t> listen;
    for (const Json& id : request.value("listen", Json::array())) {
        const std::string name = listen.empty() ? "Headphones" : deviceName(id.get<std::string>());
        edits.push_back({{"op", "addNode"}, {"id", next}, {"kind", "output"}, {"name", name}, {"device", id}});
        listen.push_back(next++);
    }
    std::optional<uint32_t> cable;
    if (const std::string id = request.value("cable", ""); !id.empty()) {
        edits.push_back({{"op", "addNode"}, {"id", next}, {"kind", "output"}, {"name", "Mic for apps"}, {"device", id}});
        cable = next++;
    }
    int mics = 0;
    for (const Json& id : request.value("mics", Json::array())) {
        ++mics;
        const uint32_t source = next++, channel = next++;
        edits.push_back({{"op", "addNode"}, {"id", source}, {"kind", "source"}, {"name", deviceName(id.get<std::string>())}, {"device", id}});
        edits.push_back({{"op", "addNode"}, {"id", channel}, {"kind", "channel"}, {"name", mics == 1 ? std::string("Microphone") : "Microphone " + std::to_string(mics)}});
        edits.push_back({{"op", "connect"}, {"from", source}, {"to", channel}});
        if (cable) edits.push_back({{"op", "connect"}, {"from", channel}, {"to", *cable}});  // (not to your own ears: no delayed echo)
    }
    std::vector<AppRule> rules;
    for (const Json& a : request.value("apps", Json::array())) {
        const std::string exe = lower(a.value("exe", ""));
        if (exe.empty()) continue;
        const std::string name = a.value("name", "").empty() ? exe : a.value("name", "");
        const uint32_t source = next++, channel = next++;
        edits.push_back({{"op", "addNode"}, {"id", source}, {"kind", "source"}, {"name", name}, {"device", "app:" + exe}});
        edits.push_back({{"op", "addNode"}, {"id", channel}, {"kind", "channel"}, {"name", name}});
        edits.push_back({{"op", "connect"}, {"from", source}, {"to", channel}});
        for (uint32_t out : listen) edits.push_back({{"op", "connect"}, {"from", channel}, {"to", out}});
        if (!listen.empty()) rules.push_back({exe, listen.front()});
    }
    if (edits.empty()) return {{"ok", false}, {"error", "nothing chosen"}};
    Json reply = handle(Json{{"cmd", "apply"}, {"edits", edits}});
    if (!reply.value("ok", false)) return reply;
    for (const auto& r : rules) {
        std::erase_if(appRules_, [&](const AppRule& o) { return o.exe == r.exe; });
        appRules_.push_back(r);
    }
    if (!rules.empty()) emit({{"event", "appRules"}});
    for (uint32_t out : listen) handle(Json{{"cmd", "setStack"}, {"node", out}, {"slots", "output"}});
    if (cable) handle(Json{{"cmd", "setStack"}, {"node", *cable}, {"slots", "output"}});
    reply["made"] = edits.size();
    return reply;
}

// The mix following the devices (devicesChanged).
Json Controller::followDevices() {
    Json added = Json::array(), removed = Json::array();
    auto result = [&] { return Json{{"added", added}, {"removed", removed}}; };
    if (!devices_) return result();
    const auto list = devices_->backend().list();
    std::set<std::string> presentNow;
    for (const auto& d : list)
        if (d.present && d.enabled) presentNow.insert(d.id);
    const bool knew = devicePresentKnown_;
    const std::set<std::string> before = std::move(devicePresent_);
    devicePresent_ = presentNow;
    devicePresentKnown_ = true;
    if (!autoDevices_ || list.empty()) {  // (an empty list: Windows didn't answer, not every device gone)
        deviceGoneSince_.clear();
        return result();
    }
    // The device a node is on: a source or output on a device of its own (not Windows' default,
    // the clock's master, an app or Faider's players).
    auto deviceOf = [](const graph::Node& n) -> std::string {
        if (n.kind != NodeKind::Source && n.kind != NodeKind::Output) return {};
        std::string k = n.deviceKey;
        if (k.rfind("loopback:", 0) == 0) k = k.substr(9);
        if (k.empty() || k == "default" || k == "master" || k == "pads" || k == "tape" || k.rfind("app:", 0) == 0) return {};
        return k;
    };
    for (const auto& d : list) deviceNames_[d.id] = d.name + "\n" + d.adapter;  // (remembered: a headset off isn't listed)
    auto gone = [&](const std::string& id) {
        for (const auto& d : list)
            if (d.id == id) return !d.present && d.enabled;  // (switched off on purpose: not gone)
        return true;  // (not found at all)
    };

    // Gone: timed from when it was first seen gone; deleted once that's past the grace time.
    const auto now = std::chrono::steady_clock::now();
    std::map<std::string, std::chrono::steady_clock::time_point> since;
    {
        const auto& g = engine_.graph();
        for (const auto& n : g.nodes())
            if (const std::string id = deviceOf(n); !id.empty() && gone(id) && !isVr(n.name) && !isVr(deviceNames_[id])) {
                const auto it = deviceGoneSince_.find(id);
                since[id] = it == deviceGoneSince_.end() ? now : it->second;
            }
        deviceGoneSince_ = since;
        Json edits = Json::array();
        std::set<uint32_t> removing;
        for (const auto& n : g.nodes()) {
            const std::string id = deviceOf(n);
            if (id.empty() || !since.count(id) || now - since[id] < deviceGrace_) continue;
            if (removing.insert(n.id.value).second) removed.push_back(n.name);
            if (n.kind == NodeKind::Source)  // (the channel it fed: nothing else can feed it)
                for (const auto& e : g.edges())
                    if (!e.key && e.from == n.id)
                        if (const graph::Node* to = g.find(e.to); to && to->kind == NodeKind::Channel) removing.insert(to->id.value);
        }
        for (uint32_t id : removing) edits.push_back({{"op", "removeNode"}, {"id", id}});
        if (!edits.empty() && !handle(Json{{"cmd", "apply"}, {"edits", edits}}).value("ok", false)) removed = Json::array();
        std::erase_if(deviceGoneSince_, [&](const auto& kv) { return now - kv.second >= deviceGrace_; });
    }

    // Connected since the last look (not on the first: what was there when Faider started is
    // already as the mix has it), not the mic cable, and not on a strip already.
    if (!knew) return result();
    for (const auto& d : list) {
        if (!d.present || !d.enabled || before.count(d.id) || isCable(d.name, d.flow == devices::Flow::Render)) continue;
        const auto& g = engine_.graph();
        bool used = false;
        for (const auto& n : g.nodes()) used |= deviceOf(n) == d.id;
        if (used) continue;
        uint32_t next = 1;
        for (const auto& n : g.nodes()) next = std::max(next, n.id.value + 1);
        Json edits = Json::array(), feeds = Json::array();
        const uint32_t made = next;
        if (d.flow == devices::Flow::Capture) {
            const uint32_t source = next++, channel = next++;
            edits.push_back({{"op", "addNode"}, {"id", source}, {"kind", "source"}, {"name", d.name}, {"device", d.id}});
            edits.push_back({{"op", "addNode"}, {"id", channel}, {"kind", "channel"}, {"name", d.name}});
            edits.push_back({{"op", "connect"}, {"from", source}, {"to", channel}});
            for (const auto& n : g.nodes())  // (into the mic cable, as Setup does: not to your own ears)
                if (n.kind == NodeKind::Output)
                    for (const auto& c : list)
                        if (c.id == n.deviceKey && isCable(c.name, true)) feeds.push_back({{"op", "connect"}, {"from", channel}, {"to", n.id.value}});
        } else {
            edits.push_back({{"op", "addNode"}, {"id", next}, {"kind", "output"}, {"name", d.name}, {"device", d.id}});
            // Fed what the first output you listen on is (one that isn't the mic cable).
            for (const auto& n : g.nodes()) {
                if (n.kind != NodeKind::Output || deviceOf(n).empty()) continue;
                bool cable = false;
                for (const auto& c : list) cable |= c.id == deviceOf(n) && isCable(c.name, true);
                if (cable) continue;
                for (const auto& e : g.edges())
                    if (!e.key && e.to == n.id) feeds.push_back({{"op", "connect"}, {"from", e.from.value}, {"to", next}});
                break;
            }
        }
        Json all = edits;
        for (const Json& f : feeds) all.push_back(f);
        bool ok = handle(Json{{"cmd", "apply"}, {"edits", all}}).value("ok", false);
        if (!ok && !feeds.empty()) ok = handle(Json{{"cmd", "apply"}, {"edits", edits}}).value("ok", false);  // (unconnected, then)
        if (!ok) continue;
        if (d.flow == devices::Flow::Render) handle(Json{{"cmd", "setStack"}, {"node", made}, {"slots", "output"}});
        added.push_back(d.name);
    }
    return result();
}

Controller::AppRule Controller::appRuleOf(const Json& j) const {
    AppRule r{lower(field<std::string>(j, "exe")), field<uint32_t>(j, "to")};
    if (r.exe.empty() || r.exe.size() > 260) throw std::runtime_error("an app rule needs the program (\"exe\")");
    const graph::Node* to = engine_.graph().find(NodeId{r.to});
    if (!to || to->kind == NodeKind::Source) throw std::runtime_error("an app rule goes to a channel, bus or output");
    return r;
}

void Controller::applyAppRules(const std::map<std::string, std::string>& playing) {
    const auto& g = engine_.graph();
    for (const auto& rule : appRules_) {
        const auto it = playing.find(rule.exe);
        if (it == playing.end() || !g.find(NodeId{rule.to})) continue;
        bool has = false;
        for (const auto& n : g.nodes()) has |= n.kind == NodeKind::Source && lower(n.deviceKey) == "app:" + rule.exe;
        if (has) continue;
        uint32_t id = 1;
        for (const auto& n : g.nodes()) id = std::max(id, n.id.value + 1);
        const std::string name = it->second.empty() ? rule.exe : it->second;
        const Json reply = handle(Json{{"cmd", "apply"},
                                       {"edits",
                                        {{{"op", "addNode"}, {"id", id}, {"kind", "source"}, {"name", name}, {"device", "app:" + rule.exe}},
                                         {{"op", "addNode"}, {"id", id + 1}, {"kind", "channel"}, {"name", name}},
                                         {{"op", "connect"}, {"from", id}, {"to", id + 1}},
                                         {{"op", "connect"}, {"from", id + 1}, {"to", rule.to}}}}});
        if (reply.value("ok", false)) emit({{"event", "appRule"}, {"exe", rule.exe}, {"name", name}, {"node", id + 1}});
        return;  // (one at a time: the graph has changed)
    }
}

// What triggers (and app rules) watch over time: levels held, the clock, apps, devices.
void Controller::checkTriggers() {
    if (triggers_.empty() && appRules_.empty()) return;
    const auto now = std::chrono::steady_clock::now();
    bool apps = !appRules_.empty(), devices = false;
    for (size_t i = 0; i < triggers_.size(); ++i) {
        const Json& t = triggers_[i];
        const std::string on = t.value("on", "");
        apps |= on == "appStart" || on == "appStop";
        devices |= on == "deviceOn" || on == "deviceOff";
        if (on != "loud" && on != "silent") continue;
        TriggerState& st = triggerStates_[i];
        const float level = engine_.level(NodeId{t["node"].get<uint32_t>()});
        if ((on == "loud") == (level > 0.001f)) {
            if (st.since == std::chrono::steady_clock::time_point{}) st.since = now;
            if (!st.on && now - st.since >= std::chrono::milliseconds(static_cast<int64_t>(t.value("seconds", 1.0) * 1000.0))) {
                st.on = true;
                startMacro(t.value("macro", ""));
            }
        } else {
            st = {};
        }
    }
    // The clock: once in the minute it says.
    const std::time_t clock = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &clock);
    char minute[8];
    std::strftime(minute, sizeof minute, "%H:%M", &local);
    if (lastMinute_ != minute) {
        const bool first = lastMinute_.empty();
        lastMinute_ = minute;
        if (!first) fire("time", [&](const Json& t) { return t.value("at", "") == lastMinute_; });
    }
    // Apps, every two seconds: those that started or closed since.
    if (apps && appLister_ && now >= nextAppCheck_) {
        nextAppCheck_ = now + std::chrono::seconds(2);
        std::set<std::string> running;
        std::map<std::string, std::string> names;
        for (const Json& a : appLister_()) {
            running.insert(lower(a.value("exe", "")));
            names[lower(a.value("exe", ""))] = a.value("name", "");
        }
        applyAppRules(names);
        if (appsKnown_) {
            for (const auto& exe : running)
                if (!appsSeen_.count(exe)) fire("appStart", [&](const Json& t) { return lower(t.value("exe", "")) == exe; });
            for (const auto& exe : appsSeen_)
                if (!running.count(exe)) fire("appStop", [&](const Json& t) { return lower(t.value("exe", "")) == exe; });
        }
        appsSeen_ = std::move(running);
        appsKnown_ = true;
    }
    // Devices: when Windows says they changed (and once, to know what's there).
    if (devices && devices_ && (devicesDirty_ || !devicesKnown_)) {
        devicesDirty_ = false;
        std::set<std::string> present;
        for (const auto& d : devices_->backend().list())
            if (d.present) present.insert(d.name);
        auto has = [](const std::string& name, const Json& t) { return lower(name).find(lower(t.value("device", ""))) != std::string::npos; };
        if (devicesKnown_) {
            for (const auto& name : present)
                if (!devicesSeen_.count(name)) fire("deviceOn", [&](const Json& t) { return has(name, t); });
            for (const auto& name : devicesSeen_)
                if (!present.count(name)) fire("deviceOff", [&](const Json& t) { return has(name, t); });
        }
        devicesSeen_ = std::move(present);
        devicesKnown_ = true;
    }
}

std::string Controller::recordPath(uint32_t node) const {
    if (recordFolder_.empty()) return {};
    const graph::Node* n = engine_.graph().find(NodeId{node});
    if (!n) return {};
    std::string name = n->name;
    for (char& ch : name)
        if (std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) ch = '_';
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", &local);
    const std::string base = recordFolder_ + "\\" + name + " " + stamp;
    // (two strips of one name, recorded in the same second: a number on the second)
    auto taken = [&](const std::string& path) {
        return std::any_of(recordings_.begin(), recordings_.end(), [&](const auto& r) { return r.second->recording() && r.second->path() == path; });
    };
    std::string path = base + ".wav";
    for (int k = 2; taken(path); ++k) path = base + " (" + std::to_string(k) + ").wav";
    return path;
}

// One OSC message in: run, and logged with what came of it (Settings > Automation shows the log).
void Controller::serveOsc(const OscMessage& m) {
    std::string args;
    for (const auto& a : m.args) {
        if (!args.empty()) args += " ";
        if (auto* i = std::get_if<int32_t>(&a)) args += std::to_string(*i);
        else if (auto* f = std::get_if<float>(&a)) args += Json(*f).dump();
        else if (auto* b = std::get_if<bool>(&a)) args += *b ? "T" : "F";
        else if (auto* s = std::get_if<std::string>(&a)) args += "\"" + *s + "\"";
    }
    Json entry = {{"address", m.address}, {"args", args}};
    if (auto command = oscCommand(m)) {
        const Json reply = handle(*command);
        entry["result"] = reply.value("ok", false) ? std::string("ok") : reply.value("error", std::string("refused"));
    } else {
        entry["result"] = "unknown";
    }
    oscLog_.push_back(std::move(entry));
    while (oscLog_.size() > 50) oscLog_.pop_front();
}

void Controller::serve(WebSocketServer* ws, OscServer* osc) {
    if (ws)
        for (const auto& m : ws->take()) ws->send(m.client, handle(m.text));
    if (osc)
        for (const auto& m : osc->take())
            serveOsc(m);
    if (obs_->connected()) obsBridge_->pump(0);  // OBS events -> Faider commands (which may add events)
    std::vector<Json> events;
    events.swap(pending_);
    for (const Json& e : events) {
        if (ws) ws->broadcast(e.dump());
        std::string why;
        if (obs_->connected()) obsBridge_->forward(e, why);
    }
    tick();
}

void Controller::syncRates() {
    rateDirty_ = false;
    if (!devices_ || (!rateSyncAll_ && rateSync_.empty())) {
        rateSyncErrors_.clear();
        return;
    }
    const auto rate = static_cast<uint32_t>(std::lround(engine_.sampleRate()));
    std::set<std::string> chosen;
    for (const auto& k : rateSync_)
        if (auto d = devices_->resolve(k)) chosen.insert(d->id);
    std::map<std::string, std::string> errors;
    bool changed = false;
    for (const auto& d : devices_->backend().list()) {
        if (!d.present || !d.enabled || (!rateSyncAll_ && !chosen.count(d.id))) continue;
        const auto now = devices_->backend().format(d.id);
        if (!now || now->sampleRate == rate) continue;
        // The clock's rate, as close to what it runs at now as it offers: channels, bits, float.
        std::optional<devices::DeviceFormat> best;
        int bestScore = -1;
        for (const auto& f : devices_->backend().formats(d.id)) {
            if (f.sampleRate != rate) continue;
            const int score = (f.channels == now->channels ? 4 : 0) + (f.bits == now->bits ? 2 : 0) + (f.floating == now->floating ? 1 : 0);
            if (score > bestScore) best = f, bestScore = score;
        }
        std::string why;
        if (!best) why = "doesn't take " + std::to_string(rate) + " Hz";
        else if (const auto e = devices_->setFormat(d.id, *best); e != devices::DeviceError::None) why = devices::toString(e);
        if (why.empty()) {
            changed = true;
            emit({{"event", "rateSynced"}, {"device", d.name}, {"rate", rate}});
            continue;
        }
        const auto before = rateSyncErrors_.find(d.id);
        if (before == rateSyncErrors_.end() || before->second != why)  // (once, not on every check)
            emit({{"event", "rateSyncFailed"}, {"device", d.name}, {"error", why}});
        errors[d.id] = why;
    }
    rateSyncErrors_ = std::move(errors);
    if (changed) emit({{"event", "devices"}});
    rateDirty_ = false;  // (its own change needs no second look)
}

void Controller::watchMutedTalk() {
    const auto now = std::chrono::steady_clock::now();
    if (now < nextMutedCheck_) return;
    nextMutedCheck_ = now + std::chrono::milliseconds(100);
    const auto& g = engine_.graph();
    auto isMic = [](const graph::Node& n) {
        const auto& k = n.deviceKey;
        return n.kind == NodeKind::Source && !k.empty() && k != "pads" && k != "tape" && k.rfind("loopback:", 0) != 0 && k.rfind("app:", 0) != 0;
    };
    std::map<uint32_t, int> heard;
    for (const auto& n : g.nodes()) {
        if (n.kind != NodeKind::Channel || !engine_.muted(n.id) || !engine_.active(n.id)) continue;
        float level = 0.0f;
        bool mic = false;
        for (const auto& e : g.edges())
            if (e.to == n.id && !e.key)
                if (const auto* from = g.find(e.from); from && isMic(*from)) {
                    mic = true;
                    level = std::max(level, engine_.level(from->id));
                }
        if (!mic) continue;
        const auto it = mutedTalk_.find(n.id.value);
        const int before = it == mutedTalk_.end() ? 0 : it->second;
        int count = level > 0.0316f ? before + 1 : std::max(0, before - 1);  // (-30 dBFS)
        if (count >= 5 && (lastMutedWarning_ == std::chrono::steady_clock::time_point{} || now - lastMutedWarning_ >= std::chrono::seconds(15))) {
            lastMutedWarning_ = now;
            count = 0;
            emit({{"event", "talkingMuted"}, {"node", n.id.value}, {"name", n.name}});
        }
        heard[n.id.value] = count;
    }
    mutedTalk_ = std::move(heard);

    // Clipping: a strip at full scale (a "clip" event, each strip at most every 5 s).
    for (const auto& n : g.nodes()) {
        if (n.kind == NodeKind::Source) continue;
        const auto [l, r] = engine_.levels(n.id);
        if (std::max(l, r) < 0.999f) continue;
        auto& last = lastClip_[n.id.value];
        if (last != std::chrono::steady_clock::time_point{} && now - last < std::chrono::seconds(5)) continue;
        last = now;
        emit({{"event", "clip"}, {"node", n.id.value}, {"name", n.name}});
    }
}

void Controller::watchLight() {
    const auto now = std::chrono::steady_clock::now();
    if (now < nextLight_) return;
    nextLight_ = now + std::chrono::milliseconds(50);
    const auto& g = engine_.graph();
    auto on = [&](NodeId id) { return !engine_.muted(id) && engine_.active(id); };
    bool live = false;
    float level = 0.0f;
    for (const auto& mic : g.nodes()) {
        if (!isMicNode(mic) || engine_.muted(mic.id)) continue;
        // Through strips unmuted and on, to an output unmuted and on.
        std::set<uint32_t> seen;
        std::vector<uint32_t> stack{mic.id.value};
        bool reaches = false;
        while (!stack.empty() && !reaches) {
            const uint32_t at = stack.back();
            stack.pop_back();
            if (!seen.insert(at).second) continue;
            for (const auto& e : g.edges()) {
                if (e.key || e.from.value != at) continue;
                const auto* to = g.find(e.to);
                if (!to || !on(to->id)) continue;
                if (to->kind == NodeKind::Output) reaches = true;
                else stack.push_back(to->id.value);
            }
        }
        if (!reaches) continue;
        live = true;
        level = std::max(level, engine_.level(mic.id));
    }
    if (live && level > 0.0316f) talkingUntil_ = now + std::chrono::milliseconds(250);  // (-30 dBFS)
    bool recording = false;
    for (const auto& [node, r] : recordings_) recording = recording || r->recording();
    const Json light = {{"live", live}, {"talking", live && now < talkingUntil_}, {"recording", recording},
                        {"held", !talkHeld_.empty() || !undoOnRelease_.empty()}};
    if (light == light_) return;
    light_ = light;
    Json e = light;
    e["event"] = "light";
    emit(e);
}

void Controller::tick() {
    if (rateDirty_) syncRates();
    watchMutedTalk();
    watchLight();
    glideStep();
    sendMeters();
    checkTriggers();
    // The devices a new mix uses looked at once, then those gone every 2 s (gone long enough?).
    if (followPending_ || (!deviceGoneSince_.empty() && std::chrono::steady_clock::now() >= nextDeviceCheck_)) {
        followPending_ = false;
        nextDeviceCheck_ = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        if (const Json c = followDevices(); !c["removed"].empty() || !c["added"].empty())
            emit({{"event", "devices"}, {"added", c["added"]}, {"removed", c["removed"]}});
    }
    runMacros();
    runDucks();
    engine_.refreshLatency();
    engine_.collect();
}

void Controller::midi(const MidiMessage& m) {
    const bool isNote = m.isNote(), isCc = m.isCc();
    if (!isNote && !isCc) return;
    const double at = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const bool released = isNote && !m.isNoteOn();
    lastMidi_ = {{"device", m.device}, {"channel", m.channel()}, {"kind", isNote ? "note" : "cc"}, {"number", m.data1},
                 {"value", released ? 0 : m.data2}};
    if (learning_) {
        if (released) return;  // (a note's release teaches nothing)
        MidiMapping learnt;
        learnt.source = {m.device, m.channel(), isNote, m.data1};
        learnt.target = *learning_;
        learnt.movedAt = at;
        learning_.reset();
        // One control drives one thing, and one thing has one control: what either had goes.
        std::erase_if(midi_, [&](const MidiMapping& old) { return old.source == learnt.source || old.target == learnt.target; });
        midi_.push_back(learnt);
        return;
    }
    for (auto& map : midi_) {
        if (!map.source.matches(m)) continue;
        map.movedAt = at;
        const MidiTarget& t = map.target;
        const int v = released ? 0 : m.data2;
        if (released && t.action != "pad") continue;  // notes act on press (a hold pad lets go on release)
        if (t.action == "fader") {
            if (isCc) handle(Json{{"cmd", "setFader"}, {"node", t.node}, {"db", faderDbFor(v)}});
        } else if (t.action == "pan") {
            // 0 hard left, 64 the middle, 127 hard right; a note puts it back in the middle.
            const float pan = isNote ? 0.0f : v <= 64 ? (static_cast<float>(v) - 64.0f) / 64.0f : (static_cast<float>(v) - 64.0f) / 63.0f;
            handle(Json{{"cmd", "setPan"}, {"node", t.node}, {"pan", pan}});
        } else if (t.action == "mute") {
            const bool muted = isNote ? !engine_.muted(NodeId{t.node}) : v >= 64;
            handle(Json{{"cmd", "setMute"}, {"node", t.node}, {"muted", muted}});
        } else if (t.action == "bypass") {
            auto stack = engine_.stack(NodeId{t.node});
            if (!stack || t.slot >= stack->size()) continue;
            const bool bypassed = isNote ? !stack->at(t.slot).bypassed.load() : v >= 64;
            handle(Json{{"cmd", "setBypassed"}, {"node", t.node}, {"slot", t.slot}, {"bypassed", bypassed}});
        } else if (t.action == "pad") {
            if (v > 0) handle(Json{{"cmd", "padTrigger"}, {"node", t.node}, {"pad", t.param}, {"gain", static_cast<float>(v) / 127.0f}});
            else handle(Json{{"cmd", "padRelease"}, {"node", t.node}, {"pad", t.param}});  // (a hold pad let go)
        } else if (t.action == "param") {
            auto stack = engine_.stack(NodeId{t.node});
            if (!stack || t.slot >= stack->size()) continue;
            const auto& mod = stack->at(t.slot);
            faider_param_info p{};
            bool found = false;
            for (uint32_t i = 0; i < mod.paramCount() && !found; ++i) found = mod.paramInfo(i, p) && p.id == t.param;
            if (!found) continue;
            float value = p.min_value + (p.max_value - p.min_value) * static_cast<float>(v) / 127.0f;
            if (isNote) value = mod.param(p.id) > (p.min_value + p.max_value) * 0.5f ? p.min_value : p.max_value;  // a note flips it
            handle(Json{{"cmd", "setParam"}, {"node", t.node}, {"slot", t.slot}, {"param", t.param}, {"value", value}});
        }
    }
}

namespace {
double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

Json Controller::snapshot() const {
    Json nodes = Json::object();
    for (const auto& n : engine_.graph().nodes()) {
        if (n.kind == NodeKind::Source) continue;
        Json slots = Json::array();
        if (auto stack = engine_.stack(n.id))
            for (size_t i = 0; i < stack->size(); ++i) {
                const auto& m = stack->at(i);
                Json params = Json::object();
                for (uint32_t k = 0; k < m.paramCount(); ++k) {
                    faider_param_info p{};
                    if (m.paramInfo(k, p) && !(p.flags & FAIDER_PARAM_OUTPUT)) params[std::to_string(p.id)] = m.param(p.id);
                }
                slots.push_back({{"modifier", m.id()}, {"bypassed", m.bypassed.load()}, {"params", params}});
            }
        nodes[std::to_string(n.id.value)] = {{"fader", engine_.fader(n.id)}, {"pan", engine_.pan(n.id)}, {"muted", engine_.muted(n.id)},
                                             {"slots", slots}};
    }
    return nodes;
}

std::string Controller::recall(const Json& scene, double glideSeconds) {
    glides_.clear();
    for (const auto& [key, s] : scene.items()) {
        const NodeId id{static_cast<uint32_t>(std::stoul(key))};
        if (!engine_.graph().find(id)) continue;  // (gone since: left out)
        engine_.setMuted(id, s.value("muted", false));
        glides_.push_back({id.value, 0, 0, true, false, engine_.fader(id), s.value("fader", 0.0f)});
        if (s.contains("pan")) glides_.push_back({id.value, 0, 0, false, true, engine_.pan(id), s.value("pan", 0.0f)});
        auto stack = engine_.stack(id);
        if (!stack) continue;
        const Json slots = s.value("slots", Json::array());
        for (size_t i = 0; i < slots.size() && i < stack->size(); ++i) {
            const auto& m = stack->at(i);
            if (slots[i].value("modifier", "") != m.id()) continue;  // a different section there now: left alone
            engine_.setBypassed(id, static_cast<uint32_t>(i), slots[i].value("bypassed", false));
            const Json params = slots[i].value("params", Json::object());  // (items() needs it to outlive the loop)
            for (const auto& [pk, value] : params.items()) {
                const auto param = static_cast<uint32_t>(std::stoul(pk));
                faider_param_info p{};
                bool found = false;
                for (uint32_t k = 0; k < m.paramCount() && !found; ++k) found = m.paramInfo(k, p) && p.id == param;
                if (!found || (p.flags & FAIDER_PARAM_OUTPUT)) continue;
                if (p.flags & (FAIDER_PARAM_BOOLEAN | FAIDER_PARAM_STEPPED)) engine_.setParam(id, static_cast<uint32_t>(i), param, value.get<float>());
                else glides_.push_back({id.value, static_cast<uint32_t>(i), param, false, false, m.param(param), value.get<float>()});
            }
        }
    }
    glideStart_ = now();
    glideLength_ = glideSeconds;
    glideStep();
    return {};
}

// A step of the glide in progress (straight lines; faders in dB). Control thread.
void Controller::glideStep() {
    if (glides_.empty()) return;
    const double t = glideLength_ <= 0.0 ? 1.0 : std::min(1.0, (now() - glideStart_) / glideLength_);
    for (const Glide& g : glides_) {
        const float v = g.from + (g.to - g.from) * static_cast<float>(t);
        if (g.fader) engine_.setFader(NodeId{g.node}, v);
        else if (g.pan) engine_.setPan(NodeId{g.node}, v);
        else engine_.setParam(NodeId{g.node}, g.slot, g.param, v);
    }
    if (t >= 1.0) glides_.clear();
}

Json Controller::devicesChanged() {
    followPending_ = false;
    Json changes = followDevices();
    emit({{"event", "devices"}, {"added", changes["added"]}, {"removed", changes["removed"]}});
    return changes;
}

modifiers::Modifier* Controller::modifier(uint32_t node, uint32_t slot) const {
    auto stack = engine_.stackForControl(NodeId{node});
    return stack && slot < stack->size() ? &stack->at(slot) : nullptr;
}

Json Controller::session() const {
    Json s = graphJson();
    s["version"] = 1;            // (the session format's)
    s["faider"] = FAIDER_VERSION;  // (what wrote it)
    Json stacks = Json::object();
    for (const auto& n : engine_.graph().nodes()) {
        auto stack = engine_.stack(n.id);
        if (!stack || stack->size() == 0) continue;
        stacks[std::to_string(n.id.value)] = slotsJson(*stack);
    }
    s["stacks"] = stacks;
    // The plugins Faider knows (where each is, what it is), so a session can be rebuilt after a
    // restart without scanning first.
    s["plugins"] = catalog_ ? pluginsJson(*catalog_) : Json::array();
    Json midi = Json::array();
    for (const auto& m : midi_) midi.push_back(toJson(m));
    s["midi"] = midi;
    Json osc = Json::array();
    for (const auto& t : oscTargets_) osc.push_back({{"host", t.host}, {"port", t.port}, {"meters", t.meters}});
    s["oscTargets"] = osc;
    Json in = Json::array(), out = Json::array();
    for (const auto& r : obsBridge_->rules()) in.push_back({{"event", r.event}, {"match", r.match}, {"command", r.command}});
    for (const auto& r : obsBridge_->outRules()) out.push_back({{"match", r.match}, {"request", r.request}, {"data", r.data}});
    s["obs"] = {{"host", obsHost_}, {"port", obsPort_}, {"fromObs", in}, {"fromFaider", out}};  // (never the password)
    Json scenes = Json::object();
    for (const auto& [name, scene] : scenes_) scenes[name] = scene;
    s["scenes"] = scenes;
    Json hotkeys = Json::array();
    for (const auto& h : hotkeys_) hotkeys.push_back(hotkeyJson(h));
    s["hotkeys"] = hotkeys;
    Json macros = Json::object();
    for (const auto& [name, steps] : macros_) macros[name] = steps;
    s["macros"] = macros;
    s["macroMomentary"] = Json(std::vector<std::string>(momentary_.begin(), momentary_.end()));
    s["triggers"] = Json(triggers_);
    Json ducks = Json::array();
    for (const auto& d : ducks_) ducks.push_back(duckJson(d));
    s["ducks"] = ducks;
    Json synced = Json::array();
    for (const auto& k : rateSync_)
        synced.push_back({{"id", k.id}, {"name", k.name}, {"flow", k.flow == devices::Flow::Render ? "playback" : "recording"}});
    s["rateSync"] = {{"all", rateSyncAll_}, {"devices", synced}};
    s["autoDevices"] = autoDevices_;
    Json appRules = Json::array();
    for (const auto& r : appRules_) appRules.push_back({{"exe", r.exe}, {"to", r.to}});
    s["appRules"] = appRules;
    Json combinators = Json::array();
    for (const auto& [sum, paths] : combinators_) combinators.push_back({{"node", sum}, {"paths", paths}});
    s["combinators"] = combinators;
    if (replay_ && engine_.graph().find(NodeId{replayNode_})) s["replay"] = {{"node", replayNode_}, {"seconds", replay_->seconds()}};
    Json players = Json::object();
    for (const auto& [node, p] : pads_) {
        Json list = Json::object();
        for (uint32_t i = 0; i < engine::PadPlayer::kPads; ++i)
            if (!p->path(i).empty()) list[std::to_string(i)] = p->path(i);
        players[std::to_string(node)]["pads"] = list;
        Json options = Json::object();
        for (uint32_t i = 0; i < engine::PadPlayer::kPads; ++i)
            if (!(p->options(i) == engine::PadOptions{})) options[std::to_string(i)] = padOptionsJson(p->options(i));
        if (!options.empty()) players[std::to_string(node)]["options"] = options;
    }
    for (const auto& [node, t] : tapes_) players[std::to_string(node)]["tape"] = t->playlist();
    s["players"] = players;
    return s;
}

std::string Controller::loadSession(const Json& s) {
    try {
        if (!s.is_object() || field<int>(s, "version") != 1) return "not a version 1 session";
        // The plugins it knew, back in the catalog first (listing one loads nothing), so its
        // stacks can find them.
        // (only those whose files are still there: a plugin that's gone stays gone)
        if (catalog_ && s.contains("plugins")) addPlugins(*catalog_, s["plugins"]);
        loadWarnings_.clear();
        // Everything is checked and built before anything changes.
        std::vector<graph::Edit> edits;
        for (const auto& n : engine_.graph().nodes()) edits.push_back(graph::RemoveNode{n.id});
        std::vector<graph::Node> nodes;
        for (const Json& n : s.at("nodes")) {
            Json add = n;
            add["op"] = "addNode";
            auto e = editOf(add);
            nodes.push_back(std::get<graph::AddNode>(e).node);
            edits.push_back(e);
        }
        for (const Json& e : s.at("edges")) {
            Json edge = e;
            edge["op"] = e.value("key", false) ? "connectKey" : "connect";
            edits.push_back(editOf(edge));
        }
        auto check = graph::Graph{}.apply(std::vector<graph::Edit>(edits.begin() + static_cast<std::ptrdiff_t>(engine_.graph().nodes().size()), edits.end()));
        if (!check.succeeded()) return std::string("the session's graph is invalid: ") + graph::toString(check.rejection().error);
        std::vector<std::pair<NodeId, std::shared_ptr<modifiers::Stack>>> stacks;
        if (s.contains("stacks"))
            for (const auto& [key, slots] : s["stacks"].items()) {
                const NodeId id{static_cast<uint32_t>(std::stoul(key))};
                const graph::Node* node = check.value().find(id);
                if (!node || node->kind == NodeKind::Source) return "a stack for node " + key + ", which can't have one";
                std::shared_ptr<modifiers::Stack> stack;
                if (auto why = buildStack(*node, slots, stack, &loadWarnings_); !why.empty()) return "node " + key + ": " + why;
                stacks.emplace_back(id, std::move(stack));
            }
        std::vector<MidiMapping> midi;
        if (s.contains("midi"))
            for (const Json& m : s["midi"]) midi.push_back(mappingFromJson(m));
        if (auto rejection = engine_.apply(edits)) return std::string("the session couldn't be applied: ") + graph::toString(rejection->error);
        midi_ = std::move(midi);
        learning_.reset();
        scenes_.clear();
        glides_.clear();
        if (s.contains("scenes"))
            for (const auto& [name, scene] : s["scenes"].items()) scenes_[name] = scene;
        // Hotkeys: those that still make sense in this mix (a node gone: that one's left out).
        // Macros and triggers: those that make sense here (a broken one's left out).
        macros_.clear();
        runs_.clear();
        const Json macrosIn = s.value("macros", Json::object());  // (kept: items() of a temporary dangles)
        for (const auto& [name, steps] : macrosIn.items()) {
            try {
                if (!name.empty() && name.size() <= 64) macros_[name] = macroStepsOf(steps);
            } catch (const std::exception&) {
            }
        }
        momentary_.clear();
        undoOnRelease_.clear();
        for (const Json& n : s.value("macroMomentary", Json::array()))
            if (n.is_string() && macros_.count(n.get<std::string>())) momentary_.insert(n.get<std::string>());
        ducks_.clear();
        for (const Json& j : s.value("ducks", Json::array())) {
            try {
                ducks_.push_back(duckOf(j));
            } catch (const std::exception&) {
            }
        }
        rateSync_.clear();
        const Json rateSync = s.value("rateSync", Json::object());
        rateSyncAll_ = rateSync.value("all", false);
        autoDevices_ = s.value("autoDevices", true);
        deviceGoneSince_.clear();
        followPending_ = true;
        for (const Json& j : rateSync.value("devices", Json::array()))
            if (j.is_object() && (!j.value("id", "").empty() || !j.value("name", "").empty()))
                rateSync_.push_back({j.value("id", ""), j.value("name", ""), j.value("flow", "") == "recording" ? devices::Flow::Capture : devices::Flow::Render});
        rateSyncErrors_.clear();
        rateDirty_ = true;
        appRules_.clear();
        for (const Json& j : s.value("appRules", Json::array())) {
            try {
                appRules_.push_back(appRuleOf(j));
            } catch (const std::exception&) {
            }
        }
        combinators_.clear();
        for (const Json& j : s.value("combinators", Json::array()))
            if (j.is_object() && j.contains("node") && j["node"].is_number_unsigned() && j.value("paths", Json::array()).is_array()) {
                auto& paths = combinators_[j["node"].get<uint32_t>()];
                for (const Json& p : j["paths"])
                    if (p.is_number_unsigned()) paths.push_back(p.get<uint32_t>());
            }
        triggers_.clear();
        triggerStates_.clear();
        for (const Json& j : s.value("triggers", Json::array())) {
            try {
                triggers_.push_back(triggerOf(j));
                triggerStates_.emplace_back();
            } catch (const std::exception&) {
            }
        }
        hotkeys_.clear();
        for (const Json& j : s.value("hotkeys", Json::array())) {
            try {
                hotkeys_.push_back(hotkeyOf(j));
            } catch (const std::exception&) {
            }
        }
        oscTargets_.clear();
        if (s.contains("oscTargets"))
            for (const Json& t : s["oscTargets"])
                oscTargets_.push_back({t.value("host", "127.0.0.1"), static_cast<uint16_t>(t.value("port", 0)), std::clamp(t.value("meters", 0), 0, 30)});
        obsBridge_->clear();
        if (s.contains("obs")) {
            const Json& o = s["obs"];
            obsHost_ = o.value("host", obsHost_);
            obsPort_ = static_cast<uint16_t>(o.value("port", static_cast<int>(obsPort_)));
            for (const Json& r : o.value("fromObs", Json::array()))
                obsBridge_->add(ObsRule{r.value("event", ""), r.value("match", Json::object()), r.value("command", Json::object())});
            for (const Json& r : o.value("fromFaider", Json::array()))
                obsBridge_->add(ObsOutRule{r.value("match", Json::object()), r.value("request", ""), r.value("data", Json::object())});
        }
        for (auto& [id, stack] : stacks) engine_.setStack(id, stack);
        colours_.clear();
        spacers_.clear();
        solo_.clear();  // (solo isn't kept: a mix never starts cut)
        for (const Json& n : s.at("nodes")) {
            const NodeId id{nodeIdField(n, "id")};
            if (n.contains("fader")) engine_.setFader(id, field<float>(n, "fader"));
            if (n.contains("muted")) engine_.setMuted(id, field<bool>(n, "muted"));
            if (n.contains("pan")) engine_.setPan(id, field<float>(n, "pan"));
            if (n.contains("colour") && n["colour"].is_string()) colours_[id.value] = n["colour"].get<std::string>();
            if (n.contains("active") && n["active"].is_boolean()) engine_.setActive(id, n["active"].get<bool>());
            if (n.value("spacer", false)) spacers_.insert(id.value);
        }
        order_.clear();
        if (s.contains("order") && s["order"].is_array())
            for (const Json& id : s["order"])
                if (id.is_number_integer() && id.get<int64_t>() > 0) order_.push_back(id.get<uint32_t>());
        undo_.clear();
        redo_.clear();
        bindPlayers();
        if (s.contains("players"))
            for (const auto& [key, p] : s["players"].items()) {
                const uint32_t node = static_cast<uint32_t>(std::stoul(key));
                std::string why;  // (a file gone since is left out, not a reason to refuse the session)
                if (auto it = pads_.find(node); it != pads_.end() && p.contains("pads"))
                    for (const auto& [pad, path] : p["pads"].items()) it->second->load(static_cast<uint32_t>(std::stoul(pad)), path.get<std::string>(), why);
                if (auto it = pads_.find(node); it != pads_.end() && p.contains("options"))
                    for (const auto& [pad, o] : p["options"].items()) {
                        const auto i = static_cast<uint32_t>(std::stoul(pad));
                        it->second->setOptions(i, padOptionsOf(o, it->second->options(i)));
                    }
                if (auto it = tapes_.find(node); it != tapes_.end() && p.contains("tape"))
                    for (const Json& path : p["tape"]) it->second->add(path.get<std::string>());
            }
        // Instant replay, armed again (on the same strip, for as long).
        handle(Json{{"cmd", "replayDisarm"}});
        if (s.contains("replay") && s["replay"].is_object())
            handle(Json{{"cmd", "replayArm"}, {"node", s["replay"].value("node", 0u)}, {"seconds", s["replay"].value("seconds", 60.0)}});
        if (onGraphChanged) onGraphChanged();
        return {};
    } catch (const std::exception& e) {
        return std::string("the session is malformed: ") + e.what();
    }
}

}  // namespace faider::control
