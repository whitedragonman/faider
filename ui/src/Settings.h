#pragma once

// The console's own settings (%APPDATA%\Faider-next\settings.json): the language, what runs the
// audio (the clock) and its buffer. The mix itself is the session, not here.

#include <juce_core/juce_core.h>

namespace faider::ui::settings {

juce::String get(const juce::String& key, const juce::String& fallback = {});
int getInt(const juce::String& key, int fallback);
void set(const juce::String& key, const juce::var& value);  // (var(): forgotten)
// Where it's kept (checks point it elsewhere, so a real one isn't touched).
void setFile(const juce::File& file);
juce::File where();

}  // namespace faider::ui::settings
