#include "Views.h"
#include "Encode.h"
#include "Frames.h"

#include "Hotkeys.h"
#include "Language.h"
#include "Settings.h"
#include "Tuning.h"
#include "faider/Version.h"
#include "faider/windows/AudioBoost.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include "FaiderAssets.h"

#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <thread>

namespace faider::ui {

using namespace juce;

namespace {
String str(const Json& j, const char* key, const char* fallback = "") {
    return j.contains(key) && j[key].is_string() ? String::fromUTF8(j[key].get<std::string>().c_str()) : String(fallback);
}
float toDb(float gain) { return gain <= 1.0e-6f ? -120.0f : 20.0f * std::log10(gain); }
// Steinberg's ASIO Compatible logo, unaltered, with the trademark notice (in English, as they give it).
void showAsioLogo(ImageComponent& c) {
    c.setImage(ImageCache::getFromMemory(FaiderAssets::asiocompatible_png, FaiderAssets::asiocompatible_pngSize), RectanglePlacement::centred);
    c.setTooltip("ASIO is a registered trademark of Steinberg Media Technologies GmbH.");
}
}  // namespace

const std::vector<std::pair<const char*, const char*>>& colours::themes() {
    static const std::vector<std::pair<const char*, const char*>> list{
        {"dark", NEEDS_TRANS("Dark")}, {"midnight", NEEDS_TRANS("Midnight")}, {"graphite", NEEDS_TRANS("Graphite")}, {"contrast", NEEDS_TRANS("High contrast")}};
    return list;
}

void colours::useTheme(const String& id) {
    struct Set {
        const char* id;
        uint32 background, panel, raised, line, text, dim, accent;
    };
    static const Set sets[] = {
        {"dark", 0xff1c1e20, 0xff282b2e, 0xff3b4045, 0xff555b61, 0xfff1f0ec, 0xffb0b4b8, 0xffe9e4d6},
        {"midnight", 0xff0f1420, 0xff161d2c, 0xff1f2839, 0xff2e3a50, 0xffdde6f3, 0xff8593ab, 0xff5aa9e6},
        {"graphite", 0xff1a1a1a, 0xff232323, 0xff2e2e2e, 0xff404040, 0xffe6e6e6, 0xff9a9a9a, 0xff3bb7b0},
        {"contrast", 0xff000000, 0xff0d0d0d, 0xff1c1c1c, 0xff5a5a5a, 0xffffffff, 0xffbdbdbd, 0xffffc83d},
    };
    const Set* s = &sets[0];
    for (const Set& x : sets)
        if (id == x.id) s = &x;
    background = Colour(s->background);
    panel = Colour(s->panel);
    raised = Colour(s->raised);
    line = Colour(s->line);
    text = Colour(s->text);
    dim = Colour(s->dim);
    accent = Colour(s->accent);
}

Colour colours::forNode(const Json& node) {
    const std::string c = node.value("colour", std::string());
    if (c.size() == 7 && c[0] == '#') return Colour::fromString("ff" + String(c.substr(1)));
    static const uint32 channels[] = {0xfff08a65, 0xff7fb2f2, 0xffcf9bee, 0xffe5c75b, 0xff9ccf7a, 0xfff291b5, 0xff62c6cf, 0xffd7a879};
    static const uint32 mixes[] = {0xffe9e4d6, 0xff86d3c0, 0xffe7a3b4, 0xffa9c7ea, 0xffc9d684, 0xffdcb98c};
    const std::string kind = node.value("kind", std::string());
    const size_t place = node.value("place", size_t{0});
    if (kind == "source") return Colour(0xff9aa1a8);
    return Colour(kind == "channel" ? channels[place % std::size(channels)] : mixes[place % std::size(mixes)]);
}

Colour colours::on(Colour c) { return c.getPerceivedBrightness() > 0.5f ? Colour(0xff17181a) : Colours::white; }

const std::vector<std::pair<const char*, const char*>>& colours::palette() {
    static const std::vector<std::pair<const char*, const char*>> list{
        {NEEDS_TRANS("Red"), "#e5534b"},  {NEEDS_TRANS("Orange"), "#e8853a"}, {NEEDS_TRANS("Yellow"), "#e8c84a"},
        {NEEDS_TRANS("Green"), "#4cc38a"}, {NEEDS_TRANS("Teal"), "#3bb7b0"},   {NEEDS_TRANS("Blue"), "#4a90d9"},
        {NEEDS_TRANS("Purple"), "#a274e0"}, {NEEDS_TRANS("Pink"), "#de6fb0"},
    };
    return list;
}

// ---------------------------------------------------------------- Tips

namespace {
const std::pair<const char*, const char*> kTips[] = {
    {"mixer", NEEDS_TRANS("%1 finds any setting, scene or strip. %2 undoes, %3 maps MIDI.")},
    {"general", NEEDS_TRANS("Boost helps Windows devices that crackle. It needs Faider installed for all users.")},
    {"preflight", NEEDS_TRANS("Each problem found has a button that fixes it.")},
    {"audio", NEEDS_TRANS("The clock runs the audio. ASIO gives the lowest latency.")},
    {"devices", NEEDS_TRANS("Volume, mute, default roles and format for every device, in one list.")},
    {"plugins", NEEDS_TRANS("Scan once after installing plugins. Failed plugins are listed, not loaded.")},
    {"midi", NEEDS_TRANS("Learn, then move a control. Esc or Cancel stops learning.")},
    {"hotkeys", NEEDS_TRANS("Hotkeys work while a game has focus. Delete clears a key.")},
};
}  // namespace

String tips::text(const String& page) {
    for (const auto& [id, text] : kTips)
        if (page == id)
            return TRANS(text).replace("%1", ownkeys::text(ownkeys::Find)).replace("%2", ownkeys::text(ownkeys::Undo)).replace("%3", ownkeys::text(ownkeys::Map));
    return {};
}

const std::vector<String>& tips::pages() {
    static const std::vector<String> list = [] {
        std::vector<String> l;
        for (const auto& t : kTips) l.push_back(t.first);
        return l;
    }();
    return list;
}

bool tips::on() { return settings::getInt("tips", 1) != 0; }
void tips::setOn(bool on) { settings::set("tips", on ? 1 : 0); }
bool tips::seen(const String& page) { return settings::getInt("tipSeen." + page, 0) != 0; }
void tips::markSeen(const String& page) { settings::set("tipSeen." + page, 1); }
void tips::showAgain() {
    for (const String& p : pages()) settings::set("tipSeen." + p, 0);
    setOn(true);
}

TipBar::TipBar() {
    text_.setColour(Label::textColourId, colours::text);
    text_.setMinimumHorizontalScale(0.7f);
    close_.setButtonText(String::fromUTF8("\xc3\x97"));
    close_.onClick = [this] { dismiss(); };
    addAndMakeVisible(text_);
    addAndMakeVisible(close_);
    setVisible(false);
}

bool TipBar::offer(const String& page) {
    const String t = tips::text(page);
    const bool show = t.isNotEmpty() && tips::on() && !tips::seen(page);
    if (show) {
        tips::markSeen(page);
        text_.setText(TRANS("Tip") + ": " + t, dontSendNotification);
    }
    if (show != isVisible() || show) {
        setVisible(show);
        if (onChange) onChange();
    }
    return show;
}

void TipBar::dismiss() {
    if (!isVisible()) return;
    setVisible(false);
    if (onChange) onChange();
}

void TipBar::resized() {
    auto b = getLocalBounds().reduced(10, 4);
    close_.setBounds(b.removeFromRight(28));
    b.removeFromRight(8);
    text_.setBounds(b);
}

void TipBar::paint(Graphics& g) {
    const auto box = getLocalBounds().reduced(6, 2).toFloat();
    g.setColour(colours::raised);
    g.fillRoundedRectangle(box, 5.0f);
    g.setColour(colours::accent);
    g.fillRoundedRectangle(box.withWidth(4.0f), 2.0f);
}

void askText(const String& title, const String& now, std::function<void(const String&)> then) {
    auto* w = new AlertWindow(title, {}, MessageBoxIconType::NoIcon);
    w->addTextEditor("text", now);
    w->addButton(TRANS("OK"), 1, KeyPress(KeyPress::returnKey));
    w->addButton(TRANS("Cancel"), 0, KeyPress(KeyPress::escapeKey));
    w->enterModalState(true, ModalCallbackFunction::create([w, then = std::move(then)](int ok) {
        const String said = w->getTextEditorContents("text").trim();
        if (ok && said.isNotEmpty()) then(said);
    }), true);
}

void ask(Component* owner, const String& question, const String& yes, std::function<void()> then) {
    if (answer) {
        if (answer(question) && then) then();
        return;
    }
    auto* w = new AlertWindow(yes, question, MessageBoxIconType::NoIcon, owner);
    w->addButton(yes, 1, KeyPress(KeyPress::returnKey));
    w->addButton(TRANS("Cancel"), 0, KeyPress(KeyPress::escapeKey));
    w->enterModalState(true, ModalCallbackFunction::create([then = std::move(then)](int result) {
                           if (result == 1 && then) then();
                       }),
                       true);
}

// Words that reach the screen from data (node kinds, device flows, MIDI actions, what undo would
// do): translated where they're shown, listed here so the translations check knows them.
[[maybe_unused]] static const char* const kShownWords[] = {
    NEEDS_TRANS("source"), NEEDS_TRANS("channel"), NEEDS_TRANS("bus"), NEEDS_TRANS("output"), NEEDS_TRANS("playback"),
    NEEDS_TRANS("recording"), NEEDS_TRANS("fader"), NEEDS_TRANS("pan"), NEEDS_TRANS("mix level"), NEEDS_TRANS("mute"), NEEDS_TRANS("bypass"),
    NEEDS_TRANS("param"), NEEDS_TRANS("pad"), NEEDS_TRANS("plugins"), NEEDS_TRANS("colour"), NEEDS_TRANS("strip order"), NEEDS_TRANS("switch"), NEEDS_TRANS("spacer"),
    NEEDS_TRANS("routing"),
};

// ---------------------------------------------------------------- Look

Look::Look()
    : regular_(Typeface::createSystemTypefaceFor(FaiderAssets::BarlowSemiCondensedMedium_ttf, FaiderAssets::BarlowSemiCondensedMedium_ttfSize)),
      bold_(Typeface::createSystemTypefaceFor(FaiderAssets::BarlowSemiCondensedSemiBold_ttf, FaiderAssets::BarlowSemiCondensedSemiBold_ttfSize)) {
    applyColours();
}

Typeface::Ptr Look::getTypefaceForFont(const Font& font) {
    if (font.getTypefaceName() != Font::getDefaultSansSerifFontName()) return LookAndFeel_V4::getTypefaceForFont(font);
    return font.isBold() ? bold_ : regular_;
}

Font Look::getTextButtonFont(TextButton&, int height) { return Font(FontOptions(std::min(16.0f, static_cast<float>(height) * 0.62f), Font::bold)); }

void Look::drawButtonBackground(Graphics& g, Button& b, const Colour& colour, bool over, bool down) {
    const Colour c = colour.withMultipliedAlpha(b.isEnabled() ? 1.0f : 0.5f);
    g.setColour(down ? c.contrasting(0.15f) : over ? c.contrasting(0.07f) : c);
    g.fillRoundedRectangle(b.getLocalBounds().toFloat().reduced(0.5f), 4.0f);
}

int Look::getSliderThumbRadius(Slider& s) {
    return s.isHorizontal() ? 6 : LookAndFeel_V4::getSliderThumbRadius(s);
}

void Look::applyColours() {
    setColour(ResizableWindow::backgroundColourId, colours::background);
    setColour(TextButton::buttonColourId, colours::raised);
    setColour(TextButton::buttonOnColourId, colours::accent);
    setColour(TextButton::textColourOffId, colours::text);
    setColour(TextButton::textColourOnId, colours::on(colours::accent));
    setColour(ComboBox::backgroundColourId, colours::background);
    setColour(ComboBox::arrowColourId, colours::text);
    setColour(ComboBox::textColourId, colours::text);
    setColour(ComboBox::outlineColourId, colours::line);
    setColour(PopupMenu::backgroundColourId, colours::panel);
    setColour(PopupMenu::textColourId, colours::text);
    setColour(PopupMenu::highlightedBackgroundColourId, colours::accent);
    setColour(PopupMenu::highlightedTextColourId, colours::on(colours::accent));
    setColour(Label::textColourId, colours::text);
    setColour(Slider::textBoxTextColourId, colours::text);
    setColour(Slider::textBoxOutlineColourId, colours::line);
    setColour(Slider::thumbColourId, colours::accent);
    setColour(Slider::trackColourId, colours::line);
    setColour(ToggleButton::textColourId, colours::text);
    setColour(ToggleButton::tickColourId, colours::accent);
    setColour(TabbedButtonBar::tabTextColourId, colours::dim);
    setColour(TabbedButtonBar::frontTextColourId, colours::accent);
    setColour(TabbedComponent::backgroundColourId, colours::background);
    setColour(TabbedComponent::outlineColourId, colours::line);
    setColour(ListBox::backgroundColourId, colours::panel);
    setColour(ScrollBar::thumbColourId, colours::line);
}

void Look::drawLinearSlider(Graphics& g, int x, int y, int w, int h, float pos, float min, float max, Slider::SliderStyle style,
                            Slider& s) {
    const Colour cap = s.findColour(Slider::thumbColourId).withMultipliedAlpha(s.isEnabled() ? 1.0f : 0.35f);
    const Colour slot = colours::background.darker(0.6f);
    const auto area = Rectangle<int>(x, y, w, h).toFloat();
    if (style == Slider::LinearHorizontal) {
        g.setColour(slot);
        g.fillRoundedRectangle(area.withSizeKeepingCentre(area.getWidth() + 8.0f, 4.0f), 2.0f);
        g.setColour(cap);
        g.fillRoundedRectangle(Rectangle<float>(10.0f, std::min(18.0f, area.getHeight())).withCentre({pos, area.getCentreY()}), 2.0f);
        return;
    }
    if (style != Slider::LinearVertical) return LookAndFeel_V4::drawLinearSlider(g, x, y, w, h, pos, min, max, style, s);
    // A console fader: a slot, and a wide cap with a line across.
    g.setColour(slot);
    g.fillRoundedRectangle(area.withSizeKeepingCentre(5.0f, area.getHeight() + 12.0f), 2.0f);
    const auto r = Rectangle<float>(std::min(40.0f, area.getWidth()), 22.0f).withCentre({area.getCentreX(), pos});
    g.setColour(Colours::black.withAlpha(0.35f));
    g.fillRoundedRectangle(r.translated(0.0f, 2.0f), 3.0f);
    g.setColour(cap);
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(Colour(0xff17181a));
    g.fillRect(r.withSizeKeepingCentre(r.getWidth(), 3.0f));
}

void Look::drawCallOutBoxBackground(CallOutBox&, Graphics& g, const Path& outline, Image&) {
    g.setColour(colours::panel);
    g.fillPath(outline);
    g.setColour(colours::line);
    g.strokePath(outline, PathStrokeType(1.0f));
}

// ---------------------------------------------------------------- LedMeter

void LedMeter::setLevel(float gain) {
    if (std::fabs(gain - level_) < 1.0e-4f) return;
    level_ = gain;
    repaint();
}

void LedMeter::paint(Graphics& g) {
    constexpr int kLeds = 16;
    const float yellow = static_cast<float>(tuning::get(Tune::MeterYellow)), red = static_cast<float>(tuning::get(Tune::MeterRed));
    const float db = toDb(level_);
    const auto b = getLocalBounds().toFloat().reduced(1.0f);
    const float step = b.getHeight() / kLeds, d = std::min(b.getWidth(), step) * 0.8f;
    for (int i = 0; i < kLeds; ++i) {
        // LED i (from the bottom) stands for -48 dB .. 0 dB.
        const float at = -48.0f + 48.0f * static_cast<float>(i + 1) / kLeds;
        const Colour c = at > red ? colours::hot : at > yellow ? colours::warn : colours::good;
        const bool lit = db >= at - 48.0f / kLeds;
        g.setColour(lit ? c : c.withAlpha(0.13f));
        g.fillEllipse(b.getCentreX() - d * 0.5f, b.getBottom() - step * static_cast<float>(i + 1) + (step - d) * 0.5f, d, d);
    }
}

// ---------------------------------------------------------------- StripMeter

float StripMeter::position(float db) {
    // -60..0 dB on a curve with -20 dB half way: the top 20 dB (where a mix lives) gets half the bar.
    const float n = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
    return std::pow(n, 1.7095f);
}

void StripMeter::reset() {
    maxDb_ = -120.0f;
    clipped_[0] = clipped_[1] = false;
    repaint();
}

void StripMeter::setLevels(float left, float right, bool stereo) {
    const uint32 now = Time::getMillisecondCounter();
    bool changed = stereo != stereo_;
    stereo_ = stereo;
    const float in[2] = {left, right};
    const auto hold = static_cast<uint32>(tuning::get(Tune::MeterHold) * 1000.0);
    for (int i = 0; i < 2; ++i) {
        const float db = toDb(in[i]);
        changed |= std::fabs(in[i] - level_[i]) >= 1.0e-4f;
        level_[i] = in[i];
        if (db >= holdDb_[i] || now - holdAt_[i] > hold) {  // (a new peak, or the old one held long enough)
            changed |= holdDb_[i] != db;
            holdDb_[i] = db;
            holdAt_[i] = now;
        }
        if (db > maxDb_ + 0.05f) {
            maxDb_ = db;
            changed = true;
        }
        if (in[i] >= 0.999f && !clipped_[i]) {
            clipped_[i] = true;
            changed = true;
        }
    }
    if (changed) repaint();
}

void StripMeter::paint(Graphics& g) {
    auto b = getLocalBounds();
    auto lights = b.removeFromTop(8);
    b.removeFromTop(3);
    auto readout = b.removeFromBottom(14);
    b.removeFromBottom(3);
    auto bars = b.removeFromLeft(21);
    b.removeFromLeft(5);
    const auto scale = b;
    const int sides = stereo_ ? 2 : 1;
    const int barWidth = stereo_ ? 9 : 21;
    const float red = static_cast<float>(tuning::get(Tune::MeterRed)), yellow = std::min(red, static_cast<float>(tuning::get(Tune::MeterYellow)));
    const struct {
        float from, to;
        Colour colour;
    } zones[] = {{-60.0f, yellow, colours::good}, {yellow, red, colours::warn}, {red, 0.0f, colours::hot}};
    for (int i = 0; i < sides; ++i) {
        const auto bar = bars.withX(bars.getX() + i * (barWidth + 3)).withWidth(barWidth).toFloat();
        const auto light = lights.withX(bars.getX() + i * (barWidth + 3)).withWidth(barWidth).toFloat().reduced(0.0f, 1.0f);
        auto y = [&](float db) { return bar.getBottom() - position(db) * bar.getHeight(); };
        // The clip light, the track, then the bar in its zones' colours.
        g.setColour(clipped_[i] ? colours::hot : colours::hot.withAlpha(0.15f));
        g.fillRoundedRectangle(light, 2.0f);
        g.setColour(colours::background.darker(0.6f));
        g.fillRect(bar);
        const float db = toDb(level_[i]);
        for (const auto& z : zones) {
            if (db <= z.from) break;
            const float top = y(std::min(db, z.to)), bottom = y(z.from);
            g.setColour(z.colour);
            g.fillRect(bar.getX(), top, bar.getWidth(), bottom - top);
        }
        // The peak held.
        if (holdDb_[i] > -60.0f) {
            const Colour c = holdDb_[i] > red ? colours::hot : holdDb_[i] > yellow ? colours::warn : colours::good;
            g.setColour(c.brighter(0.3f));
            g.fillRect(bar.getX(), y(holdDb_[i]) - 1.0f, bar.getWidth(), 2.0f);
        }
    }
    // The scale.
    const auto barsF = bars.toFloat();
    auto y = [&](float db) { return barsF.getBottom() - position(db) * barsF.getHeight(); };
    g.setFont(Font(FontOptions(12.0f)));
    const float room = barsF.getHeight();
    for (const int mark : {0, -6, -12, -18, -24, -36, -48, -60}) {
        if (room < 170.0f && (mark == -6 || mark == -18 || mark == -48)) continue;  // (a short meter: fewer marks)
        const float at = y(static_cast<float>(mark));
        g.setColour(colours::dim);
        g.drawText(String(-mark), scale.withY(roundToInt(at) - 7).withHeight(14).withTrimmedLeft(3), Justification::centredLeft, false);
    }
    // The highest since a click: red at or over 0 dB.
    g.setFont(Font(FontOptions(12.0f)));
    g.setColour(maxDb_ >= -0.05f ? colours::hot : colours::dim);
    g.drawText(maxDb_ <= -119.0f ? String("-inf") : String(maxDb_, 1), readout.withWidth(28).withX(readout.getX() - 3), Justification::centred, false);
}

// ---------------------------------------------------------------- DevicesView

namespace {
String formatText(const Json& f) {
    return String(f.value("rate", 0)) + " Hz, " + String(f.value("bits", 0)) + "-bit" + (f.value("float", false) ? " float" : "") +
           (f.value("channels", 0) == 2 ? String() : ", " + String(f.value("channels", 0)) + " ch");
}
}  // namespace

struct DevicesView::Row : Component {
    std::string id;
    bool enabled = true, present = true;
    Label name, flow;
    Slider volume{Slider::LinearHorizontal, Slider::TextBoxRight};
    ToggleButton muted, on, sync;
    TextButton makeDefault;
    ComboBox format;
    Json formats = Json::array();
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        on.setBounds(b.removeFromRight(56));
        if (!enabled || !present) {
            flow.setBounds(b.removeFromLeft(90));
            name.setBounds(b);
            return;
        }
        sync.setBounds(b.removeFromRight(64));
        makeDefault.setBounds(b.removeFromRight(110));
        format.setBounds(b.removeFromRight(190).reduced(4, 0));
        muted.setBounds(b.removeFromRight(70));
        flow.setBounds(b.removeFromLeft(90));
        name.setBounds(b.removeFromLeft(b.getWidth() / 2));
        volume.setBounds(b);
    }
};

DevicesView::DevicesView(Model& model) : model_(model) {
    syncAll_.setButtonText(TRANS("Sync all"));
    syncAll_.onClick = [this] {
        model_.run(Json{{"cmd", "setRateSync"}, {"all", syncAll_.getToggleState()}});
        refresh();
    };
    auto_.setButtonText(TRANS("Auto"));
    auto_.onClick = [this] { model_.run(Json{{"cmd", "setAutoDevices"}, {"on", auto_.getToggleState()}}); };
    addAndMakeVisible(auto_);
    clockRate_.setColour(Label::textColourId, colours::dim);
    addAndMakeVisible(syncAll_);
    addAndMakeVisible(clockRate_);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);
    logTitle_.setText(TRANS("Log").toUpperCase(), dontSendNotification);
    logTitle_.setFont(Font(FontOptions(11.0f, Font::bold)));
    logTitle_.setColour(Label::textColourId, colours::dim);
    log_.setMultiLine(true, false);
    log_.setReadOnly(true);
    log_.setCaretVisible(false);
    log_.setScrollbarsShown(true);
    log_.setFont(Font(FontOptions(Font::getDefaultMonospacedFontName(), 12.0f, Font::plain)));
    log_.setColour(TextEditor::backgroundColourId, colours::panel);
    log_.setColour(TextEditor::textColourId, colours::text);
    log_.setColour(TextEditor::outlineColourId, colours::line);
    addChildComponent(logTitle_);
    addChildComponent(log_);
    model_.addChangeListener(this);
    refresh();
    startTimer(2000);
}

DevicesView::~DevicesView() { model_.removeChangeListener(this); }

void DevicesView::changeListenerCallback(ChangeBroadcaster*) {
    // Windows said its devices changed: read them again now rather than at the next tick.
    if (model_.deviceChanges() == seenChanges_) return;
    seenChanges_ = model_.deviceChanges();
    if (isShowing()) refresh();  // (off screen: read when it's shown)
}

void DevicesView::refresh() {
    // The log: newest at the bottom, kept in view.
    if (logTail) {
        const String text = logTail(200).joinIntoString("\n");
        if (text != log_.getText()) {
            log_.setText(text, false);
            log_.moveCaretToEnd();
        }
        if (!log_.isVisible()) {
            logTitle_.setVisible(true);
            log_.setVisible(true);
            resized();
        }
    }
    // Connected devices only: one unplugged (or a headset that's off) isn't listed. Switched-off
    // ones are, so they can be switched on again.
    Json list = Json::array();
    for (const Json& d : model_.devices())
        if (d.value("present", false) || !d.value("enabled", true)) list.push_back(d);
    std::string shape;
    for (const Json& d : list)
        shape += d["id"].get<std::string>() + (d.value("present", false) ? "+" : "-") + (d.value("enabled", true) ? "1" : "0") +
                 (d.contains("format") ? d["format"].dump() : "") + ";";
    if (shape != shape_) {
        shape_ = shape;
        rows_.clear();
        // Playback first, then recording; switched-off devices last in each.
        std::vector<Json> sorted(list.begin(), list.end());
        std::stable_sort(sorted.begin(), sorted.end(), [](const Json& a, const Json& b) {
            const auto rank = [](const Json& d) { return (d["flow"] == "playback" ? 0 : 2) + (d.value("present", false) ? 0 : 1); };
            return rank(a) < rank(b);
        });
        for (const Json& d : sorted) {
            auto r = std::make_unique<Row>();
            r->id = d["id"];
            r->enabled = d.value("enabled", true);
            r->present = d.value("present", false);
            r->name.setText(str(d, "name"), dontSendNotification);
            r->name.setColour(Label::textColourId, r->present ? colours::text : colours::dim);
            r->flow.setText(TRANS(str(d, "flow")), dontSendNotification);
            r->flow.setColour(Label::textColourId, colours::dim);
            const std::string id = r->id;
            r->on.setButtonText(TRANS("On"));
            r->on.setToggleState(r->enabled, dontSendNotification);
            r->on.onClick = [this, id, b = &r->on] {
                model_.run(Json{{"cmd", "setEnabled"}, {"device", id}, {"enabled", b->getToggleState()}});
                MessageManager::callAsync([self = SafePointer<DevicesView>(this)] { if (self) self->refresh(); });  // (this button is rebuilt)
            };
            for (Component* c : std::initializer_list<Component*>{&r->name, &r->flow, &r->on}) r->addAndMakeVisible(c);
            if (r->enabled && r->present) {
                r->volume.setRange(0.0, 100.0, 1.0);
                r->volume.setTextValueSuffix(" %");
                r->volume.onDragEnd = [this, id, v = &r->volume] {
                    model_.run(Json{{"cmd", "setVolume"}, {"device", id}, {"value", v->getValue() / 100.0}});
                };
                r->muted.setButtonText(TRANS("Mute"));
                r->muted.onClick = [this, id, m = &r->muted] { model_.run(Json{{"cmd", "setMuted"}, {"device", id}, {"muted", m->getToggleState()}}); };
                r->makeDefault.onClick = [this, id] {
                    for (const char* role : {"console", "multimedia", "communications"})
                        model_.run(Json{{"cmd", "setDefault"}, {"device", id}, {"role", role}});
                };
                // Its formats (what it takes): asked once, when the row is made.
                r->formats = model_.controller().handle(Json{{"cmd", "deviceFormats"}, {"device", id}}).value("formats", Json::array());
                int item = 1;
                for (const Json& f : r->formats) r->format.addItem(formatText(f), item++);
                if (d.contains("format"))
                    for (size_t i = 0; i < r->formats.size(); ++i)
                        if (r->formats[i] == d["format"]) r->format.setSelectedItemIndex(static_cast<int>(i), dontSendNotification);
                r->format.setTextWhenNothingSelected(d.contains("format") ? formatText(d["format"]) : TRANS("Format..."));
                r->format.onChange = [this, id, row = r.get()] {
                    const int i = row->format.getSelectedItemIndex();
                    if (i < 0 || static_cast<size_t>(i) >= row->formats.size()) return;
                    model_.run(Json{{"cmd", "setFormat"}, {"device", id}, {"format", row->formats[static_cast<size_t>(i)]}});
                };
                r->sync.setButtonText(TRANS("Sync"));
                r->sync.onClick = [this, id, s = &r->sync] {
                    model_.run(Json{{"cmd", "setRateSync"}, {"device", id}, {"on", s->getToggleState()}});
                    refresh();
                };
                for (Component* c : std::initializer_list<Component*>{&r->volume, &r->muted, &r->makeDefault, &r->format, &r->sync})
                    r->addAndMakeVisible(c);
            }
            content_.addAndMakeVisible(*r);
            rows_.push_back(std::move(r));
        }
        resized();
    }
    for (auto& r : rows_)
        for (const Json& d : list)
            if (d["id"] == r->id && r->enabled && r->present) {
                if (!r->volume.isMouseButtonDown() && d.contains("volume")) r->volume.setValue(d["volume"].get<double>() * 100.0, dontSendNotification);
                if (d.contains("muted")) r->muted.setToggleState(d["muted"].get<bool>(), dontSendNotification);
                const bool isDefault = d.contains("default") && d["default"].value("console", false);
                r->makeDefault.setEnabled(!isDefault);
                r->makeDefault.setButtonText(isDefault ? TRANS("Default") : TRANS("Make default"));
            }
    showSync();
}

void DevicesView::showSync() {
    const Json s = model_.controller().handle(Json{{"cmd", "rateSync"}});
    const bool all = s.value("all", false);
    const Json chosen = s.value("devices", Json::array()), errors = s.value("errors", Json::object());
    syncAll_.setToggleState(all, dontSendNotification);
    auto_.setToggleState(model_.controller().handle(Json{{"cmd", "autoDevices"}}).value("on", true), dontSendNotification);
    clockRate_.setText(String(s.value("rate", 0)) + " Hz", dontSendNotification);
    for (auto& r : rows_) {
        const bool on = all || std::find(chosen.begin(), chosen.end(), Json(r->id)) != chosen.end();
        r->sync.setToggleState(on, dontSendNotification);
        r->sync.setEnabled(!all);
        r->sync.setTooltip(errors.contains(r->id) ? String::fromUTF8(errors[r->id].get<std::string>().c_str()) : String());
        r->sync.setColour(ToggleButton::textColourId, errors.contains(r->id) ? colours::hot : colours::text);
    }
}

void DevicesView::resized() {
    auto top = getLocalBounds().reduced(8).removeFromTop(28);
    syncAll_.setBounds(top.removeFromLeft(110));
    clockRate_.setBounds(top.removeFromLeft(120));
    auto_.setBounds(top.removeFromRight(80));
    auto body = getLocalBounds().reduced(8).withTrimmedTop(34);
    if (log_.isVisible()) {
        log_.setBounds(body.removeFromBottom(std::min(160, body.getHeight() / 3)));
        logTitle_.setBounds(body.removeFromBottom(20));
        body.removeFromBottom(4);
    }
    viewport_.setBounds(body);
    const int width = viewport_.getMaximumVisibleWidth();
    int y = 0;
    for (auto& r : rows_) {
        r->setBounds(0, y, width, 34);
        y += 34;
    }
    content_.setSize(width, std::max(1, y));
}

void DevicesView::paint(Graphics& g) {
    g.fillAll(colours::background);
    if (rows_.empty()) {
        g.setColour(colours::dim);
        g.drawText(TRANS("No devices"), getLocalBounds(), Justification::centred);
    }
}

// ---------------------------------------------------------------- PluginsView

struct PluginsView::Rows : ListBoxModel {
    PluginsView& owner;
    explicit Rows(PluginsView& o) : owner(o) {}
    int getNumRows() override { return static_cast<int>(owner.found_.size() + owner.problems_.size()); }
    void paintListBoxItem(int row, Graphics& g, int w, int h, bool selected) override {
        if (selected) g.fillAll(colours::raised);
        const auto r = static_cast<size_t>(row);
        if (r < owner.found_.size()) {
            const auto& p = owner.found_[r];
            g.setColour(colours::text);
            g.drawText(String::fromUTF8((p.name + "   " + p.vendor).c_str()), 8, 0, w - 140, h, Justification::centredLeft);
            g.setColour(colours::dim);
            g.drawText(hosts::toString(p.format), w - 130, 0, 120, h, Justification::centredRight);
        } else if (r - owner.found_.size() < owner.problems_.size()) {
            g.setColour(colours::hot);
            g.drawText(String::fromUTF8(owner.problems_[r - owner.found_.size()].c_str()), 8, 0, w - 16, h, Justification::centredLeft);
        }
    }
    void listBoxItemDoubleClicked(int row, const MouseEvent&) override {
        if (static_cast<size_t>(row) < owner.found_.size()) owner.model_.addPlugin(owner.found_[static_cast<size_t>(row)]);
    }
};

PluginsView::PluginsView(Model& model, std::string scanTool) : model_(model), tool_(std::move(scanTool)) {
    rows_ = std::make_unique<Rows>(*this);
    list_.setModel(rows_.get());
    list_.setRowHeight(26);
    scan_.onClick = [this] { scan(); };
    status_.setColour(Label::textColourId, colours::dim);
    addAndMakeVisible(scan_);
    addAndMakeVisible(status_);
    addAndMakeVisible(list_);
}

PluginsView::~PluginsView() {
    if (scanner_) scanner_->stopThread(30000);
}

void PluginsView::scan() {
    if (scanner_ && scanner_->isThreadRunning()) return;
    // Without the scanner there's nothing to scan with: said once, not once per plugin.
    if (!File(String::fromUTF8(tool_.c_str())).existsAsFile()) {
        status_.setText(TRANS("Scanner missing: %1")
                            .replace("%1", File(String::fromUTF8(tool_.c_str())).getFileName()),
                        dontSendNotification);
        status_.setColour(Label::textColourId, colours::hot);
        return;
    }
    status_.setColour(Label::textColourId, colours::dim);
    scan_.setEnabled(false);
    status_.setText(TRANS("Scanning..."), dontSendNotification);
    scanDone_ = false;
    struct Scanner : Thread {
        PluginsView& v;
        explicit Scanner(PluginsView& owner) : Thread("plugin scan"), v(owner) {}
        void run() override {
            for (auto format : {hosts::Format::Clap, hosts::Format::Vst3, hosts::Format::Lv2})
                for (const auto& folder : hosts::standardFolders(format))
                    for (const auto& path : hosts::findPlugins(format, folder)) {
                        if (threadShouldExit()) return;
                        std::string error;
                        std::vector<hosts::PluginInfo> found;
                        try {
                            found = hosts::scanOutOfProcess(format, path, v.tool_, error);
                        } catch (const std::exception& e) {  // (whatever happens, one plugin's trouble is its own)
                            error = e.what();
                        }
                        std::lock_guard<std::mutex> lock(v.mutex_);
                        for (auto& p : found) v.incoming_.push_back(std::move(p));
                        if (!error.empty() && found.empty()) v.incomingProblems_.push_back(path + ": " + error);
                    }
            v.scanDone_ = true;
        }
    };
    found_.clear();  // (each scan's list is its own: what it finds now)
    problems_.clear();
    list_.updateContent();
    scanner_ = std::make_unique<Scanner>(*this);
    scanner_->startThread();
    startTimer(200);
}

void PluginsView::timerCallback() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& p : incoming_) {
            model_.addPlugin(p);  // (straight into the Sections list)
            found_.push_back(std::move(p));
        }
        for (auto& p : incomingProblems_) problems_.push_back(std::move(p));
        incoming_.clear();
        incomingProblems_.clear();
    }
    list_.updateContent();
    if (scanDone_) {
        stopTimer();
        scan_.setEnabled(true);
        // A whole scan: what wasn't found again in the folders scanned is taken off the list.
        std::vector<std::string> folders;
        for (auto format : {hosts::Format::Clap, hosts::Format::Vst3, hosts::Format::Lv2})
            for (const auto& folder : hosts::standardFolders(format)) folders.push_back(folder);
        const size_t gone = model_.finishScan(found_, folders);
        String text = (problems_.empty() ? TRANS("%1 plugins found")
                                         : TRANS("%1 plugins found, %2 failed"))
                          .replace("%1", String(static_cast<int>(found_.size())))
                          .replace("%2", String(static_cast<int>(problems_.size())));
        if (gone) text << " " << TRANS("%1 plugins removed").replace("%1", String(static_cast<int>(gone)));
        status_.setText(text, dontSendNotification);
    }
}

void PluginsView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto top = b.removeFromTop(32);
    scan_.setBounds(top.removeFromLeft(160));
    status_.setBounds(top.withTrimmedLeft(10));
    list_.setBounds(b.withTrimmedTop(6));
}

void PluginsView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- MidiView

struct MidiView::Row : Component {
    Label text;
    TextButton remove{TRANS("Remove")};
    bool lit = false;  // its control moved just now
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        remove.setBounds(b.removeFromRight(90));
        text.setBounds(b);
    }
    void paint(Graphics& g) override {
        if (lit) g.fillAll(colours::good.withAlpha(0.25f));
    }
};

namespace {
const char* const kMidiActions[] = {"fader", "pan", "mute", "bypass", "param", "pad", "solo", "record", "send", "scene", "tape", "tapeNext"};
enum { kFader, kPan, kMute, kBypass, kParam, kPad, kSolo, kRecord, kSend, kScene, kTapePlay, kTapeNext };
bool midiOnTape(int a) { return a == kTapePlay || a == kTapeNext; }
// What a MIDI action works on: a strip, a Pads or a Tape source (a scene isn't a node).
bool midiFits(int a, const Json& n) {
    const bool source = n["kind"] == "source";
    if (a == kPad) return source && n.value("device", "") == "pads";
    if (midiOnTape(a)) return source && n.value("device", "") == "tape";
    if (a == kSend) return n["kind"] == "channel" || n["kind"] == "bus";
    return !source && !(a == kSolo && n["kind"] == "output");
}

String midiSourceText(const Json& s) {
    return (s.value("kind", "cc") == "note" ? TRANS("Note") : String("CC")) + " " + String(s.value("number", 0)) +
           (s.value("channel", 0) ? ", " + TRANS("channel %1").replace("%1", String(s.value("channel", 0))) : String()) +
           (s.contains("device") ? "  (" + str(s, "device") + ")" : String());
}
}  // namespace

MidiView::MidiView(Model& model) : model_(model) {
    action_.addItemList({TRANS("Fader"), TRANS("Pan"), TRANS("Mute"), TRANS("Plugin in/out"), TRANS("Parameter"), TRANS("Pad"), TRANS("Solo"), TRANS("Record"),
                         TRANS("Mix level"), TRANS("Scene"), TRANS("Tape: play, pause"), TRANS("Tape: next")}, 1);
    action_.setSelectedId(1, dontSendNotification);
    node_.setTextWhenNothingSelected(TRANS("Strip..."));
    slot_.setTextWhenNothingSelected(TRANS("Plugin..."));
    param_.setTextWhenNothingSelected(TRANS("Parameter..."));
    node_.onChange = [this] { fillSlots(); };
    action_.onChange = [this] { fillTargets(); };  // (a pad's list is the Pads sources)
    slot_.onChange = [this] { fillSlots(); };
    learn_.onClick = [this] {
        if (learning_) return cancelLearn();  // (Learn again: cancelled)
        const int n = node_.getSelectedItemIndex(), a = std::max(0, action_.getSelectedItemIndex());
        if (n < 0)
            return model_.report((a == kPad ? TRANS("choose a Pads source") : midiOnTape(a) ? TRANS("choose a Tape source") : a == kScene ? TRANS("choose a scene") : TRANS("choose a strip")).toStdString());
        Json target = {{"action", kMidiActions[a]}};
        if (a == kScene) target["scene"] = sceneNames_[static_cast<size_t>(n)];
        else target["node"] = nodeIds_[static_cast<size_t>(n)];
        if (a == kBypass || a == kParam) target["slot"] = std::max(0, slot_.getSelectedItemIndex());
        if (a == kParam || a == kPad || a == kSend) {
            if (param_.getSelectedItemIndex() < 0)
                return model_.report((a == kPad ? TRANS("choose a pad") : a == kSend ? TRANS("choose a mix") : TRANS("choose a parameter")).toStdString());
            target["param"] = paramIds_[static_cast<size_t>(param_.getSelectedItemIndex())];
        }
        model_.run(Json{{"cmd", "midiLearn"}, {"target", target}});
        grabKeyboardFocus();  // (so Esc cancels)
        refresh();
    };
    clear_.onClick = [this] { clearAll(); };
    map_.setTooltip(ownkeys::text(ownkeys::Map));
    map_.onClick = [this] {
        if (onMap) onMap();
    };
    refreshInputs_.onClick = [this] {
        if (reopenInputs) reopenInputs();
        inputsShape_.clear();
        refresh();
    };
    setWantsKeyboardFocus(true);
    status_.setColour(Label::textColourId, colours::dim);
    last_.setColour(Label::textColourId, colours::dim);
    last_.setJustificationType(Justification::centredRight);
    for (Component* c : std::initializer_list<Component*>{&node_, &action_, &slot_, &param_, &learn_, &clear_, &refreshInputs_, &map_, &status_, &last_})
        addAndMakeVisible(c);
    model_.addChangeListener(this);
    fillTargets();
    refresh();
    startTimer(100);
}

MidiView::~MidiView() { model_.removeChangeListener(this); }

bool MidiView::rowLit(size_t i) const { return i < rows_.size() && rows_[i]->lit; }

bool MidiView::keyPressed(const KeyPress& key) {
    if (key == KeyPress::escapeKey && learning_) {
        cancelLearn();
        return true;
    }
    return false;
}

void MidiView::cancelLearn() {
    model_.run(Json{{"cmd", "midiCancelLearn"}});
    learning_ = false;
    learn_.setButtonText(TRANS("Learn"));
}

void MidiView::clearAll(bool ask) {
    if (!ask) {
        model_.run(Json{{"cmd", "midiClear"}});
        learning_ = false;
        refresh();
        return;
    }
    ui::ask(this, TRANS("Clear all mappings?"), TRANS("Clear all"), [self = SafePointer<MidiView>(this)] {
        if (self) self->clearAll(false);
    });
}

void MidiView::fillTargets() {
    const int was = node_.getSelectedItemIndex();
    const int a = std::max(0, action_.getSelectedItemIndex());
    const auto before = nodeIds_;
    const auto scenesBefore = sceneNames_;
    node_.clear(dontSendNotification);
    nodeIds_.clear();
    sceneNames_.clear();
    if (a == kScene) {
        for (const Json& s : model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array())) {
            sceneNames_.push_back(s);
            node_.addItem(String::fromUTF8(sceneNames_.back().c_str()), static_cast<int>(sceneNames_.size()));
        }
    } else {
        for (const Json& n : model_.graph()["nodes"])
            if (midiFits(a, n)) {
                nodeIds_.push_back(n["id"]);
                node_.addItem(str(n, "name"), static_cast<int>(nodeIds_.size()));
            }
    }
    node_.setTextWhenNothingSelected(a == kPad ? TRANS("Pads...") : midiOnTape(a) ? TRANS("Tape...") : a == kScene ? TRANS("Scene...") : TRANS("Strip..."));
    if (was >= 0 && nodeIds_ == before && sceneNames_ == scenesBefore && was < node_.getNumItems()) node_.setSelectedItemIndex(was, dontSendNotification);
    else if ((a == kPad || midiOnTape(a)) && nodeIds_.size() == 1) node_.setSelectedItemIndex(0, dontSendNotification);
    fillSlots();
}

void MidiView::fillSlots() {
    const int a = action_.getSelectedItemIndex();
    const bool needsSlot = a == kBypass || a == kParam, needsParam = a == kParam || a == kPad || a == kSend;
    slot_.setVisible(needsSlot);
    param_.setVisible(needsParam);
    const int n = node_.getSelectedItemIndex(), wasSlot = slot_.getSelectedItemIndex(), wasParam = param_.getSelectedItemIndex();
    slot_.clear(dontSendNotification);
    param_.clear(dontSendNotification);
    paramIds_.clear();
    if (a == kPad) {
        param_.setTextWhenNothingSelected(TRANS("Pad..."));
        for (uint32_t p = 0; p < 64; ++p) {
            paramIds_.push_back(p);
            param_.addItem(TRANS("Pad %1").replace("%1", String(p + 1)), static_cast<int>(p + 1));
        }
        if (wasParam >= 0 && wasParam < 64) param_.setSelectedItemIndex(wasParam, dontSendNotification);
        return;
    }
    if (a == kSend) {  // (the mixes it can go to)
        param_.setTextWhenNothingSelected(TRANS("Mix..."));
        for (const char* kind : {"bus", "output"})
            for (const Json& m : model_.nodes(kind))
                if (n < 0 || m["id"].get<uint32_t>() != nodeIds_[static_cast<size_t>(n)]) {
                    paramIds_.push_back(m["id"]);
                    param_.addItem(str(m, "name"), static_cast<int>(paramIds_.size()));
                }
        if (wasParam >= 0 && wasParam < param_.getNumItems()) param_.setSelectedItemIndex(wasParam, dontSendNotification);
        return;
    }
    param_.setTextWhenNothingSelected(TRANS("Parameter..."));
    if (n < 0 || a == kScene) return;
    const Json slots = model_.stack(nodeIds_[static_cast<size_t>(n)]).value("slots", Json::array());
    int item = 1;
    for (const Json& s : slots) slot_.addItem(str(s, "name"), item++);
    if (wasSlot >= 0 && wasSlot < static_cast<int>(slots.size())) slot_.setSelectedItemIndex(wasSlot, dontSendNotification);
    const int s = slot_.getSelectedItemIndex();
    if (s >= 0)
        for (const Json& p : slots[static_cast<size_t>(s)]["params"])
            if (!p.value("readOnly", false)) {
                paramIds_.push_back(p["id"]);
                param_.addItem(str(p, "name"), static_cast<int>(paramIds_.size()));
            }
}

void MidiView::fillInputs() {
    // One switch per input on this PC (on: Faider listens to it).
    std::vector<Input> list;
    if (inputs) list = inputs();
    std::string shape;
    for (const auto& i : list) shape += i.name + (i.on ? "+" : "-") + (i.open ? "o" : "") + "\n";
    if (shape == inputsShape_) return;
    inputsShape_ = shape;
    inputButtons_.clear();
    for (const auto& i : list) {
        auto b = std::make_unique<ToggleButton>(String::fromUTF8(i.name.c_str()));
        b->setToggleState(i.on, dontSendNotification);
        if (i.on && !i.open) {
            b->setColour(ToggleButton::textColourId, colours::hot);
            b->setTooltip(TRANS("In use"));
        }
        b->onClick = [this, name = i.name, raw = b.get()] {
            if (setInput) setInput(name, raw->getToggleState());
            // (read again after this click: the list is rebuilt, this button with it)
            MessageManager::callAsync([self = SafePointer<MidiView>(this)] {
                if (!self) return;
                self->inputsShape_.clear();
                self->refresh();
            });
        };
        addAndMakeVisible(*b);
        inputButtons_.push_back(std::move(b));
    }
    resized();
}

void MidiView::refresh() {
    const Json reply = model_.controller().handle(Json{{"cmd", "midiMappings"}});
    learning_ = reply.value("learning", false);
    learn_.setButtonText(learning_ ? TRANS("Cancel") : TRANS("Learn"));
    learn_.setColour(TextButton::buttonColourId, learning_ ? colours::accent : getLookAndFeel().findColour(TextButton::buttonColourId));
    fillInputs();
    if (inputs) {
        status_.setText(inputButtons_.empty() ? TRANS("No MIDI inputs") : TRANS("Inputs:"), dontSendNotification);
    } else {
        const Json devices = model_.controller().handle(Json{{"cmd", "midiDevices"}}).value("devices", Json::array());
        status_.setText(devices.empty() ? TRANS("No MIDI inputs")
                                        : TRANS("Inputs:") + " " + String::fromUTF8(devices.dump().c_str()).removeCharacters("[]\""),
                        dontSendNotification);
    }
    last_.setText(learning_ ? TRANS("Move a control")
                  : reply.contains("last")
                      ? TRANS("Last:") + " " + midiSourceText(reply["last"]) + " = " + String(reply["last"].value("value", 0))
                      : String(),
                  dontSendNotification);
    const Json list = reply.value("mappings", Json::array());
    Json shape = Json::array();
    for (const Json& m : list) shape.push_back({m.value("source", Json::object()), m.value("target", Json::object())});
    clear_.setEnabled(!list.empty());
    if (shape.dump() != shape_) {
        shape_ = shape.dump();
        rows_.clear();
        for (size_t i = 0; i < list.size(); ++i) {
            const Json& m = list[i];
            auto row = std::make_unique<Row>();
            const Json t = m.value("target", Json::object());
            const auto which = std::find(std::begin(kMidiActions), std::end(kMidiActions), t.value("action", std::string()));
            String target = action_.getItemText(static_cast<int>(which - std::begin(kMidiActions))) + ": " + str(t, "scene");
            if (auto n = model_.node(t.value("node", 0u))) target += str(*n, "name");
            if (t.contains("slot")) target += ", " + TRANS("plugin %1").replace("%1", String(t.value("slot", 0) + 1));
            if (t.value("action", std::string()) == "pad") target += ", " + TRANS("Pad %1").replace("%1", String(t.value("param", 0) + 1));
            else if (t.value("action", std::string()) == "send") {
                if (auto mix = model_.node(t.value("param", 0u))) target += ", " + str(*mix, "name");
            } else if (t.contains("param")) target += ", " + TRANS("parameter %1").replace("%1", String(t["param"].get<int>()));
            row->text.setText(midiSourceText(m["source"]) + "  ->  " + target, dontSendNotification);
            row->remove.onClick = [this, i] {
                model_.run(Json{{"cmd", "midiUnmap"}, {"index", i}});
                MessageManager::callAsync([self = SafePointer<MidiView>(this)] { if (self) self->refresh(); });  // (this row is rebuilt)
            };
            row->addAndMakeVisible(row->text);
            row->addAndMakeVisible(row->remove);
            addAndMakeVisible(*row);
            rows_.push_back(std::move(row));
        }
        resized();
    }
    for (size_t i = 0; i < rows_.size() && i < list.size(); ++i) {
        const bool lit = list[i].value("moved", false);
        if (lit != rows_[i]->lit) {
            rows_[i]->lit = lit;
            rows_[i]->repaint();
        }
    }
}

void MidiView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto top = b.removeFromTop(30);
    learn_.setBounds(top.removeFromRight(170));
    const int w = top.getWidth() / 4;
    node_.setBounds(top.removeFromLeft(w).reduced(2, 0));
    action_.setBounds(top.removeFromLeft(w).reduced(2, 0));
    slot_.setBounds(top.removeFromLeft(w).reduced(2, 0));
    param_.setBounds(top.reduced(2, 0));
    b.removeFromTop(6);
    auto inputsRow = b.removeFromTop(28);
    refreshInputs_.setBounds(inputsRow.removeFromRight(110));
    status_.setBounds(inputsRow.removeFromLeft(70));
    for (auto& t : inputButtons_) t->setBounds(inputsRow.removeFromLeft(std::min(220, inputsRow.getWidth())));
    auto lastRow = b.removeFromTop(28);
    clear_.setBounds(lastRow.removeFromRight(110));
    lastRow.removeFromRight(6);
    map_.setBounds(lastRow.removeFromRight(110));
    last_.setBounds(lastRow.withTrimmedRight(8));
    for (auto& r : rows_) r->setBounds(b.removeFromTop(32));
}

void MidiView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- PadsView / TapeView

namespace {
// A player's title: its source's name.
void titleOf(Model& model, uint32_t node, Label& title) {
    const auto n = model.node(node);
    title.setText(n ? str(*n, "name") : String(), dontSendNotification);
    title.setFont(Font(FontOptions(18.0f, Font::bold)));
}
}  // namespace

PadsView::PadsView(Model& model, uint32_t source) : model_(model), node_(source) {
    titleOf(model_, node_, title_);
    addAndMakeVisible(title_);
    for (int b = 0; b < 4; ++b) {
        banks_[static_cast<size_t>(b)] = std::make_unique<TextButton>(String::charToString(static_cast<juce_wchar>('A' + b)));
        banks_[static_cast<size_t>(b)]->setClickingTogglesState(false);
        banks_[static_cast<size_t>(b)]->onClick = [this, b] { setBank(b); };
        addAndMakeVisible(*banks_[static_cast<size_t>(b)]);
    }
    for (int i = 0; i < 16; ++i) {
        auto& p = pads_[static_cast<size_t>(i)];
        p = std::make_unique<TextButton>();
        p->setTriggeredOnMouseDown(true);
        p->onClick = [this, i] {
            const uint32_t pad = static_cast<uint32_t>(bank_ * 16 + i);
            selectPad(pad);
            if (ModifierKeys::getCurrentModifiers().isPopupMenu()) {
                PopupMenu menu;
                menu.addItem(1, TRANS("Load a file..."));
                menu.addItem(2, TRANS("Stop"));
                menu.showMenuAsync(PopupMenu::Options().withTargetComponent(pads_[static_cast<size_t>(i)].get()),
                                   [self = SafePointer<PadsView>(this), pad](int r) {
                    if (!self) return;  // (closed while the menu was up)
                    if (r == 2) self->model_.run(Json{{"cmd", "padStop"}, {"node", self->node()}, {"pad", pad}});
                    if (r != 1) return;
                    self->chooser_ = std::make_unique<FileChooser>(TRANS("Pad %1 sound").replace("%1", String(pad + 1)), File(), "*.wav;*.mp3;*.m4a;*.flac;*.aac;*.wma;*.ogg");
                    self->chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [self, pad](const FileChooser& fc) {
                        if (!self) return;
                        if (fc.getResult() != File())
                            self->model_.run(Json{{"cmd", "padLoad"}, {"node", self->node()}, {"pad", pad}, {"path", fc.getResult().getFullPathName().toStdString()}});
                        self->refresh();
                        self->selectPad(pad);
                    });
                });
                return;
            }
            model_.run(Json{{"cmd", "padTrigger"}, {"node", node()}, {"pad", pad}});
        };
        p->addMouseListener(this, false);
        addAndMakeVisible(*p);
    }

    // The editor.
    editTitle_.setFont(FontOptions(15.0f, Font::bold));
    const std::pair<Label*, String> labels[] = {{&modeLabel_, TRANS("Mode")},  {&chokeLabel_, TRANS("Choke")},       {&levelLabel_, TRANS("Level")},
                                                {&startLabel_, TRANS("Start")}, {&endLabel_, TRANS("End")},           {&fadeInLabel_, TRANS("Fade in")},
                                                {&fadeOutLabel_, TRANS("Fade out")}};
    for (const auto& [label, text] : labels) {
        label->setText(text, dontSendNotification);
        addAndMakeVisible(label);
    }
    mode_.addItemList({TRANS("One-shot"), TRANS("Hold"), TRANS("Loop")}, 1);
    choke_.addItem(TRANS("Off"), 1);
    for (int g = 1; g <= 8; ++g) choke_.addItem(String(g), g + 1);
    for (ComboBox* box : {&mode_, &choke_}) {
        box->onChange = [this] { sendOptions(); };
        addAndMakeVisible(box);
    }
    level_.setRange(-60.0, 12.0, 0.1);
    level_.setTextValueSuffix(" dB");
    for (Slider* s : {&start_, &end_}) s->setTextValueSuffix(" s");
    for (Slider* s : {&fadeIn_, &fadeOut_}) {
        s->setRange(0.0, 5.0, 0.01);
        s->setTextValueSuffix(" s");
    }
    for (Slider* s : {&level_, &start_, &end_, &fadeIn_, &fadeOut_}) {
        s->setSliderStyle(Slider::LinearHorizontal);
        s->setTextBoxStyle(Slider::TextBoxRight, false, 64, 20);
        s->onValueChange = [this] { sendOptions(); };
        addAndMakeVisible(s);
    }
    hotkey_.onClick = [this] {
        capturing_ = true;
        hotkey_.setButtonText(TRANS("Press keys..."));
        keyStatus_.setText({}, dontSendNotification);
        grabKeyboardFocus();
    };
    keyStatus_.setColour(Label::textColourId, colours::dim);
    fromReplay_.setButtonText(TRANS("From replay"));
    fromReplay_.onClick = [this] {
        if (selected_ < 0) return;
        const auto pad = static_cast<uint32_t>(selected_);
        const std::string error = model_.run(Json{{"cmd", "replayToPad"}, {"node", node()}, {"pad", pad}});
        keyStatus_.setText(String::fromUTF8(error.c_str()), dontSendNotification);
        refresh();
        if (error.empty()) selectPad(pad);
    };
    for (Component* c : std::initializer_list<Component*>{&editTitle_, &hotkey_, &keyStatus_, &fromReplay_}) addAndMakeVisible(c);
    setWantsKeyboardFocus(true);

    model_.addChangeListener(this);
    setBank(0);
    selectPad(0);
    startTimer(1000);
}

PadsView::~PadsView() { model_.removeChangeListener(this); }

void PadsView::setBank(int bank) {
    bank_ = bank;
    for (int b = 0; b < 4; ++b) banks_[static_cast<size_t>(b)]->setColour(TextButton::buttonColourId, b == bank ? colours::accent.darker(0.4f) : colours::raised);
    refresh();
}

void PadsView::selectPad(uint32_t pad) {
    if (pad >= 64) return;
    selected_ = static_cast<int>(pad);
    capturing_ = false;
    Json info;
    if (model_.node(node_))
        for (const Json& p : model_.controller().handle(Json{{"cmd", "pads"}, {"node", node()}}).value("pads", Json::array()))
            if (p["pad"] == pad) info = p;
    String title = TRANS("Pad %1").replace("%1", String(pad + 1));
    if (!info.is_null()) title << "   " << File(String::fromUTF8(info["path"].get<std::string>().c_str())).getFileNameWithoutExtension();
    editTitle_.setText(title, dontSendNotification);
    const Json o = info.is_null() ? Json::object() : info["options"];
    const double length = info.is_null() ? 0.0 : info.value("seconds", 0.0);
    const std::string mode = o.value("mode", "oneShot");
    mode_.setSelectedId(mode == "hold" ? 2 : mode == "loop" ? 3 : 1, dontSendNotification);
    choke_.setSelectedId(o.value("choke", 0) + 1, dontSendNotification);
    level_.setValue(o.value("db", 0.0), dontSendNotification);
    for (Slider* s : {&start_, &end_}) s->setRange(0.0, std::max(0.01, length), 0.01);
    start_.setValue(o.value("start", 0.0), dontSendNotification);
    const double end = o.value("end", 0.0);
    end_.setValue(end > 0.0 ? end : length, dontSendNotification);
    fadeIn_.setValue(o.value("fadeIn", 0.0), dontSendNotification);
    fadeOut_.setValue(o.value("fadeOut", 0.0), dontSendNotification);
    for (Component* c : std::initializer_list<Component*>{&mode_, &choke_, &level_, &start_, &end_, &fadeIn_, &fadeOut_, &hotkey_})
        c->setEnabled(!info.is_null());
    keyStatus_.setText({}, dontSendNotification);
    fromReplay_.setEnabled(model_.controller().handle(Json{{"cmd", "replay"}}).value("armed", false));
    showHotkey();
}

void PadsView::sendOptions() {
    if (selected_ < 0) return;
    const char* modes[] = {"oneShot", "hold", "loop"};
    const double length = end_.getMaximum();
    model_.run(Json{{"cmd", "padOptions"}, {"node", node()}, {"pad", selected_}, {"mode", modes[std::clamp(mode_.getSelectedId() - 1, 0, 2)]},
                    {"choke", std::max(0, choke_.getSelectedId() - 1)}, {"db", level_.getValue()}, {"start", start_.getValue()},
                    {"end", end_.getValue() >= length ? 0.0 : end_.getValue()}, {"fadeIn", fadeIn_.getValue()}, {"fadeOut", fadeOut_.getValue()}});
}

void PadsView::showHotkey() {
    String key;
    for (const Json& h : model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array()))
        if (h.value("action", "") == "pad" && h.value("node", 0u) == node_ && h.value("pad", -1) == selected_) key = String::fromUTF8(h.value("key", "").c_str());
    hotkey_.setButtonText(key.isEmpty() ? TRANS("Hotkey") : key);
}

bool PadsView::keyPressed(const KeyPress& key) {
    if (!capturing_) return false;
    if (key == KeyPress::escapeKey) {
        capturing_ = false;
        showHotkey();
        return true;
    }
    if (!GlobalHotkeys::usable(key)) {
        keyStatus_.setText(TRANS("Needs Ctrl, Alt or an F key"), dontSendNotification);
        return true;
    }
    // This pad's hotkey changed, or a new one.
    const Json h = {{"key", key.getTextDescription().toStdString()}, {"action", "pad"}, {"node", node_}, {"pad", selected_}};
    const Json list = model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
    std::optional<size_t> index;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].value("action", "") == "pad" && list[i].value("node", 0u) == node_ && list[i].value("pad", -1) == selected_) index = i;
    const std::string error = index ? model_.run(Json{{"cmd", "hotkeySet"}, {"index", *index}, {"hotkey", h}})
                                    : model_.run(Json{{"cmd", "hotkeyAdd"}, {"hotkey", h}});
    keyStatus_.setText(String::fromUTF8(error.c_str()), dontSendNotification);
    capturing_ = false;
    showHotkey();
    return true;
}

void PadsView::mouseUp(const MouseEvent& e) {
    for (int i = 0; i < 16; ++i)
        if (e.eventComponent == pads_[static_cast<size_t>(i)].get())
            model_.run(Json{{"cmd", "padRelease"}, {"node", node()}, {"pad", bank_ * 16 + i}});
}

void PadsView::refresh() {
    std::map<uint32_t, std::string> names;
    if (model_.node(node_))
        for (const Json& p : model_.controller().handle(Json{{"cmd", "pads"}, {"node", node()}}).value("pads", Json::array()))
            names[p["pad"].get<uint32_t>()] = File(String::fromUTF8(p["path"].get<std::string>().c_str())).getFileNameWithoutExtension().toStdString();
    for (int i = 0; i < 16; ++i) {
        const uint32_t pad = static_cast<uint32_t>(bank_ * 16 + i);
        auto it = names.find(pad);
        pads_[static_cast<size_t>(i)]->setButtonText(String(pad + 1) + (it != names.end() ? "\n" + String::fromUTF8(it->second.c_str()) : String()));
        pads_[static_cast<size_t>(i)]->setColour(TextButton::buttonColourId, it != names.end() ? colours::raised.brighter(0.2f) : colours::panel);
        pads_[static_cast<size_t>(i)]->setEnabled(model_.node(node_).has_value());
    }
}

void PadsView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto top = b.removeFromTop(30);
    for (int i = 3; i >= 0; --i) banks_[static_cast<size_t>(i)]->setBounds(top.removeFromRight(40).reduced(2, 0));
    title_.setBounds(top);
    b.removeFromTop(8);
    auto edit = b.removeFromRight(300);
    b.removeFromRight(12);
    const int size = std::min(b.getWidth(), b.getHeight()) / 4;
    for (int i = 0; i < 16; ++i)
        pads_[static_cast<size_t>(i)]->setBounds(b.getX() + (i % 4) * size, b.getY() + (i / 4) * size, size - 6, size - 6);
    editTitle_.setBounds(edit.removeFromTop(28));
    edit.removeFromTop(6);
    const std::pair<Label*, Component*> rows[] = {{&modeLabel_, &mode_},    {&chokeLabel_, &choke_},     {&levelLabel_, &level_},
                                                  {&startLabel_, &start_},  {&endLabel_, &end_},         {&fadeInLabel_, &fadeIn_},
                                                  {&fadeOutLabel_, &fadeOut_}};
    for (const auto& [label, control] : rows) {
        auto row = edit.removeFromTop(32);
        label->setBounds(row.removeFromLeft(80));
        control->setBounds(row.reduced(0, 3));
    }
    edit.removeFromTop(8);
    auto keys = edit.removeFromTop(28);
    hotkey_.setBounds(keys.removeFromLeft(140));
    keys.removeFromLeft(8);
    fromReplay_.setBounds(keys.removeFromLeft(140));
    keyStatus_.setBounds(edit.removeFromTop(24));
}
void PadsView::paint(Graphics& g) { g.fillAll(colours::background); }

namespace {
// The deck's own colours: brushed metal, a smoked window, the cassette, its paper.
const Colour kMetalTop{0xff3b3e44}, kMetalBottom{0xff222428}, kShell{0xff2a2725}, kPaper{0xffefe7d3}, kRule{0xffd2c4a0},
    kInk{0xff24252b}, kTape{0xff3d2b20}, kHub{0xffdcd9d2}, kKey{0xffc9cdd3}, kRed{0xffb4463e};

// The transport's keys: piano keys in a slot, each with its symbol and name, sunk while held down
// or while it holds (its toggle state: play while playing, pause while paused).
struct DeckKeys : LookAndFeel_V4 {
    static Rectangle<float> face(Button& b, bool sunk) {
        return b.getLocalBounds().toFloat().reduced(4.0f).withTrimmedTop(sunk ? 4.0f : 0.0f).withTrimmedBottom(sunk ? 0.0f : 4.0f);
    }
    void drawButtonBackground(Graphics& g, Button& b, const Colour&, bool over, bool down) override {
        const bool sunk = down || b.getToggleState();
        const auto slot = b.getLocalBounds().toFloat().reduced(1.0f);
        g.setColour(Colours::black.withAlpha(0.65f));
        g.fillRoundedRectangle(slot, 4.0f);
        const auto key = face(b, sunk);
        Colour top = b.getComponentID() == "clear" ? kRed : kKey;
        if (!b.isEnabled()) top = top.withMultipliedSaturation(0.3f).darker(0.5f);
        else if (over && !sunk) top = top.brighter(0.08f);
        if (!sunk) {  // (its front edge, while it's up)
            g.setColour(top.darker(0.7f));
            g.fillRoundedRectangle(key.translated(0.0f, 4.0f), 3.0f);
        }
        g.setGradientFill(ColourGradient(top.brighter(0.18f), 0.0f, key.getY(), top.darker(0.22f), 0.0f, key.getBottom(), false));
        g.fillRoundedRectangle(key, 3.0f);
        g.setColour(Colours::white.withAlpha(sunk ? 0.12f : 0.4f));
        g.drawHorizontalLine(roundToInt(key.getY()) + 1, key.getX() + 3.0f, key.getRight() - 3.0f);
    }
    void drawButtonText(Graphics& g, TextButton& b, bool, bool down) override {
        auto r = face(b, down || b.getToggleState()).reduced(4.0f, 3.0f);
        const String id = b.getComponentID();
        Colour ink = id == "clear" ? Colour(0xfff6ebe9) : kInk;
        if (!b.isEnabled()) ink = ink.withAlpha(0.35f);
        g.setColour(ink);
        auto name = r.removeFromBottom(13.0f);
        g.setFont(FontOptions(10.0f, Font::bold));
        g.drawFittedText(b.getTitle().toUpperCase(), name.toNearestInt(), Justification::centred, 1);
        const auto c = r.getCentre();
        const float u = std::min(r.getWidth(), r.getHeight()) * 0.2f;
        Path p;
        auto triangle = [&](float x) { p.addTriangle(x - u * 0.6f, c.y - u, x - u * 0.6f, c.y + u, x + u * 0.9f, c.y); };
        if (id == "play") {
            triangle(c.x);
        } else if (id == "pause") {
            p.addRectangle(c.x - u * 0.8f, c.y - u, u * 0.55f, u * 2.0f);
            p.addRectangle(c.x + u * 0.25f, c.y - u, u * 0.55f, u * 2.0f);
        } else if (id == "next") {
            triangle(c.x - u * 0.9f);
            triangle(c.x + u * 0.4f);
            p.addRectangle(c.x + u * 1.35f, c.y - u, u * 0.35f, u * 2.0f);
        } else if (id == "eject") {
            p.addTriangle(c.x - u * 1.1f, c.y + u * 0.15f, c.x + u * 1.1f, c.y + u * 0.15f, c.x, c.y - u * 1.0f);
            p.addRectangle(c.x - u * 1.1f, c.y + u * 0.5f, u * 2.2f, u * 0.45f);
        } else {
            Path cross;
            cross.startNewSubPath(c.x - u * 0.8f, c.y - u * 0.8f);
            cross.lineTo(c.x + u * 0.8f, c.y + u * 0.8f);
            cross.startNewSubPath(c.x + u * 0.8f, c.y - u * 0.8f);
            cross.lineTo(c.x - u * 0.8f, c.y + u * 0.8f);
            PathStrokeType(u * 0.42f, PathStrokeType::mitered, PathStrokeType::square).createStrokedPath(p, cross);
        }
        g.fillPath(p);
    }
};

void screw(Graphics& g, float x, float y, float r) {
    g.setGradientFill(ColourGradient(Colour(0xffa9aeb5), x - r, y - r, Colour(0xff55595f), x + r, y + r, false));
    g.fillEllipse(x - r, y - r, r * 2.0f, r * 2.0f);
    g.setColour(Colour(0xff2e3034));
    g.drawLine(x - r * 0.7f, y + r * 0.3f, x + r * 0.7f, y - r * 0.3f, std::max(1.0f, r * 0.3f));
}
}  // namespace

// A line of the playlist.
struct TapeView::Item : Component {
    TapeView& tape;
    size_t place;
    String text;
    bool now = false;
    Item(TapeView& t, size_t i) : tape(t), place(i) {}
    void paint(Graphics& g) override {
        if (isMouseOver()) g.fillAll(kInk.withAlpha(0.07f));
        g.setColour(now ? kRed : kInk);
        g.setFont(FontOptions(14.0f, now ? Font::bold : Font::plain));
        g.drawText(text, getLocalBounds().reduced(4, 0), Justification::centredLeft);
    }
    void mouseEnter(const MouseEvent&) override { repaint(); }
    void mouseExit(const MouseEvent&) override { repaint(); }
    void mouseDown(const MouseEvent& e) override {
        if (e.mods.isPopupMenu()) tape.showItemMenu(place);
    }
    void mouseDoubleClick(const MouseEvent& e) override {
        // (this line may be gone by the time it's played)
        if (!e.mods.isPopupMenu()) MessageManager::callAsync([t = SafePointer<TapeView>(&tape), i = place] { if (t) t->playItem(i); });
    }
};

TapeView::TapeView(Model& model, uint32_t source) : model_(model), node_(source), keys_(std::make_unique<DeckKeys>()) {
    titleOf(model_, node_, title_);
    title_.setColour(Label::textColourId, Colour(0xffcfd2d7));
    auto send = [this](const char* cmd) { model_.run(Json{{"cmd", cmd}, {"node", node()}}); refresh(); };
    play_.onClick = [send] { send("tapePlay"); };
    pause_.onClick = [send] { send("tapePause"); };
    next_.onClick = [send] { send("tapeNext"); };
    clear_.onClick = [send] { send("tapeClear"); };
    add_.onClick = [this] {
        chooser_ = std::make_unique<FileChooser>(TRANS("Add to tape"), File(), "*.wav;*.mp3;*.m4a;*.flac;*.aac;*.wma;*.ogg");
        chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
                              [this](const FileChooser& fc) {
                                  for (const File& f : fc.getResults())
                                      model_.run(Json{{"cmd", "tapeAdd"}, {"node", node()}, {"path", f.getFullPathName().toStdString()}});
                                  refresh();
                              });
    };
    const std::pair<TextButton*, std::pair<const char*, String>> keys[] = {{&add_, {"eject", TRANS("Add files...")}},
                                                                           {&play_, {"play", TRANS("Play")}},
                                                                           {&pause_, {"pause", TRANS("Pause")}},
                                                                           {&next_, {"next", TRANS("Next")}},
                                                                           {&clear_, {"clear", TRANS("Clear")}}};
    for (const auto& [b, what] : keys) {
        b->setComponentID(what.first);
        b->setTitle(what.second);
        b->setTooltip(what.second);
        b->setLookAndFeel(keys_.get());
        addAndMakeVisible(*b);
    }
    warning_.setColour(Label::textColourId, Colour(0xffe8a64a));
    warning_.setFont(FontOptions(12.0f));
    warning_.setJustificationType(Justification::topLeft);
    addAndMakeVisible(title_);
    addAndMakeVisible(warning_);
    upLabel_.setText(TRANS("Start time"), dontSendNotification);
    downLabel_.setText(TRANS("Stop time"), dontSendNotification);
    for (Label* l : {&upLabel_, &downLabel_}) {
        l->setColour(Label::textColourId, Colour(0xffcfd2d7));
        addAndMakeVisible(l);
    }
    for (Slider* s : {&up_, &down_}) {
        s->setSliderStyle(Slider::LinearHorizontal);
        s->setTextBoxStyle(Slider::TextBoxRight, false, 56, 22);
        s->setRange(0.0, engine::TapePlayer::kSpinMax, 0.1);
        s->setSkewFactorFromMidPoint(2.0);
        s->setTextValueSuffix(" s");
        s->onValueChange = [this] { sendOptions(); };
        addAndMakeVisible(s);
    }
    up_.setDoubleClickReturnValue(true, engine::TapePlayer::kSpinUp);
    down_.setDoubleClickReturnValue(true, engine::TapePlayer::kSpinDown);
    loop_.setButtonText(TRANS("Loop"));
    loop_.setColour(ToggleButton::textColourId, Colour(0xffcfd2d7));
    loop_.onClick = [this] { sendOptions(); };
    addAndMakeVisible(loop_);
    model_.addChangeListener(this);
    refresh();
    startTimer(33);
}

TapeView::~TapeView() {
    model_.removeChangeListener(this);
    for (Button* b : {&add_, &play_, &pause_, &next_, &clear_}) b->setLookAndFeel(nullptr);
}

void TapeView::sendOptions() {
    model_.run(Json{{"cmd", "tapeOptions"}, {"node", node()}, {"up", up_.getValue()}, {"down", down_.getValue()}, {"loop", loop_.getToggleState()}});
}

void TapeView::playItem(size_t i) {
    model_.run(Json{{"cmd", "tapeGo"}, {"node", node()}, {"item", i}});
    refresh();
}

void TapeView::moveItem(size_t i, int by) {
    model_.run(Json{{"cmd", "tapeMove"}, {"node", node()}, {"item", i}, {"to", static_cast<size_t>(std::max(0, static_cast<int>(i) + by))}});
    refresh();
}

void TapeView::removeItem(size_t i) {
    model_.run(Json{{"cmd", "tapeRemove"}, {"node", node()}, {"item", i}});
    refresh();
}

void TapeView::showItemMenu(size_t i) {
    PopupMenu m;
    m.addItem(1, TRANS("Play"));
    m.addItem(2, TRANS("Move up"), i > 0);
    m.addItem(3, TRANS("Move down"), i + 1 < items_.size());
    m.addSeparator();
    m.addItem(4, TRANS("Remove"));
    m.showMenuAsync(PopupMenu::Options(), [self = SafePointer<TapeView>(this), i](int r) {
        if (!self) return;
        if (r == 1) self->playItem(i);
        if (r == 2 || r == 3) self->moveItem(i, r == 2 ? -1 : 1);
        if (r == 4) self->removeItem(i);
    });
}

void TapeView::mouseWheelMove(const MouseEvent&, const MouseWheelDetails& w) {
    first_ += w.deltaY > 0.0f ? -1 : w.deltaY < 0.0f ? 1 : 0;
    layOutItems();
}

void TapeView::timerCallback() {
    if (!isShowing()) return;  // (a page not on screen isn't read again: some reads are slow)
    if (++ticks_ % 8 == 0) refresh();
    if (speed_ > 0.0f) {
        reel_ = std::fmod(reel_ + 0.11f * speed_, MathConstants<float>::twoPi);
        const float tick = static_cast<float>(getTimerInterval()) / 1000.0f;
        const double takes = playing_ ? up_.getValue() : down_.getValue();
        const float by = takes > 0.0 ? tick / static_cast<float>(takes) : 1.0f;
        speed_ = jlimit(0.0f, 1.0f, speed_ + (playing_ ? by : -by));
        repaint(window_);
    }
}

void TapeView::refresh() {
    const bool there = model_.node(node_).has_value();
    for (Component* c : std::initializer_list<Component*>{&add_, &play_, &pause_, &next_, &clear_, &up_, &down_, &loop_}) c->setEnabled(there);
    if (!there) {
        show(Json{{"playlist", Json::array()}});
        return;
    }
    show(model_.controller().handle(Json{{"cmd", "tape"}, {"node", node()}}));
}

void TapeView::show(const Json& t) {
    const Json list = t.value("playlist", Json::array());
    playing_ = t.value("playing", false);
    speed_ = t.value("speed", playing_ ? 1.0f : 0.0f);
    const int before = current_;
    current_ = t.value("current", -1);
    count_ = list.size();
    const Json options = t.value("options", Json::object());
    if (!up_.isMouseButtonDown()) up_.setValue(options.value("up", engine::TapePlayer::kSpinUp), dontSendNotification);
    if (!down_.isMouseButtonDown()) down_.setValue(options.value("down", engine::TapePlayer::kSpinDown), dontSendNotification);
    loop_.setToggleState(options.value("loop", false), dontSendNotification);
    position_ = t.value("position", 0.0);
    play_.setToggleState(playing_, dontSendNotification);
    pause_.setToggleState(!playing_ && current_ >= 0, dontSendNotification);
    label_ = current_ >= 0 && static_cast<size_t>(current_) < list.size()
                 ? File(String::fromUTF8(list[static_cast<size_t>(current_)].get<std::string>().c_str())).getFileNameWithoutExtension()
                 : String();
    warning_.setText(t.contains("warning") ? str(t, "warning") : String(), dontSendNotification);
    const std::string shape = list.dump() + std::to_string(current_);
    if (shape != shape_) {
        shape_ = shape;
        items_.clear();
        for (size_t i = 0; i < list.size(); ++i) {
            auto item = std::make_unique<Item>(*this, i);
            item->now = static_cast<int>(i) == current_;
            item->text = String(static_cast<int>(i) + 1) + ".  " + File(String::fromUTF8(list[i].get<std::string>().c_str())).getFileName();
            addAndMakeVisible(*item);
            items_.push_back(std::move(item));
        }
        if (current_ != before && current_ >= 0) {  // (another one playing: in sight)
            if (current_ < first_) first_ = current_;
            else if (current_ >= first_ + fit_) first_ = current_ - fit_ + 1;
        }
        resized();
    }
    repaint();
}

void TapeView::resized() {
    auto b = getLocalBounds().reduced(20, 16);
    title_.setBounds(b.removeFromTop(26));
    b.removeFromTop(6);
    auto deck = b.removeFromTop(196);
    window_ = deck.removeFromLeft(roundToInt(deck.getWidth() * 0.7f));
    deck.removeFromLeft(16);
    counter_ = deck.removeFromTop(58);
    deck.removeFromTop(10);
    lamp_ = deck.removeFromTop(22);
    deck.removeFromTop(6);
    warning_.setBounds(deck);
    b.removeFromTop(14);
    auto keys = b.removeFromTop(66);
    const int w = (keys.getWidth() - 24) / 5;
    for (Button* x : {&add_, &play_, &pause_, &next_}) x->setBounds(keys.removeFromLeft(w));
    keys.removeFromLeft(24);  // (clear, apart from the transport)
    clear_.setBounds(keys);
    b.removeFromTop(12);
    auto options = b.removeFromTop(26);
    loop_.setBounds(options.removeFromRight(90));
    options.removeFromRight(12);
    const int half = options.getWidth() / 2;
    for (const auto& [label, slider] : {std::pair<Label*, Slider*>{&upLabel_, &up_}, {&downLabel_, &down_}}) {
        auto side = options.removeFromLeft(half).withTrimmedRight(12);
        label->setBounds(side.removeFromLeft(78));
        slider->setBounds(side);
    }
    b.removeFromTop(12);
    card_ = b;
    layOutItems();
}

void TapeView::layOutItems() {
    auto rows = card_.reduced(18, 10).withTrimmedLeft(16);
    fit_ = std::max(1, rows.getHeight() / 22);
    first_ = jlimit(0, std::max(0, static_cast<int>(items_.size()) - fit_), first_);
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        const bool shown = i >= first_ && i < first_ + fit_;
        items_[static_cast<size_t>(i)]->setVisible(shown);
        if (shown) items_[static_cast<size_t>(i)]->setBounds(rows.removeFromTop(22));
    }
    repaint(card_);
}

void TapeView::paintCassette(Graphics& g, Rectangle<float> w) const {
    // The window: smoked glass, the cassette behind it.
    g.setColour(Colour(0xff08090a));
    g.fillRoundedRectangle(w, 7.0f);
    auto shell = w.reduced(12.0f, 10.0f);
    g.setGradientFill(ColourGradient(kShell.brighter(0.1f), 0.0f, shell.getY(), kShell.darker(0.3f), 0.0f, shell.getBottom(), false));
    g.fillRoundedRectangle(shell, 7.0f);
    // The head opening along the bottom.
    const float hw = shell.getWidth() * 0.6f, hh = shell.getHeight() * 0.15f, cx = shell.getCentreX();
    Path head;
    head.addQuadrilateral(cx - hw / 2, shell.getBottom(), cx + hw / 2, shell.getBottom(), cx + hw / 2 - hh, shell.getBottom() - hh, cx - hw / 2 + hh,
                          shell.getBottom() - hh);
    g.setColour(kShell.brighter(0.2f));
    g.fillPath(head);
    for (float x : {cx - hw * 0.3f, cx + hw * 0.3f}) {
        g.setColour(Colour(0xff111111));
        g.fillEllipse(x - 3.0f, shell.getBottom() - hh * 0.55f - 3.0f, 6.0f, 6.0f);
    }
    for (float x : {shell.getX() + 8.0f, shell.getRight() - 8.0f})
        for (float y : {shell.getY() + 8.0f, shell.getBottom() - 8.0f}) screw(g, x, y, 3.5f);
    // The label: the track's name, a stripe, a side.
    auto label = shell.reduced(shell.getWidth() * 0.07f, 0.0f).withTrimmedTop(shell.getHeight() * 0.07f);
    label.setHeight(shell.getHeight() * 0.66f);
    g.setColour(kPaper);
    g.fillRoundedRectangle(label, 4.0f);
    g.setColour(colours::accent.withAlpha(0.9f));
    g.fillRect(label.getX(), label.getY() + label.getHeight() * 0.8f, label.getWidth(), label.getHeight() * 0.08f);
    auto line = label.reduced(12.0f, 6.0f).removeFromTop(label.getHeight() * 0.22f);
    g.setColour(kInk);
    g.setFont(FontOptions(14.0f, Font::bold));
    g.drawText("A", line.removeFromLeft(18.0f), Justification::centredLeft);
    g.setFont(FontOptions(15.0f, Font::italic));
    g.drawFittedText(label_, line.toNearestInt(), Justification::centredLeft, 1);
    g.setColour(kRule);
    g.drawHorizontalLine(roundToInt(line.getBottom()), label.getX() + 30.0f, label.getRight() - 12.0f);
    // The tape window in the label: the reels, the tape going from the left one to the right one
    // along the playlist.
    auto mid = label.withTrimmedTop(label.getHeight() * 0.28f);
    mid.setHeight(label.getHeight() * 0.5f);
    mid = mid.reduced(label.getWidth() * 0.1f, 0.0f);
    g.setColour(Colour(0xff151515));
    g.fillRoundedRectangle(mid, mid.getHeight() / 2);
    const float r = mid.getHeight() * 0.5f, hub = r * 0.42f;
    const Point<float> left{mid.getX() + r, mid.getCentreY()}, right{mid.getRight() - r, mid.getCentreY()};
    const float done = count_ && current_ >= 0 ? jlimit(0.0f, 1.0f, (static_cast<float>(current_) + 0.5f) / static_cast<float>(count_)) : 0.0f;
    auto pack = [&](Point<float> c, float amount) {
        const float pr = count_ ? hub * 1.2f + (r * 0.97f - hub * 1.2f) * amount : hub * 1.05f;
        g.setColour(kTape);
        g.fillEllipse(c.x - pr, c.y - pr, pr * 2, pr * 2);
        g.setColour(kTape.brighter(0.25f));
        g.drawEllipse(c.x - pr * 0.8f, c.y - pr * 0.8f, pr * 1.6f, pr * 1.6f, 0.6f);
    };
    pack(left, 1.0f - done);
    pack(right, done);
    if (count_) {  // (the tape between them, along the bottom)
        g.setColour(kTape.darker(0.2f));
        g.fillRect(left.x, mid.getBottom() - 4.0f, right.x - left.x, 2.5f);
    }
    for (const auto& c : {left, right}) {
        g.setColour(kHub);
        g.fillEllipse(c.x - hub, c.y - hub, hub * 2, hub * 2);
        g.setColour(Colour(0xff151515));
        g.fillEllipse(c.x - hub * 0.66f, c.y - hub * 0.66f, hub * 1.32f, hub * 1.32f);
        for (int i = 0; i < 6; ++i) {
            Path tooth;
            tooth.addRectangle(-hub * 0.11f, -hub * 0.7f, hub * 0.22f, hub * 0.26f);
            g.setColour(kHub);
            g.fillPath(tooth, AffineTransform::rotation(reel_ + static_cast<float>(i) * MathConstants<float>::pi / 3.0f).translated(c));
        }
    }
    // The glass: a sheen across it.
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(0.07f), w.getX(), w.getY(), Colours::transparentWhite, w.getX() + w.getWidth() * 0.5f,
                                     w.getBottom(), false));
    g.fillRoundedRectangle(w, 7.0f);
    g.setColour(Colours::black);
    g.drawRoundedRectangle(w, 7.0f, 2.0f);
}

void TapeView::paintCounter(Graphics& g, Rectangle<float> area) const {
    // Number drums, minutes and seconds into the track.
    const int secs = static_cast<int>(position_);
    const String digits = String(std::min(99, secs / 60)).paddedLeft('0', 2) + String(secs % 60).paddedLeft('0', 2);
    g.setColour(Colours::black);
    g.fillRoundedRectangle(area, 4.0f);
    auto drums = area.reduced(6.0f, 6.0f);
    const float gap = 10.0f, cell = (drums.getWidth() - gap) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        if (i == 2) {  // (the colon, in the gap)
            const auto colon = drums.removeFromLeft(gap);
            g.setColour(Colour(0xffd8d8d8));
            g.fillEllipse(colon.getCentreX() - 2.0f, colon.getCentreY() - 8.0f, 4.0f, 4.0f);
            g.fillEllipse(colon.getCentreX() - 2.0f, colon.getCentreY() + 4.0f, 4.0f, 4.0f);
        }
        auto d = drums.removeFromLeft(cell).reduced(1.5f, 0.0f);
        ColourGradient drum(Colour(0xff0b0b0b), 0.0f, d.getY(), Colour(0xff0b0b0b), 0.0f, d.getBottom(), false);
        drum.addColour(0.5, Colour(0xff2c2c2c));
        g.setGradientFill(drum);
        g.fillRect(d);
        g.setColour(Colour(0xfff1f1f1));
        g.setFont(FontOptions(d.getHeight() * 0.72f, Font::bold));
        g.drawText(digits.substring(i, i + 1), d, Justification::centred);
    }
}

void TapeView::paint(Graphics& g) {
    g.fillAll(colours::background);
    // The deck: brushed metal, screwed down.
    const auto body = getLocalBounds().toFloat().reduced(4.0f);
    g.setGradientFill(ColourGradient(kMetalTop, 0.0f, body.getY(), kMetalBottom, 0.0f, body.getBottom(), false));
    g.fillRoundedRectangle(body, 8.0f);
    Random grain(7);
    for (float y = body.getY() + 3.0f; y < body.getBottom() - 3.0f; y += 2.0f) {
        g.setColour(Colours::white.withAlpha(0.01f + grain.nextFloat() * 0.025f));
        g.drawHorizontalLine(static_cast<int>(y), body.getX() + 6.0f, body.getRight() - 6.0f);
    }
    g.setColour(Colours::black.withAlpha(0.8f));
    g.drawRoundedRectangle(body, 8.0f, 1.5f);
    for (float x : {body.getX() + 11.0f, body.getRight() - 11.0f})
        for (float y : {body.getY() + 11.0f, body.getBottom() - 11.0f}) screw(g, x, y, 4.5f);

    paintCassette(g, window_.toFloat());
    paintCounter(g, counter_.toFloat());

    // The lamp: green while it plays, amber while paused, dark with nothing on it.
    const auto lamp = lamp_.toFloat();
    const Colour lit = playing_ ? colours::good : current_ >= 0 ? colours::warn : Colour(0xff3a3c40);
    const Rectangle<float> bulb(lamp.getX() + 2.0f, lamp.getCentreY() - 6.0f, 12.0f, 12.0f);
    if (playing_ || current_ >= 0) {
        g.setColour(lit.withAlpha(0.3f));
        g.fillEllipse(bulb.expanded(4.0f));
    }
    g.setColour(lit);
    g.fillEllipse(bulb);
    g.setColour(Colours::black.withAlpha(0.6f));
    g.drawEllipse(bulb, 1.0f);
    g.setColour(Colour(0xffcfd2d7));
    g.setFont(FontOptions(12.0f, Font::bold));
    g.drawText((playing_ ? TRANS("Playing") : TRANS("Stopped")).toUpperCase(), lamp.withTrimmedLeft(22.0f), Justification::centredLeft);

    // The card: the playlist, written on the cassette's paper insert.
    const auto card = card_.toFloat();
    g.setColour(kPaper);
    g.fillRoundedRectangle(card, 4.0f);
    g.setColour(kRule);
    for (float y = card.getY() + 10.0f + 22.0f; y < card.getBottom() - 4.0f; y += 22.0f) g.drawHorizontalLine(static_cast<int>(y), card.getX() + 10.0f, card.getRight() - 10.0f);
    g.setColour(kRed.withAlpha(0.5f));
    g.drawVerticalLine(roundToInt(card.getX() + 30.0f), card.getY() + 4.0f, card.getBottom() - 4.0f);
    if (const auto all = static_cast<float>(items_.size()); all > static_cast<float>(fit_)) {  // (more than fits: where it is)
        const auto track = card.reduced(5.0f, 10.0f).removeFromRight(4.0f);
        g.setColour(kInk.withAlpha(0.35f));
        g.fillRoundedRectangle(track.withHeight(track.getHeight() * static_cast<float>(fit_) / all).translated(0.0f, track.getHeight() * static_cast<float>(first_) / all), 2.0f);
    }
}

// ---------------------------------------------------------------- AudioView

namespace {
void sectionTitle(Label& l, const String& text) {
    l.setText(text, dontSendNotification);
    l.setFont(Font(FontOptions(19.0f, Font::bold)));
    l.setBorderSize({});
}
}  // namespace

AudioView::AudioView(AudioSystem& system) : system_(system) {
    sectionTitle(streamsTitle_, TRANS("Streams"));
    clockLabel_.setText(TRANS("Clock"), dontSendNotification);
    sectionTitle(cableTitle_, TRANS("VB-CABLE"));
    rateLabel_.setText(TRANS("Rate"), dontSendNotification);
    blockLabel_.setText(TRANS("Block"), dontSendNotification);
    asioLabel_.setText(TRANS("Buffer"), dontSendNotification);
    for (Label* l : {&clockLabel_, &rateLabel_, &blockLabel_, &asioLabel_}) {
        l->setColour(Label::textColourId, colours::dim);
        l->setBorderSize({});
    }
    showAsioLogo(asioLogo_);
    addAndMakeVisible(asioLogo_);
    note_.setColour(Label::textColourId, colours::dim);
    cableNote_.setColour(Label::textColourId, colours::dim);

    fillClocks();
    for (int r : {44100, 48000, 88200, 96000, 176400, 192000}) rate_.addItem(String(r) + " Hz", r);
    for (int b : {32, 64, 128, 256, 480, 512, 1024, 2048}) block_.addItem(String(b), b);
    rate_.setSelectedId(settings::getInt("builtinRate", 48000), dontSendNotification);
    block_.setSelectedId(settings::getInt("builtinBlock", 480), dontSendNotification);
    clock_.onChange = [this] { choose(); };
    rate_.onChange = [this] {
        settings::set("builtinRate", rate_.getSelectedId());
        choose();
    };
    block_.onChange = [this] {
        settings::set("builtinBlock", block_.getSelectedId());
        choose();
    };
    asioBuffer_.onChange = [this] {
        if (asioBuffer_.getSelectedId() > 0) settings::set("asioBuffer", asioBuffer_.getSelectedId());
        choose();
    };
    asioAuto_.setButtonText(TRANS("Use its ASIO driver"));
    asioAuto_.setToggleState(settings::getInt("asioAuto", 1) != 0, dontSendNotification);
    asioAuto_.onClick = [this] {
        settings::set("asioAuto", asioAuto_.getToggleState() ? 1 : 0);
        choose();
    };
    panel_.setButtonText(TRANS("Control panel"));
    panel_.onClick = [this] {
        if (!system_.asioControlPanel()) note_.setText(TRANS("Control panel unavailable"), dontSendNotification);
    };
    restart_.setButtonText(TRANS("Restart now"));
    restart_.onClick = [this] { system_.restart(); };

    // VB-CABLE: its rate and most latency, as its own settings.
    for (int r : {44100, 48000, 88200, 96000, 176400, 192000}) cableRate_.addItem(String(r) + " Hz", r);
    for (int s : {512, 1024, 2048, 3072, 4096, 5120, 6144, 7168}) cableLatency_.addItem(TRANS("%1 samples max").replace("%1", String(s)), s);
    cableRate_.onChange = [this] { updateCable(); };
    cableLatency_.onChange = [this] { updateCable(); };
    cableApply_.setButtonText(TRANS("Apply"));
    cableApply_.onClick = [this] {
        bool restarted = false;
        std::string why;
        if (!system_.applyCable(cableRate_.getSelectedId(), cableLatency_.getSelectedId(), restarted, why)) {
            cableNote_.setText(TRANS("Nothing changed: %1").replace("%1", String::fromUTF8(why.c_str())), dontSendNotification);
            return;
        }
        cableNote_.setText(restarted ? TRANS("Applying...") : TRANS("Restart Windows to apply"), dontSendNotification);
        cableApply_.setEnabled(false);
        cableChecks_ = 30;  // (watched for a while: when the values land, it says so)
    };

    for (Component* c : std::initializer_list<Component*>{&clockLabel_, &streamsTitle_, &cableTitle_, &note_, &cableNote_, &rateLabel_, &blockLabel_,
                                                          &asioLabel_, &clock_, &rate_, &block_, &asioBuffer_, &cableRate_, &cableLatency_, &panel_,
                                                          &restart_, &cableApply_, &asioAuto_})
        addAndMakeVisible(c);
    refresh();
    startTimer(500);
}

AudioView::~AudioView() = default;

void AudioView::fillClocks() {
    auto now = system_.clocks();
    const auto same = [](const auto& a, const auto& b) { return a.key == b.key && a.label == b.label; };
    if (clock_.getNumItems() > 0 && std::equal(now.begin(), now.end(), clocks_.begin(), clocks_.end(), same)) return;
    // What runs the audio: the one chosen before (settings), else what runs it now (if a chosen
    // device isn't connected, it isn't listed).
    const String chosen = settings::get("clock", String::fromUTF8(system_.clockKeyNow().c_str()));
    const String running = String::fromUTF8(system_.clockKeyNow().c_str());
    clocks_ = std::move(now);
    clock_.clear(dontSendNotification);
    int item = 1, chosenItem = 0, runningItem = 0;
    for (const auto& c : clocks_) {
        clock_.addItem(String::fromUTF8(c.label.c_str()), item);
        if (chosen == String::fromUTF8(c.key.c_str())) chosenItem = item;
        if (running == String::fromUTF8(c.key.c_str())) runningItem = item;
        ++item;
    }
    if (chosenItem || runningItem) clock_.setSelectedId(chosenItem ? chosenItem : runningItem, dontSendNotification);
}

void AudioView::choose() {
    const int i = clock_.getSelectedItemIndex();
    if (i >= 0 && static_cast<size_t>(i) < clocks_.size()) settings::set("clock", String::fromUTF8(clocks_[static_cast<size_t>(i)].key.c_str()));
    note_.setText(TRANS("Now: %1").replace("%1", String::fromUTF8(system_.clockNow().c_str())) + " " +
                      TRANS("Applies after restart"),
                  dontSendNotification);
    restart_.setVisible(true);
    refresh();
}

void AudioView::refresh() {
    const int i = clock_.getSelectedItemIndex();
    const std::string key = i >= 0 && static_cast<size_t>(i) < clocks_.size() ? clocks_[static_cast<size_t>(i)].key : std::string();
    const bool builtin = key == "builtin", asio = key.rfind("asio:", 0) == 0;
    for (Component* c : std::initializer_list<Component*>{&rateLabel_, &rate_, &blockLabel_, &block_}) c->setVisible(builtin);
    asioLabel_.setVisible(asio);
    asioAuto_.setVisible(key == "default");
    asioBuffer_.setVisible(asio);
    panel_.setVisible(asio);
    // ASIO's sizes are the driver's own: known while it runs.
    const auto sizes = system_.asioBufferSizes();
    const bool running = asio && key == system_.clockKeyNow() && !sizes.empty();
    if (running && asioBuffer_.getNumItems() != static_cast<int>(sizes.size())) {
        asioBuffer_.clear(dontSendNotification);
        for (uint32_t s : sizes) asioBuffer_.addItem(String(static_cast<int>(s)), static_cast<int>(s));
        asioBuffer_.setSelectedId(settings::getInt("asioBuffer", static_cast<int>(system_.asioBufferNow())), dontSendNotification);
        if (asioBuffer_.getSelectedId() == 0) asioBuffer_.setSelectedId(static_cast<int>(system_.asioBufferNow()), dontSendNotification);
    }
    asioBuffer_.setEnabled(running);
    asioBuffer_.setTextWhenNothingSelected(TRANS("Not running"));
    panel_.setEnabled(running);
    if (!restart_.isVisible()) note_.setText(TRANS("Now: %1").replace("%1", String::fromUTF8(system_.clockNow().c_str())), dontSendNotification);

    cable_ = system_.cable();
    for (ComboBox* c : {&cableRate_, &cableLatency_}) c->setEnabled(cable_.installed);
    if (!cable_.installed) {
        cableApply_.setEnabled(false);
        cableNote_.setText(TRANS("Not installed"), dontSendNotification);
    } else if (cableChecks_ == 0) {
        if (cableRate_.indexOfItemId(cable_.sampleRate) < 0) cableRate_.addItem(String(cable_.sampleRate) + " Hz", cable_.sampleRate);
        if (cableLatency_.indexOfItemId(cable_.latency) < 0)
            cableLatency_.addItem(TRANS("%1 samples max").replace("%1", String(cable_.latency)), cable_.latency);
        if (cableRate_.getSelectedId() == 0) cableRate_.setSelectedId(cable_.sampleRate, dontSendNotification);
        if (cableLatency_.getSelectedId() == 0) cableLatency_.setSelectedId(cable_.latency, dontSendNotification);
        updateCable();
    }
    streams_ = system_.streams();
    now_ = system_.now();
    resized();
    repaint();
}

void AudioView::updateCable() {
    if (!cable_.installed || cableChecks_ > 0) return;
    const bool changed = cableRate_.getSelectedId() != cable_.sampleRate || cableLatency_.getSelectedId() != cable_.latency;
    cableApply_.setEnabled(changed);
    cableNote_.setText(changed ? TRANS("Not applied")
                               : TRANS("%1 Hz, %2 samples").replace("%1", String(cable_.sampleRate)).replace("%2", String(cable_.latency)),
                       dontSendNotification);
}

void AudioView::timerCallback() {
    if (!isShowing()) return;  // (the streams are read only while the page is on screen)
    if (cableChecks_ > 0) {  // an Apply: has it landed?
        const auto now = system_.cable();
        if ((now.sampleRate == cableRate_.getSelectedId() && now.latency == cableLatency_.getSelectedId()) || --cableChecks_ == 0) {
            const bool landed = now.sampleRate == cableRate_.getSelectedId() && now.latency == cableLatency_.getSelectedId();
            cableChecks_ = 0;
            cable_ = now;
            updateCable();
            if (landed)
                cableNote_.setText(TRANS("Applied: %1 Hz, %2 samples").replace("%1", String(now.sampleRate)).replace("%2", String(now.latency)),
                                   dontSendNotification);
        }
    }
    streams_ = system_.streams();
    repaint(streamsArea_);
    now_ = system_.now();
    repaint(headArea_);
    if (++ticks_ % 4 == 0 && !clock_.isPopupActive()) {  // (every 2 s) devices connected or gone
        const int before = clock_.getNumItems();
        fillClocks();
        if (clock_.getNumItems() != before) refresh();
    }
}

void AudioView::resized() {
    auto b = getLocalBounds().reduced(28, 20);
    // What runs the audio now, large; Steinberg's logo beside it.
    auto head = b.removeFromTop(104);
    asioLogo_.setBounds(head.removeFromRight(112));
    head.removeFromRight(12);
    headArea_ = head;
    b.removeFromTop(12);
    // What will: the clock, and its rate and block (or its buffer), each under its name.
    cardArea_ = b.removeFromTop(116);
    auto card = cardArea_.reduced(16, 12);
    auto names = card.removeFromTop(20);
    auto boxes = card.removeFromTop(34);
    auto place = [&](Label& name, Component& box, int width) {
        name.setBounds(names.removeFromRight(width));
        box.setBounds(boxes.removeFromRight(width));
        names.removeFromRight(10);
        boxes.removeFromRight(10);
    };
    if (panel_.isVisible()) {
        panel_.setBounds(boxes.removeFromRight(130));
        names.removeFromRight(140);
        boxes.removeFromRight(10);
        place(asioLabel_, asioBuffer_, 130);
    }
    if (rate_.isVisible()) {
        place(blockLabel_, block_, 100);
        place(rateLabel_, rate_, 130);
    }
    if (asioAuto_.isVisible()) {
        asioAuto_.setBounds(boxes.removeFromRight(210));
        boxes.removeFromRight(10);
    }
    clockLabel_.setBounds(names);
    clock_.setBounds(boxes);
    card.removeFromTop(8);
    if (restart_.isVisible()) restart_.setBounds(card.removeFromRight(130));
    note_.setBounds(card);
    b.removeFromTop(18);
    // VB-CABLE at the bottom; the streams fill what's between.
    auto cable = b.removeFromBottom(34);
    cableTitle_.setBounds(cable.removeFromLeft(110));
    cableRate_.setBounds(cable.removeFromLeft(130));
    cable.removeFromLeft(10);
    cableLatency_.setBounds(cable.removeFromLeft(180));
    cable.removeFromLeft(10);
    cableApply_.setBounds(cable.removeFromLeft(100));
    cable.removeFromLeft(10);
    cableNote_.setBounds(cable);
    b.removeFromBottom(18);
    streamsTitle_.setBounds(b.removeFromTop(24));
    b.removeFromTop(6);
    streamsArea_ = b;
}

void AudioView::paint(Graphics& g) {
    g.fillAll(colours::background);
    auto head = headArea_.withSizeKeepingCentre(headArea_.getWidth(), 72);
    g.setColour(colours::text);
    g.setFont(Font(FontOptions(32.0f, Font::bold)));
    g.drawFittedText(String::fromUTF8(now_.name.c_str()), head.removeFromTop(40), Justification::centredLeft, 1, 0.6f);
    const Colour state = now_.running ? colours::good : colours::hot;
    auto line = head.removeFromTop(28);
    g.setFont(Font(FontOptions(18.0f)));
    g.setColour(state);
    g.fillEllipse(line.removeFromLeft(12).toFloat().withSizeKeepingCentre(10.0f, 10.0f));
    line.removeFromLeft(6);
    auto say = [&](const String& text) {
        const int w = GlyphArrangement::getStringWidthInt(g.getCurrentFont(), text) + 22;
        g.drawText(text, line.removeFromLeft(w), Justification::centredLeft, false);
    };
    say(now_.running ? TRANS("Running") : TRANS("Not running"));
    if (now_.running && now_.rate > 0) {
        g.setColour(colours::text);
        say(String(now_.rate / 1000.0, now_.rate % 1000 == 0 ? 0 : 1) + " kHz");
        say(TRANS("%1 samples").replace("%1", String(now_.block)));
        say(String(1000.0 * now_.block / now_.rate, 1) + " ms");
    }
    g.setColour(colours::panel);
    g.fillRoundedRectangle(cardArea_.toFloat(), 6.0f);

    // The streams: each open device, how far it drifts and how its buffer is doing.
    constexpr int kLine = 32;
    auto area = streamsArea_;
    const int rows = std::min(1 + std::max(1, static_cast<int>(streams_.size())), area.getHeight() / kLine);
    g.fillRect(area.withHeight(rows * kLine));
    auto cells = [&](int r, const std::array<String, 5>& texts, Colour last) {
        auto row = area.withHeight(kLine).translated(0, r * kLine).reduced(12, 0);
        const int w = row.getWidth();
        const auto ink = g.getCurrentFont();
        row.removeFromLeft(20);
        g.drawText(texts[0], row.removeFromLeft(w * 24 / 100), Justification::centredLeft, true);
        g.drawText(texts[1], row.removeFromLeft(w * 30 / 100), Justification::centredLeft, true);
        g.drawText(texts[2], row.removeFromLeft(w * 12 / 100), Justification::centredRight, true);
        g.drawText(texts[3], row.removeFromLeft(w * 13 / 100), Justification::centredRight, true);
        row.removeFromLeft(24);
        g.setColour(last);
        g.setFont(ink);
        g.drawText(texts[4], row, Justification::centredLeft, true);
    };
    g.setFont(Font(FontOptions(15.0f, Font::bold)));
    g.setColour(colours::dim);
    cells(0, {TRANS("Stream"), TRANS("Device"), TRANS("Drift"), TRANS("Dropouts"), TRANS("State")}, colours::dim);
    g.setFont(Font(FontOptions(15.0f)));
    if (streams_.empty() && rows > 1) {
        g.setColour(colours::dim);
        g.drawText(TRANS("No active streams"), area.withHeight(kLine).translated(0, kLine).reduced(12, 0), Justification::centredLeft);
        return;
    }
    for (int r = 1; r < rows; ++r) {
        const auto& s = streams_[static_cast<size_t>(r - 1)];
        const String name = String::fromUTF8(s.name.c_str());
        const auto row = area.withHeight(kLine).translated(0, r * kLine);
        g.setColour(colours::background);
        g.fillRect(row.withHeight(1));
        g.setColour(colourOf ? colourOf(name) : colours::dim);
        g.fillRoundedRectangle(row.withTrimmedLeft(12).withWidth(10).withSizeKeepingCentre(10, 10).toFloat(), 2.0f);
        const uint32_t dropouts = s.underruns + s.overruns + s.resyncs;
        const bool broken = !s.open || s.lost;
        const String state = !s.open ? String::fromUTF8(s.error.c_str()) : s.lost ? TRANS("lost") : TRANS("ok");
        g.setColour(colours::text);
        cells(r, {name, String::fromUTF8(s.device.c_str()), !s.open ? String("-") : s.direct ? TRANS("clock") : String(s.ppm, 1) + " ppm",
                  !s.open || s.direct ? String("-") : String(static_cast<int>(dropouts)), state},
              broken ? colours::hot : dropouts ? colours::warn : colours::good);
    }
}

// ---------------------------------------------------------------- HotkeysView

namespace {
const char* const kHotkeyActions[] = {"mute", "talk",     "cut",    "solo",      "scene", "pad",  "tape",
                                      "tapeNext", "record", "recordAll", "undo",  "redo", "replay", "mini", "overlay"};
bool hotkeyOnStrip(const std::string& a) { return a == "mute" || a == "talk" || a == "cut" || a == "solo" || a == "record"; }
bool hotkeyOnTape(const std::string& a) { return a == "tape" || a == "tapeNext"; }
bool hotkeyHasNode(const std::string& a) { return hotkeyOnStrip(a) || hotkeyOnTape(a) || a == "pad"; }
bool hotkeyFits(const std::string& a, const Json& n) {
    if (a == "pad") return n.value("device", "") == "pads";
    if (hotkeyOnTape(a)) return n.value("device", "") == "tape";
    return n["kind"] != "source" && !(a == "solo" && n["kind"] == "output");
}
String hotkeyActionName(const std::string& a) {
    if (a == "mute") return TRANS("Mute");
    if (a == "talk") return TRANS("Hold to talk");
    if (a == "cut") return TRANS("Hold to mute");
    if (a == "solo") return TRANS("Solo");
    if (a == "tape") return TRANS("Tape: play, pause");
    if (a == "tapeNext") return TRANS("Tape: next");
    if (a == "record") return TRANS("Record");
    if (a == "recordAll") return TRANS("Record all");
    if (a == "undo") return TRANS("Undo");
    if (a == "redo") return TRANS("Redo");
    if (a == "scene") return TRANS("Scene");
    if (a == "pad") return TRANS("Pad");
    if (a == "overlay") return TRANS("Overlay");
    if (a == "replay") return TRANS("Save instant replay");
    return TRANS("Mini mixer");
}
}  // namespace

struct HotkeysView::Row : Component {
    TextButton key, remove;
    ComboBox action, target, pad;
    Label status;
    std::vector<Json> targets;  // what target's items stand for (a node id, or a scene's name)
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        key.setBounds(b.removeFromLeft(190));
        b.removeFromLeft(8);
        action.setBounds(b.removeFromLeft(150));
        b.removeFromLeft(8);
        remove.setBounds(b.removeFromRight(80));
        b.removeFromRight(8);
        status.setBounds(b.removeFromRight(170));
        if (pad.isVisible()) {
            pad.setBounds(b.removeFromRight(80));
            b.removeFromRight(8);
        }
        target.setBounds(b.withWidth(std::min(b.getWidth(), 240)));
    }
};

HotkeysView::HotkeysView(Model& model) : model_(model) {
    add_.setButtonText(TRANS("Add hotkey"));
    add_.onClick = [this] {
        // A new one: hold to talk on the first strip, if there is one; else the overlay.
        Json h = {{"key", ""}, {"action", "overlay"}};
        for (const Json& n : model_.graph()["nodes"])
            if (n["kind"] != "source") {
                h = {{"key", ""}, {"action", "talk"}, {"node", n["id"]}};
                break;
            }
        if (model_.run(Json{{"cmd", "hotkeyAdd"}, {"hotkey", h}}).empty()) {
            refresh();
            capturing_ = static_cast<int>(rows_.size()) - 1;  // (its key next)
            refresh();
            grabKeyboardFocus();
        }
    };
    for (int id = 0; id < ownkeys::Count; ++id) {
        auto* b = ownKeys_.add(new TextButton());
        b->onClick = [this, id] {
            const bool again = capturingOwn_ == id;
            capturing_ = -1;
            capturingOwn_ = again ? -1 : id;
            ownStatus_.setText({}, dontSendNotification);
            grabKeyboardFocus();
            showOwnKeys();
        };
        addAndMakeVisible(b);
    }
    ownStatus_.setColour(Label::textColourId, colours::hot);
    addAndMakeVisible(ownStatus_);
    showOwnKeys();
    empty_.setText(TRANS("No hotkeys"), dontSendNotification);
    empty_.setColour(Label::textColourId, colours::dim);
    addAndMakeVisible(add_);
    addAndMakeVisible(empty_);
    setWantsKeyboardFocus(true);
    model_.addChangeListener(this);
    refresh();
}

HotkeysView::~HotkeysView() { model_.removeChangeListener(this); }

void HotkeysView::refresh() {
    const Json list = model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
    const Json scenes = model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array());
    // What the rows show of the strips (not their faders and meters: those change all the time).
    std::string shape = list.dump() + scenes.dump() + std::to_string(capturing_);
    for (const Json& n : model_.graph().value("nodes", Json::array()))
        shape += std::to_string(n.value("id", 0u)) + n.value("name", std::string()) + n.value("kind", std::string()) + n.value("device", std::string()) + ";";
    for (size_t i = 0; i < list.size() && statusOf; ++i) shape += statusOf(i).toStdString();
    if (shape == shape_) return;
    shape_ = shape;
    rows_.clear();
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& h = list[i];
        auto r = std::make_unique<Row>();
        const std::string key = h.value("key", ""), action = h.value("action", "");
        r->key.setButtonText(static_cast<int>(i) == capturing_ ? TRANS("Press keys") : key.empty() ? TRANS("Set key") : String(key).toUpperCase());
        r->key.setColour(TextButton::buttonColourId, static_cast<int>(i) == capturing_ ? colours::accent.darker(0.3f) : colours::raised);
        r->key.onClick = [this, i] {
            capturing_ = capturing_ == static_cast<int>(i) ? -1 : static_cast<int>(i);
            capturingOwn_ = -1;
            showOwnKeys();
            grabKeyboardFocus();
            // (the rows are rebuilt, this button with them: after its click has returned)
            MessageManager::callAsync([self = SafePointer<HotkeysView>(this)] { if (self) self->refresh(); });
        };
        int item = 1;
        for (const char* a : kHotkeyActions) {
            r->action.addItem(hotkeyActionName(a), item);
            if (action == a) r->action.setSelectedId(item, dontSendNotification);
            ++item;
        }
        // What it acts on: a strip, a tape, a scene, or a pads source and a pad.
        item = 1;
        if (hotkeyHasNode(action)) {
            for (const Json& n : model_.graph()["nodes"]) {
                if (!hotkeyFits(action, n)) continue;
                r->target.addItem(str(n, "name"), item);
                r->targets.push_back(n["id"]);
                if (n["id"].get<uint32_t>() == h.value("node", 0u)) r->target.setSelectedId(item, dontSendNotification);
                ++item;
            }
        } else if (action == "scene") {
            for (const Json& s : scenes) {
                r->target.addItem(String::fromUTF8(s.get<std::string>().c_str()), item);
                r->targets.push_back(s);
                if (s.get<std::string>() == h.value("scene", std::string())) r->target.setSelectedId(item, dontSendNotification);
                ++item;
            }
        }
        r->target.setVisible(hotkeyHasNode(action) || action == "scene");
        for (int p = 1; p <= 64; ++p) r->pad.addItem(String(p), p);
        r->pad.setSelectedId(static_cast<int>(h.value("pad", 0u)) + 1, dontSendNotification);
        r->pad.setVisible(action == "pad");
        r->status.setColour(Label::textColourId, colours::hot);
        String status = statusOf ? statusOf(i) : String();
        // Two with one key: only the first works (Windows gives a key to one).
        for (size_t j = 0; j < list.size() && status.isEmpty() && !key.empty(); ++j)
            if (j != i && String(list[j].value("key", "")).equalsIgnoreCase(String(key)))
                status = TRANS("Same key as %1").replace("%1", hotkeyActionName(list[j].value("action", "")));
        r->status.setText(status, dontSendNotification);
        r->remove.setButtonText(TRANS("Remove"));
        r->remove.onClick = [this, i] {
            if (capturing_ == static_cast<int>(i)) capturing_ = -1;
            model_.run(Json{{"cmd", "hotkeyRemove"}, {"index", i}});
            MessageManager::callAsync([self = SafePointer<HotkeysView>(this)] { if (self) self->refresh(); });  // (this row is rebuilt)
        };
        r->action.onChange = [this, i] { set(i); };
        r->target.onChange = [this, i] { set(i); };
        r->pad.onChange = [this, i] { set(i); };
        for (Component* c : std::initializer_list<Component*>{&r->key, &r->action, &r->target, &r->pad, &r->status, &r->remove})
            r->addChildComponent(c);
        for (Component* c : std::initializer_list<Component*>{&r->key, &r->action, &r->status, &r->remove}) c->setVisible(true);
        addAndMakeVisible(*r);
        rows_.push_back(std::move(r));
    }
    empty_.setVisible(rows_.empty());
    resized();
}

void HotkeysView::set(size_t index) {
    if (index >= rows_.size()) return;
    const Row& r = *rows_[index];
    const Json list = model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
    if (index >= list.size()) return;
    const int a = r.action.getSelectedItemIndex();
    if (a < 0) return;
    const std::string action = kHotkeyActions[a];
    Json h = {{"key", list[index].value("key", "")}, {"action", action}};
    // (the same choice of targets as it had: the one picked; another: its first)
    const std::string had = list[index].value("action", "");
    const bool sameKind = had == action || (hotkeyOnStrip(action) && hotkeyOnStrip(had)) || (hotkeyOnTape(action) && hotkeyOnTape(had));
    const int t = sameKind ? r.target.getSelectedItemIndex() : -1;
    if (hotkeyHasNode(action)) {
        Json node, first;
        for (const Json& n : model_.graph()["nodes"])
            if (hotkeyFits(action, n)) {
                if (first.is_null()) first = n["id"];
                if (t >= 0 && static_cast<size_t>(t) < r.targets.size() && r.targets[static_cast<size_t>(t)] == n["id"]) node = n["id"];
            }
        if (node.is_null()) node = first;
        if (node.is_null()) {
            model_.report((action == "pad" ? TRANS("No Pads source") : hotkeyOnTape(action) ? TRANS("No Tape source") : TRANS("No channels")).toStdString());
            shape_.clear();  // (its action as it was)
            return refresh();
        }
        h["node"] = node;
        if (action == "pad") h["pad"] = std::max(0, r.pad.getSelectedId() - 1);
    } else if (action == "scene") {
        const Json scenes = model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array());
        if (t >= 0 && static_cast<size_t>(t) < r.targets.size()) h["scene"] = r.targets[static_cast<size_t>(t)];
        else if (!scenes.empty()) h["scene"] = scenes[0];
        else return model_.report(TRANS("No scenes").toStdString());
    }
    model_.run(Json{{"cmd", "hotkeySet"}, {"index", index}, {"hotkey", h}});
    refresh();
}

void HotkeysView::showOwnKeys() {
    for (int id = 0; id < ownkeys::Count; ++id) {
        ownKeys_[id]->setButtonText(id == capturingOwn_ ? TRANS("Press keys") : ownkeys::text(id));
        ownKeys_[id]->setColour(TextButton::buttonColourId, id == capturingOwn_ ? colours::accent.darker(0.3f) : colours::raised);
    }
}

void HotkeysView::takeOwnKey(const KeyPress& key) {
    ownStatus_.setText({}, dontSendNotification);
    if (key == KeyPress::deleteKey || key == KeyPress::backspaceKey) {
        ownkeys::set(capturingOwn_, {});  // (the usual one)
    } else if (key != KeyPress::escapeKey) {
        if (!GlobalHotkeys::usable(key)) return ownStatus_.setText(TRANS("Needs Ctrl, Alt or an F key"), dontSendNotification);
        for (int id = 0; id < ownkeys::Count; ++id)
            if (id != capturingOwn_ && ownkeys::get(id) == key)
                return ownStatus_.setText(TRANS("Same key as %1").replace("%1", ownkeys::name(id)), dontSendNotification);
        ownkeys::set(capturingOwn_, key);
    }
    capturingOwn_ = -1;
    showOwnKeys();
}

bool HotkeysView::keyPressed(const KeyPress& key) {
    if (capturingOwn_ >= 0) {
        takeOwnKey(key);
        return true;
    }
    if (capturing_ < 0) return false;
    const auto index = static_cast<size_t>(capturing_);
    if (key == KeyPress::escapeKey) {
        capturing_ = -1;
        refresh();
        return true;
    }
    if (key == KeyPress::deleteKey || key == KeyPress::backspaceKey) {  // no key (the row stays)
        const Json list = model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
        if (index < list.size()) {
            Json h = list[index];
            h["key"] = "";
            model_.run(Json{{"cmd", "hotkeySet"}, {"index", index}, {"hotkey", h}});
        }
        capturing_ = -1;
        refresh();
        return true;
    }
    if (!GlobalHotkeys::usable(key)) {
        if (index < rows_.size()) rows_[index]->status.setText(TRANS("Needs Ctrl, Alt or an F key"), dontSendNotification);
        return true;
    }
    const Json list = model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
    if (index < list.size()) {
        Json h = list[index];
        h["key"] = key.getTextDescription().toStdString();
        model_.run(Json{{"cmd", "hotkeySet"}, {"index", index}, {"hotkey", h}});
    }
    capturing_ = -1;
    refresh();
    return true;
}

void HotkeysView::focusLost(FocusChangeType) {
    // Capturing stops when the keyboard goes elsewhere (another window, another page). Checked
    // after this event: a click on one of the page's own buttons moves focus within it.
    MessageManager::callAsync([self = SafePointer<HotkeysView>(this)] {
        if (self && self->capturing_ >= 0 && !self->hasKeyboardFocus(true)) {
            self->capturing_ = -1;
            self->refresh();
        }
        if (self && self->capturingOwn_ >= 0 && !self->hasKeyboardFocus(true)) {
            self->capturingOwn_ = -1;
            self->showOwnKeys();
        }
    });
}

void HotkeysView::resized() {
    auto b = getLocalBounds().reduced(12);
    add_.setBounds(b.removeFromTop(30).withWidth(150));
    b.removeFromTop(10);
    empty_.setBounds(b.removeFromTop(30));
    b.removeFromBottom(30 + 34 * ownKeys_.size());
    for (auto& r : rows_) r->setBounds(b.removeFromTop(38));
    ownArea_ = getLocalBounds().reduced(12).removeFromBottom(30 + 34 * ownKeys_.size());
    auto own = ownArea_;
    ownStatus_.setBounds(own.removeFromTop(30).withTrimmedLeft(120));
    for (auto* k : ownKeys_) k->setBounds(own.removeFromTop(34).withTrimmedLeft(120).withWidth(190).reduced(0, 3));
}

void HotkeysView::paint(Graphics& g) {
    g.fillAll(colours::background);
    auto b = ownArea_;
    g.setColour(colours::dim);
    g.setFont(FontOptions(13.0f, Font::bold));
    g.drawText(TRANS("In Faider"), b.removeFromTop(30).withWidth(120), Justification::centredLeft);
    g.setColour(colours::text);
    g.setFont(FontOptions(15.0f));
    for (int id = 0; id < ownkeys::Count; ++id) g.drawText(ownkeys::name(id), b.removeFromTop(34).withWidth(112), Justification::centredLeft);
}

Button* HotkeysView::keyButton(size_t row) { return row < rows_.size() ? &rows_[row]->key : nullptr; }
ComboBox* HotkeysView::actionBox(size_t row) { return row < rows_.size() ? &rows_[row]->action : nullptr; }
ComboBox* HotkeysView::targetBox(size_t row) { return row < rows_.size() ? &rows_[row]->target : nullptr; }
ComboBox* HotkeysView::padBox(size_t row) { return row < rows_.size() ? &rows_[row]->pad : nullptr; }
Label* HotkeysView::statusLabel(size_t row) { return row < rows_.size() ? &rows_[row]->status : nullptr; }

// ---------------------------------------------------------------- MiniMixer

struct MiniMixer::Column : Component {
    uint32_t id = 0;
    Label name;
    Slider fader;
    TextButton mute;
    LedMeter meter;
    void resized() override {
        auto b = getLocalBounds();
        name.setBounds(b.removeFromTop(22));
        b.removeFromTop(4);
        mute.setBounds(b.removeFromBottom(26));
        b.removeFromBottom(4);
        meter.setBounds(b.removeFromRight(10));
        b.removeFromRight(2);
        fader.setBounds(b);
    }
};

std::vector<uint32_t> MiniMixer::chosen() {
    std::vector<uint32_t> out;
    StringArray ids;
    ids.addTokens(settings::get("mini"), ",", "");
    for (const auto& id : ids)
        if (id.trim().isNotEmpty()) out.push_back(static_cast<uint32_t>(id.trim().getLargeIntValue()));
    return out;
}

bool MiniMixer::isChosen(uint32_t node) {
    const auto list = chosen();
    return std::find(list.begin(), list.end(), node) != list.end();
}

void MiniMixer::choose(uint32_t node, bool in) {
    auto list = chosen();
    std::erase(list, node);
    if (in) list.push_back(node);
    StringArray ids;
    for (auto id : list) ids.add(String(id));
    settings::set("mini", ids.joinIntoString(","));
}

MiniMixer::MiniMixer(Model& model) : model_(model) {
    open_.setButtonText(TRANS("Open"));
    open_.onClick = [this] {
        if (onOpen) onOpen();
    };
    pin_.setButtonText(TRANS("Pin"));
    pin_.setClickingTogglesState(true);
    pin_.setColour(TextButton::buttonOnColourId, colours::accent.darker(0.3f));
    pin_.onClick = [this] {
        if (onPin) onPin(pin_.getToggleState());
    };
    addAndMakeVisible(open_);
    addAndMakeVisible(pin_);
    model_.addChangeListener(this);
    refresh();
    startTimerHz(30);
}

MiniMixer::~MiniMixer() { model_.removeChangeListener(this); }

void MiniMixer::setPinned(bool pinned) { pin_.setToggleState(pinned, dontSendNotification); }

uint32_t MiniMixer::stripId(size_t i) const { return i < columns_.size() ? columns_[i]->id : 0; }
Slider* MiniMixer::fader(size_t i) { return i < columns_.size() ? &columns_[i]->fader : nullptr; }
Button* MiniMixer::mute(size_t i) { return i < columns_.size() ? &columns_[i]->mute : nullptr; }
LedMeter* MiniMixer::meter(size_t i) { return i < columns_.size() ? &columns_[i]->meter : nullptr; }

void MiniMixer::refresh() {
    // The chosen strips still in the mix, in the desk's order; else the outputs.
    std::vector<Json> wanted;
    const auto picked = chosen();
    for (uint32_t id : model_.order())
        if (auto n = model_.node(id); n && (*n)["kind"] != "source" &&
                                      (picked.empty() ? (*n)["kind"] == "output" : std::find(picked.begin(), picked.end(), id) != picked.end()))
            wanted.push_back(*n);
    std::string shape;
    for (const Json& n : wanted) shape += std::to_string(n["id"].get<uint32_t>()) + str(n, "name").toStdString() + ";";
    if (shape != shape_) {
        shape_ = shape;
        columns_.clear();
        for (const Json& n : wanted) {
            auto c = std::make_unique<Column>();
            const uint32_t id = n["id"];
            c->id = id;
            c->name.setText(str(n, "name"), dontSendNotification);
            c->name.setJustificationType(Justification::centred);
            c->name.setFont(Font(FontOptions(13.0f)));
            c->name.setColour(Label::backgroundColourId, colours::forNode(n).withAlpha(0.25f));
            c->fader.setSliderStyle(Slider::LinearVertical);
            c->fader.setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            c->fader.setRange(engine::kFaderMin, engine::kFaderMax, 0.1);
            c->fader.setSkewFactorFromMidPoint(-12.0);
            c->fader.setDoubleClickReturnValue(true, 0.0);
            c->fader.setPopupDisplayEnabled(true, true, nullptr);
            c->fader.setTextValueSuffix(" dB");
            c->fader.onValueChange = [this, id, f = &c->fader] { model_.setFader(id, static_cast<float>(f->getValue())); };
            c->mute.setButtonText(TRANS("Mute"));
            c->mute.setClickingTogglesState(true);
            c->mute.setColour(TextButton::buttonOnColourId, colours::hot);
            c->mute.onClick = [this, id, m = &c->mute] { model_.setMute(id, m->getToggleState()); };
            for (Component* comp : std::initializer_list<Component*>{&c->name, &c->fader, &c->mute, &c->meter}) c->addAndMakeVisible(comp);
            addAndMakeVisible(*c);
            columns_.push_back(std::move(c));
        }
        resized();
    }
    const int width = std::max(200, 12 + static_cast<int>(columns_.size()) * (tuning::whole(Tune::MiniWidth) + 6)), height = tuning::whole(Tune::MiniHeight);
    if (width != getWidth() || height != getHeight()) setSize(width, height);
    for (auto& c : columns_)
        if (auto n = model_.node(c->id)) {
            if (!c->fader.isMouseButtonDown()) c->fader.setValue(n->value("fader", 0.0), dontSendNotification);
            c->mute.setToggleState(n->value("muted", false), dontSendNotification);
        }
}

void MiniMixer::timerCallback() {
    if (getPeer() != nullptr && !isShowing()) return;  // (its window hidden)
    const Json meters = model_.meters();
    for (auto& c : columns_) {
        const auto it = meters.find(std::to_string(c->id));
        c->meter.setLevel(it != meters.end() ? it->value("level", 0.0f) : 0.0f);
    }
}

void MiniMixer::resized() {
    auto b = getLocalBounds().reduced(6);
    auto top = b.removeFromTop(26);
    pin_.setBounds(top.removeFromRight(56));
    top.removeFromRight(4);
    open_.setBounds(top.removeFromRight(64));
    b.removeFromTop(6);
    for (auto& c : columns_) {
        c->setBounds(b.removeFromLeft(tuning::whole(Tune::MiniWidth)));
        b.removeFromLeft(6);
    }
}

void MiniMixer::paint(Graphics& g) {
    g.fillAll(colours::background);
    g.setColour(colours::dim);
    g.setFont(Font(FontOptions(13.0f, Font::bold)));
    g.drawText("FAIDER", getLocalBounds().reduced(8, 6).removeFromTop(26), Justification::centredLeft);
}

// ---------------------------------------------------------------- Overlay

namespace {
constexpr int kOverlayPad = 8, kOverlayRow = 26, kOverlayKey = 22;
}

Overlay::Overlay(Model& model) : model_(model) {
    setOpaque(false);
    setAlwaysOnTop(true);
    setWantsKeyboardFocus(false);
    model_.addChangeListener(this);
    refresh();
    startTimerHz(20);
}

Overlay::~Overlay() { model_.removeChangeListener(this); }

Button* Overlay::sceneKey(size_t i) { return i < scenes_.size() ? scenes_[i].get() : nullptr; }

void Overlay::refresh() {
    const std::vector<uint32_t> mics = model_.micChannels();
    const Json scenes = model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array());
    const int most = tuning::whole(Tune::OverlayScenes), width = tuning::whole(Tune::OverlayWidth);
    const std::string shape = Json(mics).dump() + scenes.dump() + std::to_string(most) + "," + std::to_string(width);
    if (shape == shape_ && getWidth() > 0) {
        repaint();  // (a mute or a name)
        return;
    }
    shape_ = shape;
    mics_ = mics;
    levels_.assign(mics_.size(), 0.0f);
    shown_.assign(mics_.size(), -1);
    scenes_.clear();
    for (size_t i = 0; i < scenes.size() && static_cast<int>(i) < most; ++i) {
        auto k = std::make_unique<TextButton>(String::fromUTF8(scenes[i].get<std::string>().c_str()));
        k->setWantsKeyboardFocus(false);
        k->setMouseClickGrabsKeyboardFocus(false);
        k->onClick = [this, name = scenes[i].get<std::string>()] { model_.run(Json{{"cmd", "sceneRecall"}, {"name", name}}); };
        addAndMakeVisible(*k);
        scenes_.push_back(std::move(k));
    }
    const int rows = static_cast<int>(std::max<size_t>(1, mics_.size()));
    setSize(width, kOverlayPad + kOverlayPad + rows * (kOverlayRow + 4) + (scenes_.empty() ? 0 : kOverlayKey + 4));
    resized();
    repaint();
}

void Overlay::timerCallback() {
    if (isOnDesktop()) readLevels();
}

void Overlay::readLevels() {
    const Json meters = model_.meters();
    bool changed = false;
    for (size_t i = 0; i < mics_.size(); ++i) {
        const auto it = meters.find(std::to_string(mics_[i]));
        levels_[i] = it != meters.end() ? it->value("input", 0.0f) : 0.0f;  // (before the fader and mute: seen while muted)
        const float db = toDb(levels_[i]);
        const int shown = roundToInt(jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f) * 200.0f) + (db > static_cast<float>(tuning::get(Tune::OverlayTalk)) ? 1000 : 0);
        if (i < shown_.size() && shown_[i] != shown) {
            shown_[i] = shown;
            changed = true;
        }
    }
    // (a layered window on top: each repaint is copied to the screen whole, so only when it shows something new)
    if (changed) repaint();
}

void Overlay::paint(Graphics& g) {
    const auto r = getLocalBounds().toFloat();
    g.setColour(colours::panel.withAlpha(static_cast<float>(tuning::get(Tune::OverlayOpacity)) / 100.0f));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(colours::line);
    g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);
    if (mics_.empty()) {
        g.setColour(colours::dim);
        g.setFont(Font(FontOptions(12.0f)));
        g.drawText(TRANS("No mic channels"), Rectangle<int>(kOverlayPad, kOverlayPad, getWidth() - 2 * kOverlayPad, kOverlayRow),
                   Justification::centredLeft);
        return;
    }
    int y = kOverlayPad;
    for (size_t i = 0; i < mics_.size(); ++i) {
        auto row = Rectangle<int>(kOverlayPad, y, getWidth() - 2 * kOverlayPad, kOverlayRow);
        y += kOverlayRow + 4;
        const auto n = model_.node(mics_[i]);
        if (!n) continue;
        const bool live = !n->value("muted", false);
        const float db = toDb(levels_[i]);
        const bool talking = db > static_cast<float>(tuning::get(Tune::OverlayTalk));
        const Colour state = live ? colours::good : colours::hot;
        g.setColour(state.withAlpha(talking ? 1.0f : 0.2f));
        g.fillEllipse(static_cast<float>(row.getX()) + 1.0f, static_cast<float>(row.getCentreY()) - 5.0f, 10.0f, 10.0f);
        row.removeFromLeft(18);
        auto tag = row.removeFromRight(64).reduced(0, 3);
        g.setColour(state.withAlpha(talking || !live ? 0.95f : 0.5f));
        g.fillRoundedRectangle(tag.toFloat(), 3.0f);
        g.setColour(Colours::black);
        g.setFont(Font(FontOptions(11.0f, Font::bold)));
        g.drawText(live ? TRANS("LIVE") : TRANS("MUTED"), tag, Justification::centred);
        row.removeFromRight(6);
        auto meter = row.removeFromBottom(4);
        g.setColour(colours::text);
        g.setFont(Font(FontOptions(13.0f)));
        g.drawFittedText(str(*n, "name"), row, Justification::centredLeft, 1, 0.8f);
        g.setColour(colours::background);
        g.fillRect(meter);
        g.setColour(live ? colours::good : colours::dim);
        g.fillRect(meter.withWidth(roundToInt(static_cast<float>(meter.getWidth()) * jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f))));
    }
}

void Overlay::resized() {
    const int rows = static_cast<int>(std::max<size_t>(1, mics_.size()));
    auto b = Rectangle<int>(kOverlayPad, kOverlayPad + rows * (kOverlayRow + 4), getWidth() - 2 * kOverlayPad, kOverlayKey);
    const int n = static_cast<int>(scenes_.size());
    if (n == 0) return;
    const int w = (b.getWidth() - (n - 1) * 4) / n;
    for (auto& k : scenes_) {
        k->setBounds(b.removeFromLeft(w));
        b.removeFromLeft(4);
    }
}

void Overlay::mouseDown(const MouseEvent& e) { dragger_.startDraggingComponent(this, e); }
void Overlay::mouseDrag(const MouseEvent& e) { dragger_.dragComponent(this, e, nullptr); }
void Overlay::mouseUp(const MouseEvent&) {
    if (onMoved) onMoved(getScreenPosition());
}

// ---------------------------------------------------------------- Light

Light Light::of(const Json& j) {
    return {j.value("live", false), j.value("talking", false), j.value("recording", false), j.value("held", false)};
}

Light Light::now(Model& model) { return of(model.controller().handle(Json{{"cmd", "light"}})); }

// ---------------------------------------------------------------- SettingsView (General)

// ---------------------------------------------------------------- PreflightView

struct PreflightView::Row : Component {
    bool ok = true;
    Label text;
    TextButton fix;
    Json commands;
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        b.removeFromLeft(22);
        fix.setBounds(b.removeFromRight(150));
        text.setBounds(b);
    }
    void paint(Graphics& g) override {
        g.setColour(ok ? colours::good : colours::hot);
        g.fillEllipse(Rectangle<float>(8.0f, getHeight() / 2.0f - 5.0f, 10.0f, 10.0f));
    }
};

bool PreflightView::atStart() { return settings::getInt("preflightAtStart", 1) != 0; }

PreflightView::PreflightView(Model& model) : model_(model) {
    run_.setButtonText(TRANS("Run"));
    run_.onClick = [this] { run(); };
    atStart_.setButtonText(TRANS("At start"));
    atStart_.setToggleState(atStart(), dontSendNotification);
    atStart_.onClick = [this] { settings::set("preflightAtStart", atStart_.getToggleState() ? 1 : 0); };
    addAndMakeVisible(run_);
    addAndMakeVisible(atStart_);
}

int PreflightView::run() {
    rows_.clear();
    int failed = 0;
    Json checks = model_.controller().handle(Json{{"cmd", "preflight"}}).value("checks", Json::array());
    if (moreChecks)
        for (const Json& k : moreChecks()) checks.push_back(k);
    for (const Json& k : checks) {
        auto r = std::make_unique<Row>();
        r->ok = k.value("ok", true);
        failed += r->ok ? 0 : 1;
        r->text.setText(String::fromUTF8(k.value("text", "").c_str()), dontSendNotification);
        r->commands = k.value("commands", Json::array());
        r->fix.setButtonText(String::fromUTF8(k.value("fix", "").c_str()));
        r->fix.setVisible(!r->ok && !r->commands.empty());
        r->fix.onClick = [this, commands = r->commands] {
            for (const Json& c : commands) {
                if (c.contains("open")) {
                    const String where = String::fromUTF8(c["open"].get<std::string>().c_str());
                    if (where.startsWith("http")) URL(where).launchInDefaultBrowser();
                    else if (openPage) openPage(where);
                } else {
                    model_.run(c);
                }
            }
            MessageManager::callAsync([self = SafePointer<PreflightView>(this)] { if (self) self->run(); });  // (this row is rebuilt)
        };
        r->addAndMakeVisible(r->text);
        r->addChildComponent(r->fix);
        addAndMakeVisible(*r);
        rows_.push_back(std::move(r));
    }
    resized();
    repaint();
    return failed;
}

Button* PreflightView::fixButton(size_t i) { return i < rows_.size() && rows_[i]->fix.isVisible() ? &rows_[i]->fix : nullptr; }
String PreflightView::rowText(size_t i) const { return i < rows_.size() ? rows_[i]->text.getText() : String(); }

void PreflightView::resized() {
    auto b = getLocalBounds().reduced(12);
    auto top = b.removeFromTop(28);
    run_.setBounds(top.removeFromLeft(110));
    top.removeFromLeft(12);
    atStart_.setBounds(top.removeFromLeft(140));
    b.removeFromTop(8);
    for (auto& r : rows_) r->setBounds(b.removeFromTop(34));
}

void PreflightView::paint(Graphics& g) { g.fillAll(colours::background); }

SettingsView::SettingsView() {
    // Updates.
    updateLabel_.setText(TRANS("Updates"), dontSendNotification);
    showAsioLogo(asioLogo_);
    addAndMakeVisible(asioLogo_);
    updateState_.setColour(Label::textColourId, colours::dim);
    updateCheck_.setButtonText(TRANS("Check for updates"));
    updateCheck_.setToggleState(settings::getInt("updateCheck", 1) != 0, dontSendNotification);
    updateCheck_.onClick = [this] { settings::set("updateCheck", updateCheck_.getToggleState() ? 1 : 0); };
    checkNow_.setButtonText(TRANS("Check now"));
    checkNow_.onClick = [this] { checkUpdates(false); };
    download_.setButtonText(TRANS("Download"));
    download_.onClick = [this] {
        if (latest_.url.isNotEmpty()) URL(latest_.url).launchInDefaultBrowser();
    };
    for (Component* c : std::initializer_list<Component*>{&updateLabel_, &updateCheck_, &checkNow_, &updateState_}) addAndMakeVisible(c);
    addChildComponent(download_);
    updateState_.setText(TRANS("Faider %1").replace("%1", FAIDER_VERSION), dontSendNotification);

    languageLabel_.setText(TRANS("Language"), dontSendNotification);
    keptLabel_.setText(TRANS("Settings file"), dontSendNotification);
    for (Label* l : {&note_, &kept_}) l->setColour(Label::textColourId, colours::dim);
    kept_.setText(settings::where().getFullPathName(), dontSendNotification);
    kept_.setMinimumHorizontalScale(0.6f);
    openFolder_.setButtonText(TRANS("Open folder"));
    openFolder_.onClick = [] {
        const File folder = settings::where().getParentDirectory();
        folder.createDirectory();
        folder.startAsProcess();
    };
    const String now = language::chosen();
    int item = 1;
    for (const auto& e : language::all()) {
        language_.addItem(String::fromUTF8(e.name), item);
        if (now == e.code) language_.setSelectedId(item, dontSendNotification);
        ++item;
    }
    language_.onChange = [this] {
        const int i = language_.getSelectedItemIndex();
        if (i < 0) return;
        language::choose(language::all()[static_cast<size_t>(i)].code);
        note_.setText(TRANS("Applies after restart"), dontSendNotification);
        restart_.setVisible(restartNow != nullptr);
    };
    restart_.setButtonText(TRANS("Restart now"));
    restart_.onClick = [this] {
        if (restartNow) restartNow();
    };
    addChildComponent(restart_);
    reportLabel_.setText(TRANS("Problem report"), dontSendNotification);
    reportState_.setColour(Label::textColourId, colours::dim);
    report_.setButtonText(TRANS("Save report..."));
    report_.onClick = [this] {
        const File where = File::getSpecialLocation(File::userDesktopDirectory).getChildFile("Faider report.zip");
        chooser_ = std::make_unique<FileChooser>(TRANS("Save report..."), where, "*.zip");
        chooser_->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
                              [this](const FileChooser& fc) {
                                  if (fc.getResult() == File()) return;
                                  const File zip = fc.getResult().withFileExtension("zip");
                                  const String error = saveReport(zip);
                                  reportState_.setText(error.isEmpty() ? zip.getFullPathName() : error, dontSendNotification);
                                  if (error.isEmpty()) zip.revealToUser();
                              });
    };
    for (Component* c : std::initializer_list<Component*>{&reportLabel_, &report_, &reportState_}) addAndMakeVisible(c);
    warnMuted_.setButtonText(TRANS("Warn when talking while muted"));
    warnMuted_.setToggleState(settings::getInt("warnMutedTalk", 1) != 0, dontSendNotification);
    warnMuted_.onClick = [this] { settings::set("warnMutedTalk", warnMuted_.getToggleState() ? 1 : 0); };
    for (Component* c : std::initializer_list<Component*>{&languageLabel_, &language_, &note_, &keptLabel_, &kept_, &openFolder_, &warnMuted_})
        addAndMakeVisible(c);
    noticesLabel_.setText(TRANS("Notices"), dontSendNotification);
    addAndMakeVisible(noticesLabel_);
    for (const auto& [kind, label] : {std::pair<const char*, String>{"devices", TRANS("Devices")}, {"clip", TRANS("Clipping")},
                                      {"scenes", TRANS("Scenes")}, {"undo", TRANS("Undo and redo")}}) {
        auto* t = notices_.add(new ToggleButton(label));
        t->setToggleState(Notices::enabled(kind), dontSendNotification);
        t->onClick = [t, k = String(kind)] { Notices::enable(k, t->getToggleState()); };
        addAndMakeVisible(t);
    }

    tips_.setButtonText(TRANS("Tips"));
    tips_.setToggleState(tips::on(), dontSendNotification);
    tips_.onClick = [this] { tips::setOn(tips_.getToggleState()); };
    tipsAgain_.setButtonText(TRANS("Show again"));
    tipsAgain_.onClick = [this] {
        tips::showAgain();
        tips_.setToggleState(true, dontSendNotification);
    };
    for (Component* c : std::initializer_list<Component*>{&tips_, &tipsAgain_}) addAndMakeVisible(c);
    startLabel_.setText(TRANS("Start with Windows"), dontSendNotification);
    startWithWindows_.setButtonText(TRANS("In the tray"));
    startWithWindows_.setToggleState(windows::startup::enabled(startupName), dontSendNotification);
    startWithWindows_.onClick = [this] {
        const String exe = File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
        const String command = "\"" + exe + "\" --tray";
        if (!windows::startup::set(startupName, command.toWideCharPointer(), startWithWindows_.getToggleState()))
            startWithWindows_.setToggleState(windows::startup::enabled(startupName), dontSendNotification);
    };
    boostLabel_.setText(TRANS("Windows audio"), dontSendNotification);
    boostState_.setColour(Label::textColourId, colours::dim);
    boost_.setButtonText(TRANS("Boost"));
    unboost_.setButtonText(TRANS("Back to normal"));
    for (auto* b : {&boost_, &unboost_}) {
        const bool back = b == &unboost_;
        b->onClick = [this, back] {
            settings::set("boostWanted", back ? 0 : 1);
            boostState_.setText(TRANS("Waiting for Windows..."), dontSendNotification);
            void* owner = getPeer() ? getPeer()->getNativeHandle() : nullptr;
            windows::boost::start(back, settings::getInt("boostPin", 0) != 0, owner, [safe = SafePointer<SettingsView>(this), back](int code) {
                MessageManager::callAsync([safe, back, code] {
                    if (!safe) return;
                    safe->showBoost();
                    if (code != windows::boost::ok)
                        safe->boostState_.setText(TRANS(windows::boost::describe(code, back)), dontSendNotification);
                });
            });
        };
    }
    pin_.setButtonText(TRANS("Pin to one core"));
    pin_.setToggleState(settings::getInt("boostPin", 0) != 0, dontSendNotification);
    pin_.onClick = [this] { settings::set("boostPin", pin_.getToggleState() ? 1 : 0); };  // (from the next Boost)
    for (Component* c : std::initializer_list<Component*>{&startLabel_, &startWithWindows_, &boostLabel_, &boostState_, &boost_, &unboost_, &pin_})
        addAndMakeVisible(c);
    showBoost();
}

String SettingsView::saveReport(const File& zip) {
    const File folder = settings::where().getParentDirectory();
    ZipFile::Builder builder;
    auto newest = [](const File& dir, const String& pattern, int count) {
        Array<File> files = dir.findChildFiles(File::findFiles, false, pattern);
        std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
        files.removeRange(count, files.size());
        return files;
    };
    for (const File& f : newest(folder.getChildFile("logs"), "*", 3)) builder.addFile(f, 9, "logs/" + f.getFileName());
    for (const File& f : newest(folder.getChildFile("crashes"), "*", 1)) builder.addFile(f, 9, "crashes/" + f.getFileName());
    if (settings::where().existsAsFile()) builder.addFile(settings::where(), 9, settings::where().getFileName());
    const String versions = "Faider " + String(FAIDER_VERSION) + "\n" + SystemStats::getOperatingSystemName() + "\n" +
                            SystemStats::getCpuModel() + ", " + String(SystemStats::getNumCpus()) + " threads, " +
                            String(SystemStats::getMemorySizeInMegabytes()) + " MB\n";
    MemoryBlock text(versions.toRawUTF8(), versions.getNumBytesAsUTF8());
    builder.addEntry(new MemoryInputStream(text, true), 9, "versions.txt", Time::getCurrentTime());
    zip.deleteFile();
    FileOutputStream out(zip);
    if (out.failedToOpen()) return TRANS("Not saved") + ": " + out.getStatus().getErrorMessage();
    if (!builder.writeToStream(out, nullptr)) return TRANS("Not saved");
    out.flush();
    return out.getStatus().wasOk() ? String() : TRANS("Not saved") + ": " + out.getStatus().getErrorMessage();
}

void SettingsView::showBoost() {
    const auto s = windows::boost::read();
    String state = s.pid == 0 ? TRANS("Not running") : TRANS("Priority: %1").replace("%1", TRANS(windows::boost::priorityName(s.priority)));
    if (s.pinnedCore >= 0) state += ", " + TRANS("core %1").replace("%1", String(s.pinnedCore));
    boostState_.setText(state, dontSendNotification);
    boost_.setEnabled(!windows::boost::isBoosted(s.priority));
    unboost_.setEnabled(s.priority != windows::boost::Priority::normal || s.pinnedCore >= 0);
}

void SettingsView::resized() {
    auto b = getLocalBounds().reduced(12);
    auto row = b.removeFromTop(30);
    languageLabel_.setBounds(row.removeFromLeft(160));
    language_.setBounds(row.removeFromLeft(240));
    row.removeFromLeft(12);
    restart_.setBounds(row.removeFromLeft(130));
    note_.setBounds(b.removeFromTop(30));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    keptLabel_.setBounds(row.removeFromLeft(160));
    openFolder_.setBounds(row.removeFromRight(150));
    kept_.setBounds(row.withTrimmedRight(8));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    warnMuted_.setBounds(row.removeFromLeft(400));
    tips_.setBounds(row.removeFromLeft(100));
    tipsAgain_.setBounds(row.removeFromLeft(120));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    noticesLabel_.setBounds(row.removeFromLeft(160));
    for (auto* t : notices_) t->setBounds(row.removeFromLeft(130));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    startLabel_.setBounds(row.removeFromLeft(160));
    startWithWindows_.setBounds(row.removeFromLeft(200));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    boostLabel_.setBounds(row.removeFromLeft(160));
    boost_.setBounds(row.removeFromLeft(110));
    row.removeFromLeft(8);
    unboost_.setBounds(row.removeFromLeft(140));
    row.removeFromLeft(12);
    pin_.setBounds(row.removeFromLeft(170));
    boostState_.setBounds(row);
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    updateLabel_.setBounds(row.removeFromLeft(160));
    updateCheck_.setBounds(row.removeFromLeft(200));
    checkNow_.setBounds(row.removeFromLeft(110));
    row.removeFromLeft(12);
    download_.setBounds(row.removeFromRight(110));
    updateState_.setBounds(row.withTrimmedRight(8));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    reportLabel_.setBounds(row.removeFromLeft(160));
    report_.setBounds(row.removeFromLeft(140));
    row.removeFromLeft(12);
    reportState_.setBounds(row);
    asioLogo_.setBounds(b.removeFromBottom(150).removeFromRight(160));  // (what the rows leave)
}

void SettingsView::checkUpdates(bool quiet) {
    if (checker_.busy()) return;
    if (!quiet) updateState_.setText(TRANS("Checking..."), dontSendNotification);
    checker_.check([this, quiet](update::Release r, String error) { showRelease(r, error, quiet); });
}

void SettingsView::showRelease(const update::Release& latest, const String& error, bool quiet) {
    if (error.isEmpty()) update::markChecked();
    const bool newer = latest.version.isNotEmpty() && update::newer(latest.version, FAIDER_VERSION);
    if (newer) latest_ = latest;
    download_.setVisible(newer);
    if (newer) {
        updateState_.setText(TRANS("Faider %1 is out").replace("%1", latest.version), dontSendNotification);
        if (onNewVersion) onNewVersion(latest.version);
    } else if (!quiet) {
        updateState_.setText(error.isNotEmpty() ? TRANS("Couldn't check") + ": " + error : TRANS("Up to date"), dontSendNotification);
    }
}

void SettingsView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- SettingsPanel

SettingsPanel::SettingsPanel() {
    missing_.setText(TRANS("Unavailable"), dontSendNotification);
    missing_.setColour(Label::textColourId, colours::dim);
    missing_.setJustificationType(Justification::centred);
    addChildComponent(missing_);
    addChildComponent(tip_);
    find_.setTextToShowWhenEmpty(TRANS("Find"), colours::dim);
    find_.setFont(Font(FontOptions(15.0f)));
    find_.setColour(TextEditor::backgroundColourId, colours::background);
    find_.setColour(TextEditor::outlineColourId, colours::line);
    find_.onTextChange = [this] { resized(); };
    find_.onReturnKey = [this] {  // (the first page left)
        for (auto& p : pages_)
            if (p.button->isVisible()) return show(p.id);
    };
    find_.onEscapeKey = [this] {
        find_.clear();
        resized();
    };
    addAndMakeVisible(find_);
    tip_.onChange = [this] { resized(); };
}

namespace {
// A page in the Settings list: its name at the left, the chosen one filled.
struct PageKey : TextButton {
    using TextButton::TextButton;
    void paintButton(Graphics& g, bool over, bool) override {
        const auto box = getLocalBounds().toFloat();
        if (getToggleState() || over) {
            g.setColour(getToggleState() ? colours::accent : colours::raised.withAlpha(0.6f));
            g.fillRoundedRectangle(box, 4.0f);
        }
        g.setColour(getToggleState() ? colours::on(colours::accent) : colours::text);
        g.setFont(Font(FontOptions(16.0f, Font::bold)));
        g.drawFittedText(getButtonText(), getLocalBounds().reduced(12, 0), Justification::centredLeft, 1, 0.7f);
    }
};
}  // namespace

void SettingsPanel::addPage(const String& group, const String& id, const String& title, const String& words, Component* view) {
    Page p;
    p.group = group;
    p.id = id;
    p.title = title;
    p.words = words;
    p.view = view;
    p.button = std::make_unique<PageKey>(title);
    p.button->onClick = [this, id] { show(id); };
    addAndMakeVisible(*p.button);
    pages_.push_back(std::move(p));
    if (current_.isEmpty()) show(id);
    resized();
}

std::vector<std::array<String, 3>> SettingsPanel::pages() const {
    std::vector<std::array<String, 3>> out;
    for (const auto& p : pages_) out.push_back({p.id, p.title, p.words});
    return out;
}

void SettingsPanel::setPageView(const String& id, Component* view) {
    for (auto& p : pages_)
        if (p.id == id) {
            if (p.view && p.view->getParentComponent() == this) removeChildComponent(p.view);
            p.view = view;
        }
    if (current_ == id) show(id);
}

void SettingsPanel::show(const String& id) {
    const Page* chosen = nullptr;
    for (auto& p : pages_) {
        const bool it = p.id == id;
        p.button->setToggleState(it, dontSendNotification);
        if (it) chosen = &p;
        else if (p.view && p.view->getParentComponent() == this) removeChildComponent(p.view);
    }
    if (!chosen) return;
    current_ = id;
    missing_.setVisible(chosen->view == nullptr);
    if (chosen->view) addAndMakeVisible(chosen->view);
    if (isShowing()) tip_.offer(id);  // (a page picked here; openTool offers it otherwise)
    else tip_.dismiss();
    tip_.toFront(false);
    resized();
}

Button* SettingsPanel::pageButton(const String& id) {
    for (auto& p : pages_)
        if (p.id == id) return p.button.get();
    return nullptr;
}

void SettingsPanel::resized() {
    auto b = getLocalBounds();
    auto side = b.removeFromLeft(kSide).reduced(12, 14);
    find_.setBounds(side.removeFromTop(32));
    find_.setIndents(8, 7);
    // The pages whose title or words have every word typed, under their group's name.
    const auto words = StringArray::fromTokens(find_.getText().toLowerCase(), " ", "");
    headings_.clear();
    for (auto& p : pages_) {
        const String hay = (p.title + " " + p.words).toLowerCase();
        const bool shown = std::all_of(words.begin(), words.end(), [&](const String& w) { return hay.contains(w); });
        p.button->setVisible(shown);
        if (!shown) continue;
        if (headings_.empty() || headings_.back().first != p.group) {
            side.removeFromTop(12);
            headings_.push_back({p.group, side.removeFromTop(24).getY()});
        }
        p.button->setBounds(side.removeFromTop(34));
        side.removeFromTop(2);
    }
    if (tip_.isVisible()) tip_.setBounds(b.removeFromBottom(TipBar::kHeight));
    for (auto& p : pages_)
        if (p.id == current_ && p.view) p.view->setBounds(b);
    missing_.setBounds(b);
    repaint();
}

void SettingsPanel::paint(Graphics& g) {
    g.fillAll(colours::background);
    g.setColour(colours::panel.interpolatedWith(colours::background, 0.35f));
    g.fillRect(getLocalBounds().removeFromLeft(kSide));
    g.setColour(colours::dim);
    g.setFont(Font(FontOptions(14.0f)));
    for (const auto& [name, y] : headings_) g.drawText(name, 24, y, kSide - 36, 24, Justification::centredLeft);
}

// ---------------------------------------------------------------- MainComponent

// The Settings window (the panel stays the console's: closing hides it). It opens at its own size
// (the panel is sized first, then the window fits round it), and can't be made smaller than a
// usable minimum.
struct MainComponent::ToolWindow : DocumentWindow {
    String tool;
    ToolWindow(const String& name, const String& title, Component& view, Rectangle<int> size, bool onDesktop = true)
        : DocumentWindow(title, colours::background, DocumentWindow::closeButton, onDesktop), tool(name) {
        setUsingNativeTitleBar(true);
        view.setSize(size.getWidth(), size.getHeight());
        setContentNonOwned(&view, true);  // (the window to the view's size, not the view to the window's)
        setResizable(true, false);
        setResizeLimits(std::min(760, size.getWidth()), std::min(420, size.getHeight()), 4000, 3000);
        centreWithSize(getWidth(), getHeight());
        themeTitleBar(*this);
    }
    void closeButtonPressed() override { setVisible(false); }
};

Rectangle<int> MainComponent::toolSize(const String&) { return {0, 0, 1160, 700}; }

Rectangle<int> MainComponent::toolWindowContentSize(const String& tool) {
    ToolWindow window(tool, tool, settingsPanel_, toolSize(tool), false);  // (never on the desktop: nothing shows)
    const auto size = window.getContentComponent()->getBounds();
    window.clearContentComponent();
    return size;
}

MainComponent::MainComponent(Model& model, std::string scanTool, std::string info)
    : model_(model), info_(std::move(info)), mixer_(model), devices_(model),
      plugins_(model, std::move(scanTool)), midi_(model), recording_(model), hotkeys_(model), preflight_(model) {
    // Settings: a page each (Audio arrives with what it works on: setAudioSystem).
    const String sound = TRANS("Sound"), control = TRANS("Control");
    settingsPanel_.addPage(sound, "audio", TRANS("Audio"), "clock asio buffer rate sample built-in streams drift vb-cable cable restart", nullptr);
    settingsPanel_.addPage(sound, "recording", TRANS("Recording"), "record folder file name format wav flac mp3 ffmpeg", &recording_);
    settingsPanel_.addPage(sound, "devices", TRANS("Devices"), "volume mute default format sync rate sample windows", &devices_);
    settingsPanel_.addPage(sound, "preflight", TRANS("Check"), "pre-flight preflight problems fix defaults cable solo", &preflight_);
    settingsPanel_.addPage(control, "hotkeys", TRANS("Hotkeys"), "keys keyboard push to talk global", &hotkeys_);
    settingsPanel_.addPage(control, "midi", TRANS("MIDI"), "controller learn mapping", &midi_);
    settingsPanel_.addPage("Faider", "general", TRANS("General"), "language settings file warn muted talking notices tips updates boost start report", &settings_);
    settingsPanel_.addPage("Faider", "appearance", TRANS("Appearance"), "theme zoom colours strip width plugin panel height show pan solo record loudness", &appearance_);
    settingsPanel_.addPage("Faider", "plugins", TRANS("Plugins"), "scan vst3 clap lv2 folders", &plugins_);
    settingsPanel_.addPage("Faider", "advanced", TRANS("Advanced"), "meters peak hold colour talking muted clipping notices glide removed overlay width opacity mini versions logs history close tray", &advanced_);
    settingsPanel_.show("general");
    appearance_.onDesk = [this] { mixer_.applyLook(); };
    preflight_.openPage = [this](const String& page) { openTool(page); };
    midi_.onMap = [this] {
        mixer_.setMapping(true);
        if (auto* top = getTopLevelComponent()) top->toFront(true);
    };
    settingsPanel_.setSize(toolSize("settings").getWidth(), toolSize("settings").getHeight());
    mixer_.onTool = [this](const String& tool) {
        if (tool == "manual") {  // (the manual's page, in the browser)
            URL(kManualUrl).launchInDefaultBrowser();
            return;
        }
        if (tool == "mini" || tool == "overlay") {
            if (onWindow) onWindow(tool);
            return;
        }
        if (tool == "find") return openPalette();
        openTool(tool);
    };
    mixer_.scanTool = plugins_.tool();
    mixer_.onScan = [this] {
        openTool("plugins");
        plugins_.scan();
    };
    addAndMakeVisible(mixer_);
    addChildComponent(palette_);
    addChildComponent(notices_);
    addChildComponent(tip_);
    tip_.onChange = [this] { resized(); };
    setWantsKeyboardFocus(true);
    status_.setColour(Label::textColourId, colours::dim);
    status_.setText(info_, dontSendNotification);
    addAndMakeVisible(status_);
    model_.addChangeListener(this);
    setSize(1280, 760);
}

MainComponent::~MainComponent() {
    tools_.clear();
    model_.removeChangeListener(this);
}

void MainComponent::openTool(const String& tool) {
    const String page = tool == "settings" ? String("general") : tool;
    settingsPanel_.show(page);
    if (page == "audio" && audio_) audio_->refresh();
    if (page == "midi") midi_.refresh();
    if (page == "devices") devices_.refresh();
    if (page == "hotkeys") hotkeys_.refresh();
    if (page == "advanced") advanced_.show();
    if (page == "preflight") preflight_.run();
    const String title = TRANS("Settings");
    settingsPanel_.tip().offer(page);
    if (showTool) return showTool(settingsPanel_, title);
    if (!tools_.empty()) {
        tools_.front()->setVisible(true);
        tools_.front()->toFront(true);
        return;
    }
    tools_.push_back(std::make_unique<ToolWindow>("settings", title, settingsPanel_, toolSize("settings")));
    tools_.back()->setVisible(true);
}

void MainComponent::setAudioSystem(AudioSystem* system) {
    settingsPanel_.setPageView("audio", nullptr);  // (the old view goes: the panel lets go of it first)
    audio_ = system ? std::make_unique<AudioView>(*system) : nullptr;
    if (audio_)
        audio_->colourOf = [this](const String& name) {
            for (const Json& n : model_.graph()["nodes"])
                if (str(n, "name") == name) {  // (a source: the strip it feeds)
                    for (const Json& e : model_.graph()["edges"])
                        if (n["kind"] == "source" && e["from"] == n["id"] && !e.value("key", false))
                            if (const auto to = model_.node(e["to"]); to && (*to)["kind"] == "channel") return colours::forNode(*to);
                    return colours::forNode(n);
                }
            return colours::dim;
        };
    settingsPanel_.setPageView("audio", audio_.get());
}
void MainComponent::changeListenerCallback(ChangeBroadcaster*) {
    // An error in red; else a note (plain); else what the console runs on.
    const auto& error = model_.lastError();
    const auto& note = model_.lastNote();
    status_.setColour(Label::textColourId, !error.empty() ? colours::hot : !note.empty() ? colours::text : colours::dim);
    status_.setText(!error.empty() ? String::fromUTF8(error.c_str()) : !note.empty() ? String::fromUTF8(note.c_str()) : String(info_),
                    dontSendNotification);
}

void MainComponent::resized() {
    auto b = getLocalBounds();
    status_.setBounds(b.removeFromBottom(24).reduced(8, 2));
    if (tip_.isVisible()) tip_.setBounds(b.removeFromBottom(TipBar::kHeight));
    mixer_.setBounds(b);
    const int rows = static_cast<int>(palette_.shown().size());
    palette_.setBounds(Rectangle<int>(0, 0, std::min(560, getWidth() - 32), 48 + rows * 28).withCentre({getWidth() / 2, 0}).withY(60));
    const int h = static_cast<int>(notices_.count()) * Notices::kHeight;
    notices_.setBounds(getWidth() - 360, b.getBottom() - h - 8, 344, h);
}
void MainComponent::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- Notices

Notices::Notices() {
    setInterceptsMouseClicks(false, false);
    setVisible(false);
}

bool Notices::enabled(const String& kind) { return settings::getInt("notice." + kind, 1) != 0; }
void Notices::enable(const String& kind, bool on) { settings::set("notice." + kind, on ? 1 : 0); }

void Notices::add(const String& kind, const String& text, bool problem) {
    if (!enabled(kind)) return;
    shown_.push_back({text, problem, Time::getMillisecondCounter()});
    while (static_cast<int>(shown_.size()) > tuning::whole(Tune::NoticeCount)) shown_.erase(shown_.begin());
    setVisible(true);
    if (auto* p = getParentComponent()) p->resized();
    repaint();
    startTimer(250);
}

void Notices::timerCallback() {
    const uint32 now = Time::getMillisecondCounter();
    const size_t before = shown_.size();
    const auto keep = static_cast<uint32>(tuning::get(Tune::NoticeTime) * 1000.0);
    std::erase_if(shown_, [&](const Shown& s) { return now - s.at > keep; });
    if (shown_.size() == before) return;
    if (shown_.empty()) {
        stopTimer();
        setVisible(false);
    }
    if (auto* p = getParentComponent()) p->resized();
    repaint();
}

void Notices::paint(Graphics& g) {
    g.setFont(FontOptions(13.0f));
    for (size_t i = 0; i < shown_.size(); ++i) {
        const auto box = Rectangle<int>(0, static_cast<int>(i) * kHeight, getWidth(), kHeight).reduced(0, 2).toFloat();
        g.setColour(colours::raised);
        g.fillRoundedRectangle(box, 5.0f);
        g.setColour(shown_[i].problem ? colours::hot : colours::accent);
        g.fillRoundedRectangle(box.withWidth(4.0f), 2.0f);
        g.setColour(colours::text);
        g.drawText(shown_[i].text, box.reduced(12.0f, 0.0f), Justification::centredLeft, true);
    }
}

// ---------------------------------------------------------------- Palette

Palette::Palette() {
    box_.setTextToShowWhenEmpty(TRANS("Find"), colours::dim);
    box_.setFont(FontOptions(16.0f));
    box_.addListener(this);
    addAndMakeVisible(box_);
    setWantsKeyboardFocus(false);
    setVisible(false);
}

void Palette::open(std::vector<Item> items) {
    items_ = std::move(items);
    box_.clear();
    filter();
    setVisible(true);
    toFront(false);
    box_.grabKeyboardFocus();
}

void Palette::close() {
    setVisible(false);
    if (auto* p = getParentComponent()) p->grabKeyboardFocus();
}

void Palette::filter() {
    const auto words = StringArray::fromTokens(box_.getText().toLowerCase(), " ", "");
    shown_.clear();
    for (size_t i = 0; i < items_.size() && shown_.size() < static_cast<size_t>(kMax); ++i) {
        const String hay = (items_[i].title + " " + items_[i].words).toLowerCase();
        bool all = true;
        for (const auto& w : words) all &= w.isEmpty() || hay.contains(w);
        if (all) shown_.push_back(i);
    }
    selected_ = 0;
    if (auto* p = getParentComponent()) resized(), p->resized();
    repaint();
}

void Palette::runSelected() {
    if (selected_ < 0 || static_cast<size_t>(selected_) >= shown_.size()) return;
    auto run = items_[shown_[static_cast<size_t>(selected_)]].run;
    close();
    if (run) run();
}

bool Palette::keyPressed(const KeyPress& key) {
    if (key == KeyPress::downKey || key == KeyPress::upKey) {
        const int n = static_cast<int>(shown_.size());
        if (n > 0) selected_ = (selected_ + (key == KeyPress::downKey ? 1 : n - 1)) % n;
        repaint();
        return true;
    }
    return false;
}

void Palette::resized() { box_.setBounds(getLocalBounds().removeFromTop(40).reduced(6)); }

void Palette::paint(Graphics& g) {
    g.setColour(colours::panel);
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 6.0f);
    g.setColour(colours::line);
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 6.0f, 1.0f);
    g.setFont(FontOptions(14.0f));
    for (size_t r = 0; r < shown_.size(); ++r) {
        const auto row = Rectangle<int>(0, 40 + static_cast<int>(r) * kRow, getWidth(), kRow).reduced(6, 1);
        if (static_cast<int>(r) == selected_) {
            g.setColour(colours::raised);
            g.fillRoundedRectangle(row.toFloat(), 4.0f);
        }
        g.setColour(colours::text);
        g.drawText(items_[shown_[r]].title, row.reduced(8, 0), Justification::centredLeft);
    }
}

void Palette::mouseUp(const MouseEvent& e) {
    const int r = (e.y - 40) / kRow;
    if (e.y >= 40 && r >= 0 && static_cast<size_t>(r) < shown_.size()) {
        selected_ = r;
        runSelected();
    }
}

void MainComponent::openPalette() {
    std::vector<Palette::Item> items;
    auto add = [&](const String& title, const String& words, std::function<void()> run) { items.push_back({title, words, std::move(run)}); };
    const String settingsWord = TRANS("Settings");
    for (const auto& [id, title, words] : settingsPanel_.pages()) add(settingsWord + ": " + title, words, [this, page = id] { openTool(page); });
    add(TRANS("Mini mixer"), "tray window", [this] { if (onWindow) onWindow("mini"); });
    add(TRANS("Overlay"), "game window", [this] { if (onWindow) onWindow("overlay"); });
    add(TRANS("Manual"), "help guide", [] { URL(kManualUrl).launchInDefaultBrowser(); });
    add(TRANS("MIDI map"), "midi learn controller", [this] { mixer_.setMapping(!mixer_.mapping()); });
    add(TRANS("Simple"), "mode", [this] { mixer_.setSimple(true); });
    add(TRANS("Pro"), "mode", [this] { mixer_.setSimple(false); });
    add(TRANS("Undo"), "", [this] { model_.undo(); });
    add(TRANS("Redo"), "", [this] { model_.redo(); });
    add(TRANS("Record all"), "recording every strip multitrack", [this] { model_.run(Json{{"cmd", "recordAll"}}); });
    add(TRANS("Stop all recordings"), "recording", [this] { model_.run(Json{{"cmd", "recordAllStop"}}); });
    add(TRANS("Save instant replay"), "replay recording", [this] { model_.run(Json{{"cmd", "replaySave"}}); });
    const Json scenes = model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array());
    for (const Json& s : scenes) {
        const std::string name = s.get<std::string>();
        add(TRANS("Scene") + ": " + String::fromUTF8(name.c_str()), "recall", [this, name] { model_.run(Json{{"cmd", "sceneRecall"}, {"name", name}}); });
        add(TRANS("Delete scene") + ": " + String::fromUTF8(name.c_str()), "remove scene", [this, name] { mixer_.deleteScene(name); });
    }
    for (const char* kind : {"channel", "bus", "output"})
        for (const Json& n : model_.nodes(kind)) {
            const uint32_t id = n["id"];
            const String name = String::fromUTF8(n["name"].get<std::string>().c_str());
            const bool muted = n.value("muted", false), solo = n.value("solo", false), on = n.value("active", true);
            add((muted ? TRANS("Unmute") : TRANS("Mute")) + ": " + name, "strip", [this, id, muted] { model_.run(Json{{"cmd", "setMute"}, {"node", id}, {"muted", !muted}}); });
            add((solo ? TRANS("Unsolo") : TRANS("Solo")) + ": " + name, "strip", [this, id, solo] { model_.run(Json{{"cmd", "setSolo"}, {"node", id}, {"solo", !solo}}); });
            add((on ? TRANS("Switch off") : TRANS("Switch on")) + ": " + name, "strip active", [this, id, on] { model_.run(Json{{"cmd", "setActive"}, {"node", id}, {"active", !on}}); });
        }
    palette_.open(std::move(items));
    resized();
}

bool MainComponent::keyPressed(const KeyPress& key) {
    if (ownkeys::pressed(ownkeys::Find, key)) openPalette();
    else if (ownkeys::pressed(ownkeys::Map, key)) mixer_.setMapping(!mixer_.mapping());
    else if (ownkeys::pressed(ownkeys::Undo, key)) model_.undo();
    else if (ownkeys::pressed(ownkeys::Redo, key)) model_.redo();
    else return false;
    return true;
}

}  // namespace faider::ui
