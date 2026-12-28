// Pads and tape against a stand-in decoder whose files hold known values.

#include "Check.h"
#include "faider/engine/Players.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <thread>

using namespace faider::engine;

namespace {

// "file:<value>:<frames>": every sample is <value> (right channel: -value).
struct Fake : AudioReader {
    float value;
    uint32_t left;
    Fake(float v, uint32_t frames) : value(v), left(frames) {}
    uint32_t read(float* l, float* r, uint32_t frames) override {
        const uint32_t n = std::min(frames, left);
        for (uint32_t i = 0; i < n; ++i) l[i] = value, r[i] = -value;
        left -= n;
        return n;
    }
    double seconds() const override { return 0.0; }
};

// "saw:<frames>": each sample is its own place in the file, so what's heard says where the tape is
// and how fast it moves.
struct Saw : AudioReader {
    uint32_t at = 0, size;
    explicit Saw(uint32_t frames) : size(frames) {}
    uint32_t read(float* l, float* r, uint32_t frames) override {
        const uint32_t n = std::min(frames, size - at);
        for (uint32_t i = 0; i < n; ++i) l[i] = r[i] = static_cast<float>(at++) / 65536.0f;
        return n;
    }
    double seconds() const override { return 0.0; }
};

std::unique_ptr<AudioReader> open(const std::string& path, double, std::string& error) {
    float v = 0;
    unsigned frames = 0;
    if (sscanf_s(path.c_str(), "saw:%u", &frames) == 1) return std::make_unique<Saw>(frames);
    if (sscanf_s(path.c_str(), "file:%f:%u", &v, &frames) != 2) {
        error = "not found";
        return nullptr;
    }
    return std::make_unique<Fake>(v, frames);
}

struct Block {
    std::vector<float> l, r;
    float* ch[2];
    explicit Block(uint32_t n) : l(n, 0.0f), r(n, 0.0f) { ch[0] = l.data(), ch[1] = r.data(); }
    void clear() { std::fill(l.begin(), l.end(), 0.0f), std::fill(r.begin(), r.end(), 0.0f); }
};

void pads() {
    PadPlayer p(open, 48000.0);
    std::string error;
    CHECK(p.load(0, "file:0.5:1000", error));
    CHECK(p.load(1, "file:0.25:300", error));
    CHECK(!p.load(2, "nowhere", error) && error == "not found");
    CHECK(!p.load(99, "file:1:1", error));
    CHECK(!p.trigger(5));  // empty pad
    Block b(256);
    p.read(b.ch, 2, 256);  // (the loads reach the audio side)
    CHECK(b.l[0] == 0.0f);

    CHECK(p.trigger(0));
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.5f && b.r[255] == -0.5f && p.voices() == 1);
    // A second pad on top: they sum.
    p.trigger(1);
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(std::fabs(b.l[0] - 0.75f) < 1e-6f && p.voices() == 2);
    // Pad 1 (300 frames) ends 44 frames into the next block.
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(std::fabs(b.l[43] - 0.75f) < 1e-6f && b.l[44] == 0.5f && p.voices() == 1);
    // Pad 0 again: from the start (still one voice).
    p.trigger(0, 2.0f);
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] == 1.0f && p.voices() == 1);
    // Mono: both sides averaged (here they cancel).
    p.trigger(1);
    Block mono(256);
    float* m[1] = {mono.l.data()};
    p.read(m, 1, 256);
    CHECK(mono.l[0] == 0.0f);
    p.stop(PadPlayer::kPads);  // (a 5 ms fade: 240 frames)
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] > b.l[200] && b.l[200] > 0.0f && b.l[240] == 0.0f && b.l[255] == 0.0f && p.voices() == 0);
    // Reloading a playing pad stops it.
    p.trigger(0);
    p.read(b.ch, 2, 256);
    CHECK(p.load(0, "file:0.1:500", error));
    b.clear();
    p.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.0f);
    CHECK(p.path(0) == "file:0.1:500" && std::fabs(p.seconds(0) - 500.0 / 48000.0) < 1e-9);
}

// A pad's options: level, trim, fade in, loop (a second press stops it), hold (let go stops it),
// choke groups (one stops the other).
void padOptions() {
    PadPlayer p(open, 48000.0);
    std::string error;
    CHECK(p.load(0, "file:0.5:4800", error) && p.load(1, "file:0.25:4800", error));
    Block b(2048);
    auto play = [&] {
        b.clear();
        p.read(b.ch, 2, 2048);
    };
    PadOptions o;
    o.db = -6.0f;
    CHECK(p.setOptions(0, o));
    p.trigger(0);
    play();
    CHECK(std::fabs(b.l[0] - 0.5f * std::pow(10.0f, -6.0f / 20.0f)) < 1e-5f);
    p.stop(0);
    play();
    // Trim: 0.05 to 0.075 s, 1200 frames.
    o = {};
    o.start = 0.05;
    o.end = 0.075;
    p.setOptions(0, o);
    p.trigger(0);
    play();
    CHECK(b.l[1199] == 0.5f && b.l[1200] == 0.0f && p.voices() == 0);
    // Fade in over 10 ms (480 frames).
    o = {};
    o.fadeIn = 0.01;
    p.setOptions(0, o);
    p.trigger(0);
    play();
    CHECK(b.l[0] == 0.0f && std::fabs(b.l[240] - 0.25f) < 1e-3f && b.l[600] == 0.5f);
    p.stop(0);
    play();
    // Loop: past its end until pressed again, then a short fade.
    o = {};
    o.mode = PadOptions::Loop;
    p.setOptions(0, o);
    p.trigger(0);
    for (int i = 0; i < 4; ++i) play();  // (8192 frames of a 4800-frame file)
    CHECK(b.l[2047] == 0.5f && p.voices() == 1);
    p.trigger(0);
    play();
    CHECK(b.l[2047] == 0.0f && p.voices() == 0);
    // Hold: let go, it stops; a one-shot let go plays on.
    o.mode = PadOptions::Hold;
    p.setOptions(0, o);
    p.trigger(0);
    play();
    p.release(0);
    play();
    CHECK(b.l[2047] == 0.0f && p.voices() == 0);
    p.setOptions(0, {});
    p.trigger(0);
    play();
    p.release(0);
    play();
    CHECK(b.l[100] == 0.5f && p.voices() == 1);
    p.stop(PadPlayer::kPads);
    play();
    // Choke: pads 0 and 1 in group 1; pad 1 stops pad 0.
    o = {};
    o.choke = 1;
    p.setOptions(0, o);
    p.setOptions(1, o);
    p.trigger(0);
    play();
    p.trigger(1);
    play();
    CHECK(b.l[1000] == 0.25f && p.voices() == 1);
    // Out of range: held to the ranges.
    o.db = 40.0f;
    o.fadeOut = 99.0;
    o.choke = 20;
    CHECK(p.setOptions(2, o) && p.options(2).db == 12.0f && p.options(2).fadeOut == 5.0 && p.options(2).choke == 8);
}

void tape() {
    TapePlayer t(open, 48000.0);
    t.setSpin(0.0, 0.0);  // (at once: what's checked here is what plays; the spin is below)
    t.add("file:0.1:1000");
    t.add("missing");
    t.add("file:0.2:1000");
    CHECK(t.playlist().size() == 3);
    Block b(256);
    // Give the decoder a moment (it runs on its own thread).
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    t.read(b.ch, 2, 256);  // not playing: silence
    CHECK(b.l[0] == 0.0f);
    t.play(true);
    std::vector<float> heard;
    for (int i = 0; i < 12; ++i) {
        b.clear();
        t.read(b.ch, 2, 256);
        heard.insert(heard.end(), b.l.begin(), b.l.end());
        if (i == 1) CHECK(t.current() == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // Gapless: 1000 frames of 0.1, then straight into 0.2 (the missing file skipped).
    CHECK(heard[999] == 0.1f && heard[1000] == 0.2f && heard[1999] == 0.2f && heard[2000] == 0.0f);
    CHECK(t.current() == 2);
    CHECK(t.lastError().find("missing") != std::string::npos);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(!t.playing());  // (all of it heard: stopped)

    // Clear: silence, and adding starts again.
    t.clear();
    t.read(b.ch, 2, 256);
    t.add("file:0.3:100000");
    t.add("file:0.4:100000");
    t.play(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    t.read(b.ch, 2, 256);  // (starting over takes one block: the ring is emptied)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    b.clear();
    t.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.3f);
    t.next();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    for (int i = 0; i < 3; ++i) {
        b.clear();
        t.read(b.ch, 2, 256);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    b.clear();
    t.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.4f);
    CHECK(t.current() == 1);
    t.play(false);
    b.clear();
    t.read(b.ch, 2, 256);
    CHECK(b.l[0] == 0.0f);
}

// Play runs the tape up to speed, pause slows it to a stop.
void tapeSpin() {
    TapePlayer t(open, 48000.0);
    t.add("saw:300000");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::vector<float> heard;
    auto listen = [&](double seconds) {
        heard.clear();
        for (int i = 0; i < static_cast<int>(seconds * 48000.0) / 64; ++i) {
            Block b(64);
            t.read(b.ch, 2, 64);
            heard.insert(heard.end(), b.l.begin(), b.l.end());
        }
    };
    auto speedAt = [&](double seconds) {  // (over the 480 frames from there)
        const size_t i = static_cast<size_t>(seconds * 48000.0);
        return (heard[i + 480] - heard[i]) * 65536.0f / 480.0f;
    };
    t.play(true);
    CHECK(t.speed() == 0.0f);
    listen(0.7);
    CHECK(std::fabs(speedAt(0.3) - 0.5f) < 0.03f && std::fabs(speedAt(0.45) - 0.75f) < 0.03f);
    CHECK(t.speed() == 1.0f && std::fabs(t.position() - 0.4) < 0.01);
    bool exact = true;  // (at speed: each sample as it was decoded)
    for (size_t i = heard.size() - 1000; i < heard.size(); ++i) exact = exact && (heard[i] - heard[i - 1]) * 65536.0f == 1.0f;
    CHECK(exact);

    t.play(false);
    CHECK(!t.playing() && t.speed() == 1.0f);
    listen(1.0);
    CHECK(std::fabs(speedAt(0.2) - 0.75f) < 0.03f && std::fabs(speedAt(0.4) - 0.5f) < 0.03f);
    CHECK(t.speed() == 0.0f && heard.back() == 0.0f && std::fabs(t.position() - 0.8) < 0.01);
    float step = 0.0f;  // (no click on the way down)
    for (size_t i = 1; i < heard.size(); ++i) step = std::max(step, std::fabs(heard[i] - heard[i - 1]));
    CHECK(step < 0.001f);
    const double stopped = t.position();
    listen(0.1);
    CHECK(t.position() == stopped && *std::max_element(heard.begin(), heard.end()) == 0.0f);

    // Pressed again on the way: on from the speed it has.
    t.play(true);
    listen(0.3);
    t.play(false);
    listen(0.2);
    const float slow = t.speed();
    CHECK(std::fabs(slow - 0.25f) < 0.02f);
    t.play(true);
    listen(0.064);
    CHECK(t.speed() > slow && t.speed() < 0.4f);
    // Clear: stopped at once, there's no tape left to slow down.
    t.clear();
    listen(0.01);
    CHECK(t.speed() == 0.0f);
}

// The playlist changed as it plays: an item chosen, moved, removed; looped; played again from its end.
void tapeList() {
    TapePlayer t(open, 48000.0);
    t.setSpin(0.0, 0.0);
    for (const char* f : {"file:0.1:200000", "file:0.2:200000", "file:0.3:200000"}) t.add(f);
    Block b(256);
    auto settle = [&] {  // (the ring emptied, then filled again)
        for (int i = 0; i < 3; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            b.clear();
            t.read(b.ch, 2, 256);
        }
        return b.l[255];
    };
    t.play(true);
    CHECK(settle() == 0.1f);
    CHECK(t.go(2) && settle() == 0.3f && t.current() == 2);
    CHECK(!t.go(3) && !t.remove(3) && !t.move(0, 3));
    CHECK(t.move(2, 0) && t.current() == 0 && settle() == 0.3f);  // (moved: it plays on)
    CHECK(t.playlist() == (std::vector<std::string>{"file:0.3:200000", "file:0.1:200000", "file:0.2:200000"}));
    CHECK(t.remove(2) && settle() == 0.3f && t.current() == 0);    // (another one gone: it plays on)
    CHECK(t.remove(0) && settle() == 0.1f && t.current() == 0 && t.playlist().size() == 1);
    t.next();  // (past the last: silence)
    CHECK(settle() == 0.0f && t.current() == -1);
    t.play(true);  // (played to its end: from the top)
    CHECK(settle() == 0.1f);

    // Next, in the middle of a sound: down to silence, not cut off.
    TapePlayer cut(open, 48000.0);
    cut.setSpin(0.0, 0.0);
    cut.add("file:0.5:200000");
    cut.play(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    b.clear();
    cut.read(b.ch, 2, 256);
    CHECK(b.l[255] == 0.5f);
    cut.next();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    float last = 0.5f, step = 0.0f;
    for (int i = 0; i < 8; ++i) {
        Block small(64);
        cut.read(small.ch, 2, 64);
        for (float v : small.l) step = std::max(step, std::fabs(v - last)), last = v;
    }
    CHECK(step < 0.01f && last == 0.0f);

    // Looped: the first again straight after the last, and the counter starts again with it.
    TapePlayer loop(open, 48000.0);
    loop.setSpin(0.0, 0.0);
    loop.setLoop(true);
    loop.add("saw:4000");
    loop.play(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    std::vector<float> heard;
    for (int i = 0; i < 40; ++i) {
        b.clear();
        loop.read(b.ch, 2, 256);
        heard.insert(heard.end(), b.l.begin(), b.l.end());
    }
    CHECK(heard[3999] * 65536.0f == 3999.0f && heard[4000] == 0.0f && heard[4001] * 65536.0f == 1.0f && heard[8500] * 65536.0f == 500.0f);
    CHECK(loop.current() == 0 && std::fabs(loop.position() - 2240.0 / 48000.0) < 0.0001);
}

}  // namespace

int main() {
    pads();
    padOptions();
    tape();
    tapeSpin();
    tapeList();
    return finish("PlayersTest");
}
