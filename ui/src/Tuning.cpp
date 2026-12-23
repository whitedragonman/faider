#include "Tuning.h"

#include "Language.h"
#include "Settings.h"

#include <array>
#include <cmath>
#include <optional>

namespace faider::ui {

using namespace juce;

namespace tuning {
const std::vector<Item>& items() {
    static const char *const meters = NEEDS_TRANS("Meters"), *const warnings = NEEDS_TRANS("Warnings"), *const notices = NEEDS_TRANS("Notices"),
                      *const scenes = NEEDS_TRANS("Scenes"), *const devices = NEEDS_TRANS("Devices"), *const overlay = NEEDS_TRANS("Overlay"),
                      *const mini = NEEDS_TRANS("Mini mixer"), *const files = NEEDS_TRANS("Files");
    static const std::vector<Item> list = {
        {Tune::MeterYellow, "meterYellow", meters, NEEDS_TRANS("Yellow from"), " dB", -40, -1, 1, -18},
        {Tune::MeterRed, "meterRed", meters, NEEDS_TRANS("Red from"), " dB", -20, 0, 1, -6},
        {Tune::MeterHold, "meterHold", meters, NEEDS_TRANS("Peak hold"), " s", 0, 10, 0.1, 1.5},
        {Tune::TalkLevel, "talkLevel", warnings, NEEDS_TRANS("Talking from"), " dB", -60, -10, 1, -30},
        {Tune::TalkAfter, "talkAfter", warnings, NEEDS_TRANS("Muted talk after"), " s", 0.1, 5, 0.1, 0.5},
        {Tune::TalkEvery, "talkEvery", warnings, NEEDS_TRANS("Again after"), " s", 5, 300, 1, 15},
        {Tune::ClipEvery, "clipEvery", warnings, NEEDS_TRANS("Clipping again after"), " s", 1, 60, 1, 5},
        {Tune::NoticeTime, "noticeTime", notices, NEEDS_TRANS("Shown for"), " s", 1, 30, 1, 4},
        {Tune::NoticeCount, "noticeCount", notices, NEEDS_TRANS("At most"), "", 1, 8, 1, 4},
        {Tune::SceneGlide, "sceneGlide", scenes, NEEDS_TRANS("Glide"), " s", 0, 60, 0.1, 0},
        {Tune::DeviceGrace, "deviceGrace", devices, NEEDS_TRANS("Removed after"), " s", 5, 600, 1, 30},
        {Tune::OverlayWidth, "overlayWidth", overlay, NEEDS_TRANS("Width"), " px", 160, 600, 10, 240},
        {Tune::OverlayOpacity, "overlayOpacity", overlay, NEEDS_TRANS("Opacity"), " %", 20, 100, 1, 88},
        {Tune::OverlayScenes, "overlayScenes", overlay, NEEDS_TRANS("Scenes"), "", 0, 8, 1, 4},
        {Tune::OverlayTalk, "overlayTalk", overlay, NEEDS_TRANS("Talking from"), " dB", -60, -10, 1, -40},
        {Tune::MiniWidth, "miniWidth", mini, NEEDS_TRANS("Strip width"), " px", 60, 160, 2, 72},
        {Tune::MiniHeight, "miniHeight", mini, NEEDS_TRANS("Height"), " px", 220, 800, 10, 320},
        {Tune::Versions, "versions", files, NEEDS_TRANS("Mix versions kept"), "", 5, 500, 1, 60},
        {Tune::VersionEvery, "versionEvery", files, NEEDS_TRANS("A version every"), " min", 1, 60, 1, 2},
        {Tune::LogDays, "logDays", files, NEEDS_TRANS("Logs kept"), " d", 1, 365, 1, 14},
    };
    return list;
}

const Item& item(Tune t) { return items()[static_cast<size_t>(t)]; }

namespace {
std::array<std::optional<double>, static_cast<size_t>(Tune::Count)> read_;
}

double get(Tune t) {
    auto& now = read_[static_cast<size_t>(t)];
    if (!now) {
        const Item& i = item(t);
        const String kept = settings::get(i.key);
        const double v = kept.isEmpty() ? i.usual : kept.getDoubleValue();
        now = std::isfinite(v) ? jlimit(i.low, i.high, v) : i.usual;
    }
    return *now;
}

void set(Tune t, double value) {
    const Item& i = item(t);
    const double v = jlimit(i.low, i.high, value);
    read_[static_cast<size_t>(t)] = v;
    settings::set(i.key, std::fabs(v - i.usual) < 1.0e-6 ? var() : var(v));
}

void reload() { read_.fill({}); }
}  // namespace tuning

namespace ownkeys {
namespace {
struct Key {
    const char *setting, *name, *usual;
};
const Key kKeys[] = {{"key.find", NEEDS_TRANS("Find"), "ctrl + K"},
                     {"key.map", NEEDS_TRANS("MIDI map"), "ctrl + L"},
                     {"key.undo", NEEDS_TRANS("Undo"), "ctrl + Z"},
                     {"key.redo", NEEDS_TRANS("Redo"), "ctrl + Y"}};
bool usual(int id) { return get(id) == KeyPress::createFromDescription(kKeys[id].usual); }
}  // namespace

String name(int id) { return TRANS(kKeys[id].name); }

KeyPress get(int id) {
    const KeyPress kept = KeyPress::createFromDescription(settings::get(kKeys[id].setting));
    return kept.isValid() ? kept : KeyPress::createFromDescription(kKeys[id].usual);
}

void set(int id, const KeyPress& key) {
    settings::set(kKeys[id].setting, key.isValid() && !(key == KeyPress::createFromDescription(kKeys[id].usual)) ? var(key.getTextDescription()) : var());
}

bool pressed(int id, const KeyPress& key) {
    const KeyPress plain(key.getKeyCode(), key.getModifiers().withoutMouseButtons(), 0);
    if (plain == get(id)) return true;
    // (other programs' ways to the same, while the usual key is)
    if (id == Find) return plain == KeyPress::createFromDescription("ctrl + shift + P") && usual(id);
    if (id == Redo) return plain == KeyPress::createFromDescription("ctrl + shift + Z") && usual(id) && usual(Undo);
    return false;
}

String text(int id) {
    StringArray parts = StringArray::fromTokens(get(id).getTextDescription(), "+", "");
    for (auto& p : parts) p = p.trim().substring(0, 1).toUpperCase() + p.trim().substring(1);
    return parts.joinIntoString("+");
}
}  // namespace ownkeys

}  // namespace faider::ui
