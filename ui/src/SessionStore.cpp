#include "SessionStore.h"

namespace faider::ui {

using namespace juce;
using control::Json;

SessionStore::SessionStore(File folder) : folder_(std::move(folder)) {}

bool SessionStore::writeWhole(const File& to, const std::string& text) {
    to.getParentDirectory().createDirectory();
    const File next = to.getSiblingFile(to.getFileName() + ".new");
    // (replaceFileIn swaps it in with ReplaceFile: there's never a moment with no file)
    if (next.replaceWithText(String::fromUTF8(text.c_str())) && next.replaceFileIn(to)) return true;
    return to.replaceWithText(String::fromUTF8(text.c_str()));  // (moving failed, e.g. open elsewhere: in place)
}

std::optional<Json> SessionStore::load(std::string& why) {
    // (no session.json but a whole session.json.new: a crash between writing it and swapping it in)
    if (const File next = file().getSiblingFile(file().getFileName() + ".new"); !file().existsAsFile() && next.existsAsFile())
        next.moveFileTo(file());
    if (!file().existsAsFile()) return std::nullopt;
    Json json = Json::parse(file().loadFileAsString().toStdString(), nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        const File aside = setAside();
        why = "not JSON (kept as " + aside.getFileName().toStdString() + ")";
        return std::nullopt;
    }
    lastWritten_ = json.dump(2);
    return json;
}

File SessionStore::setAside() {
    const File aside = folder_.getChildFile("session.bad-" + Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S") + ".json")
                           .getNonexistentSibling();
    // (moved, or if that can't be done, copied: either way the bad one is kept before anything's saved)
    if (!file().moveFileTo(aside) && !file().copyFileTo(aside)) return {};
    lastWritten_.clear();
    return aside;
}

bool SessionStore::save(const Json& session) {
    const std::string text = session.dump(2);
    if (text == lastWritten_) return false;
    if (!writeWhole(file(), text)) return false;
    lastWritten_ = text;
    const auto list = versions();
    if (list.empty() || Time::getCurrentTime() - list.front().time >= versionEvery) keepVersion(session);
    return true;
}

void SessionStore::keepVersion(const Json& session) {
    const std::string text = session.dump(2);
    if (text == lastVersion_) return;
    if (const auto list = versions(); !list.empty() && list.front().file.loadFileAsString().toStdString() == text) {
        lastVersion_ = text;
        return;
    }
    // history\<milliseconds since 1970>.json: the name is the time (a copied file keeps it).
    int64 ms = Time::currentTimeMillis();
    File to = folder_.getChildFile("history").getChildFile(String(ms) + ".json");
    while (to.exists()) to = to.getSiblingFile(String(++ms) + ".json");
    if (!writeWhole(to, text)) return;
    lastVersion_ = text;
    auto list = versions();
    for (size_t i = versionsKept; i < list.size(); ++i) list[i].file.deleteFile();
}

std::vector<SessionStore::Version> SessionStore::versions() const {
    std::vector<Version> out;
    for (const auto& f : folder_.getChildFile("history").findChildFiles(File::findFiles, false, "*.json")) {
        const String stem = f.getFileNameWithoutExtension();
        if (stem.isEmpty() || !stem.containsOnly("0123456789")) continue;
        out.push_back({f, Time(stem.getLargeIntValue())});
    }
    std::sort(out.begin(), out.end(), [](const Version& a, const Version& b) { return a.time > b.time; });
    return out;
}

std::optional<Json> SessionStore::read(const File& f) const {
    Json json = Json::parse(f.loadFileAsString().toStdString(), nullptr, false);
    if (json.is_discarded() || !json.is_object()) return std::nullopt;
    return json;
}

}  // namespace faider::ui
