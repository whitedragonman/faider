#include "faider/control/Controller.h"

#include "faider/Version.h"
#include "faider/control/Base64.h"
#include "faider/control/Plugins.h"

#include <cstring>
#include <filesystem>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <sstream>
#include <string_view>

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

// A tape's settings as JSON, and set from it (keys left out: as they are).
Json tapeOptionsJson(const engine::TapePlayer& t) { return {{"up", t.spinUp()}, {"down", t.spinDown()}, {"loop", t.loop()}}; }

void tapeOptions(engine::TapePlayer& t, const Json& j) {
    const double up = j.value("up", t.spinUp()), down = j.value("down", t.spinDown());
    const bool loop = j.value("loop", t.loop());
    if (!(up >= 0.0 && up <= engine::TapePlayer::kSpinMax && down >= 0.0 && down <= engine::TapePlayer::kSpinMax))
        throw std::runtime_error("up and down: 0..10 seconds");
    t.setSpin(up, down);
    t.setLoop(loop);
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
    : engine_(engine), devices_(devices), catalog_(catalog), extensions_(extensions) {}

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

void Controller::emit(Json event) {
    const std::string kind = event.value("event", "");
    if (kind == "devices") rateDirty_ = true;
    if (onEvent) onEvent(event);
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
    for (const auto& e : engine_.graph().edges()) {
        edges.push_back({{"from", e.from.value}, {"to", e.to.value}, {"key", e.key}});
        if (const auto* to = engine_.graph().find(e.to); !e.key && to->kind != NodeKind::Channel) edges.back()["db"] = engine_.send(e.from, e.to);
    }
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
        Json slot = {{"modifier", m.id()}, {"name", m.name()}, {"bypassed", m.bypassed.load()}, {"params", params}, {"tag", m.tag}};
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
                     {"editor", m.hasEditor()}, {"tag", m.tag}, {"level", m.level()}, {"params", paramsOf(m)}};
        if (const auto* d = findModifier(m.id())) slot["vendor"] = d->vendor ? d->vendor : "";
        slots.push_back(slot);
    }
    return slots;
}

std::string Controller::buildStack(const graph::Node& node, const Json& slots, std::shared_ptr<modifiers::Stack>& out,
                                   std::vector<std::string>* leftOut) const {
    if (!slots.is_array()) return "\"slots\" isn't a list";
    auto stack = std::make_shared<modifiers::Stack>(engine_.sampleRate(), engine_.maxFrames(), node.channels);
    // {"keep": I}: the node's section I as it is now (its modifier, bypass, parameters and its
    // whole state: a plugin's preset, IR or sample too), so editing the stack loses nothing.
    // It keeps its tag too (which section it is, for a plugin window following it).
    std::optional<Json> current;
    std::shared_ptr<const modifiers::Stack> now;
    auto keep = [&](size_t i) -> std::optional<Json> {
        if (!current) {
            now = engine_.stack(node.id);
            current = now ? slotsJson(*now) : Json::array();
        }
        return i < current->size() ? std::optional<Json>((*current)[i]) : std::nullopt;
    };
    std::set<uint64_t> tagged;  // (tags given out in this stack: each section its own)
    for (size_t i = 0; i < slots.size(); ++i) {
        Json s = slots[i];
        // (a tag given, from undo or redo: that section again, so its plugin window stays; a mix
        // loaded starts its own)
        uint64_t tag = !leftOut && s.is_object() && s.contains("tag") && s["tag"].is_number_unsigned() ? s["tag"].get<uint64_t>() : 0;
        if (s.is_object() && s.contains("keep")) {
            const Json& at = s["keep"];
            const auto k = at.is_number_integer() && at.get<int64_t>() >= 0 ? keep(static_cast<size_t>(at.get<int64_t>())) : std::nullopt;
            if (!k) return "slot " + std::to_string(i) + ": no section " + s["keep"].dump() + " to keep";
            tag = now->at(static_cast<size_t>(at.get<int64_t>())).tag;
            s = *k;
        }
        const std::string id = field<std::string>(s, "modifier");
        const auto* d = findModifier(id);
        const bool plugin = id.rfind("clap:", 0) == 0 || id.rfind("vst3:", 0) == 0 || id.rfind("lv2:", 0) == 0;
        const std::string label = node.name + ": " + s.value("name", plugin ? id.substr(id.find(':') + 1) : id);
        // A plugin that has gone or won't load, or a built-in one Faider no longer has: left out (and
        // said), so the rest of the session still loads.
        static constexpr std::string_view kRetired[] = {"dev.faider.robot", "dev.faider.echo", "dev.faider.radio", "dev.faider.pitch", "dev.faider.tone"};
        if (!d && leftOut && (plugin || std::find(std::begin(kRetired), std::end(kRetired), id) != std::end(kRetired))) {
            leftOut->push_back(label);
            continue;
        }
        if (!d) return "slot " + std::to_string(i) + ": no modifier \"" + id + "\"";
        if (auto e = stack->insert(stack->size(), d); e != modifiers::LoadError::None) {
            if (plugin && leftOut) {
                leftOut->push_back(label + " (" + modifiers::toString(e) + ")");
                continue;
            }
            return "slot " + std::to_string(i) + " (" + id + "): " + modifiers::toString(e);
        }
        auto& m = stack->at(stack->size() - 1);
        m.tag = tag && !tagged.count(tag) ? tag : ++nextTag_;
        nextTag_ = std::max(nextTag_, m.tag);
        tagged.insert(m.tag);
        // Its own state first (a plugin's), then the parameters over it. A plugin whose state was
        // taken already has its parameters in it: setting them again would only race it.
        bool stated = false;
        if (s.contains("state")) {
            std::vector<uint8_t> state;
            if (!s["state"].is_string() || !unbase64(s["state"].get<std::string>(), state))
                return "slot " + std::to_string(i) + ": \"state\" isn't base64";
            stated = m.loadState(state.data(), state.size());
            if (!stated && !leftOut) return "slot " + std::to_string(i) + " (" + id + "): its state was refused";
            if (!stated) leftOut->push_back(label + " (its settings were refused: it starts as new)");
        }
        if (s.contains("params") && !(plugin && stated)) {
            if (!s["params"].is_object()) return "slot " + std::to_string(i) + ": \"params\" isn't an object";
            for (const auto& [key, value] : s["params"].items()) {
                uint32_t param = 0;
                try {
                    param = static_cast<uint32_t>(std::stoul(key));
                } catch (...) {
                    return "slot " + std::to_string(i) + ": parameter \"" + key + "\" isn't a number";
                }
                // (loading a mix: a parameter a newer version doesn't have is skipped)
                if ((!value.is_number() || !m.setParam(param, value.get<float>())) && !leftOut)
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
        // Echo cancel given a key as its stack went in: undone in the same step, key first.
        if (request.value("cmd", std::string()) == "setStack" && reply.contains("key"))
            pending->step.undo.insert(pending->step.undo.begin(),
                                      Json{{"cmd", "apply"}, {"edits", {{{"op", "disconnectKey"}, {"from", reply["key"]}, {"to", request["node"]}}}}});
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
    } else if (cmd == "setSend") {
        const uint32_t from = nodeIdField(request, "from"), to = nodeIdField(request, "to");
        p.step.label = "mix level";
        p.step.undo = {{{"cmd", "setSend"}, {"from", from}, {"to", to}, {"db", engine_.send(NodeId{from}, NodeId{to})}}};
        p.step.merge = "send:" + std::to_string(from) + ":" + std::to_string(to);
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
        p.step.label = "plugins";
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
            // And what refers to nodes, which goes with them: put back for the ones that come back.
            std::vector<Hotkey> hotkeys;
            std::vector<Duck> ducks;
            std::vector<MidiMapping> midi;
            Json order;
            std::map<std::pair<uint32_t, uint32_t>, float> sends;
        };
        auto before = std::make_shared<Before>();
        before->graph = engine_.graph();
        before->hotkeys = hotkeys_;
        before->ducks = ducks_;
        before->midi = midi_;
        before->order = graphJson()["order"];
        for (const auto& e : before->graph.edges())
            if (!e.key) before->sends[{e.from.value, e.to.value}] = engine_.send(e.from, e.to);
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
                if (std::find(now.edges().begin(), now.edges().end(), e) == now.edges().end()) {
                    edits.push_back({{"op", e.key ? "connectKey" : "connect"}, {"from", e.from.value}, {"to", e.to.value}});
                    if (!e.key) edits.back()["db"] = before->sends[{e.from.value, e.to.value}];
                }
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
            if (added.empty()) return;
            std::set<uint32_t> back;
            for (const graph::Node* n : added) back.insert(n->id.value);
            for (const Hotkey& h : before->hotkeys)
                if (back.count(h.node)) step.undo.push_back({{"cmd", "hotkeyAdd"}, {"hotkey", hotkeyJson(h)}});
            for (const Duck& d : before->ducks)
                if (back.count(d.key) || back.count(d.target)) step.undo.push_back({{"cmd", "duckAdd"}, {"duck", duckJson(d)}});
            for (const MidiMapping& m : before->midi)
                if (back.count(m.target.node) || (m.target.action == "send" && back.count(m.target.param))) step.undo.push_back({{"cmd", "midiMap"}, {"mapping", toJson(m)}});
            step.undo.push_back({{"cmd", "setOrder"}, {"nodes", before->order}});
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

namespace {
bool hotkeyHasNode(const std::string& action) {
    static const char* actions[] = {"mute", "talk", "cut", "solo", "record", "pad", "tape", "tapeNext"};
    return std::any_of(std::begin(actions), std::end(actions), [&](const char* a) { return action == a; });
}
}  // namespace

Json Controller::hotkeyJson(const Hotkey& h) {
    Json j = {{"key", h.key}, {"action", h.action}};
    if (hotkeyHasNode(h.action)) j["node"] = h.node;
    if (h.action == "pad") j["pad"] = h.pad;
    if (h.action == "scene") j["scene"] = h.scene;
    return j;
}

Controller::Hotkey Controller::hotkeyOf(const Json& j) const {
    Hotkey h;
    h.key = field<std::string>(j, "key");
    h.action = field<std::string>(j, "action");
    static const char* actions[] = {"mute",   "talk",      "cut",  "solo", "scene",  "pad",  "tape", "tapeNext",
                                    "record", "recordAll", "undo", "redo", "replay", "mini", "overlay"};
    if (std::none_of(std::begin(actions), std::end(actions), [&](const char* a) { return h.action == a; }))
        throw std::runtime_error("unknown action \"" + h.action + "\"");
    if (hotkeyHasNode(h.action)) {
        h.node = nodeIdField(j, "node");
        const graph::Node* n = engine_.graph().find(NodeId{h.node});
        if (!n) throw std::runtime_error("no such node");
        const bool tape = h.action == "tape" || h.action == "tapeNext";
        if (tape && n->deviceKey != "tape") throw std::runtime_error("that node isn't a tape");
        if (h.action != "pad" && !tape && n->kind == NodeKind::Source) throw std::runtime_error("a source has no strip");
        if (h.action == "solo" && n->kind == NodeKind::Output) throw std::runtime_error("an output isn't soloed (it's what you hear)");
    }
    if (h.action == "pad") h.pad = field<uint32_t>(j, "pad");
    if (h.action == "scene") h.scene = field<std::string>(j, "scene");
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
            if (cmd == "hotkeySet") releaseHeld();  // (one held may be the one changed)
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
            releaseHeld();  // (what it held let go; the indices move)
            hotkeys_.erase(hotkeys_.begin() + static_cast<std::ptrdiff_t>(index));
            emit({{"event", "hotkeys"}});
        } else if (cmd == "hotkeyPress" || cmd == "hotkeyRelease") {
            const auto index = field<size_t>(request, "index");
            if (index >= hotkeys_.size()) return fail("no such hotkey");
            const Hotkey h = hotkeys_[index];
            const bool press = cmd == "hotkeyPress";
            if (h.action == "talk" || h.action == "cut" || h.action == "pad") {
                if (press) held_.insert(index);
                else held_.erase(index);
            }
            const NodeId node{h.node};
            // Each through its own command, so it's checked, announced and undoable as any other.
            if (h.action == "mute" && press) return handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", !engine_.muted(node)}});
            if (h.action == "talk") return handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", !press}});
            if (h.action == "cut") return handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", press}});
            if (h.action == "scene" && press) return handle(Json{{"cmd", "sceneRecall"}, {"name", h.scene}});
            if (h.action == "pad") return handle(Json{{"cmd", press ? "padTrigger" : "padRelease"}, {"node", h.node}, {"pad", h.pad}});
            if (h.action == "replay" && press) return handle(Json{{"cmd", "replaySave"}});
            if (h.action == "solo" && press) return handle(Json{{"cmd", "setSolo"}, {"node", h.node}, {"solo", solo_.count(h.node) == 0}});
            if (h.action == "record" && press) return handle(Json{{"cmd", recordings_.count(h.node) ? "recordStop" : "record"}, {"node", h.node}});
            if (h.action == "recordAll" && press) return handle(Json{{"cmd", recordings_.empty() ? "recordAll" : "recordAllStop"}});
            if (h.action == "tape" && press) {
                const auto it = tapes_.find(h.node);
                return handle(Json{{"cmd", it != tapes_.end() && it->second->playing() ? "tapePause" : "tapePlay"}, {"node", h.node}});
            }
            if (h.action == "tapeNext" && press) return handle(Json{{"cmd", "tapeNext"}, {"node", h.node}});
            if ((h.action == "undo" || h.action == "redo") && press) return handle(Json{{"cmd", h.action}});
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
        } else if (cmd == "duckSet") {  // (as deep as it is now, and on from there)
            const auto index = field<size_t>(request, "index");
            if (index >= ducks_.size()) return fail("no such duck");
            Duck d = duckOf(request.at("duck"));
            if (d.key != ducks_[index].key || d.target != ducks_[index].target) return fail("a duck keeps its key and target");
            d.now = ducks_[index].now;
            d.quietSince = ducks_[index].quietSince;
            d.last = ducks_[index].last;
            ducks_[index] = d;
            runDucks();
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
            // A strip removed: its plugins' windows shut now, not when it's freed (but only once the
            // edit is taken: a refused one leaves them open).
            std::set<uint32_t> removed;
            std::vector<std::shared_ptr<modifiers::Stack>> closing;
            for (const auto& e : edits)
                if (const auto* r = std::get_if<graph::RemoveNode>(&e); r && engine_.graph().find(r->id)) {
                    removed.insert(r->id.value);
                    if (auto old = engine_.stackForControl(r->id)) closing.push_back(std::move(old));
                }
            // Held hotkeys on a node going: let go now, while their nodes are the ones they held (a
            // refused edit leaves them let go: a talk key's mic muted, the safe way round).
            if (std::any_of(hotkeys_.begin(), hotkeys_.end(), [&](const Hotkey& h) { return h.node && removed.count(h.node); })) releaseHeld();
            if (auto rejection = engine_.apply(edits))
                return fail(std::string("edit ") + std::to_string(rejection->editIndex) + ": " + graph::toString(rejection->error));
            for (const Json& e : list)  // (a route made with its level)
                if (e.value("op", "") == "connect" && e.contains("db") && e["db"].is_number())
                    engine_.setSend(NodeId{nodeIdField(e, "from")}, NodeId{nodeIdField(e, "to")}, e["db"].get<float>());
            for (const auto& old : closing) closeEditorsOf(old);
            forgetNodes([&](uint32_t id) { return removed.count(id) > 0 || !engine_.graph().find(NodeId{id}); });
            std::erase_if(colours_, [&](const auto& c) { return !engine_.graph().find(NodeId{c.first}); });
            std::erase_if(solo_, [&](uint32_t id) { return !engine_.graph().find(NodeId{id}); });
            std::erase_if(spacers_, [&](uint32_t id) { return !engine_.graph().find(NodeId{id}); });
            applySolo();
            // (a node gone leaves the order too: a new node given its id later starts afresh)
            std::erase_if(order_, [&](uint32_t id) { return !engine_.graph().find(NodeId{id}); });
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
            auto old = engine_.stackForControl(NodeId{node});
            if (engine_.setStack(NodeId{node}, stack) != engine::EngineError::None) return fail("the stack doesn't fit the node");
            closeEditorsOf(old);  // (after: a refused stack leaves its windows open)
            std::erase_if(glides_, [&](const Glide& g) { return g.node == node && !g.fader && !g.pan; });  // (its sections moved)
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
                    // (not a step of its own: this setStack's step takes it back too; see handle)
                    const bool wasReplaying = replaying_;
                    replaying_ = true;
                    const Json r = handle(Json{{"cmd", "apply"}, {"edits", {{{"op", "connectKey"}, {"from", out}, {"to", node}}}}});
                    replaying_ = wasReplaying;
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
        } else if (cmd == "setSend") {
            const NodeId from{nodeIdField(request, "from")}, to{nodeIdField(request, "to")};
            if (engine_.setSend(from, to, field<float>(request, "db")) != engine::EngineError::None) return fail("no such route into a mix");
            emit({{"event", "send"}, {"from", from.value}, {"to", to.value}, {"db", engine_.send(from, to)}});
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
            if (m.target.action != "scene" && !engine_.graph().find(NodeId{m.target.node})) return fail("no such node");
            midi_.push_back(m);
            reply["index"] = midi_.size() - 1;
        } else if (cmd == "midiUnmap") {
            const auto index = field<size_t>(request, "index");
            if (index >= midi_.size()) return fail("no such mapping");
            midi_.erase(midi_.begin() + static_cast<std::ptrdiff_t>(index));
        } else if (cmd == "midiLearn") {
            MidiTarget t = targetFromJson(request.at("target"));
            if (t.action != "scene" && !engine_.graph().find(NodeId{t.node})) return fail("no such node");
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
            const double glide = request.value("glide", sceneGlide_);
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
            if (path.empty()) path = recordPath(n->name);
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
                path = recordPath("Replay " + n->name);
                if (path.empty()) return fail("no path (and no record folder)");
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
        } else if (cmd == "tapeGo") {  // (that item, playing)
            if (!tapeOf(request)->go(field<size_t>(request, "item"))) return fail("no such item");
            return handle(Json{{"cmd", "tapePlay"}, {"node", request["node"]}});
        } else if (cmd == "tapeRemove") {
            if (!tapeOf(request)->remove(field<size_t>(request, "item"))) return fail("no such item");
        } else if (cmd == "tapeMove") {
            if (!tapeOf(request)->move(field<size_t>(request, "item"), field<size_t>(request, "to"))) return fail("no such item");
        } else if (cmd == "tapeOptions") {
            tapeOptions(*tapeOf(request), request);
        } else if (cmd == "tape") {
            auto* t = tapeOf(request);
            reply["playlist"] = t->playlist();
            reply["playing"] = t->playing();
            reply["speed"] = t->speed();
            reply["options"] = tapeOptionsJson(*t);
            reply["current"] = t->current();
            reply["position"] = t->position();
            if (auto e = t->lastError(); !e.empty()) reply["warning"] = e;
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

namespace {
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
    if (!j.is_object()) throw std::runtime_error("a duck is {key, target, db?, threshold?, attack?, hold?, release?}");
    Duck d;
    d.key = nodeIdField(j, "key");
    d.target = nodeIdField(j, "target");
    const graph::Node* key = engine_.graph().find(NodeId{d.key});
    const graph::Node* target = engine_.graph().find(NodeId{d.target});
    if (!key || !target) throw std::runtime_error("no such node");
    if (target->kind == NodeKind::Source) throw std::runtime_error("a source can't be ducked (it has no fader)");
    if (d.key == d.target) throw std::runtime_error("a strip can't duck itself");
    d.db = j.value("db", -12.0f);
    d.threshold = j.value("threshold", -40.0f);
    d.attack = j.value("attack", 0.0);
    d.hold = j.value("hold", 0.3);
    d.release = j.value("release", 1.0);
    if (!(d.db >= -60.0f && d.db <= 0.0f)) throw std::runtime_error("db: -60..0");
    if (!(d.threshold >= -60.0f && d.threshold <= 0.0f)) throw std::runtime_error("threshold: -60..0");
    if (!(d.attack >= 0.0 && d.attack <= 2.0)) throw std::runtime_error("attack: 0..2 seconds");
    if (!(d.hold >= 0.0 && d.hold <= 5.0)) throw std::runtime_error("hold: 0..5 seconds");
    if (!(d.release >= 0.0 && d.release <= 10.0)) throw std::runtime_error("release: 0..10 seconds");
    return d;
}

Json Controller::duckJson(const Duck& d) {
    return {{"key", d.key}, {"target", d.target}, {"db", d.db}, {"threshold", d.threshold}, {"attack", d.attack}, {"hold", d.hold}, {"release", d.release}};
}

// Each duck follows its key; a target ducked by several goes down by the most.
void Controller::runDucks() {
    if (ducks_.empty()) return;
    const auto now = std::chrono::steady_clock::now();
    std::map<uint32_t, float> down;
    for (auto& d : ducks_) {
        const double dt = d.last == std::chrono::steady_clock::time_point{} ? 0.0 : std::chrono::duration<double>(now - d.last).count();
        d.last = now;
        if (engine_.level(NodeId{d.key}) > std::pow(10.0f, d.threshold / 20.0f)) {
            d.quietSince = {};
            d.now = d.attack <= 0.0 ? d.db : std::max(d.db, d.now + static_cast<float>(d.db * dt / d.attack));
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

// What changed in Windows' devices since the last look, as the original Faider logged it
// ("added: NAME", "removed: NAME", "NAME: active -> unplugged", "Windows default playback: NAME"),
// and the mix following them (devicesChanged).
Json Controller::followDevices() {
    Json removed = Json::array(), log = Json::array();
    auto result = [&] { return Json{{"removed", removed}, {"log", log}}; };
    if (!devices_) return result();
    const auto list = devices_->backend().list();
    if (list.empty()) {  // (Windows didn't answer, not every device gone)
        deviceGoneSince_.clear();
        return result();
    }
    {
        std::map<std::string, SeenDevice> now;
        for (const auto& d : list) {
            SeenDevice s{d.name, !d.enabled ? "disabled" : !d.present ? "unplugged" : "active", d.flow == devices::Flow::Render, false};
            if (d.present && d.enabled)
                if (const auto st = devices_->backend().state(d.id)) s.isDefault = st->defaultFor[static_cast<size_t>(devices::Role::Console)];
            now[d.id] = std::move(s);
        }
        if (endpointsKnown_) {
            for (const auto& [id, s] : now) {
                const auto was = endpoints_.find(id);
                if (was == endpoints_.end()) log.push_back("added: " + s.name);
                else if (was->second.state != s.state) log.push_back(s.name + ": " + was->second.state + " -> " + s.state);
                if (s.isDefault && (was == endpoints_.end() || !was->second.isDefault))
                    log.push_back(std::string("Windows default ") + (s.playback ? "playback" : "recording") + ": " + s.name);
            }
            for (const auto& [id, s] : endpoints_)
                if (!now.count(id)) log.push_back("removed: " + s.name);
        }
        endpoints_ = std::move(now);
        endpointsKnown_ = true;
    }
    if (!autoDevices_) {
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

    // Gone: timed from when it was first seen gone; deleted once that's past the grace time. New
    // devices are never given a strip: that's the user's to do.
    const auto now = std::chrono::steady_clock::now();
    std::map<std::string, std::chrono::steady_clock::time_point> since;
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
    return result();
}

std::string Controller::recordPath(std::string strip) const {
    if (recordFolder_.empty()) return {};
    for (char& ch : strip)
        if (static_cast<unsigned char>(ch) < 32 || std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) ch = '_';
    while (!strip.empty() && (strip.back() == '.' || strip.back() == ' ')) strip.pop_back();  // (Windows drops them)
    if (strip.empty()) strip = "Strip";
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char date[16], time[16];
    std::strftime(date, sizeof date, "%Y-%m-%d", &local);
    std::strftime(time, sizeof time, "%H-%M-%S", &local);
    std::string name;
    for (size_t i = 0; i < recordName_.size();) {
        const std::pair<const char*, std::string> parts[] = {{"{strip}", strip}, {"{date}", date}, {"{time}", time}};
        const auto* part = std::find_if(std::begin(parts), std::end(parts), [&](const auto& p) { return recordName_.compare(i, 7, p.first) == 0 || recordName_.compare(i, 6, p.first) == 0; });
        if (part == std::end(parts)) name += recordName_[i++];
        else name += part->second, i += std::strlen(part->first);
    }
    const std::string base = recordFolder_ + "\\" + name;
    std::error_code ignored;  // (one that can't be made: the recording says so)
    std::filesystem::create_directories(std::filesystem::path(std::u8string(base.begin(), base.end())).parent_path(), ignored);
    // (one there already, in any format, or two strips of one name in the same second: a number after it)
    auto taken = [&](const std::string& path) {
        std::error_code none;
        for (const char* ending : {"wav", "flac", "aiff", "ogg", "mp3", "m4a", "opus"}) {
            const std::string there = path.substr(0, path.size() - 3) + ending;
            if (std::filesystem::exists(std::filesystem::path(std::u8string(there.begin(), there.end())), none)) return true;
        }
        return std::any_of(recordings_.begin(), recordings_.end(), [&](const auto& r) { return r.second->recording() && r.second->path() == path; });
    };
    std::string path = base + ".wav";
    for (int k = 2; taken(path); ++k) path = base + " (" + std::to_string(k) + ").wav";
    return path;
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
    const float talking = std::pow(10.0f, warnings_.talkDb / 20.0f);
    const int enough = std::max(1, static_cast<int>(std::lround(warnings_.talkAfter * 10.0)));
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
        int count = level > talking ? before + 1 : std::max(0, before - 1);
        if (count >= enough && (lastMutedWarning_ == std::chrono::steady_clock::time_point{} || now - lastMutedWarning_ >= std::chrono::duration<double>(warnings_.talkEvery))) {
            lastMutedWarning_ = now;
            count = 0;
            emit({{"event", "talkingMuted"}, {"node", n.id.value}, {"name", n.name}});
        }
        heard[n.id.value] = count;
    }
    mutedTalk_ = std::move(heard);

    // Clipping: a strip at full scale (a "clip" event, each strip only so often).
    for (const auto& n : g.nodes()) {
        if (n.kind == NodeKind::Source) continue;
        const auto [l, r] = engine_.levels(n.id);
        if (std::max(l, r) < 0.999f) continue;
        auto& last = lastClip_[n.id.value];
        if (last != std::chrono::steady_clock::time_point{} && now - last < std::chrono::duration<double>(warnings_.clipEvery)) continue;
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
                if (!to || !on(to->id) || engine_.send(e.from, e.to) <= engine::kFaderMin) continue;
                if (to->kind == NodeKind::Output) reaches = true;
                else stack.push_back(to->id.value);
            }
        }
        if (!reaches) continue;
        live = true;
        level = std::max(level, engine_.level(mic.id));
    }
    if (live && level > std::pow(10.0f, warnings_.talkDb / 20.0f)) talkingUntil_ = now + std::chrono::milliseconds(250);
    bool recording = false;
    for (const auto& [node, r] : recordings_) recording = recording || r->recording();
    const Json light = {{"live", live}, {"talking", live && now < talkingUntil_}, {"recording", recording},
                        {"held", std::any_of(held_.begin(), held_.end(), [&](size_t i) { return i < hotkeys_.size() && hotkeys_[i].action == "talk"; })}};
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
    // Plugins' control-thread work: a VST3's window shown Faider's changes, a CLAP's callbacks.
    if (const auto now = std::chrono::steady_clock::now(); now >= nextIdle_) {
        nextIdle_ = now + std::chrono::milliseconds(50);
        for (const auto& n : engine_.graph().nodes())
            if (auto stack = engine_.stackForControl(n.id))
                for (size_t i = 0; i < stack->size(); ++i) stack->at(i).idle();
    }
    // The devices a new mix uses looked at once, then those gone every 2 s (gone long enough?).
    if (followPending_ || (!deviceGoneSince_.empty() && std::chrono::steady_clock::now() >= nextDeviceCheck_)) {
        followPending_ = false;
        nextDeviceCheck_ = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        if (const Json c = followDevices(); !c["removed"].empty() || !c["log"].empty())
            emit({{"event", "devices"}, {"removed", c["removed"]}, {"log", c["log"]}});
    }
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
        const bool pressed = isNote ? !released : v >= 64 && !map.down;
        if (isCc) map.down = v >= 64;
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
        } else if (t.action == "solo") {
            handle(Json{{"cmd", "setSolo"}, {"node", t.node}, {"solo", isNote ? solo_.count(t.node) == 0 : v >= 64}});
        } else if (t.action == "send") {
            if (isCc) handle(Json{{"cmd", "setSend"}, {"from", t.node}, {"to", t.param}, {"db", faderDbFor(v)}});
        } else if (t.action == "scene") {
            if (pressed) handle(Json{{"cmd", "sceneRecall"}, {"name", t.scene}});
        } else if (t.action == "tapeNext") {
            if (pressed) handle(Json{{"cmd", "tapeNext"}, {"node", t.node}});
        } else if (t.action == "tape") {
            const auto it = tapes_.find(t.node);
            if (pressed && it != tapes_.end()) handle(Json{{"cmd", it->second->playing() ? "tapePause" : "tapePlay"}, {"node", t.node}});
        } else if (t.action == "record") {
            if (pressed) handle(Json{{"cmd", recordings_.count(t.node) ? "recordStop" : "record"}, {"node", t.node}});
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
        Json levels = Json::object();  // (what each of its inputs sends to it)
        for (const auto& e : engine_.graph().edges())
            if (!e.key && e.to == n.id && n.kind != NodeKind::Channel) levels[std::to_string(e.from.value)] = engine_.send(e.from, e.to);
        if (!levels.empty()) nodes[std::to_string(n.id.value)]["inputs"] = levels;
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
        const Json levels = s.value("inputs", Json::object());
        for (const auto& [from, db] : levels.items()) {
            const NodeId in{static_cast<uint32_t>(std::stoul(from))};
            if (engine_.graph().hasEdge(in, id)) glides_.push_back({id.value, 0, 0, false, false, engine_.send(in, id), db.get<float>(), in.value});
        }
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
        if (g.send) engine_.setSend(NodeId{g.send}, NodeId{g.node}, v);
        else if (g.fader) engine_.setFader(NodeId{g.node}, v);
        else if (g.pan) engine_.setPan(NodeId{g.node}, v);
        else engine_.setParam(NodeId{g.node}, g.slot, g.param, v);
    }
    if (t >= 1.0) glides_.clear();
}

Json Controller::devicesChanged() {
    followPending_ = false;
    Json changes = followDevices();
    emit({{"event", "devices"}, {"removed", changes["removed"]}, {"log", changes["log"]}});
    return changes;
}

void Controller::closeEditors(uint32_t node) { closeEditorsOf(engine_.stackForControl(NodeId{node})); }

void Controller::closeEditorsOf(const std::shared_ptr<modifiers::Stack>& old) {
    // (the old stack may outlive the swap a moment, in the audio thread's last program: its plugins'
    // windows go now, on this thread, not whenever it's freed)
    if (old)
        for (size_t i = 0; i < old->size(); ++i) old->at(i).closeEditor();
}

void Controller::releaseHeld() {
    // Hotkeys held down, let go as their key would (a talk key: muted again), before the list
    // changes under them; their release, when the key comes up, then finds nothing.
    const auto held = held_;
    held_.clear();
    for (size_t i : held) {
        if (i >= hotkeys_.size()) continue;
        const Hotkey h = hotkeys_[i];
        if (!engine_.graph().find(NodeId{h.node})) continue;
        if (h.action == "talk") handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", true}});
        else if (h.action == "cut") handle(Json{{"cmd", "setMute"}, {"node", h.node}, {"muted", false}});
        else if (h.action == "pad") handle(Json{{"cmd", "padRelease"}, {"node", h.node}, {"pad", h.pad}});
    }
}

void Controller::forgetNodes(const std::function<bool(uint32_t)>& gone) {
    // What referred to nodes that went (or were removed and made again: their ids reused), so
    // nothing drives a new node by an old one's id.
    // (held hotkeys were let go by the caller, before the graph changed)
    std::erase_if(hotkeys_, [&](const Hotkey& h) { return h.node && gone(h.node); });
    // A duck whose key went: its target up again (the engine keeps a duck until told).
    for (const Duck& d : ducks_)
        if ((gone(d.key) || gone(d.target)) && !gone(d.target)) engine_.setDuck(NodeId{d.target}, 0.0f);
    std::erase_if(ducks_, [&](const Duck& d) { return gone(d.key) || gone(d.target); });
    runDucks();
    // A strip recording when it went: its file finished, as Stop does.
    std::vector<uint32_t> recording;
    for (const auto& [node, r] : recordings_)
        if (gone(node)) recording.push_back(node);
    for (uint32_t node : recording) {
        auto it = recordings_.find(node);
        it->second->stop();
        const std::string path = it->second->path();
        recordings_.erase(it);
        emit({{"event", "recording"}, {"node", node}, {"recording", false}});
        if (onRecorded) onRecorded(node, path);
    }
    auto lost = [&](const MidiTarget& t) { return t.action != "scene" && (gone(t.node) || (t.action == "send" && gone(t.param))); };
    std::erase_if(midi_, [&](const MidiMapping& m) { return lost(m.target); });
    if (learning_ && lost(*learning_)) learning_.reset();
    std::erase_if(combinators_, [&](const auto& c) { return gone(c.first); });
    for (auto& [sum, paths] : combinators_) std::erase_if(paths, [&](uint32_t p) { return gone(p); });
    std::erase_if(glides_, [&](const Glide& g) { return gone(g.node) || (g.send && gone(g.send)); });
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
    Json scenes = Json::object();
    for (const auto& [name, scene] : scenes_) scenes[name] = scene;
    s["scenes"] = scenes;
    Json hotkeys = Json::array();
    for (const auto& h : hotkeys_) hotkeys.push_back(hotkeyJson(h));
    s["hotkeys"] = hotkeys;
    Json ducks = Json::array();
    for (const auto& d : ducks_) ducks.push_back(duckJson(d));
    s["ducks"] = ducks;
    Json synced = Json::array();
    for (const auto& k : rateSync_)
        synced.push_back({{"id", k.id}, {"name", k.name}, {"flow", k.flow == devices::Flow::Render ? "playback" : "recording"}});
    s["rateSync"] = {{"all", rateSyncAll_}, {"devices", synced}};
    s["autoDevices"] = autoDevices_;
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
    for (const auto& [node, t] : tapes_) players[std::to_string(node)].update({{"tape", t->playlist()}, {"tapeOptions", tapeOptionsJson(*t)}});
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
        // Every stack is replaced: the old ones' windows shut, and the old mix's hotkeys, ducks,
        // recordings and mappings let go (every node goes; the same ids come back as new nodes).
        std::vector<std::shared_ptr<modifiers::Stack>> closing;
        for (const auto& n : engine_.graph().nodes())
            if (auto old = engine_.stackForControl(n.id)) closing.push_back(std::move(old));
        releaseHeld();  // (a talk key held: muted again, on the node it held, before it goes)
        if (auto rejection = engine_.apply(edits)) return std::string("the session couldn't be applied: ") + graph::toString(rejection->error);
        for (const auto& old : closing) closeEditorsOf(old);
        forgetNodes([](uint32_t) { return true; });
        undo_.clear();  // (the old mix's steps would edit nodes that are new now)
        redo_.clear();
        // From here the new graph is in: a part that's malformed is left out (and said), not a
        // reason to stop half way.
        auto part = [&](const char* what, const std::function<void()>& f) {
            try {
                f();
            } catch (const std::exception& e) {
                loadWarnings_.push_back(std::string(what) + " (" + e.what() + ")");
            }
        };
        part("MIDI and scenes", [&] {
            midi_ = std::move(midi);
            learning_.reset();
            scenes_.clear();
            glides_.clear();
            if (s.contains("scenes"))
                for (const auto& [name, scene] : s["scenes"].items()) scenes_[name] = scene;
        });
        part("ducks", [&] {
            ducks_.clear();
            for (const Json& j : s.value("ducks", Json::array())) {
                try {
                    ducks_.push_back(duckOf(j));
                } catch (const std::exception&) {
                }
            }
        });
        part("device settings", [&] {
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
        });
        part("combinators", [&] {
            combinators_.clear();
            for (const Json& j : s.value("combinators", Json::array()))
                if (j.is_object() && j.contains("node") && j["node"].is_number_unsigned() && j.value("paths", Json::array()).is_array()) {
                    auto& paths = combinators_[j["node"].get<uint32_t>()];
                    for (const Json& p : j["paths"])
                        if (p.is_number_unsigned()) paths.push_back(p.get<uint32_t>());
                }
        });
        // Hotkeys: those that still make sense in this mix (one that doesn't read: left out).
        part("hotkeys", [&] {
            hotkeys_.clear();
            for (const Json& j : s.value("hotkeys", Json::array())) {
                try {
                    hotkeys_.push_back(hotkeyOf(j));
                } catch (const std::exception&) {
                }
            }
        });
        for (auto& [id, stack] : stacks) {
            closeEditors(id.value);
            engine_.setStack(id, stack);
        }
        part("faders", [&] {
            colours_.clear();
            spacers_.clear();
            solo_.clear();  // (solo isn't kept: a mix never starts cut)
            applySolo();
            for (const Json& e : s.at("edges"))
                if (e.contains("db") && e["db"].is_number()) engine_.setSend(NodeId{nodeIdField(e, "from")}, NodeId{nodeIdField(e, "to")}, e["db"].get<float>());
            for (const Json& n : s.at("nodes")) {
                const NodeId id{nodeIdField(n, "id")};
                if (n.contains("fader")) engine_.setFader(id, field<float>(n, "fader"));
                if (n.contains("muted")) engine_.setMuted(id, field<bool>(n, "muted"));
                if (n.contains("pan")) engine_.setPan(id, field<float>(n, "pan"));
                if (n.contains("colour") && n["colour"].is_string()) colours_[id.value] = n["colour"].get<std::string>();
                if (n.contains("active") && n["active"].is_boolean()) engine_.setActive(id, n["active"].get<bool>());
                if (n.value("spacer", false)) spacers_.insert(id.value);
            }
        });
        part("order", [&] {
            order_.clear();
            if (s.contains("order") && s["order"].is_array())
                for (const Json& id : s["order"])
                    if (id.is_number_integer() && id.get<int64_t>() > 0) order_.push_back(id.get<uint32_t>());
        });
        bindPlayers();
        part("players", [&] {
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
                    if (auto it = tapes_.find(node); it != tapes_.end() && p.contains("tapeOptions")) tapeOptions(*it->second, p["tapeOptions"]);
                }
        });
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
