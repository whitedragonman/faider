#include "Model.h"

#include "faider/control/Plugins.h"
#include "faider/modifiers/Builtins.h"

#include <algorithm>

namespace faider::ui {

void Model::refresh() {
    Json g = controller_.handle(Json{{"cmd", "graph"}});
    graph_ = g.value("ok", false) ? g : Json{{"nodes", Json::array()}, {"edges", Json::array()}};
    if (selected_ && !node(selected_)) selected_ = 0;
}

std::vector<Json> Model::nodes(const std::string& kind) const {
    std::vector<Json> out;
    for (const Json& n : graph_["nodes"])
        if (n["kind"] == kind) out.push_back(n);
    return out;
}

std::optional<Json> Model::node(uint32_t id) const {
    for (const Json& n : graph_["nodes"])
        if (n["id"] == id) return n;
    return std::nullopt;
}

bool Model::connected(uint32_t from, uint32_t to) const {
    for (const Json& e : graph_["edges"])
        if (e["from"] == from && e["to"] == to && !e.value("key", false)) return true;
    return false;
}

std::optional<uint32_t> Model::keyOf(uint32_t node) const {
    for (const Json& e : graph_["edges"])
        if (e["to"] == node && e.value("key", false)) return e["from"].get<uint32_t>();
    return std::nullopt;
}

uint32_t Model::nextId() const {
    uint32_t id = 1;
    for (const Json& n : graph_["nodes"]) id = std::max(id, n["id"].get<uint32_t>() + 1);
    return id;
}

void Model::select(uint32_t node) {
    if (selected_ == node) return;
    selected_ = node;
    sendChangeMessage();
}

Json Model::stack(uint32_t node) { return controller_.handle(Json{{"cmd", "stack"}, {"node", node}}); }
Json Model::meters() { return controller_.handle(Json{{"cmd", "meters"}}).value("meters", Json::object()); }
Json Model::devices() { return controller_.handle(Json{{"cmd", "devices"}}).value("devices", Json::array()); }
Json Model::modifiers() { return controller_.handle(Json{{"cmd", "modifiers"}}).value("modifiers", Json::array()); }

std::string Model::run(const Json& command) {
    Json reply = controller_.handle(command);
    note_.clear();
    lastError_ = reply.value("ok", false) ? std::string() : reply.value("error", std::string("refused"));
    if (onMessage && !lastError_.empty()) onMessage(command.value("cmd", std::string()) + ": " + lastError_, true);
    const std::string cmd = command.value("cmd", "");
    if (cmd != "setParam" && cmd != "setBypassed" && cmd != "padTrigger") refresh();
    sendChangeMessage();
    return lastError_;
}

std::string Model::setPan(uint32_t node, float pan) { return run(Json{{"cmd", "setPan"}, {"node", node}, {"pan", pan}}); }

std::string Model::rename(uint32_t node, const std::string& name) {
    return run(Json{{"cmd", "apply"}, {"edits", {{{"op", "rename"}, {"id", node}, {"name", name}}}}});
}

std::string Model::setColour(uint32_t node, const std::string& colour) {
    return run(Json{{"cmd", "setColour"}, {"node", node}, {"colour", colour}});
}

std::string Model::setOrder(const std::vector<uint32_t>& nodes) { return run(Json{{"cmd", "setOrder"}, {"nodes", nodes}}); }

std::vector<uint32_t> Model::order() const {
    std::vector<uint32_t> out;
    for (const Json& id : graph_.value("order", Json::array())) out.push_back(id.get<uint32_t>());
    return out;
}

std::string Model::undo() { return run(Json{{"cmd", "undo"}}); }
std::string Model::redo() { return run(Json{{"cmd", "redo"}}); }

std::string Model::nextUndo() {
    const Json h = controller_.handle(Json{{"cmd", "history"}}).value("undo", Json::array());
    return h.empty() ? std::string() : h[0].get<std::string>();
}

std::string Model::nextRedo() {
    const Json h = controller_.handle(Json{{"cmd", "history"}}).value("redo", Json::array());
    return h.empty() ? std::string() : h[0].get<std::string>();
}

std::string Model::addNode(const std::string& kind, const std::string& name, uint32_t channels, const std::string& device) {
    Json add = {{"op", "addNode"}, {"id", nextId()}, {"kind", kind}, {"name", name}, {"channels", channels}};
    if (!device.empty()) add["device"] = device;
    const std::string why = run(Json{{"cmd", "apply"}, {"edits", {add}}});
    if (why.empty() && kind == "output") run(Json{{"cmd", "setStack"}, {"node", add["id"]}, {"slots", "output"}});  // (its default sections)
    if (why.empty()) select(add["id"]);
    return why;
}

std::string Model::removeNode(uint32_t node) { return run(Json{{"cmd", "apply"}, {"edits", {{{"op", "removeNode"}, {"id", node}}}}}); }

std::string Model::toggleRoute(uint32_t from, uint32_t to) {
    const char* op = connected(from, to) ? "disconnect" : "connect";
    return run(Json{{"cmd", "apply"}, {"edits", {{{"op", op}, {"from", from}, {"to", to}}}}});
}

std::string Model::setKey(uint32_t from, uint32_t to) {
    Json edits = Json::array();
    if (auto key = keyOf(to)) edits.push_back({{"op", "disconnectKey"}, {"from", *key}, {"to", to}});
    edits.push_back({{"op", "connectKey"}, {"from", from}, {"to", to}});
    return run(Json{{"cmd", "apply"}, {"edits", edits}});
}

std::string Model::clearKey(uint32_t node) {
    auto key = keyOf(node);
    if (!key) return {};
    return run(Json{{"cmd", "apply"}, {"edits", {{{"op", "disconnectKey"}, {"from", *key}, {"to", node}}}}});
}

std::string Model::setFader(uint32_t node, float db) { return run(Json{{"cmd", "setFader"}, {"node", node}, {"db", db}}); }
std::string Model::setMute(uint32_t node, bool muted) { return run(Json{{"cmd", "setMute"}, {"node", node}, {"muted", muted}}); }
std::string Model::setParam(uint32_t node, uint32_t slot, uint32_t param, float value) {
    return run(Json{{"cmd", "setParam"}, {"node", node}, {"slot", slot}, {"param", param}, {"value", value}});
}
std::string Model::setBypassed(uint32_t node, uint32_t slot, bool bypassed) {
    return run(Json{{"cmd", "setBypassed"}, {"node", node}, {"slot", slot}, {"bypassed", bypassed}});
}

Json Model::slotsOf(uint32_t node) {
    // Each section kept as it is (its plugin's whole state too): {"keep": index}.
    Json slots = Json::array();
    const size_t n = stack(node).value("slots", Json::array()).size();
    for (size_t i = 0; i < n; ++i) slots.push_back({{"keep", i}});
    return slots;
}

// "Voice: inserted Gate" / "Voice: removed Gate" to the log, as the original said it.
void Model::logSection(uint32_t node, const std::string& what, const std::string& section) {
    if (!onMessage || section.empty()) return;
    const auto n = this->node(node);
    onMessage((n ? n->value("name", std::string()) : std::to_string(node)) + ": " + what + " " + section, false);
}

std::string Model::addSection(uint32_t node, const std::string& modifier) {
    Json slots = slotsOf(node);
    slots.push_back({{"modifier", modifier}});
    std::string why = run(Json{{"cmd", "setStack"}, {"node", node}, {"slots", slots}});
    if (why.empty()) {
        const Json now = stack(node).value("slots", Json::array());
        if (!now.empty()) logSection(node, "inserted", now.back().value("name", modifier));
    }
    return why;
}

std::string Model::removeSection(uint32_t node, uint32_t slot) {
    Json slots = slotsOf(node);
    if (slot >= slots.size()) return lastError_ = "no such section";
    const Json before = stack(node).value("slots", Json::array());
    const std::string name = slot < before.size() ? before[slot].value("name", std::string()) : std::string();
    slots.erase(slots.begin() + static_cast<std::ptrdiff_t>(slot));
    std::string why = run(Json{{"cmd", "setStack"}, {"node", node}, {"slots", slots}});
    if (why.empty()) logSection(node, "removed", name);
    return why;
}

std::string Model::moveSection(uint32_t node, uint32_t slot, int by) {
    Json slots = slotsOf(node);
    const int to = static_cast<int>(slot) + by;
    if (slot >= slots.size() || to < 0 || to >= static_cast<int>(slots.size())) return lastError_ = "can't move it there";
    std::swap(slots[slot], slots[static_cast<size_t>(to)]);
    return run(Json{{"cmd", "setStack"}, {"node", node}, {"slots", slots}});
}

std::string Model::applyPreset(uint32_t node, const std::string& preset) {
    builtin::Preset p = preset == "CALLS" ? builtin::Preset::Calls : preset == "CLEAN" ? builtin::Preset::Clean : builtin::Preset::Broadcast;
    Json slots = Json::array();
    for (const auto& slot : builtin::presetStrip(p)) {
        // Settings are by parameter name: find their ids from a throwaway instance.
        Json params = Json::object();
        if (auto m = modifiers::Modifier::create(slot.modifier, 48000.0, 64, 2))
            for (const auto& s : slot.settings)
                for (uint32_t i = 0; i < m->paramCount(); ++i) {
                    faider_param_info info{};
                    if (m->paramInfo(i, info) && std::string(info.name) == s.parameter) params[std::to_string(info.id)] = s.value;
                }
        slots.push_back({{"modifier", slot.modifier->id}, {"bypassed", slot.bypassed}, {"params", params}});
    }
    return run(Json{{"cmd", "setStack"}, {"node", node}, {"slots", slots}});
}

std::string Model::addPlugin(const hosts::PluginInfo& info) {
    if (!catalog_) return lastError_ = "no plugin catalog";
    catalog_->add(info);
    if (onPluginsChanged) onPluginsChanged();
    sendChangeMessage();
    return lastError_ = {};
}

size_t Model::finishScan(const std::vector<hosts::PluginInfo>& found, const std::vector<std::string>& folders) {
    if (!catalog_) return 0;
    const size_t gone = control::forgetMissing(*catalog_, found, folders);
    if (onPluginsChanged) onPluginsChanged();
    sendChangeMessage();
    return gone;
}

}  // namespace faider::ui
