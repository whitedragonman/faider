#pragma once

// Recordings in other formats: a finished WAV converted beside itself (same name, the format's
// extension), and the WAV removed when that worked. FLAC, AIFF and OGG are written here (JUCE's
// own encoders); MP3, AAC, Opus and ALAC need ffmpeg (the one picked in Settings, else the PATH's).

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <functional>
#include <vector>

namespace faider::ui::encode {

struct Format {
    const char* id;     // "wav", "flac", ... (the setting "recordFormat")
    const char* label;  // what the menu says
    const char* ext;    // the file's extension
    bool ffmpeg;        // needs ffmpeg
};
const std::vector<Format>& formats();
const Format* find(const juce::String& id);

// ffmpeg.exe: the picked one (setting "ffmpeg") if it's there, else the first on the PATH; or none.
juce::File ffmpeg();

// Converts now (this thread). Returns the error, or empty; `out` is the new file.
juce::String convert(const juce::File& wav, const juce::String& format, juce::File& out);

// Conversions one at a time, off the message thread; `done` back on it. Waits for the one running
// when it goes.
class Queue {
public:
    ~Queue();
    void convert(const juce::File& wav, const juce::String& format, std::function<void(juce::File out, juce::String error)> done);

private:
    // (a pointer: one still busy at exit is let go, not destroyed, as that would kill its thread mid-job)
    std::unique_ptr<juce::ThreadPool> pool_ = std::make_unique<juce::ThreadPool>(juce::ThreadPoolOptions{}.withNumberOfThreads(1));
};

}  // namespace faider::ui::encode