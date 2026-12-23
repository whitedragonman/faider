#pragma once

// The MIDI inputs on this machine (Windows' winmm), opened together. Messages arrive on winmm's
// callback thread and wait in a queue the control thread takes from.

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace faider::windows {

struct MidiIn {
    std::string device;
    uint8_t status = 0, data1 = 0, data2 = 0;
};

class MidiInputs {
public:
    ~MidiInputs() { close(); }
    static std::vector<std::string> devices();
    // Opens every input it can but those named in skip; returns their names (one that's busy
    // elsewhere is left out).
    std::vector<std::string> openAll(const std::vector<std::string>& skip = {});
    void close();
    std::vector<MidiIn> take();

private:
    struct Open;
    std::vector<Open*> open_;
    std::mutex mutex_;
    std::vector<MidiIn> queue_;
    friend struct Callback;
};

}  // namespace faider::windows
