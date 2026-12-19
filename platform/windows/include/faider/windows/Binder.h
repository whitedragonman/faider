#pragma once

// Opens what each node's "device" names and attaches it to the engine, once per node (again if the
// device changes). One that couldn't be opened (a headset not switched on yet, an app not started)
// is tried again until it opens: on the next sync, then less and less often (2, 4, 8, 16, then every
// 30 s), or at once when asked (devices changed).
//   output: "master" (the device the engine runs on; under ASIO, the interface's first outputs),
//           or a playback device's id
//   source: "default" (the default microphone), "loopback:<playback id>" (what it plays),
//           "app:<exe name>" (one app's sound), or a recording device's id

#include "faider/windows/AudioHost.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace faider::windows {

class Binder {
public:
    explicit Binder(AudioHost& host) : host_(host) {}
    // Binds what's new and retries what failed (when its wait is up, or now if `now`); reports each
    // result through `log` (if set), a failure only when its reason changes, and an attempt that took
    // longer than 50 ms. Returns how many it opened.
    size_t sync(bool now = false);
    std::function<void(const std::string&)> log;
    // A device id's name, for the log (empty or unset: the id).
    std::function<std::string(const std::string& id)> deviceName;

    // Every stream it opened (or tried to): how each is doing.
    struct Stream {
        uint32_t node = 0;
        std::string name, device;
        bool input = false;
        bool open = false;
        std::string error;          // why it isn't, if it isn't
        bool direct = false;        // on the clock itself (the master device, or ASIO's channels): no buffer between
        AudioHost::Health health;   // (the buffered ones: drift, under- and overruns)
    };
    std::vector<Stream> streams() const;

private:
    struct Bound {
        std::string device, name;
        bool input = false;
        std::string error;
        std::shared_ptr<engine::SourcePort> source;
        std::shared_ptr<engine::OutputPort> output;
        bool direct = false;
        int failures = 0;       // in a row
        double retryAt = 0.0;   // (steady seconds) not tried before this, unless asked
    };
    AudioHost& host_;
    std::map<uint32_t, Bound> bound_;
};

}  // namespace faider::windows
