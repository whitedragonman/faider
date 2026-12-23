#pragma once

// Where the console keeps the mix (%APPDATA%\Faider-next): session.json, written within a second of
// a change and always whole (written beside, then moved into place); earlier versions in history\
// (the newest 60, unless set). A session.json that won't load is set aside as
// session.bad-<time>.json rather than written over.

#include "faider/control/Controller.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <string>
#include <vector>

namespace faider::ui {

class SessionStore {
public:
    explicit SessionStore(juce::File folder);

    juce::File file() const { return folder_.getChildFile("session.json"); }

    // The mix to start with, if there is one. A file that isn't JSON is set aside (and why said).
    std::optional<control::Json> load(std::string& why);
    // The file as it is, set aside (it wouldn't load): its new name.
    juce::File setAside();

    // Written if it differs from what was last written; a version kept too when the newest is older
    // than versionEvery. True if it was written.
    bool save(const control::Json& session);
    // A version kept now (start, exit), unless it's the newest.
    void keepVersion(const control::Json& session);

    struct Version {
        juce::File file;
        juce::Time time;
    };
    std::vector<Version> versions() const;  // newest first
    std::optional<control::Json> read(const juce::File& f) const;

    size_t versionsKept = 60;
    juce::RelativeTime versionEvery = juce::RelativeTime::minutes(2);

private:
    static bool writeWhole(const juce::File& to, const std::string& text);
    juce::File folder_;
    std::string lastWritten_, lastVersion_;
};

}  // namespace faider::ui
