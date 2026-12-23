#pragma once

// Pads and tape: sources that play files. Decoding is the platform's (an AudioOpener: Media
// Foundation on Windows); these only play what it gives, stereo at the engine's rate.
//
// Pads: up to kPads samples, decoded whole when loaded; a trigger starts a voice (the same pad again
// restarts it). Samples reach the audio thread as pointers through a lock-free queue; a sample
// stays in memory until the player goes, so the audio thread never frees anything.
//
// Tape: a playlist, streamed by a decoder thread into a ring (about 2 s), one file straight after
// the other (gapless). The audio thread plays from the ring; if the decoder falls behind it plays
// silence rather than wait. Play runs it up to speed and pause slows it to a stop, the pitch going
// with it, as a tape machine does; at speed it plays what was decoded, sample for sample.

#include "faider/engine/Engine.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace faider::engine {

class AudioReader {
public:
    virtual ~AudioReader() = default;
    // Up to `frames` stereo frames; fewer (0) at the end of the file.
    virtual uint32_t read(float* left, float* right, uint32_t frames) = 0;
    virtual double seconds() const = 0;  // its length, 0 if unknown
};
using AudioOpener = std::function<std::unique_ptr<AudioReader>(const std::string& path, double sampleRate, std::string& error)>;

// A pad's settings: how it plays, its choke group, level, the part of the file it plays and fades.
struct PadOptions {
    enum Mode : uint8_t { OneShot, Hold, Loop };
    Mode mode = OneShot;  // one-shot: to the end (again: from the start); hold: while held; loop: press on, press off
    uint8_t choke = 0;    // 0: none; 1-8: pads in a group stop each other
    float db = 0.0f;      // -60 (silent) to +12
    double start = 0.0, end = 0.0;       // seconds into the file (end 0: to the end)
    double fadeIn = 0.0, fadeOut = 0.0;  // seconds, 0-5 (fade out: before the end, and on a stop)
    bool operator==(const PadOptions&) const = default;
};

class PadPlayer : public SourcePort {
public:
    static constexpr uint32_t kPads = 64;
    static constexpr uint32_t kVoices = 32;

    PadPlayer(AudioOpener opener, double sampleRate) : opener_(std::move(opener)), rate_(sampleRate) {}

    // Control thread.
    bool load(uint32_t pad, const std::string& path, std::string& error);
    bool trigger(uint32_t pad, float gain = 1.0f);
    void release(uint32_t pad);  // a hold pad let go
    void stop(uint32_t pad);     // kPads: every pad (each fades out over its fade out, at least 5 ms)
    bool setOptions(uint32_t pad, PadOptions options);  // (clamped to the ranges above)
    const PadOptions& options(uint32_t pad) const { return options_[pad < kPads ? pad : 0]; }
    const std::string& path(uint32_t pad) const { return paths_[pad < kPads ? pad : 0]; }
    double seconds(uint32_t pad) const;

    void read(float* const* channels, uint32_t numChannels, uint32_t frames) noexcept override;
    uint32_t voices() const { return active_.load(); }

private:
    struct Sample {
        std::vector<float> left, right;
    };
    struct Command {
        enum Kind : uint8_t { Load, Trigger, Release, Stop, Options } kind = Trigger;
        uint32_t pad = 0;
        const Sample* sample = nullptr;
        float gain = 1.0f;
        PadOptions options;
    };
    struct Voice {
        const Sample* sample = nullptr;
        uint32_t pad = 0;
        size_t pos = 0, start = 0, end = 0, played = 0;
        size_t fadeIn = 0, fadeOut = 0;  // frames
        size_t release = 0, releaseTotal = 0;  // fading out after a stop (frames left, of)
        float gain = 1.0f;
        bool loop = false;
    };
    bool push(const Command& c);
    void fade(Voice& v) const;  // (audio side) start a voice's fade out

    AudioOpener opener_;
    double rate_;
    // What's loaded, and what a reload replaced (control side): a replaced sample is freed once the
    // audio side has read past the Load that replaced it (that Load also stops its voices).
    std::array<std::unique_ptr<Sample>, kPads> library_{};
    struct Retired {
        std::unique_ptr<Sample> sample;
        uint32_t after = 0;  // the queue position past the Load
    };
    std::vector<Retired> retired_;
    std::array<std::string, kPads> paths_{};
    std::array<const Sample*, kPads> loaded_{};      // (control side's view)
    std::array<PadOptions, kPads> options_{};        // (control side's view)
    // The queue (control -> audio).
    std::array<Command, 256> queue_{};
    std::atomic<uint32_t> write_{0}, read_{0};
    // Audio side.
    std::array<const Sample*, kPads> pads_{};
    std::array<PadOptions, kPads> playing_{};
    std::array<Voice, kVoices> voices_{};
    std::atomic<uint32_t> active_{0};
};
class TapePlayer : public SourcePort {
public:
    static constexpr double kSpinUp = 0.6, kSpinDown = 0.8;  // seconds, stopped to full speed and back

    TapePlayer(AudioOpener opener, double sampleRate);
    ~TapePlayer() override;

    // Control thread.
    void add(const std::string& path);
    void clear();
    void play(bool playing) { playing_ = playing; }
    void next() { skip_ = true; }
    bool playing() const { return playing_.load(); }
    float speed() const { return speed_.load(); }       // now: 0 stopped, 1 full speed
    void setSpin(double up, double down) { spinUp_ = up, spinDown_ = down; }  // seconds (0: at once)
    std::vector<std::string> playlist() const;
    int current() const { return current_.load(); }     // the item being heard (-1: none)
    double position() const;                            // seconds into it
    std::string lastError() const;

    void read(float* const* channels, uint32_t numChannels, uint32_t frames) noexcept override;

private:
    void decoder();

    AudioOpener opener_;
    double rate_;
    mutable std::mutex mutex_;  // the playlist and errors (control and decoder threads)
    std::vector<std::string> playlist_;
    std::string error_;
    uint64_t generation_ = 0;   // bumped by clear(): the decoder starts over

    std::vector<float> ring_;   // interleaved stereo
    size_t capacity_ = 0;       // frames
    std::atomic<uint64_t> head_{0}, tail_{0};
    // Where each item starts in the stream (so what's heard is known, not what's decoded).
    struct Mark {
        std::atomic<uint64_t> at{0};
        std::atomic<int> item{-1};
    };
    std::array<Mark, 64> marks_;
    std::atomic<uint32_t> marksWritten_{0};
    std::atomic<int> current_{-1};
    std::atomic<uint64_t> itemStart_{0};
    std::atomic<bool> playing_{false}, skip_{false}, stop_{false}, flush_{false};
    std::atomic<double> spinUp_{kSpinUp}, spinDown_{kSpinDown};
    std::atomic<float> speed_{0.0f};  // (written by the audio thread)
    double between_ = 0.0;            // audio side: how far past the frame at tail_ it is (0 to 1)
    uint64_t first_ = 0;              // audio side: the oldest frame that belongs to what's playing
    std::thread thread_;
};

}  // namespace faider::engine
