#include "Settings.h"

namespace faider::ui::settings {

using namespace juce;

namespace {
File& file() {
    static File f = File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Faider-next").getChildFile("settings.json");
    return f;
}
// What's kept. A file that isn't whole JSON (damaged, edited by hand) is put aside as
// settings.bad.json (once: a later one doesn't replace it) and the defaults are used.
var load() {
    if (!file().existsAsFile()) return var(new DynamicObject());
    const String text = file().loadFileAsString();
    var v;
    if (JSON::parse(text, v).wasOk() && v.isObject()) return v;
    const File bad = file().getSiblingFile("settings.bad.json");
    if (!bad.existsAsFile()) file().copyFileTo(bad);
    return var(new DynamicObject());
}
}  // namespace

void setFile(const File& f) { file() = f; }
File where() { return file(); }

String get(const String& key, const String& fallback) {
    const var v = load().getProperty(Identifier(key), var());
    return v.isVoid() ? fallback : v.toString();
}

int getInt(const String& key, int fallback) {
    const var v = load().getProperty(Identifier(key), var());
    return v.isVoid() ? fallback : static_cast<int>(v);
}

void set(const String& key, const var& value) {
    var v = load();
    if (value.isVoid()) v.getDynamicObject()->removeProperty(Identifier(key));
    else v.getDynamicObject()->setProperty(Identifier(key), value);
    // Written whole beside it, then moved over it: a crash part-way leaves the old one, not half a file.
    file().getParentDirectory().createDirectory();
    const File next = file().getSiblingFile(file().getFileName() + ".new");
    if (next.replaceWithText(JSON::toString(v)) && next.replaceFileIn(file())) return;  // (ReplaceFile: never no file)
    file().replaceWithText(JSON::toString(v));  // (moving failed, e.g. the file is open elsewhere: written in place)
}

}  // namespace faider::ui::settings
