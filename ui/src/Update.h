#pragma once

// Update check: GitHub's latest release of Faider against this version. Nothing is sent but the
// request itself (no identifiers). Off in Settings > General; at most once a day by itself.

#include <juce_core/juce_core.h>

#include <functional>

namespace faider::ui::update {

constexpr const char* kLatestUrl = "https://api.github.com/repos/whitedragonman/faider/releases/latest";

struct Release {
    juce::String version;  // "0.2.0" (the tag without its "v"); empty: none
    juce::String url;      // its page
};

// GitHub's latest-release reply: its tag and page; false if it isn't one.
bool parse(const juce::String& json, Release& out);
// a later than b: numbers compared part by part ("0.1.10" after "0.1.9"; a missing part is 0).
bool newer(const juce::String& a, const juce::String& b);
// Asks GitHub (this thread; up to about 10 s). No release yet: an empty one, no error.
Release fetch(juce::String& error);
// On (setting "updateCheck", on unless switched off) and a day since the last (setting "updateCheckedAt").
bool due();
void markChecked();

// One check at a time, off the message thread; `done` back on it. Waits for one running when it goes.
class Checker {
public:
    ~Checker();
    void check(std::function<void(Release, juce::String error)> done);
    bool busy() const { return busy_; }

private:
    // (a pointer: one still busy at exit is let go, not destroyed, as that would kill its thread mid-job)
    std::unique_ptr<juce::ThreadPool> pool_ = std::make_unique<juce::ThreadPool>(juce::ThreadPoolOptions{}.withNumberOfThreads(1));
    bool busy_ = false;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace faider::ui::update