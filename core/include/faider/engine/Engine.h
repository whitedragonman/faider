#pragma once

// The engine: runs the routing graph block by block. Sources are read, each channel, bus and
// output runs its modifier stack, inputs are mixed in (with latency compensation and channel
// up/down-mixing), and outputs are written.
//
// Threads: one control thread calls everything except process(); one audio thread calls process().
// Every change (graph edits, stacks, ports) is built on the control thread into a new Program and
// swapped in whole (graph::Exchange): the audio thread never sees a half-made change, and
// nothing it may still be using is freed until it has moved on (collect()). Stacks and delay lines
// carry over from one Program to the next, so edits don't reset effects or drop delayed audio.
// Parameter and bypass changes are queued and applied by the audio thread between blocks.

#include "faider/engine/Loudness.h"
#include "faider/graph/Graph.h"
#include "faider/graph/PlanExchange.h"
#include "faider/modifiers/Stack.h"

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace faider::engine {

using graph::NodeId;

// Where a Source node's sound comes from (a device input, a captured app, pads...). Audio thread.
class SourcePort {
public:
    virtual ~SourcePort() = default;
    // Fill channels[c][0..frames) for c < numChannels (the node's count). It arrives zeroed.
    virtual void read(float* const* channels, uint32_t numChannels, uint32_t frames) noexcept = 0;
};

// Where an Output node's sound goes (a device, a recorder...). Audio thread.
class OutputPort {
public:
    virtual ~OutputPort() = default;
    virtual void write(const float* const* channels, uint32_t numChannels, uint32_t frames) noexcept = 0;
};

class DelayLine;

// A Channel's, Bus's or Output's fader, pan and mute (after its stack) and its level after them.
// The control thread sets the targets; the audio thread ramps to them across a block, so moves
// don't click, and writes the level. An Output also measures its loudness.
struct NodeState {
    std::atomic<float> faderDb{0.0f};  // kFaderMin and below: silence
    std::atomic<float> pan{0.0f};      // -1 (left) .. +1 (right); stereo nodes only (balance)
    std::atomic<bool> muted{false};
    std::atomic<float> duckDb{0.0f};   // ducking, on top of the fader
    std::atomic<bool> soloCut{false};  // cut by another's solo
    std::atomic<bool> active{true};    // off: no processing, silent
    std::atomic<float> level{0.0f};    // post-fader peak (gain), falling about 26 dB a second
    std::atomic<float> levelL{0.0f}, levelR{0.0f};  // the same, each side (after the pan)
    std::array<float, graph::kMaxChannels> applied{1, 1, 1, 1, 1, 1, 1, 1};  // (audio thread) each channel's last gain
    std::unique_ptr<Loudness> loudness;  // Outputs only
};
// A route into a bus or an output: its level (what one input sends to one mix), ramped as a fader is.
struct SendState {
    std::atomic<float> db{0.0f};
    float applied = 1.0f;  // (audio thread) the last gain
};
inline constexpr float kFaderMin = -96.0f;
inline constexpr float kFaderMax = 12.0f;

// The gain of each side of a stereo node for a pan: equal power, with the middle at 0 dB on both
// sides (so a centred pan changes nothing) and the far side silent at either end.
void panGains(float pan, float& left, float& right);

// One compiled, immutable-in-shape version of the engine (buffers' contents change; nothing else).
struct Program {
    uint64_t epoch = 0;
    graph::Plan plan;
    struct Step {
        std::vector<float> buffer;
        std::array<float*, graph::kMaxChannels> channels{};
        std::shared_ptr<modifiers::Stack> stack;  // null for a Source
        std::shared_ptr<SourcePort> source;
        std::shared_ptr<OutputPort> output;
        std::shared_ptr<NodeState> state;  // null for a Source
        std::array<std::shared_ptr<OutputPort>, 2> taps;  // copies of what the node passes (after its fader)
        std::vector<std::shared_ptr<DelayLine>> delays;  // one per plan input; null where no delay
        std::vector<std::shared_ptr<SendState>> sends;   // one per plan input; null into a channel
    };
    std::vector<Step> steps;
};

enum class EngineError : uint8_t {
    None,
    UnknownNode,
    WrongKind,       // a port on the wrong kind of node, a stack on a Source
    StackMismatch,   // a stack made for another channel count or sample rate
    QueueFull,       // the audio thread hasn't caught up; try again
};

class Engine {
public:
    Engine(double sampleRate, uint32_t maxFrames);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    double sampleRate() const { return sampleRate_; }
    uint32_t maxFrames() const { return maxFrames_; }
    const graph::Graph& graph() const { return graph_; }

    // ---- control thread ----
    // Applies the edits to the graph (all or none, as Graph::apply) and makes them live. A new
    // Channel, Bus or Output starts with an empty stack.
    std::optional<graph::Rejection> apply(const std::vector<graph::Edit>& edits);
    EngineError attachSource(NodeId node, std::shared_ptr<SourcePort> port);
    EngineError attachOutput(NodeId node, std::shared_ptr<OutputPort> port);
    // Whether a source or output has its port (a node removed and added again in one batch hasn't).
    bool attached(NodeId node) const { return sources_.count(node.value) > 0 || outputs_.count(node.value) > 0; }
    // A copy of any node's sound (after its fader; a source's as it comes in): a recorder, a meter.
    // Null removes it. Two slots each: 0 the recorder's, 1 instant replay's.
    static constexpr size_t kTapSlots = 2;
    EngineError setTap(NodeId node, std::shared_ptr<OutputPort> tap, size_t slot = 0);
    // Replaces a node's whole stack (built on the control thread). Its latency goes into the graph.
    EngineError setStack(NodeId node, std::shared_ptr<modifiers::Stack> stack);
    // The node's current stack, for reading (levels, parameters). Change it only through the queue.
    std::shared_ptr<const modifiers::Stack> stack(NodeId node) const;
    // The same stack, for its modifiers' control-thread calls (state, text, editor) only: never to
    // change its shape or parameters (those go through setStack and the queue).
    std::shared_ptr<modifiers::Stack> stackForControl(NodeId node) const;

    // A node's fader (dB, kFaderMin..kFaderMax; clamped) and mute; the next block ramps to them.
    EngineError setFader(NodeId node, float db);
    EngineError setMuted(NodeId node, bool muted);
    // The level of a route into a bus or an output (dB, as a fader; 0: as it is). Kept while both
    // nodes are there, so a route taken off and made again has it still.
    EngineError setSend(NodeId from, NodeId to, float db);
    float send(NodeId from, NodeId to) const;
    // Ducking: a gain on top of the fader (0 dB: none; -60 and below: silence), set by the
    // controller's duck rules so the fader itself (and what it says) never moves.
    EngineError setDuck(NodeId node, float db);
    float duck(NodeId node) const;
    // Solo: cut while something else is soloed (the controller works out which); mutes don't move.
    EngineError setSoloCut(NodeId node, bool cut);
    bool soloCut(NodeId node) const;
    // Switched off: its sections don't run (no CPU) and it's silent.
    EngineError setActive(NodeId node, bool active);
    bool active(NodeId node) const;
    // Balance, -1..+1 (clamped). Any node with a fader takes it; only a stereo one is changed by it.
    EngineError setPan(NodeId node, float pan);
    float fader(NodeId node) const;
    bool muted(NodeId node) const;
    float pan(NodeId node) const;
    float level(NodeId node) const;
    // Left and right (after the pan; mono: the same on both).
    std::pair<float, float> levels(NodeId node) const;  // after the fader; a source's: as read (it has no fader)
    // An Output's loudness (after its fader): null for any other node.
    const Loudness* loudness(NodeId node) const;
    void resetLoudness(NodeId node);

    // Queued for the audio thread's next block.
    EngineError setParam(NodeId node, uint32_t slot, uint32_t param, float value);
    EngineError setBypassed(NodeId node, uint32_t slot, bool bypassed);

    // Reads every stack's latency now (a bypass or a parameter may have changed it) and, where it
    // differs from the graph, recompiles so compensation follows. True if anything changed. Call it
    // regularly (after queued changes have been applied).
    bool refreshLatency();

    // Frees Programs the audio thread has finished with. Call it regularly.
    size_t collect() { return programs_.collect(); }
    size_t collectStopped() { return programs_.collectStopped(); }

    // ---- audio thread ----
    // Runs one block (split into maxFrames pieces if longer). Real-time safe.
    void process(uint32_t frames) noexcept;

private:
    struct Command {
        uint32_t node = 0, slot = 0, param = 0;
        float value = 0.0f;
        bool bypass = false;
        // The stack it's for and the program it came after: the audio side sets it only on that
        // stack (one swapped in since isn't given another's values), and waits a block when it's
        // for a program it hasn't picked up yet.
        const void* stack = nullptr;
        uint64_t epoch = 0;
    };
    uint64_t epoch_ = 0;  // the last program published
    static constexpr uint32_t kQueueSize = 1024;

    EngineError push(const Command& command);
    void drain(Program& program) noexcept;
    void runBlock(Program& program, uint32_t frames) noexcept;
    void storeLevels(NodeState& st, const float* side, uint32_t channels, uint32_t frames) const noexcept;
    void publish();

    double sampleRate_;
    uint32_t maxFrames_;
    graph::Graph graph_;
    std::map<uint32_t, std::shared_ptr<modifiers::Stack>> stacks_;
    std::map<uint32_t, std::shared_ptr<NodeState>> states_;
    std::map<uint32_t, std::shared_ptr<NodeState>> sourceLevels_;  // sources: only their level (no fader, pan or mute)
    std::map<uint32_t, std::shared_ptr<SourcePort>> sources_;
    std::map<uint32_t, std::shared_ptr<OutputPort>> outputs_;
    std::map<uint32_t, std::array<std::shared_ptr<OutputPort>, kTapSlots>> taps_;
    std::map<std::pair<uint32_t, uint32_t>, std::shared_ptr<DelayLine>> delays_;  // by (from, to)
    std::map<std::pair<uint32_t, uint32_t>, std::shared_ptr<SendState>> sends_;   // by (from, to)
    graph::Exchange<Program> programs_;

    std::array<Command, kQueueSize> queue_{};
    std::atomic<uint32_t> queueWrite_{0}, queueRead_{0};
};

}  // namespace faider::engine
