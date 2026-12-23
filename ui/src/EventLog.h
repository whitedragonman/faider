#pragma once

// What happened, for when something goes wrong: %APPDATA%\Faider-next\logs\faider-<date>.log, a line
// each ("14:02:11  text", a problem marked "!"), the newest 14 days kept (unless set). And crashes: a minidump
// in crashes\ (Windows' own format, for a debugger), said at the next start.

#include <juce_core/juce_core.h>

#include <deque>

namespace faider::ui {

class EventLog {
public:
    explicit EventLog(juce::File folder);
    void keepDays(int days);  // older ones deleted
    void add(const juce::String& text, bool problem = false);
    juce::File today() const;
    juce::StringArray tail(int lines) const;

private:
    juce::File folder_;
    // The day's latest lines, kept as they're added (the file read once a day, for what came before).
    static constexpr int kKept = 500;
    mutable juce::CriticalSection lock_;
    mutable std::deque<juce::String> recent_;
    mutable juce::String day_;
    void load() const;  // (under lock_) today's file, if the day has changed
};

namespace crash {
// From now on a crash writes folder\crash-<time>.dmp before Faider closes.
void install(const juce::File& folder);
// A minidump of this process now (a crash passes its exception; checks pass none).
bool writeDump(const juce::File& file, void* exceptionPointers = nullptr);
// The newest dump in folder, or none.
juce::File newest(const juce::File& folder);
}  // namespace crash

}  // namespace faider::ui
