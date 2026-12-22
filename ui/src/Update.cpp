#include "Update.h"

#include "Settings.h"

#include <juce_events/juce_events.h>

namespace faider::ui::update {

using namespace juce;

bool parse(const String& json, Release& out) {
    const var v = JSON::parse(json);
    const String tag = v.getProperty("tag_name", {}).toString().trim();
    if (tag.isEmpty()) return false;
    out.version = tag.trimCharactersAtStart("vV");
    out.url = v.getProperty("html_url", {}).toString();
    return true;
}

bool newer(const String& a, const String& b) {
    StringArray x = StringArray::fromTokens(a.upToFirstOccurrenceOf("-", false, false), ".", {});
    StringArray y = StringArray::fromTokens(b.upToFirstOccurrenceOf("-", false, false), ".", {});
    for (int i = 0; i < std::max(x.size(), y.size()); ++i) {
        const int p = i < x.size() ? x[i].getIntValue() : 0, q = i < y.size() ? y[i].getIntValue() : 0;
        if (p != q) return p > q;
    }
    return false;
}

Release fetch(String& error) {
    int status = 0;
    auto stream = URL(kLatestUrl).createInputStream(URL::InputStreamOptions(URL::ParameterHandling::inAddress)
                                                        .withConnectionTimeoutMs(10000)
                                                        .withExtraHeaders("User-Agent: Faider\r\nAccept: application/vnd.github+json")
                                                        .withStatusCode(&status));
    if (!stream) {
        error = "GitHub didn't answer";
        return {};
    }
    const String body = stream->readEntireStreamAsString();
    if (status == 404) return {};  // (no release yet)
    Release r;
    if (status != 200 || !parse(body, r)) {
        error = "GitHub answered " + String(status);
        return {};
    }
    return r;
}

bool due() {
    if (settings::getInt("updateCheck", 1) == 0) return false;
    const int64 last = settings::get("updateCheckedAt", "0").getLargeIntValue();
    return Time::currentTimeMillis() - last > 24 * 60 * 60 * 1000LL;
}

void markChecked() { settings::set("updateCheckedAt", String(Time::currentTimeMillis())); }

Checker::~Checker() {
    *alive_ = false;
    if (!pool_->removeAllJobs(false, 12000)) (void)pool_.release();  // (still waiting on the network: left, not killed)
}

void Checker::check(std::function<void(Release, String)> done) {
    if (busy_) return;
    busy_ = true;
    pool_->addJob([this, alive = alive_, done = std::move(done)] {
        String error;
        const Release r = fetch(error);
        MessageManager::callAsync([this, alive, done, r, error] {
            if (!*alive) return;
            busy_ = false;
            done(r, error);
        });
    });
}

}  // namespace faider::ui::update