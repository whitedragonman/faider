#include "faider/windows/Binder.h"

#include "faider/windows/AppCapture.h"

#include <algorithm>
#include <chrono>

namespace faider::windows {

namespace {
double steadySeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

size_t Binder::sync(bool now) {
    size_t opened = 0;
    auto& e = host_.engine();
    for (const auto& n : e.graph().nodes()) {
        if (n.deviceKey.empty() || n.deviceKey == "pads" || n.deviceKey == "tape") continue;  // (the controller's own players)
        std::string lastError;  // the same device's previous failure, if it failed
        int failures = 0;
        if (auto it = bound_.find(n.id.value); it != bound_.end() && it->second.device == n.deviceKey) {
            // Open and running: left alone. Lost (and not reopened by the host, as when its rate
            // was changed): opened again, at what it runs at now.
            const auto& was = it->second;
            const bool lost = was.source ? AudioHost::health(*was.source).lost : was.output ? AudioHost::health(*was.output).lost : false;
            // (and the engine still has it: a node removed and added again in one batch, as loading
            // a mix does, starts without its port)
            if ((was.source || was.output) && !lost && e.attached(n.id)) continue;
            // Failed before: not again until its wait is up (opening can take a while, and this runs
            // on the console's UI thread).
            if (!was.source && !was.output && !now && steadySeconds() < was.retryAt) continue;
            lastError = was.error;
            failures = was.failures;
        }
        const double started = steadySeconds();
        Bound b;
        b.device = n.deviceKey;
        b.name = n.name;
        b.input = n.kind == graph::NodeKind::Source;
        bool ok = false;
        if (n.kind == graph::NodeKind::Output) {
            if (n.deviceKey == "master") {
                // The clock's own output: the master device's buffer, or under ASIO, its first outputs.
                b.output = host_.clock() == AudioHost::Clock::Asio ? host_.asioOutput(0, n.channels, b.error) : host_.masterOutput();
                b.direct = true;
                if (!b.output && b.error.empty()) b.error = "there's no master device (the built-in clock is running)";
            } else {
                b.output = host_.openOutput(n.deviceKey, n.channels, b.error);
            }
            ok = b.output && e.attachOutput(n.id, b.output) == engine::EngineError::None;
        } else if (n.kind == graph::NodeKind::Source) {
            if (n.deviceKey == "default") b.source = host_.openInput("", false, n.channels, b.error);
            else if (n.deviceKey.rfind("loopback:", 0) == 0) b.source = host_.openInput(n.deviceKey.substr(9), true, n.channels, b.error);
            else if (n.deviceKey.rfind("app:", 0) == 0) {
                const uint32_t pid = findAppProcess(n.deviceKey.substr(4));
                if (pid) b.source = host_.openApp(pid, b.error);
                else b.error = n.deviceKey.substr(4) + " isn't running";
            } else {
                b.source = host_.openInput(n.deviceKey, false, n.channels, b.error);
            }
            ok = b.source && e.attachSource(n.id, b.source) == engine::EngineError::None;
        }
        if (ok) {
            b.error.clear();
            ++opened;
        } else {
            b.source.reset();  // (opened but not taken: nothing half-bound)
            b.output.reset();
            if (b.error.empty()) b.error = "the engine didn't take it";
            b.failures = failures + 1;
            b.retryAt = steadySeconds() + std::min(30.0, static_cast<double>(1 << std::min(b.failures, 5)));  // 2, 4, 8, 16, 30 s
        }
        const double tookMs = (steadySeconds() - started) * 1000.0;
        // The device by name: "Speakers (Realtek)", "what Speakers plays", "Windows' default".
        std::string label = n.deviceKey;
        {
            const bool loop = label.rfind("loopback:", 0) == 0;
            const std::string id = loop ? label.substr(9) : label;
            std::string name = deviceName && id != "default" && id != "master" && id.rfind("app:", 0) != 0 ? deviceName(id) : std::string();
            if (id == "default") name = "Windows' default";
            else if (id == "master") name = "the clock's device";
            else if (id.rfind("app:", 0) == 0) name = id.substr(4);
            if (!name.empty()) label = loop ? "what " + name + " plays" : name;
        }
        if (log && (ok || b.error != lastError))
            log(n.name + ": " + (ok ? "opened " + label : "couldn't open " + label + " (" + b.error + ")"));
        if (log && tookMs > 50.0) log(n.name + ": trying " + label + " took " + std::to_string(static_cast<int>(tookMs)) + " ms");
        bound_[n.id.value] = std::move(b);
    }
    std::erase_if(bound_, [&](const auto& b) { return !e.graph().find(graph::NodeId{b.first}); });
    return opened;
}

std::vector<Binder::Stream> Binder::streams() const {
    std::vector<Stream> out;
    for (const auto& [node, b] : bound_) {
        Stream s;
        s.node = node;
        s.device = b.device;
        s.name = b.name;
        s.input = b.input;
        s.open = b.source || b.output;
        s.error = b.error;
        s.direct = b.direct;
        if (b.source) s.health = AudioHost::health(*b.source);
        if (b.output) s.health = AudioHost::health(*b.output);
        s.direct = s.direct || s.health.direct;  // (the clock's own hardware: its channels, no stream of its own)
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace faider::windows
