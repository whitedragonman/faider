#include "faider/engine/Engine.h"

#include <algorithm>
#include <cmath>
#include <set>

#include <xmmintrin.h>

namespace faider::engine {

// A fixed delay for one input (latency compensation). Its own output buffer, so the source's
// buffer, which other nodes may also read, stays as it was.
class DelayLine {
public:
    DelayLine(uint32_t channels, uint32_t delay, uint32_t maxFrames)
        : channels_(channels), delay_(delay), length_(delay + 1),
          line_(static_cast<size_t>(channels) * length_, 0.0f), out_(static_cast<size_t>(channels) * maxFrames, 0.0f),
          maxFrames_(maxFrames) {}

    uint32_t channels() const { return channels_; }
    uint32_t delay() const { return delay_; }

    // Returns out[c] pointers (frames long): the input as it was `delay` frames ago.
    const float* run(uint32_t c, const float* in, uint32_t frames, uint32_t startPos) {
        float* line = line_.data() + static_cast<size_t>(c) * length_;
        float* out = out_.data() + static_cast<size_t>(c) * maxFrames_;
        uint32_t w = startPos;
        for (uint32_t i = 0; i < frames; ++i) {
            line[w] = in[i];
            out[i] = line[(w + 1) % length_];  // written `delay` frames ago (length is delay + 1)
            w = (w + 1) % length_;
        }
        return out;
    }
    uint32_t pos = 0;  // where the next block starts writing (all channels share it)
    uint32_t length() const { return length_; }

private:
    uint32_t channels_, delay_, length_;
    std::vector<float> line_, out_;
    uint32_t maxFrames_;
};

Engine::Engine(double sampleRate, uint32_t maxFrames) : sampleRate_(sampleRate), maxFrames_(std::max(1u, maxFrames)) {
    publish();
}

Engine::~Engine() = default;

std::optional<graph::Rejection> Engine::apply(const std::vector<graph::Edit>& edits) {
    auto result = graph_.apply(edits);
    if (!result.succeeded()) return result.rejection();
    graph_ = std::move(result.value());

    // Nodes that went: their stacks, ports and delay lines go with them (freed once the audio
    // thread is past every Program that used them). A node removed and added again in the same
    // batch (its id reused, as loading a mix does) is a new node: none of the old one's stack,
    // state, ports or taps is kept (its channels or kind may differ).
    std::set<uint32_t> removed;
    for (const auto& e : edits)
        if (const auto* r = std::get_if<graph::RemoveNode>(&e)) removed.insert(r->id.value);
    auto gone = [&](uint32_t id) { return removed.count(id) > 0 || !graph_.find(NodeId{id}); };
    std::erase_if(stacks_, [&](const auto& e) { return gone(e.first); });
    std::erase_if(states_, [&](const auto& e) { return gone(e.first); });
    std::erase_if(sourceLevels_, [&](const auto& e) { return gone(e.first); });
    std::erase_if(sources_, [&](const auto& e) { return gone(e.first); });
    std::erase_if(outputs_, [&](const auto& e) { return gone(e.first); });
    std::erase_if(taps_, [&](const auto& e) { return gone(e.first); });
    std::erase_if(delays_, [&](const auto& e) {
        return gone(e.first.first) || gone(e.first.second) || !graph_.hasEdge(NodeId{e.first.first}, NodeId{e.first.second});
    });
    std::erase_if(sends_, [&](const auto& s) { return gone(s.first.first) || gone(s.first.second); });
    for (const graph::Edge& edge : graph_.edges())
        if (const auto* to = graph_.find(edge.to); !edge.key && to->kind != graph::NodeKind::Channel)
            if (auto& s = sends_[{edge.from.value, edge.to.value}]; !s) s = std::make_shared<SendState>();
    // New nodes that process: an empty stack.
    for (const graph::Node& n : graph_.nodes())
        if (n.kind != graph::NodeKind::Source && !stacks_.count(n.id.value)) {
            stacks_[n.id.value] = std::make_shared<modifiers::Stack>(sampleRate_, maxFrames_, n.channels);
            auto state = std::make_shared<NodeState>();
            if (n.kind == graph::NodeKind::Output) state->loudness = std::make_unique<Loudness>(sampleRate_, n.channels);
            states_[n.id.value] = std::move(state);
        } else if (n.kind == graph::NodeKind::Source && !sourceLevels_.count(n.id.value)) {
            sourceLevels_[n.id.value] = std::make_shared<NodeState>();
        }
    publish();
    return std::nullopt;
}

EngineError Engine::attachSource(NodeId node, std::shared_ptr<SourcePort> port) {
    const graph::Node* n = graph_.find(node);
    if (!n) return EngineError::UnknownNode;
    if (n->kind != graph::NodeKind::Source) return EngineError::WrongKind;
    sources_[node.value] = std::move(port);
    publish();
    return EngineError::None;
}

EngineError Engine::attachOutput(NodeId node, std::shared_ptr<OutputPort> port) {
    const graph::Node* n = graph_.find(node);
    if (!n) return EngineError::UnknownNode;
    if (n->kind != graph::NodeKind::Output) return EngineError::WrongKind;
    outputs_[node.value] = std::move(port);
    publish();
    return EngineError::None;
}

EngineError Engine::setTap(NodeId node, std::shared_ptr<OutputPort> tap, size_t slot) {
    if (!graph_.find(node)) return EngineError::UnknownNode;
    if (slot >= kTapSlots) return EngineError::UnknownNode;
    auto& slots = taps_[node.value];
    slots[slot] = std::move(tap);
    if (std::none_of(slots.begin(), slots.end(), [](const auto& t) { return t != nullptr; })) taps_.erase(node.value);
    publish();
    return EngineError::None;
}

EngineError Engine::setStack(NodeId node, std::shared_ptr<modifiers::Stack> stack) {
    const graph::Node* n = graph_.find(node);
    if (!n) return EngineError::UnknownNode;
    if (n->kind == graph::NodeKind::Source || !stack) return EngineError::WrongKind;
    if (stack->channels() != n->channels || stack->sampleRate() != sampleRate_) return EngineError::StackMismatch;
    stacks_[node.value] = std::move(stack);
    if (!refreshLatency()) publish();
    return EngineError::None;
}

std::shared_ptr<const modifiers::Stack> Engine::stack(NodeId node) const {
    auto it = stacks_.find(node.value);
    return it == stacks_.end() ? nullptr : it->second;
}

EngineError Engine::setFader(NodeId node, float db) {
    auto it = states_.find(node.value);
    if (it == states_.end()) return graph_.find(node) ? EngineError::WrongKind : EngineError::UnknownNode;
    if (!(db == db)) db = kFaderMin;  // (not a number: down)
    it->second->faderDb = std::clamp(db, kFaderMin, kFaderMax);
    return EngineError::None;
}

EngineError Engine::setSend(NodeId from, NodeId to, float db) {
    auto it = sends_.find({from.value, to.value});
    if (it == sends_.end()) return EngineError::UnknownNode;
    if (!(db == db)) db = kFaderMin;
    it->second->db = std::clamp(db, kFaderMin, kFaderMax);
    return EngineError::None;
}

float Engine::send(NodeId from, NodeId to) const {
    auto it = sends_.find({from.value, to.value});
    return it == sends_.end() ? 0.0f : it->second->db.load();
}

EngineError Engine::setDuck(NodeId node, float db) {
    auto it = states_.find(node.value);
    if (it == states_.end()) return graph_.find(node) ? EngineError::WrongKind : EngineError::UnknownNode;
    if (!(db == db)) db = 0.0f;
    it->second->duckDb = std::clamp(db, -60.0f, 0.0f);
    return EngineError::None;
}

EngineError Engine::setSoloCut(NodeId node, bool cut) {
    auto it = states_.find(node.value);
    if (it == states_.end()) return graph_.find(node) ? EngineError::WrongKind : EngineError::UnknownNode;
    it->second->soloCut = cut;
    return EngineError::None;
}

bool Engine::soloCut(NodeId node) const {
    auto it = states_.find(node.value);
    return it != states_.end() && it->second->soloCut.load();
}

EngineError Engine::setActive(NodeId node, bool active) {
    auto it = states_.find(node.value);
    if (it == states_.end()) return graph_.find(node) ? EngineError::WrongKind : EngineError::UnknownNode;
    it->second->active = active;
    return EngineError::None;
}

bool Engine::active(NodeId node) const {
    auto it = states_.find(node.value);
    return it == states_.end() || it->second->active.load();
}

float Engine::duck(NodeId node) const {
    auto it = states_.find(node.value);
    return it == states_.end() ? 0.0f : it->second->duckDb.load();
}

EngineError Engine::setMuted(NodeId node, bool muted) {
    auto it = states_.find(node.value);
    if (it == states_.end()) return graph_.find(node) ? EngineError::WrongKind : EngineError::UnknownNode;
    it->second->muted = muted;
    return EngineError::None;
}

EngineError Engine::setPan(NodeId node, float pan) {
    auto it = states_.find(node.value);
    if (it == states_.end()) return graph_.find(node) ? EngineError::WrongKind : EngineError::UnknownNode;
    if (!(pan == pan)) pan = 0.0f;
    it->second->pan = std::clamp(pan, -1.0f, 1.0f);
    return EngineError::None;
}

float Engine::pan(NodeId node) const {
    auto it = states_.find(node.value);
    return it == states_.end() ? 0.0f : it->second->pan.load();
}

const Loudness* Engine::loudness(NodeId node) const {
    auto it = states_.find(node.value);
    return it == states_.end() ? nullptr : it->second->loudness.get();
}

void Engine::resetLoudness(NodeId node) {
    if (auto it = states_.find(node.value); it != states_.end() && it->second->loudness) it->second->loudness->requestReset();
}

void panGains(float pan, float& left, float& right) {
    // The near side stays at exactly 1 (so the centre is exactly unity); the far side follows
    // sqrt(2) times the equal-power curve.
    const float p = std::clamp(pan, -1.0f, 1.0f);
    const float angle = (p + 1.0f) * 0.78539816f;  // 0 .. pi/2
    left = p <= 0.0f ? 1.0f : std::max(0.0f, 1.41421356f * std::cos(angle));
    right = p >= 0.0f ? 1.0f : std::max(0.0f, 1.41421356f * std::sin(angle));
    if (p <= -1.0f) right = 0.0f;
    if (p >= 1.0f) left = 0.0f;
}

float Engine::fader(NodeId node) const {
    auto it = states_.find(node.value);
    return it == states_.end() ? 0.0f : it->second->faderDb.load();
}

bool Engine::muted(NodeId node) const {
    auto it = states_.find(node.value);
    return it != states_.end() && it->second->muted.load();
}

std::pair<float, float> Engine::levels(NodeId node) const {
    const NodeState* st = nullptr;
    if (auto s = sourceLevels_.find(node.value); s != sourceLevels_.end()) st = s->second.get();
    else if (auto it = states_.find(node.value); it != states_.end()) st = it->second.get();
    return st ? std::pair{st->levelL.load(), st->levelR.load()} : std::pair{0.0f, 0.0f};
}

float Engine::level(NodeId node) const {
    if (auto s = sourceLevels_.find(node.value); s != sourceLevels_.end()) return s->second->level.load();
    auto it = states_.find(node.value);
    return it == states_.end() ? 0.0f : it->second->level.load();
}

std::shared_ptr<modifiers::Stack> Engine::stackForControl(NodeId node) const {
    auto it = stacks_.find(node.value);
    return it == stacks_.end() ? nullptr : it->second;
}

EngineError Engine::push(const Command& command) {
    const uint32_t w = queueWrite_.load(std::memory_order_relaxed);
    if (w - queueRead_.load(std::memory_order_acquire) >= kQueueSize) return EngineError::QueueFull;
    queue_[w % kQueueSize] = command;
    queueWrite_.store(w + 1, std::memory_order_release);
    return EngineError::None;
}

EngineError Engine::setParam(NodeId node, uint32_t slot, uint32_t param, float value) {
    auto it = stacks_.find(node.value);
    if (it == stacks_.end()) return EngineError::UnknownNode;
    if (slot >= it->second->size()) return EngineError::UnknownNode;
    // Checked here, on the control thread (a plugin's param_info isn't for the audio thread):
    // the audio thread only sets it.
    const auto checked = it->second->at(slot).checkParam(param, value);
    if (!checked) return EngineError::None;  // (unknown or read-only: nothing to set, as before)
    return push({node.value, slot, param, *checked, false, it->second.get(), epoch_});
}

EngineError Engine::setBypassed(NodeId node, uint32_t slot, bool bypassed) {
    auto it = stacks_.find(node.value);
    if (it == stacks_.end()) return EngineError::UnknownNode;
    if (slot >= it->second->size()) return EngineError::UnknownNode;
    return push({node.value, slot, 0, bypassed ? 1.0f : 0.0f, true, it->second.get(), epoch_});
}

bool Engine::refreshLatency() {
    std::vector<graph::Edit> edits;
    for (const graph::Node& n : graph_.nodes()) {
        auto it = stacks_.find(n.id.value);
        const uint32_t latency = it == stacks_.end() ? 0 : it->second->latencyFrames();
        if (latency != n.latencyFrames) edits.push_back(graph::SetLatency{n.id, latency});
    }
    if (edits.empty()) return false;
    auto result = graph_.apply(edits);
    if (!result.succeeded()) return false;  // (a latency over kMaxLatencyFrames: left as it was)
    graph_ = std::move(result.value());
    publish();
    return true;
}

void Engine::publish() {
    auto program = std::make_unique<Program>();
    program->epoch = ++epoch_;
    program->plan = graph::compile(graph_);
    program->steps.resize(program->plan.steps.size());
    for (size_t s = 0; s < program->plan.steps.size(); ++s) {
        const graph::PlanStep& ps = program->plan.steps[s];
        Program::Step& step = program->steps[s];
        step.buffer.assign(static_cast<size_t>(ps.channels) * maxFrames_, 0.0f);
        for (uint32_t c = 0; c < ps.channels; ++c) step.channels[c] = step.buffer.data() + static_cast<size_t>(c) * maxFrames_;
        if (auto it = stacks_.find(ps.id.value); it != stacks_.end()) step.stack = it->second;
        if (auto it = sources_.find(ps.id.value); it != sources_.end()) step.source = it->second;
        if (auto it = outputs_.find(ps.id.value); it != outputs_.end()) step.output = it->second;
        if (auto it = states_.find(ps.id.value); it != states_.end()) step.state = it->second;
        if (auto it = sourceLevels_.find(ps.id.value); it != sourceLevels_.end()) step.state = it->second;
        if (auto it = taps_.find(ps.id.value); it != taps_.end()) step.taps = it->second;
        for (const graph::PlanInput& in : ps.inputs) {
            const graph::PlanStep& from = program->plan.steps[in.step];
            const auto key = std::make_pair(from.id.value, ps.id.value);
            std::shared_ptr<DelayLine> line;
            if (in.delayFrames > 0) {
                auto it = delays_.find(key);
                if (it != delays_.end() && it->second->delay() == in.delayFrames && it->second->channels() == from.channels)
                    line = it->second;  // kept: what's in it still comes out
                else
                    line = std::make_shared<DelayLine>(from.channels, in.delayFrames, maxFrames_);
                delays_[key] = line;
            } else {
                delays_.erase(key);
            }
            step.delays.push_back(std::move(line));
            const auto send = sends_.find(key);
            step.sends.push_back(send == sends_.end() ? nullptr : send->second);
        }
    }
    programs_.publish(std::move(program));
}

void Engine::drain(Program& program) noexcept {
    uint32_t r = queueRead_.load(std::memory_order_relaxed);
    const uint32_t w = queueWrite_.load(std::memory_order_acquire);
    for (; r != w; ++r) {
        const Command& c = queue_[r % kQueueSize];
        if (c.epoch > program.epoch) break;  // (for a program not picked up yet: next block)
        for (size_t s = 0; s < program.steps.size(); ++s) {
            Program::Step& step = program.steps[s];
            if (!step.stack || program.plan.steps[s].id.value != c.node) continue;
            if (step.stack.get() == c.stack && c.slot < step.stack->size()) {
                if (c.bypass) step.stack->setBypassed(c.slot, c.value >= 0.5f);
                else step.stack->at(c.slot).setParamChecked(c.param, c.value);
            }
            break;
        }
    }
    queueRead_.store(r, std::memory_order_release);
}

void Engine::process(uint32_t frames) noexcept {
    // Denormals flushed to zero while the engine runs (filters and envelopes decaying in silence
    // would otherwise reach them and cost many times the CPU); the caller's mode put back after.
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | 0x8040);  // FTZ | DAZ
    Program* program = programs_.acquire();
    if (program) {
        drain(*program);
        for (uint32_t done = 0; done < frames; done += maxFrames_) runBlock(*program, std::min(maxFrames_, frames - done));
    }
    _mm_setcsr(csr);
}

// A block's peaks into a node's meters: each side, and the louder (falling about 26 dB a second).
// Mono: one side, shown on both. More than two channels: odd ones left, even ones right.
void Engine::storeLevels(NodeState& st, const float* side, uint32_t channels, uint32_t frames) const noexcept {
    const float left = side[0], right = channels > 1 ? side[1] : side[0];
    const float fall = std::pow(10.0f, -26.0f * static_cast<float>(frames / sampleRate_) / 20.0f);
    auto put = [&](std::atomic<float>& meter, float peak) {
        meter.store(std::max(peak, meter.load(std::memory_order_relaxed) * fall), std::memory_order_relaxed);
    };
    put(st.levelL, left);
    put(st.levelR, right);
    put(st.level, std::max(left, right));
}

void Engine::runBlock(Program& program, uint32_t frames) noexcept {
    using graph::MixRule;
    for (size_t s = 0; s < program.steps.size(); ++s) {
        const graph::PlanStep& ps = program.plan.steps[s];
        Program::Step& step = program.steps[s];
        const uint32_t channels = ps.channels;
        for (uint32_t c = 0; c < channels; ++c) std::fill_n(step.channels[c], frames, 0.0f);

        if (ps.kind == graph::NodeKind::Source) {
            if (step.source) step.source->read(step.channels.data(), channels, frames);
            if (NodeState* st = step.state.get()) {  // (its level only: what it plays, before anything)
                float side[2] = {0.0f, 0.0f};
                for (uint32_t c = 0; c < channels; ++c)
                    for (uint32_t i = 0; i < frames; ++i) side[c & 1] = std::max(side[c & 1], std::fabs(step.channels[c][i]));
                storeLevels(*st, side, channels, frames);
            }
            for (const auto& t : step.taps)
                if (t) t->write(step.channels.data(), channels, frames);
            continue;
        }

        for (size_t k = 0; k < ps.inputs.size(); ++k) {
            const graph::PlanInput& in = ps.inputs[k];
            const Program::Step& from = program.steps[in.step];
            const uint32_t fromChannels = program.plan.steps[in.step].channels;
            const float* src[graph::kMaxChannels]{};
            DelayLine* line = step.delays[k].get();
            for (uint32_t c = 0; c < fromChannels; ++c)
                src[c] = line ? line->run(c, from.channels[c], frames, line->pos) : from.channels[c];
            if (line) line->pos = (line->pos + frames) % line->length();

            // Its level in this mix, ramped across the block when it moves.
            float g0 = 1.0f, g1 = 1.0f;
            if (SendState* send = step.sends[k].get()) {
                const float db = send->db.load(std::memory_order_relaxed);
                g0 = send->applied;
                g1 = db <= kFaderMin ? 0.0f : db == 0.0f ? 1.0f : std::pow(10.0f, db / 20.0f);
                send->applied = g1;
            }
            auto add = [&](float* out, const float* input, float scale) {
                if (g0 == g1) {
                    const float g = g1 * scale;
                    for (uint32_t i = 0; i < frames; ++i) out[i] += input[i] * g;
                } else {
                    for (uint32_t i = 0; i < frames; ++i)
                        out[i] += input[i] * scale * (g0 + (g1 - g0) * static_cast<float>(i + 1) / static_cast<float>(frames));
                }
            };
            switch (in.rule) {
                case MixRule::Direct:
                    for (uint32_t c = 0; c < channels; ++c) add(step.channels[c], src[c], 1.0f);
                    break;
                case MixRule::MonoToMulti:
                    for (uint32_t c = 0; c < channels; ++c) add(step.channels[c], src[0], 1.0f);
                    break;
                case MixRule::MultiToMono:
                    for (uint32_t c = 0; c < fromChannels; ++c) add(step.channels[0], src[c], 1.0f / static_cast<float>(fromChannels));
                    break;
            }
        }
        const bool on = !step.state || step.state->active.load(std::memory_order_relaxed);
        if (step.stack && on) {
            if (ps.keyStep >= 0) {
                const auto k = static_cast<size_t>(ps.keyStep);
                step.stack->process(step.channels.data(), frames, program.steps[k].channels.data(), program.plan.steps[k].channels);
            } else {
                step.stack->process(step.channels.data(), frames);
            }
        }
        if (NodeState* st = step.state.get()) {
            const float db = st->faderDb.load(std::memory_order_relaxed);
            const float duck = st->duckDb.load(std::memory_order_relaxed);
            const bool silent = st->muted.load(std::memory_order_relaxed) || st->soloCut.load(std::memory_order_relaxed) || !on;
            const float gain = silent || db <= kFaderMin || duck <= -60.0f ? 0.0f : std::pow(10.0f, (db + duck) / 20.0f);
            float sides[2] = {1.0f, 1.0f};
            if (channels == 2) panGains(st->pan.load(std::memory_order_relaxed), sides[0], sides[1]);
            float side[2] = {0.0f, 0.0f};  // (after the pan: it shows in the two sides)
            for (uint32_t c = 0; c < channels; ++c) {
                const float target = gain * (channels == 2 ? sides[c] : 1.0f);
                const float from = st->applied[c];
                float peak = 0.0f;
                for (uint32_t i = 0; i < frames; ++i) {
                    float& v = step.channels[c][i];
                    v *= from + (target - from) * static_cast<float>(i + 1) / static_cast<float>(frames);
                    peak = std::max(peak, std::fabs(v));
                }
                side[c & 1] = std::max(side[c & 1], peak);
                st->applied[c] = target;
            }
            storeLevels(*st, side, channels, frames);
            if (st->loudness) st->loudness->process(step.channels.data(), frames);
        }
        for (const auto& t : step.taps)
            if (t) t->write(step.channels.data(), channels, frames);
        if (ps.kind == graph::NodeKind::Output && step.output) step.output->write(step.channels.data(), channels, frames);
    }
}

}  // namespace faider::engine
