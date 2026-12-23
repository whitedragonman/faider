#pragma once

// The numbers the console works by that can be changed (Settings > Advanced), and its own keys
// (Settings > Hotkeys), kept with the settings. Read from there once, then from memory: a meter asks
// for its colours every time it's drawn.

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace faider::ui {

enum class Tune {
    MeterYellow, MeterRed, MeterHold,
    TalkLevel, TalkAfter, TalkEvery, ClipEvery,
    NoticeTime, NoticeCount,
    SceneGlide, DeviceGrace,
    OverlayWidth, OverlayOpacity, OverlayScenes, OverlayTalk,
    MiniWidth, MiniHeight,
    Versions, VersionEvery, LogDays,
    Count
};

namespace tuning {
struct Item {
    Tune id;
    const char* key;    // in the settings
    const char* group;  // on the page (to translate, as is label)
    const char* label;
    const char* unit;   // " dB", " s"... or none
    double low, high, step, usual;
};
const std::vector<Item>& items();  // in Tune's order
const Item& item(Tune t);
double get(Tune t);
inline int whole(Tune t) { return juce::roundToInt(get(t)); }
void set(Tune t, double value);  // (kept in range; the usual value: not kept, so it follows the program's)
void reload();                   // the settings file is another one: read again
}  // namespace tuning

// The keys that work in Faider's own window.
namespace ownkeys {
enum Id { Find, Map, Undo, Redo, Count };
juce::String name(int id);         // translated
juce::KeyPress get(int id);
void set(int id, const juce::KeyPress& key);  // (not valid: the usual one)
bool pressed(int id, const juce::KeyPress& key);
juce::String text(int id);         // "Ctrl+K"
}  // namespace ownkeys

}  // namespace faider::ui
