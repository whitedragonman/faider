// Real files through Media Foundation: a WAV made here at 44.1 kHz, read back at 48 kHz (its
// length and its tone), then played through pads and tape by the controller.

#include "Check.h"
#include "faider/control/Controller.h"
#include "faider/engine/Recorder.h"
#include "faider/windows/MediaFile.h"

#include <chrono>
#include <cmath>
#include <thread>

#define NOMINMAX
#include <windows.h>

using namespace faider;

namespace {

std::string tempFile(const char* name) {
    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    return std::string(temp) + name;
}

// One second of a 1 kHz sine at 0.5, 44.1 kHz stereo.
std::string makeWav() {
    const std::string path = tempFile("faider-media-test.wav");
    engine::Recorder rec;
    std::string error;
    CHECK(rec.start(path, 2, 44100.0, error));
    std::vector<float> l(441), r(441);
    const float* ch[2] = {l.data(), r.data()};
    for (int block = 0; block < 100; ++block) {
        for (int i = 0; i < 441; ++i) l[i] = r[i] = 0.5f * static_cast<float>(std::sin(6.283185307179586 * 1000.0 * (block * 441 + i) / 44100.0));
        rec.write(ch, 2, 441);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    rec.stop();
    CHECK(rec.framesWritten() == 44100);
    return path;
}

void decode(const std::string& path) {
    std::string error;
    auto reader = windows::openAudioFile(path, 48000.0, error);
    CHECK(reader != nullptr);
    if (!reader) {
        std::printf("decode: %s\n", error.c_str());
        return;
    }
    std::printf("decoded length %.3f s\n", reader->seconds());
    CHECK(std::fabs(reader->seconds() - 1.0) < 0.01);
    std::vector<float> l(1024), r(1024), all;
    for (uint32_t n; (n = reader->read(l.data(), r.data(), 1024)) > 0;) all.insert(all.end(), l.begin(), l.begin() + n);
    std::printf("decoded %zu frames at 48 kHz\n", all.size());
    CHECK(all.size() == 48000);  // a second, all of it
    CHECK(all.size() > 12 && std::fabs(all[12] - 0.5f) < 0.01f);  // (its first quarter wave where it was: no delay)
    int crossings = 0;
    float peak = 0.0f;
    for (size_t i = 1; i < all.size(); ++i) {
        if ((all[i] > 0.0f) != (all[i - 1] > 0.0f)) ++crossings;
        peak = std::max(peak, std::fabs(all[i]));
    }
    std::printf("tone: %d crossings, peak %.3f\n", crossings, peak);
    CHECK(std::abs(crossings - 2000) <= 4);  // still 1 kHz
    CHECK(std::fabs(peak - 0.5f) < 0.01f);
    CHECK(!windows::openAudioFile(tempFile("faider-no-such-file.wav"), 48000.0, error) && !error.empty());
}

void players(const std::string& path) {
    engine::Engine e(48000.0, 512);
    control::Controller c(e);
    c.setAudioOpener(windows::openAudioFile);
    using control::Json;
    CHECK(c.handle(Json{{"cmd", "apply"},
                        {"edits", {{{"op", "addNode"}, {"id", 1}, {"kind", "source"}, {"name", "Pads"}, {"device", "pads"}},
                                   {{"op", "addNode"}, {"id", 2}, {"kind", "source"}, {"name", "Tape"}, {"device", "tape"}},
                                   {{"op", "addNode"}, {"id", 10}, {"kind", "channel"}, {"name", "P"}},
                                   {{"op", "addNode"}, {"id", 11}, {"kind", "channel"}, {"name", "T"}},
                                   {{"op", "connect"}, {"from", 1}, {"to", 10}},
                                   {{"op", "connect"}, {"from", 2}, {"to", 11}}}}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "padLoad"}, {"node", 1}, {"pad", 3}, {"path", path}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "padLoad"}, {"node", 10}, {"pad", 3}, {"path", path}})["ok"] == false);  // not a pads node
    CHECK(c.handle(Json{{"cmd", "padTrigger"}, {"node", 1}, {"pad", 4}})["ok"] == false);  // empty
    CHECK(c.handle(Json{{"cmd", "padTrigger"}, {"node", 1}, {"pad", 3}})["ok"] == true);
    float peak = 0.0f;
    for (int i = 0; i < 20; ++i) {
        e.process(512);
        peak = std::max(peak, e.level(graph::NodeId{10}));
    }
    std::printf("pad level %.3f\n", peak);
    CHECK(peak > 0.4f);
    // A pad's options: set, listed, kept in the session (below); a mode that isn't one is refused.
    const Json set = c.handle(Json{{"cmd", "padOptions"}, {"node", 1}, {"pad", 3}, {"mode", "loop"}, {"choke", 2}, {"db", -3.0}, {"fadeOut", 0.5}});
    CHECK(set["ok"] == true && set["options"]["mode"] == "loop" && set["options"]["choke"] == 2);
    CHECK(c.handle(Json{{"cmd", "padOptions"}, {"node", 1}, {"pad", 3}, {"mode", "sometimes"}})["ok"] == false);
    CHECK(c.handle(Json{{"cmd", "pads"}, {"node", 1}})["pads"][0]["options"]["db"] == -3.0);
    CHECK(c.handle(Json{{"cmd", "padRelease"}, {"node", 1}, {"pad", 3}})["ok"] == true);

    CHECK(c.handle(Json{{"cmd", "tapeAdd"}, {"node", 2}, {"path", path}})["ok"] == true);
    CHECK(c.handle(Json{{"cmd", "tapePlay"}, {"node", 2}})["ok"] == true);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));  // (the decoder fills its ring)
    peak = 0.0f;
    for (int i = 0; i < 60; ++i) {  // (0.64 s: it runs up to speed first)
        e.process(512);
        peak = std::max(peak, e.level(graph::NodeId{11}));
    }
    Json status = c.handle(Json{{"cmd", "tape"}, {"node", 2}});
    std::printf("tape level %.3f, item %d at %.2f s\n", peak, status["current"].get<int>(), status["position"].get<double>());
    CHECK(peak > 0.4f && status["current"] == 0 && status["position"].get<double>() > 0.1 && status["speed"] == 1.0);

    // Instant replay of the tape channel, as pad 8's sound.
    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    std::string folder(temp);
    folder.pop_back();
    c.setRecordFolder(folder);
    CHECK(c.handle(Json{{"cmd", "replayArm"}, {"node", 11}, {"seconds", 30}})["ok"] == true);
    for (int i = 0; i < 20; ++i) e.process(512);
    const Json toPad = c.handle(Json{{"cmd", "replayToPad"}, {"node", 1}, {"pad", 7}});
    CHECK(toPad["ok"] == true && std::fabs(toPad["seconds"].get<double>() - 20 * 512 / 48000.0) < 1e-6);
    bool found = false;
    const Json padList = c.handle(Json{{"cmd", "pads"}, {"node", 1}});
    for (const Json& p : padList["pads"])
        if (p["pad"] == 7) found = std::fabs(p["seconds"].get<double>() - 20 * 512 / 48000.0) < 1e-3;
    CHECK(found);
    c.handle(Json{{"cmd", "padLoad"}, {"node", 1}, {"pad", 7}, {"path", path}});  // (the temp file not kept in the session below)
    std::remove(toPad["path"].get<std::string>().c_str());
    // The session keeps the pads' files and the playlist, and loads them again.
    engine::Engine e2(48000.0, 512);
    control::Controller c2(e2);
    c2.setAudioOpener(windows::openAudioFile);
    CHECK(c2.loadSession(c.session()).empty());
    CHECK(c2.handle(Json{{"cmd", "pads"}, {"node", 1}})["pads"].size() == 2);  // (pads 4 and 8)
    CHECK(c2.handle(Json{{"cmd", "pads"}, {"node", 1}})["pads"][0]["options"] == set["options"]);
    CHECK(c2.handle(Json{{"cmd", "tape"}, {"node", 2}})["playlist"].size() == 1);
}

}  // namespace

int main() {
    const std::string path = makeWav();
    decode(path);
    players(path);
    std::remove(path.c_str());
    return finish("MediaTest");
}
