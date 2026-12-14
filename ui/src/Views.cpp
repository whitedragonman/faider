#include "Views.h"
#include "Encode.h"

#include "Hotkeys.h"
#include "Language.h"
#include "SessionStore.h"
#include "Settings.h"
#include "faider/Version.h"
#include "faider/windows/AudioBoost.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include <cmath>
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
}  // namespace

Colour colours::forKind(const std::string& kind) {
    if (kind == "source") return source;
    if (kind == "channel") return channel;
    if (kind == "bus") return bus;
    return output;
}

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
        {"dark", 0xff16181c, 0xff1f2228, 0xff2a2e36, 0xff3a3f49, 0xffdfe3ea, 0xff8b93a1, 0xffe8b04a},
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
    return forKind(node.value("kind", std::string()));
}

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
    {"mixer", NEEDS_TRANS("Ctrl+K finds any setting, scene or macro. Ctrl+Z undoes, Ctrl+L maps MIDI.")},
    {"general", NEEDS_TRANS("Boost helps Windows devices that crackle. It needs Faider installed for all users.")},
    {"preflight", NEEDS_TRANS("Each problem found has a button that fixes it.")},
    {"mixminus", NEEDS_TRANS("Tick Minus on a guest's strip: their feed has everything but them.")},
    {"audio", NEEDS_TRANS("The clock runs the audio. ASIO gives the lowest latency.")},
    {"devices", NEEDS_TRANS("Volume, mute, default roles and format for every device, in one list.")},
    {"plugins", NEEDS_TRANS("Scan once after installing plugins. Failed plugins are listed, not loaded.")},
    {"midi", NEEDS_TRANS("Learn, then move a control. Esc or Cancel stops learning.")},
    {"hotkeys", NEEDS_TRANS("Hotkeys work while a game has focus. Delete clears a key.")},
    {"automation", NEEDS_TRANS("OSC addresses are listed in the manual. OBS rules work both ways.")},
    {"light", NEEDS_TRANS("Choose a MIDI output and a note per signal to light a controller's buttons.")},
    {"macros", NEEDS_TRANS("Momentary undoes a macro's mutes and volumes when its key is let go.")},
    {"apps", NEEDS_TRANS("A program with a rule gets its own channel when it plays.")},
    {"mix", NEEDS_TRANS("History keeps earlier versions of the mix: Restore goes back to one.")},
};
}  // namespace

String tips::text(const String& page) {
    for (const auto& [id, text] : kTips)
        if (page == id) return TRANS(text);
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
    NEEDS_TRANS("recording"), NEEDS_TRANS("fader"), NEEDS_TRANS("pan"), NEEDS_TRANS("mute"), NEEDS_TRANS("bypass"),
    NEEDS_TRANS("param"), NEEDS_TRANS("pad"), NEEDS_TRANS("sections"), NEEDS_TRANS("colour"), NEEDS_TRANS("strip order"), NEEDS_TRANS("switch"), NEEDS_TRANS("spacer"),
    NEEDS_TRANS("routing"),
};

// ---------------------------------------------------------------- Editors

// A section's own editor in a window of its own. The plugin's view is a child of this window's
// native handle. It remembers which modifier it shows: if that section has been rebuilt since,
// it's a different modifier (the old one closed its view as it went), so it's left alone.
namespace {
void useSoftwareRenderer(ComponentPeer* peer) {
    if (!peer) return;
    if (const int software = peer->getAvailableRenderingEngines().indexOf("Software Renderer"); software >= 0) peer->setCurrentRenderingEngine(software);
}

// The plugin's view goes into a native window of its own, a child of the editor window (as JUCE's
// own hosts do): attached straight to a window JUCE draws on the GPU, moving it held up the mouse.
struct PluginHolder final : HWNDComponent {
    struct Inner final : Component {
        Inner() { setOpaque(true); }
        void paint(Graphics& g) override { g.fillAll(Colours::black); }
    };
    Inner inner;
    PluginHolder() {
        setOpaque(true);
        inner.addToDesktop(0);
        useSoftwareRenderer(inner.getPeer());
        if (auto* peer = inner.getPeer()) setHWND(peer->getNativeHandle());
    }
    void* handle() const { return getHWND(); }
    void paint(Graphics& g) override { g.fillAll(Colours::black); }
};
}  // namespace

struct Editors::Window : DocumentWindow {
    Model& model;
    uint32_t node, slot;
    const void* modifier;
    PluginHolder holder;
    bool open = false;
    std::function<void()> onClose;
    Window(Model& m, uint32_t n, uint32_t s, const String& title)
        : DocumentWindow(title, colours::background, DocumentWindow::closeButton), model(m), node(n), slot(s),
          modifier(m.controller().modifier(n, s)) {
        setUsingNativeTitleBar(true);
        holder.setSize(400, 300);
        setContentNonOwned(&holder, true);
        setVisible(true);
        useSoftwareRenderer(getPeer());
        uint32_t w = 0, h = 0;
        if (holder.handle()) open = model.openEditor(node, slot, holder.handle(), w, h);
        if (open && w > 0 && h > 0) {
            holder.setSize(static_cast<int>(w), static_cast<int>(h));
            setContentNonOwned(&holder, true);
        }
        holder.updateHWNDBounds();
    }
    bool current() const { return model.controller().modifier(node, slot) == modifier; }
    ~Window() override {
        if (open && current()) model.closeEditor(node, slot);
    }
    void closeButtonPressed() override {
        if (onClose) onClose();
    }
};

Editors::Editors(Model& model) : model_(model) { model_.addChangeListener(this); }

Editors::~Editors() {
    model_.removeChangeListener(this);
    windows_.clear();
}

void Editors::closeAll() { windows_.clear(); }

bool Editors::isOpen(uint32_t node, uint32_t slot) const {
    for (auto& w : windows_)
        if (w->node == node && w->slot == slot) return true;
    return false;
}

bool Editors::open(uint32_t node, uint32_t slot, const String& title) {
    for (auto& w : windows_)
        if (w->node == node && w->slot == slot && w->current()) {
            w->toFront(true);
            return true;
        }
    auto window = std::make_unique<Window>(model_, node, slot, title);
    if (!window->open) {
        model_.report(TRANS("%1: editor failed").replace("%1", title).toStdString());
        return false;
    }
    Window* raw = window.get();
    window->onClose = [this, raw] {
        std::erase_if(windows_, [raw](const auto& w) { return w.get() == raw; });
    };
    windows_.push_back(std::move(window));
    return true;
}

void Editors::changeListenerCallback(ChangeBroadcaster*) {
    // A section gone or rebuilt: its window goes too.
    std::erase_if(windows_, [](const auto& w) { return !w->current(); });
}

// ---------------------------------------------------------------- Look

Look::Look() { applyColours(); }

void Look::applyColours() {
    setColour(ResizableWindow::backgroundColourId, colours::background);
    setColour(TextButton::buttonColourId, colours::raised);
    setColour(TextButton::buttonOnColourId, colours::accent);
    setColour(TextButton::textColourOffId, colours::text);
    setColour(TextButton::textColourOnId, colours::background);
    setColour(ComboBox::backgroundColourId, colours::raised);
    setColour(ComboBox::textColourId, colours::text);
    setColour(ComboBox::outlineColourId, colours::line);
    setColour(PopupMenu::backgroundColourId, colours::panel);
    setColour(PopupMenu::textColourId, colours::text);
    setColour(PopupMenu::highlightedBackgroundColourId, colours::accent);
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
    if (style != Slider::LinearVertical) return LookAndFeel_V4::drawLinearSlider(g, x, y, w, h, pos, min, max, style, s);
    // A console fader: a slot and a flat cap.
    const float cx = static_cast<float>(x) + static_cast<float>(w) * 0.5f;
    g.setColour(colours::background);
    g.fillRoundedRectangle(cx - 2.0f, static_cast<float>(y), 4.0f, static_cast<float>(h), 2.0f);
    const Rectangle<float> cap(cx - 13.0f, pos - 7.0f, 26.0f, 14.0f);
    g.setColour(colours::raised.brighter(0.3f));
    g.fillRoundedRectangle(cap, 2.0f);
    g.setColour(colours::accent);
    g.fillRect(cap.withSizeKeepingCentre(22.0f, 2.0f));
}

void Look::drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos, float start, float end, Slider& s) {
    const auto area = Rectangle<int>(x, y, w, h).toFloat().reduced(2.0f);
    const float radius = std::min(area.getWidth(), area.getHeight()) * 0.5f;
    const auto centre = area.getCentre();
    const float angle = start + pos * (end - start), middle = (start + end) * 0.5f;
    // The ring.
    Path ring;
    ring.addCentredArc(centre.x, centre.y, radius - 2.0f, radius - 2.0f, 0.0f, start, end, true);
    g.setColour(colours::background);
    g.strokePath(ring, PathStrokeType(3.0f, PathStrokeType::curved, PathStrokeType::rounded));
    // Lit from the middle to the value.
    if (std::fabs(angle - middle) > 0.01f) {
        Path lit;
        lit.addCentredArc(centre.x, centre.y, radius - 2.0f, radius - 2.0f, 0.0f, std::min(middle, angle), std::max(middle, angle), true);
        g.setColour(s.isEnabled() ? colours::accent : colours::dim);
        g.strokePath(lit, PathStrokeType(3.0f, PathStrokeType::curved, PathStrokeType::rounded));
    }
    // The cap and its pointer.
    g.setColour(s.isEnabled() ? colours::raised.brighter(0.3f) : colours::raised);
    g.fillEllipse(area.withSizeKeepingCentre((radius - 5.0f) * 2.0f, (radius - 5.0f) * 2.0f));
    const Point<float> tip = centre.getPointOnCircumference(radius - 6.0f, angle);
    g.setColour(s.isEnabled() ? colours::text : colours::dim);
    g.drawLine(centre.x, centre.y, tip.x, tip.y, 2.0f);
}

// ---------------------------------------------------------------- LedMeter

void LedMeter::setLevel(float gain) {
    if (std::fabs(gain - level_) < 1.0e-4f) return;
    level_ = gain;
    repaint();
}

void LedMeter::paint(Graphics& g) {
    constexpr int kLeds = 16;
    const float db = toDb(level_);
    const auto b = getLocalBounds().toFloat().reduced(1.0f);
    const float step = b.getHeight() / kLeds, d = std::min(b.getWidth(), step) * 0.8f;
    for (int i = 0; i < kLeds; ++i) {
        // LED i (from the bottom) stands for -48 dB .. 0 dB.
        const float at = -48.0f + 48.0f * static_cast<float>(i + 1) / kLeds;
        const Colour c = at > -6.0f ? colours::hot : at > -18.0f ? colours::warn : colours::good;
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
    for (int i = 0; i < 2; ++i) {
        const float db = toDb(in[i]);
        changed |= std::fabs(in[i] - level_[i]) >= 1.0e-4f;
        level_[i] = in[i];
        if (db >= holdDb_[i] || now - holdAt_[i] > 1500) {  // (a new peak, or the old one held long enough)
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
    auto bars = b.removeFromLeft(14);
    b.removeFromLeft(3);
    const auto scale = b;
    const int sides = stereo_ ? 2 : 1;
    const int barWidth = stereo_ ? 6 : 14;
    const struct {
        float from, to;
        Colour colour;
    } zones[] = {{-60.0f, -18.0f, colours::good}, {-18.0f, -6.0f, colours::warn}, {-6.0f, 0.0f, colours::hot}};
    for (int i = 0; i < sides; ++i) {
        const auto bar = bars.withX(bars.getX() + i * (barWidth + 2)).withWidth(barWidth).toFloat();
        const auto light = lights.withX(bars.getX() + i * (barWidth + 2)).withWidth(barWidth).toFloat().reduced(0.0f, 1.0f);
        auto y = [&](float db) { return bar.getBottom() - position(db) * bar.getHeight(); };
        // The clip light, the track, then the bar in its zones' colours.
        g.setColour(clipped_[i] ? colours::hot : colours::hot.withAlpha(0.15f));
        g.fillRoundedRectangle(light, 2.0f);
        g.setColour(Colour(0xff0e0f12));
        g.fillRoundedRectangle(bar, 2.0f);
        const float db = toDb(level_[i]);
        for (const auto& z : zones) {
            if (db <= z.from) break;
            const float top = y(std::min(db, z.to)), bottom = y(z.from);
            g.setColour(z.colour);
            g.fillRect(bar.getX(), top, bar.getWidth(), bottom - top);
        }
        // The peak held.
        if (holdDb_[i] > -60.0f) {
            const Colour c = holdDb_[i] > -6.0f ? colours::hot : holdDb_[i] > -18.0f ? colours::warn : colours::good;
            g.setColour(c.brighter(0.3f));
            g.fillRect(bar.getX(), y(holdDb_[i]) - 1.0f, bar.getWidth(), 2.0f);
        }
    }
    // The scale: a mark and its number; L and R under a stereo pair.
    const auto barsF = bars.toFloat();
    auto y = [&](float db) { return barsF.getBottom() - position(db) * barsF.getHeight(); };
    g.setFont(Font(FontOptions(9.0f)));
    for (const int mark : {0, -6, -12, -18, -24, -36, -48, -60}) {
        const float at = y(static_cast<float>(mark));
        g.setColour(colours::line);
        g.fillRect(static_cast<float>(scale.getX()) - 2.0f, at - 0.5f, 3.0f, 1.0f);
        g.setColour(colours::dim);
        g.drawText(String(-mark), scale.withY(roundToInt(at) - 6).withHeight(12).withTrimmedLeft(3), Justification::centredLeft, false);
    }
    // The highest since a click: red at or over 0 dB.
    g.setFont(Font(FontOptions(10.0f)));
    g.setColour(maxDb_ >= -0.05f ? colours::hot : colours::dim);
    g.drawText(maxDb_ <= -119.0f ? String("-inf") : String(maxDb_, 1), readout, Justification::centred, false);
}
// ---------------------------------------------------------------- MixerView (the desk)
namespace {
constexpr int kLane = 64;          // above the strips: where the wires between them run
constexpr int kSourceWidth = 150;  // a source's block
constexpr int kSourceHeight = 46;
constexpr int kGroupGap = 56;      // between sources, channels, buses and outputs
constexpr int kTrack = 9;          // between the tracks the wires run along
constexpr int kSpacer = 24;        // a spacer's gap after a strip
constexpr int kMinStrip = 108;     // a strip: room for M S R, the meter and the fader's value
constexpr int kMaxStrip = 150;     // (a longer name is shrunk to fit)
constexpr int kDrawerWidth = 470;  // a strip's sections, slid out beside it

// A jack: where a wire leaves (or arrives). Click an output jack to start a route.
struct Jack : Component, SettableTooltipClient {
    bool lit = false, output = true;
    std::function<void()> onClick;
    void paint(Graphics& g) override {
        const auto r = getLocalBounds().toFloat().reduced(2.0f);
        g.setColour(lit ? colours::accent : colours::background);
        g.fillEllipse(r);
        g.setColour(lit ? colours::accent.brighter(0.3f) : colours::line.brighter(0.4f));
        g.drawEllipse(r, 1.5f);
    }
    void mouseUp(const MouseEvent& e) override {
        if (e.mouseWasClicked() && !e.mods.isPopupMenu() && onClick) onClick();
    }
};
}  // namespace

// A small-format strip: its jacks and name, FX (its sections in a popout) with a dot per section
// (lit: in), pan, meter and fader, an output's loudness, mute and record. Right-click: its menu;
// drag it sideways: it moves among its kind.
struct MixerView::Strip : Component, SettableTooltipClient, DragAndDropTarget, FileDragAndDropTarget {
    // Something dropped on it: a section from the list, or plugin files from Explorer.
    std::function<void(const std::string& modifierId)> onSection;
    std::function<void(const StringArray& files)> onFiles;
    bool hover = false;
    bool isInterestedInDragSource(const SourceDetails& d) override { return d.description.toString().startsWith("section:"); }
    void itemDragEnter(const SourceDetails&) override { setHover(true); }
    void itemDragExit(const SourceDetails&) override { setHover(false); }
    void itemDropped(const SourceDetails& d) override {
        setHover(false);
        if (onSection) onSection(d.description.toString().fromFirstOccurrenceOf("section:", false, false).toStdString());
    }
    bool isInterestedInFileDrag(const StringArray& files) override;
    void fileDragEnter(const StringArray&, int, int) override { setHover(true); }
    void fileDragExit(const StringArray&) override { setHover(false); }
    void filesDropped(const StringArray& files, int, int) override {
        setHover(false);
        if (onFiles) onFiles(files);
    }
    void setHover(bool on) {
        hover = on;
        repaint();
    }
    void paintOverChildren(Graphics& g) override {
        if (!hover) return;
        g.setColour(colours::accent.withAlpha(0.12f));
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 3.0f);
        g.setColour(colours::accent);
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 3.0f, 2.0f);
    }

    uint32_t id = 0;
    std::string kind;
    Colour colour;
    Jack in, out;
    Label name;
    TextButton fx{"FX"};
    Slider pan{Slider::RotaryHorizontalVerticalDrag, Slider::NoTextBox};
    StripMeter meter;
    Slider fader{Slider::LinearVertical, Slider::TextBoxBelow};
    Label loudness;
    TextButton mute{"M"}, solo{"S"}, rec{"R"};
    Label state;
    int width = 96;  // fitted to its name (fitWidth)
    // As wide as its name needs between its jacks, and never narrower than its M S R keys and its
    // fader's value need; a long name stops at kMaxStrip (and is shrunk to fit).
    void fitWidth() {
        const int text = GlyphArrangement::getStringWidthInt(name.getFont(), name.getText());
        width = std::clamp(text + 2 * 14 + 2 * 4 + 12, kMinStrip, kMaxStrip);
    }              // Simple: what it's doing
    bool simple = false;
    std::vector<bool> sections;  // in (true) or out, in order
    bool selected = false, dragging = false;
    Rectangle<int> dots;
    std::function<void()> onPick, onMenu;
    std::function<void(int x)> onDrag, onDrop;  // x in the strip's parent

    void paint(Graphics& g) override {
        g.setColour(selected ? colours::raised.brighter(0.15f) : colours::panel);
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 3.0f);
        if (dragging) {
            g.setColour(colours::accent);
            g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 3.0f, 1.5f);
        }
        g.setColour(colour);
        g.fillRect(getLocalBounds().reduced(1).removeFromTop(3));
        // A dot per section, five to a row (two rows: the FX count says if there are more).
        const float d = 7.0f;
        for (size_t i = 0; i < sections.size() && i < 10 && !simple; ++i) {
            const float x = static_cast<float>(dots.getX()) + static_cast<float>(i % 5) * (d + 3.0f);
            const float y = static_cast<float>(dots.getY()) + static_cast<float>(i / 5) * (d + 3.0f);
            g.setColour(sections[i] ? colours::good : colours::line);
            g.fillEllipse(x, y, d, d);
        }
    }
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        b.removeFromTop(3);
        auto top = b.removeFromTop(20);
        in.setBounds(top.removeFromLeft(14).withSizeKeepingCentre(14, 14));
        out.setBounds(top.removeFromRight(14).withSizeKeepingCentre(14, 14));
        name.setBounds(top);
        if (simple) {  // On/Off, what it's doing, the volume
            b.removeFromTop(6);
            mute.setBounds(b.removeFromTop(32).reduced(2, 0));
            b.removeFromTop(4);
            state.setBounds(b.removeFromTop(18));
            b.removeFromTop(6);
            meter.setBounds(b.removeFromLeft(StripMeter::kWidth));
            fader.setBounds(b);
            return;
        }
        fx.setBounds(b.removeFromTop(22).reduced(2, 0));
        b.removeFromTop(4);
        // Always room for two rows of dots, the pan and the loudness, so every strip's fader lines up.
        dots = b.removeFromTop(20).withTrimmedLeft(std::max(0, (b.getWidth() - 50) / 2));
        b.removeFromTop(2);
        pan.setBounds(b.removeFromTop(30).withSizeKeepingCentre(30, 30));
        b.removeFromTop(2);
        auto buttons = b.removeFromBottom(22);
        const int third = buttons.getWidth() / 3;
        mute.setBounds(buttons.removeFromLeft(third).reduced(1, 0));
        solo.setBounds(buttons.removeFromLeft(third).reduced(1, 0));
        rec.setBounds(buttons.reduced(1, 0));
        loudness.setBounds(b.removeFromBottom(16));
        b.removeFromBottom(2);
        meter.setBounds(b.removeFromLeft(StripMeter::kWidth));
        fader.setBounds(b);
    }
    void mouseDown(const MouseEvent& e) override {
        if (e.mods.isPopupMenu() && onMenu) onMenu();
    }
    void mouseDrag(const MouseEvent& e) override {
        if (e.mods.isPopupMenu()) return;
        if (!dragging && std::abs(e.getDistanceFromDragStartX()) > 8) {
            dragging = true;
            toFront(false);
            repaint();
        }
        if (dragging && onDrag) onDrag(e.getEventRelativeTo(getParentComponent()).x);
    }
    void mouseUp(const MouseEvent& e) override {
        if (dragging) {
            dragging = false;
            repaint();
            if (onDrop) onDrop(e.getEventRelativeTo(getParentComponent()).x);
            return;
        }
        if (e.mouseWasClicked() && !e.mods.isPopupMenu() && onPick) onPick();  // a click on the strip (its name, its top) picks it
    }
};

// A source's block: where sound comes from (a device, an app, what a device plays, pads, tape).
// Click it to start a route from it; a Pads or Tape source opens its controls from its button.
struct MixerView::Source : Component, SettableTooltipClient {
    uint32_t id = 0;
    String device, state;  // state: Simple shows it in place of the device
    // (SettableTooltipClient: its node number, for Stream Deck and scripts)
    Colour colour;
    bool armed = false, selected = false, dragging = false, simple = false, playing = false;
    Label name;
    Jack out;
    TextButton open;
    std::function<void()> onClick, onMenu;
    std::function<void(int y)> onDrag, onDrop;  // y in the block's parent
    void paint(Graphics& g) override {
        const auto r = getLocalBounds().toFloat().reduced(1.0f);
        g.setColour(armed ? colours::raised.brighter(0.25f) : selected ? colours::raised.brighter(0.12f) : colours::raised);
        g.fillRoundedRectangle(r, 5.0f);
        g.setColour(colour);
        g.fillRoundedRectangle(r.withWidth(5.0f), 2.0f);
        if (armed || dragging) {
            g.setColour(colours::accent);
            g.drawRoundedRectangle(r, 5.0f, armed ? 2.0f : 1.5f);
        }
        g.setColour(simple && playing ? colours::good : colours::dim);
        g.setFont(Font(FontOptions(11.0f)));
        g.drawText(simple ? state : device, getLocalBounds().reduced(12, 4).withTrimmedRight(open.isVisible() ? 60 : 16), Justification::bottomLeft, true);
    }
    void resized() override {
        auto b = getLocalBounds().reduced(10, 4);
        out.setBounds(b.removeFromRight(14).withSizeKeepingCentre(14, 14).translated(8, 0));
        if (open.isVisible()) open.setBounds(b.removeFromRight(52).withSizeKeepingCentre(52, 22));
        name.setBounds(b.removeFromTop(20));
    }
    void mouseDown(const MouseEvent& e) override {
        if (e.mods.isPopupMenu() && onMenu) onMenu();
    }
    // Dragged up or down: it moves among the sources.
    void mouseDrag(const MouseEvent& e) override {
        if (e.mods.isPopupMenu()) return;
        if (!dragging && std::abs(e.getDistanceFromDragStartY()) > 6) {
            dragging = true;
            toFront(false);
            repaint();
        }
        if (dragging && onDrag) onDrag(e.getEventRelativeTo(getParentComponent()).y);
    }
    void mouseUp(const MouseEvent& e) override {
        if (dragging) {
            dragging = false;
            repaint();
            if (onDrop) onDrop(e.getEventRelativeTo(getParentComponent()).y);
            return;
        }
        if (e.mouseWasClicked() && !e.mods.isPopupMenu() && onClick) onClick();
    }
};

// What the viewport scrolls: the blocks and strips, the group titles, a hint.
struct MixerView::Desk : Component {
    MixerView& owner;
    struct Group {
        String title;
        int x = 0, width = 0;
    };
    std::vector<Group> groups;
    std::map<std::string, int> groupX;
    explicit Desk(MixerView& o) : owner(o) {}
    void paint(Graphics& g) override {
        g.fillAll(colours::background);
        g.setFont(Font(FontOptions(12.0f, Font::bold)));
        for (const auto& grp : groups) {
            g.setColour(colours::dim);
            g.drawText(grp.title, grp.x, 6, std::max(grp.width, 120), 16, Justification::left);
        }
        g.setFont(Font(FontOptions(13.0f)));
        if (owner.sources_.empty() && owner.strips_.empty()) {
            g.setColour(colours::dim);
            g.drawFittedText(TRANS("No strips"),
                             getLocalBounds().reduced(40), Justification::centred, 3);
        } else if (owner.armed_) {
            g.setColour(colours::accent);
            g.drawText(TRANS("Select a destination"), getLocalBounds().withHeight(22).withY(2).reduced(8, 0),
                       Justification::centredRight);
        }
    }
    void mouseDown(const MouseEvent& e) override {
        if (e.mods.isPopupMenu() || !owner.armed_) return;
        owner.armed_ = 0;  // a click on nothing: no route started
        owner.rebuild();
    }
};

// The routes, over everything (it takes no clicks): from each node's output to what it feeds.
struct MixerView::Wires : Component {
    MixerView& owner;
    explicit Wires(MixerView& o) : owner(o) { setInterceptsMouseClicks(false, false); }
    void paint(Graphics& g) override {
        const Json graph = owner.model_.graph();
        for (const Json& e : graph["edges"]) {
            const uint32_t from = e["from"], to = e["to"];
            if (!owner.view(from) || !owner.view(to)) continue;
            const Path p = owner.wirePath(from, to);
            const auto p1 = owner.inPoint(to);
            const bool lit = owner.armed_ && (from == owner.armed_ || to == owner.armed_);
            const bool picked = owner.model_.selected() && (from == owner.model_.selected() || to == owner.model_.selected());
            Colour c = colours::forNode(owner.model_.node(from).value_or(Json::object()));
            if (lit) c = colours::accent;
            // Simple: lit while it carries sound, dim while it doesn't.
            const float alpha = owner.simple_ ? (owner.carrying(from) ? 1.0f : 0.2f) : lit || picked ? 1.0f : 0.6f;
            g.setColour(c.withAlpha(alpha));
            if (e.value("key", false)) {
                Path dashed;
                const float dashes[] = {5.0f, 4.0f};
                PathStrokeType(1.5f).createDashedStroke(dashed, p, dashes, 2);
                g.fillPath(dashed);
            } else {
                g.strokePath(p, PathStrokeType(lit || picked ? 2.4f : 1.6f, PathStrokeType::curved, PathStrokeType::rounded));
            }
            g.fillEllipse(p1.x - 3.0f, p1.y - 3.0f, 6.0f, 6.0f);
        }
    }
};

namespace {
// A plugin file's format by its name (an LV2 plugin is a folder ending .lv2).
std::optional<hosts::Format> pluginFormat(const File& f) {
    const String ext = f.getFileExtension().toLowerCase();
    if (ext == ".vst3") return hosts::Format::Vst3;
    if (ext == ".clap") return hosts::Format::Clap;
    if (ext == ".lv2" && f.isDirectory()) return hosts::Format::Lv2;
    return std::nullopt;
}
}  // namespace

bool MixerView::Strip::isInterestedInFileDrag(const StringArray& files) {
    for (const String& f : files)
        if (pluginFormat(File(f))) return true;
    return false;
}

// The Sections list: what can go on a strip, searchable; each row drags.
struct MixerView::Palette : Component, ListBoxModel, FileDragAndDropTarget {
    MixerView& owner;
    Label title;
    TextEditor search;
    TextButton scan;
    ListBox list;
    struct Item {
        std::string id;
        String name, tag;
    };
    std::vector<Item> all, shown;
    std::string signature;
    bool hover = false;

    explicit Palette(MixerView& o) : owner(o) {
        title.setText(TRANS("SECTIONS"), dontSendNotification);
        title.setFont(Font(FontOptions(12.0f, Font::bold)));
        title.setColour(Label::textColourId, colours::dim);
        search.setTextToShowWhenEmpty(TRANS("Search..."), colours::dim);
        search.setColour(TextEditor::backgroundColourId, colours::raised);
        search.setColour(TextEditor::textColourId, colours::text);
        search.setColour(TextEditor::outlineColourId, colours::line);
        search.onTextChange = [this] { filter(); };
        scan.setButtonText(TRANS("Scan"));
        scan.onClick = [this] {
            if (owner.onScan) owner.onScan();
        };
        list.setModel(this);
        list.setRowHeight(26);
        list.setColour(ListBox::backgroundColourId, colours::panel);
        for (Component* c : std::initializer_list<Component*>{&title, &search, &scan, &list}) addAndMakeVisible(c);
    }
    // Read again what's there to add (only rebuilt when it changed).
    void refresh() {
        const Json mods = owner.model_.modifiers();
        std::string sig;
        for (const Json& m : mods) sig += m["id"].get<std::string>() + ";";
        if (sig == signature) return;
        signature = sig;
        all.clear();
        for (const Json& m : mods) {
            const String format = str(m, "format");
            String tag = m.value("builtin", true) ? String() : format == "extension" ? String("EXT") : format.toUpperCase();
            all.push_back({m["id"], TRANS(str(m, "name")), tag});
        }
        filter();
    }
    void filter() {
        const String q = search.getText().trim();
        shown.clear();
        for (const auto& i : all)
            if (q.isEmpty() || i.name.containsIgnoreCase(q) || i.tag.containsIgnoreCase(q) || String(i.id).containsIgnoreCase(q)) shown.push_back(i);
        list.updateContent();
        list.repaint();
    }
    int getNumRows() override { return static_cast<int>(shown.size()); }
    void paintListBoxItem(int row, Graphics& g, int w, int h, bool selected) override {
        if (row < 0 || static_cast<size_t>(row) >= shown.size()) return;
        const auto& i = shown[static_cast<size_t>(row)];
        if (selected) g.fillAll(colours::raised);
        g.setColour(colours::good);
        g.fillEllipse(8.0f, static_cast<float>(h) * 0.5f - 3.0f, 6.0f, 6.0f);  // (a grip: it drags)
        g.setColour(colours::text);
        g.setFont(Font(FontOptions(13.0f)));
        g.drawText(i.name, 22, 0, w - 70, h, Justification::centredLeft, true);
        g.setColour(colours::dim);
        g.setFont(Font(FontOptions(11.0f)));
        g.drawText(i.tag, w - 52, 0, 46, h, Justification::centredRight);
    }
    var getDragSourceDescription(const SparseSet<int>& rows) override {
        if (rows.isEmpty() || static_cast<size_t>(rows[0]) >= shown.size()) return {};
        return "section:" + String(shown[static_cast<size_t>(rows[0])].id);
    }
    bool isInterestedInFileDrag(const StringArray& files) override {
        for (const String& f : files)
            if (pluginFormat(File(f))) return true;
        return false;
    }
    void fileDragEnter(const StringArray&, int, int) override {
        hover = true;
        repaint();
    }
    void fileDragExit(const StringArray&) override {
        hover = false;
        repaint();
    }
    void filesDropped(const StringArray& files, int, int) override {
        hover = false;
        repaint();
        owner.addPluginFiles(0, files);
    }
    void paint(Graphics& g) override {
        g.setColour(colours::panel);
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);
    }
    void paintOverChildren(Graphics& g) override {
        if (!hover) return;
        g.setColour(colours::accent);
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 4.0f, 2.0f);
    }
    void resized() override {
        auto b = getLocalBounds().reduced(8);
        title.setBounds(b.removeFromTop(18));
        search.setBounds(b.removeFromTop(26));
        b.removeFromTop(6);
        scan.setBounds(b.removeFromBottom(28));
        b.removeFromBottom(4);
        list.setBounds(b);
    }
};

// A dropped plugin file being scanned in its own process, off the message thread.
struct MixerView::Scan {
    uint32_t node = 0;
    std::string path;
    hosts::Format format = hosts::Format::Vst3;
    std::vector<hosts::PluginInfo> found;
    std::string error;
    std::atomic<bool> done{false};
    std::thread thread;
    ~Scan() {
        if (thread.joinable()) thread.join();
    }
};

std::string MixerView::dropSection(uint32_t node, const std::string& modifierId) {
    const auto n = model_.node(node);
    if (!n || (*n)["kind"] == "source") {
        model_.report(TRANS("No sections").toStdString());
        return model_.lastError();
    }
    const std::string why = model_.addSection(node, modifierId);
    if (why.empty()) model_.select(node);
    return why;
}

void MixerView::addPluginFiles(uint32_t node, const StringArray& files) {
    for (const String& f : files) {
        const auto format = pluginFormat(File(f));
        if (!format) continue;
        auto s = std::make_unique<Scan>();
        s->node = node;
        s->path = f.toStdString();
        s->format = *format;
        Scan* raw = s.get();
        const std::string tool = scanTool;
        model_.note(TRANS("Adding %1...").replace("%1", File(f).getFileNameWithoutExtension()).toStdString());
        s->thread = std::thread([raw, tool] {
            raw->found = hosts::scanOutOfProcess(raw->format, raw->path, tool, raw->error);
            raw->done = true;
        });
        scans_.push_back(std::move(s));
    }
}

bool MixerView::scanning() const { return !scans_.empty(); }

void MixerView::pollScans() {
    for (auto it = scans_.begin(); it != scans_.end();) {
        Scan& s = **it;
        if (!s.done) {
            ++it;
            continue;
        }
        if (s.thread.joinable()) s.thread.join();
        const String name = File(String::fromUTF8(s.path.c_str())).getFileNameWithoutExtension();
        if (s.found.empty()) {
            model_.report(TRANS("%1: not a plugin (%2)").replace("%1", name).replace("%2", String::fromUTF8(s.error.c_str())).toStdString());
        } else {
            for (const auto& p : s.found) model_.addPlugin(p);
            const std::string first = std::string(hosts::toString(s.found[0].format)) + ":" + s.found[0].id;
            if (s.node && s.found.size() == 1) {
                dropSection(s.node, first);
            } else if (s.found.size() > 1) {
                model_.note(TRANS("%1: %2 plugins added")
                                .replace("%1", name).replace("%2", String(static_cast<int>(s.found.size()))).toStdString());
            } else {
                model_.note(TRANS("%1 added").replace("%1", String::fromUTF8(s.found[0].name.c_str())).toStdString());
            }
        }
        it = scans_.erase(it);
    }
}

DragAndDropTarget* MixerView::dropTarget(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return s.get();
    return nullptr;
}

FileDragAndDropTarget* MixerView::fileTarget(uint32_t node) {
    if (node == 0) return palette_.get();
    for (auto& s : strips_)
        if (s->id == node) return s.get();
    return nullptr;
}

TextEditor& MixerView::searchBox() { return palette_->search; }

std::vector<std::string> MixerView::listedSections() const {
    std::vector<std::string> out;
    for (const auto& i : palette_->shown) out.push_back(i.id);
    return out;
}

// MIDI map mode: over the desk, every fader, pan and mute outlined (amber with its control's name
// when it has one); click one, move a control, and it's mapped. Click it again or Esc: cancelled;
// right-click: Learn or Clear; Esc with nothing being learnt (or Ctrl+L): done.
struct MixerView::MapOverlay : Component, private Timer {
    explicit MapOverlay(MixerView& view) : view_(view) {
        setWantsKeyboardFocus(true);
        startTimerHz(10);
        read();
    }
    struct Target {
        Json target;  // {action, node}
        Rectangle<int> area;
        String bound;  // its control ("CC 7"), if it has one
        int mapping = -1;
    };
    std::vector<Target> targets() const {
        std::vector<Target> out;
        for (uint32_t node : view_.stripOrder())
            for (const char* action : {"fader", "pan", "mute"}) {
                Component* c = std::string(action) == "fader" ? static_cast<Component*>(view_.fader(node))
                               : std::string(action) == "pan" ? static_cast<Component*>(view_.pan(node))
                                                               : static_cast<Component*>(view_.mute(node));
                if (c == nullptr || !c->isVisible() || c->getWidth() <= 0) continue;
                const auto area = getLocalArea(c, c->getLocalBounds()).getIntersection(getLocalBounds().withTrimmedBottom(kBar));
                if (area.isEmpty()) continue;
                Target t{Json{{"action", action}, {"node", node}}, area, {}, -1};
                for (size_t i = 0; i < mappings_.size(); ++i)
                    if (mappings_[i]["target"] == t.target) {
                        const Json& s = mappings_[i]["source"];
                        t.bound = (s.value("kind", "cc") == "note" ? TRANS("Note") : String("CC")) + " " + String(s.value("number", 0));
                        t.mapping = static_cast<int>(i);
                    }
                out.push_back(std::move(t));
            }
        return out;
    }
    const Target* at(Point<int> p, const std::vector<Target>& list) const {
        for (const auto& t : list)
            if (t.area.expanded(2).contains(p)) return &t;
        return nullptr;
    }
    // A target clicked: learnt (again: cancelled); right-click: its menu.
    void pick(const Json& target, bool menu) {
        auto& model = view_.model_;
        if (!menu) {
            if (learning_ == target) model.run(Json{{"cmd", "midiCancelLearn"}});
            else model.run(Json{{"cmd", "midiLearn"}, {"target", target}});
            read();
            return;
        }
        int mapping = -1;
        for (size_t i = 0; i < mappings_.size(); ++i)
            if (mappings_[i]["target"] == target) mapping = static_cast<int>(i);
        PopupMenu m;
        m.addItem(1, TRANS("Learn"));
        m.addItem(2, TRANS("Clear"), mapping >= 0);
        m.showMenuAsync(PopupMenu::Options(), [self = SafePointer<MapOverlay>(this), target, mapping](int r) {
            if (!self) return;
            if (r == 1) self->view_.model_.run(Json{{"cmd", "midiLearn"}, {"target", target}});
            if (r == 2) self->view_.model_.run(Json{{"cmd", "midiUnmap"}, {"index", mapping}});
            self->read();
        });
    }
    void mouseDown(const MouseEvent& e) override {
        const auto list = targets();
        if (const Target* t = at(e.getPosition(), list)) pick(t->target, e.mods.isPopupMenu());
    }
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& w) override {
        // The desk scrolls under it; no control turns.
        view_.viewport_.mouseWheelMove(e.getEventRelativeTo(&view_.viewport_), w);
    }
    bool keyPressed(const KeyPress& key) override {
        if (key != KeyPress::escapeKey) return false;
        if (!learning_.is_null()) {
            view_.model_.run(Json{{"cmd", "midiCancelLearn"}});
            read();
        } else {
            view_.setMapping(false);
        }
        return true;
    }
    void read() {
        const Json reply = view_.model_.controller().handle(Json{{"cmd", "midiMappings"}});
        mappings_ = reply.value("mappings", Json::array());
        learning_ = reply.value("learning", false) ? reply.value("learningTarget", Json()) : Json();
        repaint();
    }
    void timerCallback() override {
        pulse_ = (pulse_ + 1) % 10;
        read();
        if (isShowing() && !hasKeyboardFocus(true) && Component::getCurrentlyFocusedComponent() == nullptr) grabKeyboardFocus();
    }
    void paint(Graphics& g) override {
        g.fillAll(Colours::black.withAlpha(0.45f));
        g.setFont(FontOptions(12.0f));
        for (const auto& t : targets()) {
            const bool learning = t.target == learning_;
            const auto r = t.area.toFloat().reduced(0.5f);
            const Colour c = learning ? colours::good : t.mapping >= 0 ? colours::accent : Colour(0xff4ac6e8);
            if (learning) {
                g.setColour(c.withAlpha(0.2f + 0.04f * static_cast<float>(pulse_)));
                g.fillRoundedRectangle(r, 3.0f);
            }
            g.setColour(c);
            g.drawRoundedRectangle(r, 3.0f, 1.5f);
            const String tag = learning ? TRANS("Move a control") : t.bound;
            if (tag.isNotEmpty()) {
                const auto box = t.area.withHeight(16).withY(t.area.getY() - 16).withSizeKeepingCentre(
                    std::max(t.area.getWidth(), GlyphArrangement::getStringWidthInt(g.getCurrentFont(), tag) + 8), 16);
                g.setColour(c);
                g.fillRoundedRectangle(box.toFloat(), 2.0f);
                g.setColour(Colours::black);
                g.drawText(tag, box, Justification::centred, false);
            }
        }
        auto bar = getLocalBounds().removeFromBottom(kBar);
        g.setColour(colours::panel);
        g.fillRect(bar);
        g.setColour(colours::text);
        g.setFont(FontOptions(14.0f));
        const String text = !learning_.is_null() ? TRANS("MIDI map: move a control. Esc: cancel")
                                                 : TRANS("MIDI map: click a control. Right-click: clear. Esc: done");
        g.drawText(text, bar.reduced(10, 0), Justification::centredLeft, true);
    }
    static constexpr int kBar = 30;
    MixerView& view_;
    Json mappings_ = Json::array(), learning_;
    int pulse_ = 0;
};

MixerView::MixerView(Model& model, Editors* editors)
    : model_(model), editors_(editors), desk_(std::make_unique<Desk>(*this)), wires_(std::make_unique<Wires>(*this)) {
    model_.addChangeListener(this);
    save_.setButtonText(TRANS("Save scene..."));
    recall_.setButtonText(TRANS("Recall"));
    undo_.setButtonText(TRANS("Undo"));
    redo_.setButtonText(TRANS("Redo"));
    tools_.setButtonText(TRANS("Tools"));
    addSource_.setButtonText(TRANS("+ Source"));
    addChannel_.setButtonText(TRANS("+ Channel"));
    addBus_.setButtonText(TRANS("+ Bus"));
    addOutput_.setButtonText(TRANS("+ Output"));
    scene_.setTextWhenNothingSelected(TRANS("Scene..."));
    glide_.addItemList({TRANS("At once"), TRANS("Glide 1 s"), TRANS("Glide 3 s"), TRANS("Glide 5 s")}, 1);
    glide_.setSelectedId(1, dontSendNotification);
    recall_.addMouseListener(this, false);
    scene_.addMouseListener(this, false);
    recall_.onClick = [this] {
        if (scene_.getSelectedId() <= 0) return model_.report(TRANS("choose a scene").toStdString());
        static const double seconds[] = {0.0, 1.0, 3.0, 5.0};
        model_.run(Json{{"cmd", "sceneRecall"}, {"name", scene_.getText().toStdString()},
                        {"glide", seconds[std::max(0, glide_.getSelectedItemIndex())]}});
    };
    save_.onClick = [this] {
        auto* w = new AlertWindow(TRANS("Save scene"), String(),
                                  MessageBoxIconType::NoIcon);
        w->addTextEditor("name", TRANS("Scene") + " " + String(scene_.getNumItems() + 1));
        w->addButton(TRANS("Save"), 1);
        w->addButton(TRANS("Cancel"), 0);
        w->enterModalState(true, ModalCallbackFunction::create([this, w](int ok) {
            if (ok) saveScene(w->getTextEditorContents("name").toStdString());
        }), true);
    };
    undo_.onClick = [this] { model_.undo(); };
    redo_.onClick = [this] { model_.redo(); };
    addSource_.onClick = [this] { showAddMenu("source"); };
    addChannel_.onClick = [this] { showAddMenu("channel"); };
    addBus_.onClick = [this] { showAddMenu("bus"); };
    addOutput_.onClick = [this] { showAddMenu("output"); };
    tools_.onClick = [this] {
        PopupMenu menu;
        menu.addItem(4, TRANS("Settings..."));
        menu.addSeparator();
        menu.addItem(5, TRANS("Audio"));
        menu.addItem(1, TRANS("Devices"));
        menu.addItem(2, TRANS("Plugins"));
        menu.addItem(3, TRANS("MIDI"));
        menu.addItem(6, TRANS("Hotkeys"));
        menu.addItem(9, TRANS("Automation"));
        menu.addItem(10, TRANS("Macros"));
        menu.addItem(13, TRANS("Apps"));
        menu.addItem(11, TRANS("Mix"));
        menu.addSeparator();
        menu.addItem(12, TRANS("Manual"));
        PopupMenu::Item find(TRANS("Find"));  // (the palette)
        find.itemID = 14;
        find.shortcutKeyDescription = "Ctrl+K";
        menu.addItem(find);
        menu.addSeparator();
        menu.addItem(7, TRANS("Mini mixer"));
        menu.addItem(8, TRANS("Overlay"));
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&tools_), [this](int r) {
            static const char* names[] = {"", "devices", "plugins", "midi", "settings", "audio", "hotkeys", "mini", "overlay", "automation", "macros", "mix", "manual", "apps", "find"};
            if (r > 0 && r < 15 && onTool) onTool(names[r]);
        });
    };
    simpleKey_.setButtonText(TRANS("Simple"));
    proKey_.setButtonText(TRANS("Pro"));
    for (TextButton* k : {&simpleKey_, &proKey_}) {  // (lit by setSimple: exactly one)
        k->setColour(TextButton::buttonOnColourId, colours::accent);
        k->setColour(TextButton::textColourOnId, colours::background);
    }
    simpleKey_.setConnectedEdges(Button::ConnectedOnRight);
    proKey_.setConnectedEdges(Button::ConnectedOnLeft);
    simple_ = settings::get("mode") == "simple";
    simpleKey_.setToggleState(simple_, dontSendNotification);
    proKey_.setToggleState(!simple_, dontSendNotification);
    simpleKey_.onClick = [this] { setSimple(true); };
    proKey_.onClick = [this] { setSimple(false); };
    for (Component* c : std::initializer_list<Component*>{&simpleKey_, &proKey_, &undo_, &redo_, &addSource_, &addChannel_, &addBus_, &addOutput_,
                                                          &scene_, &glide_, &save_, &recall_, &tools_})
        addAndMakeVisible(c);
    viewport_.setViewedComponent(desk_.get(), false);
    viewport_.setScrollBarsShown(false, true);
    addAndMakeVisible(viewport_);
    palette_ = std::make_unique<Palette>(*this);
    addAndMakeVisible(*palette_);
    palette_->refresh();
    refreshScenes();
    rebuild();
    startTimerHz(30);
}

void MixerView::updateHistory() {
    const std::string u = model_.nextUndo(), r = model_.nextRedo();
    undo_.setEnabled(!u.empty());
    redo_.setEnabled(!r.empty());
    undo_.setTooltip(u.empty() ? String() : TRANS("Undo") + ": " + TRANS(String::fromUTF8(u.c_str())));
    redo_.setTooltip(r.empty() ? String() : TRANS("Redo") + ": " + TRANS(String::fromUTF8(r.c_str())));
}

std::vector<uint32_t> MixerView::stripOrder() const {
    std::vector<uint32_t> out;
    for (auto& s : strips_) out.push_back(s->id);
    return out;
}

std::vector<uint32_t> MixerView::sourceOrder() const {
    std::vector<uint32_t> out;
    for (auto& b : sources_) out.push_back(b->id);
    return out;
}

void MixerView::moveStrip(uint32_t node, int index) {
    const auto n = model_.node(node);
    if (!n) return;
    const std::string kind = (*n)["kind"];
    auto ofKind = [&](const std::string& k) {
        std::vector<uint32_t> ids;
        if (k == "source") ids = sourceOrder();
        else
            for (auto& s : strips_)
                if (s->kind == k) ids.push_back(s->id);
        return ids;
    };
    std::vector<uint32_t> same = ofKind(kind);
    std::erase(same, node);
    index = std::clamp(index, 0, static_cast<int>(same.size()));
    same.insert(same.begin() + index, node);
    if (same == ofKind(kind)) return;
    // The whole order: each kind in turn, this kind's as moved.
    std::vector<uint32_t> order;
    for (const char* k : {"source", "channel", "bus", "output"}) {
        const auto ids = kind == k ? same : ofKind(k);
        order.insert(order.end(), ids.begin(), ids.end());
    }
    model_.setOrder(order);
}

int MixerView::trackOf(uint32_t from, uint32_t to) const {
    auto it = tracks_.find({from, to});
    return it == tracks_.end() ? -1 : it->second;
}

// A route's wire, squared off: up from the output jack (a source's: out to its own riser first)
// to its track, along it, and down into the input jack, corners rounded.
Path MixerView::wirePath(uint32_t from, uint32_t to) const {
    const Point<float> p0 = outPoint(from), p1 = inPoint(to);
    const float y = static_cast<float>(stripTop_ - 12 - std::max(0, trackOf(from, to)) * kTrack);
    Path p;
    p.startNewSubPath(p0);
    if (auto r = risers_.find(from); r != risers_.end()) {
        const float x = static_cast<float>(r->second);
        p.lineTo(x, p0.y);
        p.lineTo(x, y);
    } else {
        p.lineTo(p0.x, y);
    }
    p.lineTo(p1.x, y);
    p.lineTo(p1);
    return p.createPathWithRoundedCorners(6.0f);
}

std::string MixerView::click(uint32_t node) {
    if (!model_.node(node)) return "no such node";
    if (simple_) {  // (no routing in Simple: a click picks)
        armed_ = 0;
        model_.select(node);
        return {};
    }
    if (armed_ == 0 || armed_ == node) {
        armed_ = armed_ == node ? 0 : node;
        model_.select(node);
        rebuild();
        return {};
    }
    const uint32_t from = armed_;
    armed_ = 0;
    const std::string why = model_.toggleRoute(from, node);
    rebuild();
    return why;
}

void MixerView::showStripMenu(uint32_t node) {
    const auto n = model_.node(node);
    if (!n) return;
    const std::string kind = (*n)["kind"];
    PopupMenu menu, colours, keys;
    menu.addItem(1, TRANS("Rename..."));
    int item = 100;
    const std::string chosen = n->value("colour", std::string());
    colours.addItem(item++, TRANS("Default"), true, chosen.empty());
    for (const auto& [name, hex] : colours::palette())
        colours.addColouredItem(item++, TRANS(name), Colour::fromString("ff" + String(hex + 1)), true, chosen == hex);
    menu.addSubMenu(TRANS("Colour"), colours);
    std::vector<uint32_t> keyIds, duckKeys;
    if (kind != "source") {
        std::vector<uint32_t> same;
        for (auto& s : strips_)
            if (s->kind == kind) same.push_back(s->id);
        const auto at = static_cast<int>(std::find(same.begin(), same.end(), node) - same.begin());
        menu.addItem(2, TRANS("Move left"), at > 0);
        menu.addItem(3, TRANS("Move right"), at + 1 < static_cast<int>(same.size()));
        // A sidechain key: any other node's sound into this one's detectors (an output's: what the
        // speakers play, for Echo cancel).
        const auto key = model_.keyOf(node);
        for (const Json& other : model_.graph()["nodes"])
            if (other["id"].get<uint32_t>() != node) {
                keyIds.push_back(other["id"]);
                keys.addItem(1000 + static_cast<int>(keyIds.size()) - 1, str(other, "name"), true, key && *key == keyIds.back());
            }
        menu.addSubMenu(TRANS("Sidechain"), keys, !keyIds.empty());
        menu.addItem(5, TRANS("Clear sidechain"), key.has_value());
        {  // A combinator: one more path.
            const Json combinators = model_.controller().handle(Json{{"cmd", "combinators"}}).value("combinators", Json::array());
            if (std::any_of(combinators.begin(), combinators.end(), [&](const Json& k) { return k["node"].get<uint32_t>() == node; }))
                menu.addItem(11, TRANS("Add path"));
        }
        // Ducking: this strip down while another sounds, and by how much.
        PopupMenu duckUnder, duckBy;
        const Json ducks = model_.controller().handle(Json{{"cmd", "ducks"}}).value("ducks", Json::array());
        float duckDb = 0.0f;
        for (const Json& d : ducks)
            if (d["target"].get<uint32_t>() == node) duckDb = d["db"].get<float>();
        for (const Json& other : model_.graph()["nodes"])
            if (other["id"].get<uint32_t>() != node && other["kind"] != "output") {
                duckKeys.push_back(other["id"]);
                const bool on = std::any_of(ducks.begin(), ducks.end(), [&](const Json& d) {
                    return d["target"].get<uint32_t>() == node && d["key"].get<uint32_t>() == duckKeys.back();
                });
                duckUnder.addItem(2000 + static_cast<int>(duckKeys.size()) - 1, str(other, "name"), true, on);
            }
        for (int a = 0; a < 4; ++a) duckBy.addItem(3000 + a, String(-6 * (a + 1)) + " dB", duckDb < 0.0f, duckDb == -6.0f * static_cast<float>(a + 1));
        menu.addSubMenu(TRANS("Duck under"), duckUnder, !duckKeys.empty());
        menu.addSubMenu(TRANS("Duck by"), duckBy, duckDb < 0.0f);
        if (kind == "output") menu.addItem(4, TRANS("Reset loudness"));
        if (kind == "output") menu.addItem(12, TRANS("Mix-minus and stems..."));
        if (kind == "output") menu.addItem(13, TRANS("Headphone EQ..."));
        {  // Instant replay: the last while of this strip kept, saved on request.
            const Json replay = model_.controller().handle(Json{{"cmd", "replay"}});
            const bool here = replay.value("armed", false) && replay.value("node", 0u) == node;
            const double keeps = here ? replay.value("seconds", 0.0) : 0.0;
            PopupMenu instant;
            instant.addItem(4000, TRANS("Off"), true, !here);
            const std::pair<int, String> lengths[] = {{30, "30 s"}, {60, "1 min"}, {120, "2 min"}, {300, "5 min"}};
            for (const auto& [sec, label] : lengths) instant.addItem(4000 + sec, label, true, here && keeps == sec);
            instant.addSeparator();
            instant.addItem(4999, TRANS("Save instant replay"), here);
            menu.addSubMenu(TRANS("Instant replay"), instant);
        }
        menu.addItem(8, TRANS("In mini mixer"), true, MiniMixer::isChosen(node));
        menu.addItem(9, n->value("active", true) ? TRANS("Switch off") : TRANS("Switch on"));
        menu.addItem(10, TRANS("Space after"), true, n->value("spacer", false));
    } else if (n->value("device", "") == "pads" || n->value("device", "") == "tape") {
        menu.addItem(6, TRANS("Open..."));
    }
    menu.addSeparator();
    menu.addItem(7, TRANS("Remove"));
    menu.showMenuAsync(PopupMenu::Options(), [this, node, keyIds, duckKeys](int r) {
        if (r == 1) {
            const auto now = model_.node(node);
            auto* w = new AlertWindow(TRANS("Rename"), {}, MessageBoxIconType::NoIcon);
            w->addTextEditor("name", now ? str(*now, "name") : String());
            w->addButton(TRANS("Rename"), 1);
            w->addButton(TRANS("Cancel"), 0);
            w->enterModalState(true, ModalCallbackFunction::create([this, w, node](int ok) {
                const std::string name = w->getTextEditorContents("name").trim().toStdString();
                if (ok && !name.empty()) model_.rename(node, name);
            }), true);
        } else if (r == 2 || r == 3) {
            std::vector<uint32_t> same;
            const auto now = model_.node(node);
            for (auto& s : strips_)
                if (now && s->kind == (*now)["kind"].get<std::string>()) same.push_back(s->id);
            const auto at = static_cast<int>(std::find(same.begin(), same.end(), node) - same.begin());
            moveStrip(node, at + (r == 2 ? -1 : 1));
        } else if (r == 4) {
            model_.run(Json{{"cmd", "loudnessReset"}, {"node", node}});
        } else if (r == 5) {
            model_.clearKey(node);
        } else if (r == 4999) {
            model_.run(Json{{"cmd", "replaySave"}});
        } else if (r == 4000) {
            model_.run(Json{{"cmd", "replayDisarm"}});
        } else if (r > 4000 && r < 4999) {
            model_.run(Json{{"cmd", "replayArm"}, {"node", node}, {"seconds", r - 4000}});
        } else if (r == 11) {
            model_.run(Json{{"cmd", "combinatorPath"}, {"node", node}});
        } else if (r == 12) {
            if (onTool) onTool("mixminus:" + String(node));
        } else if (r == 13) {  // AutoEq's ParametricEQ.txt for these headphones
            chooser_ = std::make_unique<FileChooser>(TRANS("Headphone EQ"), File(), "*.txt");
            chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this, node](const FileChooser& fc) {
                const File f = fc.getResult();
                if (!f.existsAsFile()) return;
                const std::string error = model_.run(Json{{"cmd", "headphoneEq"}, {"node", node}, {"text", f.loadFileAsString().toStdString()}});
                if (!error.empty()) AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon, TRANS("Headphone EQ"), String::fromUTF8(error.c_str()));
            });
        } else if (r == 6) {
            openPlayer(node);
        } else if (r == 9) {
            const auto now = model_.node(node);
            model_.run(Json{{"cmd", "setActive"}, {"node", node}, {"active", now && !now->value("active", true)}});
        } else if (r == 10) {
            const auto now = model_.node(node);
            model_.run(Json{{"cmd", "setSpacer"}, {"node", node}, {"spacer", !(now && now->value("spacer", false))}});
        } else if (r == 8) {
            MiniMixer::choose(node, !MiniMixer::isChosen(node));
            model_.sync();
        } else if (r == 7) {
            if (armed_ == node) armed_ = 0;
            model_.removeNode(node);
        } else if (r == 100) {
            model_.setColour(node, "");
        } else if (r > 100 && r <= 100 + static_cast<int>(colours::palette().size())) {
            model_.setColour(node, colours::palette()[static_cast<size_t>(r - 101)].second);
        } else if (r >= 1000 && r < 2000 && static_cast<size_t>(r - 1000) < keyIds.size()) {
            model_.setKey(keyIds[static_cast<size_t>(r - 1000)], node);
        } else if (r >= 2000 && r < 3000 && static_cast<size_t>(r - 2000) < duckKeys.size()) {
            toggleDuck(duckKeys[static_cast<size_t>(r - 2000)], node);
        } else if (r >= 3000 && r < 3004) {
            setDuckDepth(node, -6.0f * static_cast<float>(r - 2999));
        }
    });
}

void MixerView::toggleDuck(uint32_t key, uint32_t target) {
    const Json ducks = model_.controller().handle(Json{{"cmd", "ducks"}}).value("ducks", Json::array());
    float db = -12.0f;  // (as deep as its other ducks, if it has any)
    for (size_t i = 0; i < ducks.size(); ++i) {
        if (ducks[i]["target"].get<uint32_t>() != target) continue;
        if (ducks[i]["key"].get<uint32_t>() == key) {
            model_.run(Json{{"cmd", "duckRemove"}, {"index", i}});
            return;
        }
        db = ducks[i]["db"].get<float>();
    }
    model_.run(Json{{"cmd", "duckAdd"}, {"duck", {{"key", key}, {"target", target}, {"db", db}}}});
}

void MixerView::setDuckDepth(uint32_t target, float db) {
    const Json ducks = model_.controller().handle(Json{{"cmd", "ducks"}}).value("ducks", Json::array());
    for (size_t i = ducks.size(); i-- > 0;)  // (this strip's ducks again, as deep as asked)
        if (ducks[i]["target"].get<uint32_t>() == target) {
            Json d = ducks[i];
            d["db"] = db;
            model_.run(Json{{"cmd", "duckRemove"}, {"index", i}});
            model_.run(Json{{"cmd", "duckAdd"}, {"duck", d}});
        }
}

void MixerView::showAddMenu(const std::string& kind) {
    PopupMenu menu;
    struct Choice {
        String label;       // what the menu says
        std::string name;   // the new node's name
        std::string device;
        uint32_t channels = 2;
        bool app = false;  // (in the apps submenu)
    };
    std::vector<Choice> choices;
    auto device = [](const Json& d) { return d["name"].get<std::string>(); };
    if (kind == "source") {
        choices.push_back({TRANS("Microphone"), TRANS("Microphone").toStdString(), "default"});
        choices.push_back({TRANS("Pads"), TRANS("Pads").toStdString(), "pads"});
        choices.push_back({TRANS("Tape"), TRANS("Tape").toStdString(), "tape"});
        for (const Json& d : model_.devices())
            if (d.value("present", false)) {
                if (d["flow"] == "recording") choices.push_back({String::fromUTF8(device(d).c_str()), device(d), d["id"]});
                else {
                    const String what = String::fromUTF8(device(d).c_str());
                    choices.push_back({what, what.toStdString(), "loopback:" + d["id"].get<std::string>()});
                }
            }
        // The apps using audio now, by name; or one typed (an app that isn't running yet).
        for (const auto& [name, exe] : appChoices()) {
            const String label = String::fromUTF8(name.c_str()) + "   (" + String::fromUTF8(exe.c_str()) + ")";
            choices.push_back({label, name, "app:" + exe, 2, true});
        }
        choices.push_back({TRANS("Other..."), "", "app:", 2, true});
    } else if (kind == "output") {
        choices.push_back({TRANS("Master"), TRANS("Master").toStdString(), "master"});
        for (const Json& d : model_.devices())
            if (d.value("present", false) && d["flow"] == "playback") choices.push_back({String::fromUTF8(device(d).c_str()), device(d), d["id"]});
    } else {
        const String n = (kind == "channel" ? TRANS("Channel %1") : TRANS("Bus %1")).replace("%1", String(static_cast<int>(model_.nodes(kind).size()) + 1));
        choices.push_back({kind == "channel" ? TRANS("Stereo channel") : TRANS("Stereo bus"), n.toStdString(), "", 2});
        choices.push_back({kind == "channel" ? TRANS("Mono channel") : TRANS("Mono bus"), n.toStdString(), "", 1});
        if (kind == "bus")  // (parallel paths, each with its own sections, summed)
            choices.push_back({TRANS("Combinator"), TRANS("Combinator").toStdString(), "combinator", 2});
    }
    PopupMenu apps;
    for (size_t i = 0; i < choices.size(); ++i) {
        if (!choices[i].app) {
            menu.addItem(static_cast<int>(i) + 1, choices[i].label);
            continue;
        }
        if (choices[i].device == "app:") {
            if (apps.getNumItems() == 0) apps.addItem(-1, TRANS("No apps playing audio"), false);
            apps.addSeparator();
        }
        apps.addItem(static_cast<int>(i) + 1, choices[i].label);
    }
    if (kind == "source") menu.addSubMenu(TRANS("An app"), apps);
    Component* button = kind == "source" ? &addSource_ : kind == "channel" ? &addChannel_ : kind == "bus" ? static_cast<Component*>(&addBus_) : &addOutput_;
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(button), [this, kind, choices](int r) {
        if (r <= 0) return;
        const Choice& c = choices[static_cast<size_t>(r - 1)];
        if (c.device == "app:") {
            auto* w = new AlertWindow(TRANS("App"), TRANS("Program name"), MessageBoxIconType::NoIcon);
            w->addTextEditor("exe", "Spotify.exe");
            w->addButton(TRANS("Add"), 1);
            w->addButton(TRANS("Cancel"), 0);
            w->enterModalState(true, ModalCallbackFunction::create([this, w](int ok) {
                const std::string exe = w->getTextEditorContents("exe").toStdString();
                if (ok && !exe.empty()) model_.addNode("source", exe, 2, "app:" + exe);
            }), true);
            return;
        }
        if (c.device == "combinator") {
            model_.run(Json{{"cmd", "combinatorAdd"}, {"name", c.name}, {"paths", 2}});
            return;
        }
        model_.addNode(kind, c.name, c.channels, c.device);
    });
}

std::vector<std::pair<std::string, std::string>> MixerView::appChoices() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const Json& a : model_.controller().handle(Json{{"cmd", "apps"}}).value("apps", Json::array()))
        out.push_back({a.value("name", a.value("exe", "")), a.value("exe", "")});
    return out;
}

void MixerView::saveScene(const std::string& name) {
    if (model_.run(Json{{"cmd", "sceneSave"}, {"name", name}}).empty()) {
        refreshScenes();
        for (int i = 0; i < scene_.getNumItems(); ++i)
            if (scene_.getItemText(i) == String::fromUTF8(name.c_str())) scene_.setSelectedItemIndex(i, dontSendNotification);
    }
}

void MixerView::deleteScene(const std::string& name) {
    ask(this, TRANS("Delete scene %1?").replace("%1", String::fromUTF8(name.c_str())), TRANS("Delete scene"), [self = SafePointer<MixerView>(this), name] {
        if (!self) return;
        self->model_.run(Json{{"cmd", "sceneDelete"}, {"name", name}});
        self->refreshScenes();
    });
}

void MixerView::mouseDown(const MouseEvent& e) {
    // Right-click Recall (or the scene list): delete the scene chosen.
    if (!e.mods.isPopupMenu() || (e.eventComponent != &recall_ && e.eventComponent != &scene_) || scene_.getSelectedId() <= 0) return;
    PopupMenu m;
    m.addItem(1, TRANS("Delete scene"));
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(e.eventComponent),
                    [self = SafePointer<MixerView>(this), name = scene_.getText().toStdString()](int r) {
                        if (self && r == 1) self->deleteScene(name);
                    });
}

void MixerView::refreshScenes() {
    const String was = scene_.getText();
    scene_.clear(dontSendNotification);
    int id = 1;
    for (const Json& n : model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array()))
        scene_.addItem(String::fromUTF8(n.get<std::string>().c_str()), id++);
    for (int i = 0; i < scene_.getNumItems(); ++i)
        if (scene_.getItemText(i) == was) scene_.setSelectedItemIndex(i, dontSendNotification);
}

MixerView::~MixerView() {
    players_.clear();
    map_.reset();
    model_.removeChangeListener(this);
    strips_.clear();
    sources_.clear();
}

void MixerView::rebuild() {
    updateHistory();
    if (drawerNode_ && !model_.node(drawerNode_)) {  // (its strip removed: the sections go too)
        drawer_.reset();
        drawerNode_ = 0;
        drawerShown_ = drawerTarget_ = 0.0f;
    }
    if (palette_) palette_->refresh();
    if (armed_ && !model_.node(armed_)) armed_ = 0;
    // The strips: channels, then buses, then outputs, each kind in the chosen order.
    std::string shape;
    std::vector<Json> nodes;
    for (const char* kind : {"channel", "bus", "output"})
        for (uint32_t id : model_.order())
            if (auto n = model_.node(id); n && (*n)["kind"] == kind) nodes.push_back(*n);
    std::vector<Json> sources;
    for (uint32_t id : model_.order())
        if (auto n = model_.node(id); n && (*n)["kind"] == "source") sources.push_back(*n);
    for (const auto& list : {sources, nodes})
        for (const Json& n : list) shape += n["id"].dump() + n["name"].dump() + n.value("colour", std::string()) + n.value("device", std::string()) + ";";
    if (shape == shape_) {
        // Same strips: just the values (a control isn't moved under a drag).
        for (auto& s : strips_)
            if (auto n = model_.node(s->id)) {
                if (!s->fader.isMouseButtonDown()) s->fader.setValue(n->value("fader", 0.0), dontSendNotification);
                if (!s->pan.isMouseButtonDown()) s->pan.setValue(n->value("pan", 0.0), dontSendNotification);
                s->mute.setToggleState(n->value("muted", false), dontSendNotification);
                s->solo.setToggleState(n->value("solo", false), dontSendNotification);
                s->setAlpha(n->value("active", true) ? 1.0f : 0.4f);
                styleMute(*s);
                s->selected = model_.selected() == s->id;
                s->out.lit = armed_ == s->id;
                s->out.repaint();
                updateSections(*s);
                s->repaint();
            }
        for (auto& b : sources_) {
            b->armed = armed_ == b->id;
            b->out.lit = b->armed;
            b->selected = model_.selected() == b->id;
            b->repaint();
        }
        applyMode();
        layOut();  // (the routes may have changed: their tracks are worked out again)
        return;
    }
    shape_ = shape;
    strips_.clear();
    sources_.clear();
    for (const Json& n : sources) {
        auto b = std::make_unique<Source>();
        b->id = n["id"];
        b->colour = colours::forNode(n);
        const std::string device = n.value("device", "");
        b->device = device == "default" ? TRANS("Microphone")
                    : device == "pads"  ? TRANS("Pads")
                    : device == "tape"  ? TRANS("Tape")
                    : device.rfind("app:", 0) == 0 ? String::fromUTF8(device.substr(4).c_str())
                                                   : String();
        b->name.setText(str(n, "name"), dontSendNotification);
        b->setTooltip(TRANS("Node %1").replace("%1", String(n["id"].get<uint32_t>())));
        b->name.setFont(Font(FontOptions(14.0f)));
        b->name.setInterceptsMouseClicks(false, false);
        b->addAndMakeVisible(b->name);
        const uint32_t id = b->id;
        b->out.onClick = [this, id] { click(id); };
        b->onClick = [this, id] { click(id); };
        b->onMenu = [this, id] { showStripMenu(id); };
        b->onDrag = [this, id](int y) {
            if (auto* v = view(id)) v->setTopLeftPosition(v->getX(), y - kSourceHeight / 2);
        };
        b->onDrop = [this, id](int y) {
            const int to = std::max(0, (y - stripTop_) / (kSourceHeight + 8));
            layOut();
            moveStrip(id, to);
        };
        b->addAndMakeVisible(b->out);
        if (device == "pads" || device == "tape") {
            b->open.setButtonText(TRANS("Open..."));
            b->open.onClick = [this, id] { openPlayer(id); };
            b->addAndMakeVisible(b->open);
        }
        b->armed = armed_ == id;
        b->out.lit = b->armed;
        b->selected = model_.selected() == id;
        desk_->addAndMakeVisible(*b);
        sources_.push_back(std::move(b));
    }
    for (const Json& n : nodes) {
        auto s = std::make_unique<Strip>();
        s->id = n["id"];
        s->kind = n["kind"];
        s->colour = colours::forNode(n);
        s->name.setText(str(n, "name"), dontSendNotification);
        s->setTooltip(TRANS("Node %1").replace("%1", String(n["id"].get<uint32_t>())));
        s->name.setJustificationType(Justification::centred);
        s->name.setFont(Font(FontOptions(13.0f)));
        s->name.setMinimumHorizontalScale(0.6f);
        s->fitWidth();
        s->name.setInterceptsMouseClicks(false, false);
        s->fx.setColour(TextButton::buttonColourId, colours::raised.brighter(0.1f));
        const uint32_t pick = n["id"];
        s->fx.onClick = [this, pick] { openSections(pick); };
        s->fx.setColour(TextButton::buttonOnColourId, colours::accent);
        s->fx.setToggleState(drawerNode_ == pick && drawerTarget_ > 0.0f, dontSendNotification);
        // A click on the strip picks it, or, with a route started, ends the route here.
        s->onPick = [this, pick] {
            if (armed_ && armed_ != pick) click(pick);
            else model_.select(pick);
        };
        s->onMenu = [this, pick] { showStripMenu(pick); };
        s->onSection = [this, pick](const std::string& id) { dropSection(pick, id); };
        s->onFiles = [this, pick](const StringArray& files) { addPluginFiles(pick, files); };
        s->in.output = false;
        s->in.onClick = [this, pick] {
            if (armed_ && armed_ != pick) click(pick);
        };
        s->out.onClick = [this, pick] { click(pick); };
        s->out.lit = armed_ == pick;
        s->onDrag = [this, pick](int x) {
            if (auto* v = view(pick)) v->setTopLeftPosition(x - v->getWidth() / 2, v->getY());
        };
        s->onDrop = [this, pick](int x) {
            const auto n2 = model_.node(pick);
            const int left = n2 ? desk_->groupX[(*n2)["kind"].get<std::string>()] : 0;
            // (among its kind: past how many of their middles it was let go)
            int to = 0;
            if (n2)
                for (auto& other : strips_)
                    if (other->kind == (*n2)["kind"].get<std::string>() && other->id != pick && x > other->getX() + other->width / 2) ++to;
            (void) left;
            layOut();
            moveStrip(pick, to);
        };
        s->addAndMakeVisible(s->in);
        s->addAndMakeVisible(s->out);
        s->out.setVisible(s->kind != "output");  // (an output feeds nothing in Faider)
        s->addAndMakeVisible(s->fx);
        s->pan.setRange(-1.0, 1.0, 0.01);
        s->pan.setValue(n.value("pan", 0.0), dontSendNotification);
        s->pan.setDoubleClickReturnValue(true, 0.0);
        s->pan.setRotaryParameters(MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
        s->pan.setEnabled(n.value("channels", 2) == 2);  // (balance: stereo only)
        s->pan.setTooltip(TRANS("Pan"));
        s->pan.onValueChange = [this, pick, p = &s->pan] { model_.setPan(pick, static_cast<float>(p->getValue())); };
        s->addAndMakeVisible(s->pan);
        s->loudness.setJustificationType(Justification::centred);
        s->loudness.setFont(Font(FontOptions(11.0f)));
        s->loudness.setColour(Label::textColourId, colours::dim);
        s->loudness.setInterceptsMouseClicks(false, false);
        s->addAndMakeVisible(s->loudness);
        s->fader.setRange(engine::kFaderMin, engine::kFaderMax, 0.1);
        s->fader.setSkewFactorFromMidPoint(-12.0);
        s->fader.setDoubleClickReturnValue(true, 0.0);
        s->fader.setTextValueSuffix(" dB");
        s->fader.setTextBoxStyle(Slider::TextBoxBelow, false, 58, 16);
        s->fader.setValue(n.value("fader", 0.0), dontSendNotification);
        const uint32_t id = s->id;
        s->fader.onValueChange = [this, id, f = &s->fader] { model_.setFader(id, static_cast<float>(f->getValue())); };
        s->mute.setClickingTogglesState(true);
        s->mute.setToggleState(n.value("muted", false), dontSendNotification);
        s->mute.setColour(TextButton::buttonOnColourId, colours::hot);
        s->mute.onClick = [this, id, m = &s->mute, st = s.get()] {
            model_.setMute(id, m->getToggleState());
            styleMute(*st);
        };
        s->solo.setClickingTogglesState(true);
        s->solo.setToggleState(n.value("solo", false), dontSendNotification);
        s->solo.setColour(TextButton::buttonOnColourId, colours::warn);
        s->solo.setColour(TextButton::textColourOnId, colours::background);
        s->solo.setEnabled(s->kind != "output");  // (an output is what you hear: not soloed)
        s->solo.onClick = [this, id, b = &s->solo] { model_.run(Json{{"cmd", "setSolo"}, {"node", id}, {"solo", b->getToggleState()}}); };
        s->addAndMakeVisible(s->solo);
        s->setAlpha(n.value("active", true) ? 1.0f : 0.4f);  // (switched off: dim)
        s->state.setJustificationType(Justification::centred);
        s->state.setFont(Font(FontOptions(12.0f)));
        s->state.setInterceptsMouseClicks(false, false);
        s->addChildComponent(s->state);
        s->rec.setClickingTogglesState(true);
        s->rec.setColour(TextButton::buttonOnColourId, colours::hot);
        s->rec.onClick = [this, id, name = str(n, "name"), r = &s->rec] {
            if (!r->getToggleState()) {
                model_.run(Json{{"cmd", "recordStop"}, {"node", id}});
                return;
            }
            // Music\Faider\<strip> <date time>.wav
            const File folder = File::getSpecialLocation(File::userMusicDirectory).getChildFile("Faider");
            folder.createDirectory();
            const String file = File::createLegalFileName(name + " " + Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S") + ".wav");
            if (!model_.run(Json{{"cmd", "record"}, {"node", id}, {"path", folder.getChildFile(file).getFullPathName().toStdString()}}).empty())
                r->setToggleState(false, dontSendNotification);
        };
        s->addAndMakeVisible(s->rec);
        s->selected = model_.selected() == id;
        s->addAndMakeVisible(s->name);
        s->addAndMakeVisible(s->meter);
        s->addAndMakeVisible(s->fader);
        s->addAndMakeVisible(s->mute);
        updateSections(*s);
        desk_->addAndMakeVisible(*s);
        strips_.push_back(std::move(s));
    }
    desk_->addAndMakeVisible(*wires_);
    wires_->toFront(false);
    applyMode();
    layOut();
}

void MixerView::setSimple(bool simple) {
    simple_ = simple;
    settings::set("mode", simple ? "simple" : "pro");
    simpleKey_.setToggleState(simple, dontSendNotification);
    proKey_.setToggleState(!simple, dontSendNotification);
    armed_ = 0;
    if (simple && drawer_) {  // (no sections in Simple)
        drawer_.reset();
        drawerNode_ = 0;
        drawerShown_ = drawerTarget_ = 0.0f;
    }
    applyMode();
    resized();
}

void MixerView::styleMute(Strip& s) {
    if (simple_) {
        // On (not muted) lit; Off dark.
        const bool off = s.mute.getToggleState();
        s.mute.setButtonText(off ? TRANS("Off") : TRANS("On"));
        s.mute.setColour(TextButton::buttonColourId, colours::good);
        s.mute.setColour(TextButton::buttonOnColourId, colours::raised);
        s.mute.setColour(TextButton::textColourOffId, colours::background);
        s.mute.setColour(TextButton::textColourOnId, colours::dim);
    } else {
        s.mute.setButtonText("M");
        s.mute.removeColour(TextButton::buttonColourId);
        s.mute.setColour(TextButton::buttonOnColourId, colours::hot);
        s.mute.removeColour(TextButton::textColourOffId);
        s.mute.removeColour(TextButton::textColourOnId);
    }
}

void MixerView::applyMode() {
    for (Component* c : std::initializer_list<Component*>{&undo_, &redo_, &addSource_, &addChannel_, &addBus_, &addOutput_, &glide_, &save_})
        c->setVisible(!simple_);
    if (palette_) palette_->setVisible(!simple_);
    for (auto& s : strips_) {
        s->simple = simple_;
        for (Component* c : std::initializer_list<Component*>{&s->fx, &s->pan, &s->solo, &s->rec, &s->loudness}) c->setVisible(!simple_);
        s->state.setVisible(simple_);
        if (simple_) {
            // The volume as the fader's place along its travel.
            s->fader.textFromValueFunction = [f = &s->fader](double v) {
                return String(roundToInt(f->valueToProportionOfLength(v) * 100.0)) + "%";
            };
            s->fader.valueFromTextFunction = [f = &s->fader](const String& text) {
                return f->proportionOfLengthToValue(jlimit(0.0, 1.0, text.retainCharacters("0123456789.").getDoubleValue() / 100.0));
            };
            s->fader.setTextValueSuffix({});  // (JUCE adds it after the text function too)
        } else {
            s->fader.textFromValueFunction = nullptr;
            s->fader.valueFromTextFunction = nullptr;
            s->fader.setTextValueSuffix(" dB");
        }
        s->fader.updateText();
        styleMute(*s);
        s->resized();
        s->repaint();
    }
    for (auto& b : sources_) {
        b->simple = simple_;
        b->repaint();
    }
    activity_.clear();
    updateMeters();
}

namespace {
constexpr float kSounding = 0.001f;  // -60 dB: below it, silent
}

String MixerView::activity(uint32_t node) const {
    const auto n = model_.node(node);
    if (!n) return {};
    if (n->value("muted", false)) return TRANS("Off");
    const auto it = levels_.find(node);
    return it != levels_.end() && it->second > kSounding ? TRANS("Playing") : TRANS("Silent");
}

bool MixerView::carrying(uint32_t from) const {
    const auto it = levels_.find(from);
    return it != levels_.end() && it->second > kSounding;  // (a strip's level is after its fader and mute)
}

Label* MixerView::stateLabel(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->state;
    return nullptr;
}

void MixerView::layOut() {
    const int height = std::max(460, viewport_.getHeight() - (viewport_.isHorizontalScrollBarShown() ? viewport_.getScrollBarThickness() : 0));
    desk_->groups.clear();
    desk_->groupX.clear();
    risers_.clear();
    tracks_.clear();

    // Across first: each column's x (the heights come once the wires' tracks are known).
    int x = 10;
    if (!sources_.empty()) {
        desk_->groups.push_back({TRANS("SOURCES"), x, kSourceWidth});
        for (auto& b : sources_) b->setBounds(x, 0, kSourceWidth, kSourceHeight);
        // Each source's wires go up at an x of their own, in the gap after the sources, so a lower
        // source's never cross a higher one's.
        int riser = x + kSourceWidth + 14;
        for (auto& b : sources_) {
            risers_[b->id] = riser;
            riser += 7;
        }
        x = std::max(x + kSourceWidth + kGroupGap, riser + 24);
    }
    const std::pair<const char*, String> kinds[] = {{"channel", TRANS("CHANNELS")}, {"bus", TRANS("BUSES")}, {"output", TRANS("OUTPUTS")}};
    for (const auto& [kind, title] : kinds) {
        desk_->groupX[kind] = x;
        int count = 0;
        int at = x;
        for (auto& s : strips_)
            if (s->kind == kind) {
                s->setBounds(at, 0, s->width, 400);
                at += s->width + 2;
                if (auto n = model_.node(s->id); n && n->value("spacer", false)) at += kSpacer;  // (a gap after it)
                ++count;
                // The sections slid out of this strip: the room for them, beside it.
                if (drawer_ && s->id == drawerNode_) at += static_cast<int>(std::round(drawerShown_ * (kDrawerWidth + 6)));
            }
        if (count == 0) continue;
        desk_->groups.push_back({title, x, at - x});
        x = at + kGroupGap;
    }

    // The tracks: the shortest wires nearest the strips; each goes on the lowest track where it
    // overlaps no other wire's stretch.
    struct Stretch {
        std::pair<uint32_t, uint32_t> edge;
        float from, to;
    };
    std::vector<Stretch> stretches;
    for (const Json& e : model_.graph()["edges"]) {
        const uint32_t from = e["from"], to = e["to"];
        if (!view(from) || !view(to)) continue;
        const float a = risers_.count(from) ? static_cast<float>(risers_[from]) : outPoint(from).x, b = inPoint(to).x;
        stretches.push_back({{from, to}, std::min(a, b) - 4.0f, std::max(a, b) + 4.0f});
    }
    std::stable_sort(stretches.begin(), stretches.end(), [](const Stretch& a, const Stretch& b) { return a.to - a.from < b.to - b.from; });
    std::vector<std::vector<std::pair<float, float>>> used;
    for (const auto& s : stretches) {
        size_t t = 0;
        for (; t < used.size(); ++t)
            if (std::none_of(used[t].begin(), used[t].end(), [&](const auto& u) { return s.from < u.second && u.first < s.to; })) break;
        if (t == used.size()) used.emplace_back();
        used[t].push_back({s.from, s.to});
        tracks_[s.edge] = static_cast<int>(t);
    }
    stripTop_ = std::max(kLane, 30 + std::max<int>(1, static_cast<int>(used.size())) * kTrack + 12);

    // Then down: sources and strips below the tracks.
    int y = stripTop_;
    for (auto& b : sources_) {
        b->setTopLeftPosition(b->getX(), y);
        y += kSourceHeight + 8;
    }
    for (auto& s : strips_) s->setBounds(s->getX(), stripTop_, s->width, std::max(300, height - stripTop_ - 8));
    if (drawer_)
        if (auto* v = view(drawerNode_)) {
            const int width = static_cast<int>(std::round(drawerShown_ * kDrawerWidth));
            drawer_->setVisible(width > 8);
            drawer_->setBounds(v->getRight() + 4, stripTop_, std::max(1, width), v->getHeight());
        }
    desk_->setSize(std::max(x, viewport_.getMaximumVisibleWidth()), std::max(height, y + 8));
    wires_->setBounds(desk_->getLocalBounds());
    wires_->repaint();
    desk_->repaint();
}
Component* MixerView::view(uint32_t node) const {
    for (auto& s : strips_)
        if (s->id == node) return s.get();
    for (auto& b : sources_)
        if (b->id == node) return b.get();
    return nullptr;
}

Point<float> MixerView::outPoint(uint32_t node) const {
    for (auto& s : strips_)
        if (s->id == node) return s->getBounds().getPosition().toFloat() + s->out.getBounds().getCentre().toFloat();
    for (auto& b : sources_)
        if (b->id == node) return b->getBounds().getPosition().toFloat() + b->out.getBounds().getCentre().toFloat();
    return {};
}

Point<float> MixerView::inPoint(uint32_t node) const {
    for (auto& s : strips_)
        if (s->id == node) return s->getBounds().getPosition().toFloat() + s->in.getBounds().getCentre().toFloat();
    return {};
}

Rectangle<int> MixerView::nodeBounds(uint32_t node) const {
    const Component* v = view(node);
    return v ? getLocalArea(v, v->getLocalBounds()) : Rectangle<int>();
}

Button* MixerView::playerButton(uint32_t node) {
    for (auto& b : sources_)
        if (b->id == node && b->open.isVisible()) return &b->open;
    return nullptr;
}

void MixerView::updateSections(Strip& s) {
    s.sections.clear();
    int in = 0;
    for (const Json& slot : model_.stack(s.id).value("slots", Json::array())) {
        const bool on = !slot.value("bypassed", false);
        s.sections.push_back(on);
        in += on ? 1 : 0;
    }
    s.fx.setButtonText(s.sections.empty() ? String("FX") : "FX " + String(in) + "/" + String(static_cast<int>(s.sections.size())));
    s.resized();
}

void MixerView::openSections(uint32_t node) {
    if (drawerNode_ == node && drawerTarget_ > 0.0f) return closeSections();  // (FX again: shut)
    model_.select(node);
    drawer_ = std::make_unique<StackView>(model_, node, editors_);
    drawer_->setOnClose([this] { closeSections(); });
    desk_->addAndMakeVisible(*drawer_);
    wires_->toFront(false);
    // Another strip's open: this one's comes out already open (no slide from shut).
    drawerShown_ = drawerNode_ && drawerTarget_ > 0.0f ? 1.0f : 0.0f;
    drawerNode_ = node;
    drawerTarget_ = 1.0f;
    for (auto& s : strips_) s->fx.setToggleState(s->id == node, dontSendNotification);
    layOut();
    // Shown whole: scrolled to if it would be off to the right.
    if (auto* v = view(node))
        if (v->getRight() + kDrawerWidth > viewport_.getViewPositionX() + viewport_.getViewWidth())
            viewport_.setViewPosition(std::max(0, v->getX() - 20), 0);
}

void MixerView::closeSections() {
    drawerTarget_ = 0.0f;
    for (auto& s : strips_) s->fx.setToggleState(false, dontSendNotification);
}

void MixerView::stepDrawer(float by) {
    if (!drawer_ || drawerShown_ == drawerTarget_) return;
    drawerShown_ = drawerTarget_ > drawerShown_ ? std::min(drawerTarget_, drawerShown_ + by) : std::max(drawerTarget_, drawerShown_ - by);
    if (drawerShown_ <= 0.0f) {  // shut: gone
        drawer_.reset();
        drawerNode_ = 0;
    }
    layOut();
}

void MixerView::settle() { stepDrawer(1.0f); }
struct MixerView::PlayerWindow : DocumentWindow {
    SafePointer<MixerView> owner;
    uint32_t node;
    String key;  // "window.pads" / "window.tape": where it was
    PlayerWindow(MixerView& o, uint32_t n, const String& kind, const String& title, std::unique_ptr<Component> content)
        : DocumentWindow(title, colours::background, DocumentWindow::closeButton), owner(&o), node(n), key("window." + kind) {
        setUsingNativeTitleBar(true);
        setContentOwned(content.release(), true);
        setResizable(true, false);
        setResizeLimits(420, 300, 4000, 3000);
        const String was = settings::get(key);
        if (was.isEmpty() || !restoreWindowStateFromString(was)) centreWithSize(getWidth(), getHeight());
    }
    ~PlayerWindow() override { settings::set(key, getWindowStateAsString()); }
    void closeButtonPressed() override {
        MessageManager::callAsync([o = owner, n = node] {  // (not while in its own handler)
            if (o) o->closePlayer(n);
        });
    }
};

void MixerView::closePlayer(uint32_t node) { players_.erase(node); }

void MixerView::openPlayer(uint32_t node) {
    const auto n = model_.node(node);
    if (!n) return;
    if (auto it = players_.find(node); it != players_.end()) {
        it->second->setVisible(true);
        it->second->toFront(true);
        return;
    }
    std::unique_ptr<Component> content;
    if (n->value("device", "") == "pads") {
        content = std::make_unique<PadsView>(model_, node);
        content->setSize(840, 580);
    } else if (n->value("device", "") == "tape") {
        content = std::make_unique<TapeView>(model_, node);
        content->setSize(640, 520);
    } else {
        return;
    }
    model_.select(node);
    Rectangle<int> area;
    if (auto* v = view(node)) area = v->getScreenBounds();
    if (showPopout) return showPopout(std::move(content), area);
    const String kind = String::fromUTF8(n->value("device", "").c_str());
    const String title = String::fromUTF8(n->value("name", "").c_str());
    auto w = std::make_unique<PlayerWindow>(*this, node, kind, title.isNotEmpty() ? title : kind, std::move(content));
    w->setVisible(true);
    players_[node] = std::move(w);
}

Button* MixerView::fxButton(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->fx;
    return nullptr;
}

void MixerView::resized() {
    auto b = getLocalBounds().reduced(6);
    auto bar = b.removeFromTop(30).reduced(0, 2);
    // Buttons as wide as their words (they're longer in some languages).
    auto fit = [&](TextButton& t, int least) { return std::max(least, t.getBestWidthForHeight(bar.getHeight()) + 8); };
    simpleKey_.setBounds(bar.removeFromLeft(fit(simpleKey_, 64)));
    proKey_.setBounds(bar.removeFromLeft(fit(proKey_, 52)));
    bar.removeFromLeft(16);
    undo_.setBounds(bar.removeFromLeft(fit(undo_, 64)));
    bar.removeFromLeft(4);
    redo_.setBounds(bar.removeFromLeft(fit(redo_, 64)));
    bar.removeFromLeft(16);
    for (TextButton* t : {&addSource_, &addChannel_, &addBus_, &addOutput_}) {
        t->setBounds(bar.removeFromLeft(fit(*t, 70)));
        bar.removeFromLeft(4);
    }
    tools_.setBounds(bar.removeFromRight(fit(tools_, 70)));
    bar.removeFromRight(16);
    recall_.setBounds(bar.removeFromRight(fit(recall_, 70)));
    glide_.setBounds(bar.removeFromRight(110).reduced(4, 0));
    save_.setBounds(bar.removeFromRight(fit(save_, 120) + 8).reduced(4, 0));
    scene_.setBounds(bar.removeFromRight(std::min(180, std::max(100, bar.getWidth()))));
    b.removeFromTop(4);
    if (!simple_) {  // (Simple has no Sections list: the desk takes the room)
        palette_->setBounds(b.removeFromRight(240));
        b.removeFromRight(6);
    }
    viewport_.setBounds(b);
    layOut();
    if (map_) map_->setBounds(viewport_.getBounds());
}

void MixerView::setMapping(bool on) {
    if (on == (map_ != nullptr)) return;
    if (on) {
        map_ = std::make_unique<MapOverlay>(*this);
        addAndMakeVisible(*map_);
        map_->setBounds(viewport_.getBounds());
        if (isShowing()) map_->grabKeyboardFocus();
    } else {
        model_.run(Json{{"cmd", "midiCancelLearn"}});
        map_.reset();
    }
}

void MixerView::mapPick(uint32_t node, const std::string& action, bool menu) {
    if (map_) map_->pick(Json{{"action", action}, {"node", node}}, menu);
}

size_t MixerView::mapTargets() const { return map_ ? map_->targets().size() : 0; }

void MixerView::paint(Graphics& g) { g.fillAll(colours::background); }

void MixerView::changeListenerCallback(ChangeBroadcaster*) {
    std::erase_if(players_, [this](const auto& p) { return !model_.node(p.first); });  // (its source gone: its window too)
    rebuild();
}

void MixerView::timerCallback() {
    // A scene gliding moves faders the model hasn't seen: read them again while it does.
    if (model_.controller().handle(Json{{"cmd", "scenes"}}).value("gliding", false)) model_.sync();
    pollScans();
    if (getPeer() != nullptr && !isShowing()) return;  // (minimised or in the tray: no meters to draw)
    stepDrawer(0.25f);  // (a slide in progress: about 150 ms open or shut)
    updateMeters();
}

void MixerView::updateMeters() {
    const Json meters = model_.meters();
    levels_.clear();
    for (auto it = meters.begin(); it != meters.end(); ++it)
        levels_[static_cast<uint32_t>(std::stoul(it.key()))] = it->value("level", 0.0f);
    if (simple_) {
        // What each is doing, and the wires again when what's lit has changed.
        std::string lit;
        for (auto& s : strips_) {
            const String a = activity(s->id);
            s->state.setText(a, dontSendNotification);
            s->state.setColour(Label::textColourId, a == TRANS("Playing") ? colours::good : colours::dim);
            lit += a.toStdString() + ";";
        }
        for (auto& b : sources_) {
            const String a = activity(b->id);
            const bool playing = a == TRANS("Playing");
            if (b->state != a || b->playing != playing) {
                b->state = a;
                b->playing = playing;
                b->repaint();
            }
            lit += a.toStdString() + ";";
        }
        if (lit != activity_) {
            activity_ = lit;
            wires_->repaint();
        }
    }
    for (auto& s : strips_) {
        const std::string key = std::to_string(s->id);
        // Two sides for a stereo strip (after its pan), one for mono.
        const Json m = meters.contains(key) ? meters[key] : Json::object();
        const auto n = model_.node(s->id);
        if (n && n->value("channels", 2) >= 2) s->meter.setLevels(m.value("left", 0.0f), m.value("right", 0.0f));
        else s->meter.setLevel(m.value("level", 0.0f));
        // An output's loudness: short-term on the strip; momentary and integrated in its tooltip.
        if (meters.contains(key) && meters[key].contains("loudness")) {
            const Json& l = meters[key]["loudness"];
            auto text = [](float lufs) { return lufs <= -119.0f ? String("-inf") : String(lufs, 1); };
            const float s3 = l.value("shortTerm", -120.0f);
            s->loudness.setText(text(s3) + " LUFS", dontSendNotification);
            s->loudness.setColour(Label::textColourId, s3 > -9.0f ? colours::hot : s3 > -14.0f ? colours::warn : colours::dim);
            s->setTooltip(TRANS("Node %1").replace("%1", String(s->id)) + "   " + TRANS("Loudness") + ": M " + text(l.value("momentary", -120.0f)) + "  S " + text(s3) + "  I " +
                          text(l.value("integrated", -120.0f)) + " LUFS");
        }
    }
}

Slider* MixerView::fader(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->fader;
    return nullptr;
}
Slider* MixerView::pan(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->pan;
    return nullptr;
}
Label* MixerView::loudness(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->loudness;
    return nullptr;
}
Button* MixerView::mute(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->mute;
    return nullptr;
}
Button* MixerView::solo(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->solo;
    return nullptr;
}
StripMeter* MixerView::meter(uint32_t node) {
    for (auto& s : strips_)
        if (s->id == node) return &s->meter;
    return nullptr;
}

// ---------------------------------------------------------------- StackView

struct StackView::Slot : Component {
    uint32_t index = 0;
    Label title;
    ToggleButton in{TRANS("In")};
    TextButton up{"^"}, down{"v"}, remove{"x"}, edit{TRANS("Open window")};
    // A plugin with its own window: a placeholder (what it is, and a button to its window) rather
    // than its parameters, which its window shows as its makers meant.
    bool hasEditor = false;
    Label placeholder;
    LedMeter meter;
    struct Control {
        uint32_t param = 0;
        bool readOnly = false;
        float min = 0.0f, max = 1.0f;
        std::unique_ptr<Label> label;
        std::unique_ptr<Slider> slider;
        std::unique_ptr<ToggleButton> toggle;
        std::unique_ptr<ComboBox> choice;
        std::unique_ptr<Label> reading;
    };
    std::vector<Control> controls;

    int heightNeeded() const { return hasEditor ? 34 + 44 : 34 + 26 * static_cast<int>(controls.size()); }
    void paint(Graphics& g) override {
        g.setColour(in.getToggleState() ? colours::raised : colours::panel);
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2.0f), 4.0f);
    }
    void resized() override {
        auto b = getLocalBounds().reduced(6);
        auto top = b.removeFromTop(24);
        meter.setBounds(top.removeFromRight(14));
        remove.setBounds(top.removeFromRight(26));
        down.setBounds(top.removeFromRight(26));
        up.setBounds(top.removeFromRight(26));
        in.setBounds(top.removeFromRight(50));
        title.setBounds(top);
        if (hasEditor) {
            auto row = b.removeFromTop(40).reduced(0, 4);
            edit.setBounds(row.removeFromRight(150));
            placeholder.setBounds(row);
            return;
        }
        for (auto& c : controls) {
            auto row = b.removeFromTop(26);
            c.label->setBounds(row.removeFromLeft(140));
            if (c.slider) c.slider->setBounds(row);
            if (c.toggle) c.toggle->setBounds(row);
            if (c.choice) c.choice->setBounds(row.withWidth(std::min(row.getWidth(), 220)));
            if (c.reading) c.reading->setBounds(row);
        }
    }
};

StackView::StackView(Model& model, uint32_t node, Editors* editors)
    : model_(model), fixed_(node), ownEditors_(editors ? nullptr : std::make_unique<Editors>(model)),
      editors_(editors ? editors : ownEditors_.get()) {
    model_.addChangeListener(this);
    title_.setFont(Font(FontOptions(18.0f, Font::bold)));
    addAndMakeVisible(title_);
    remove_.setButtonText(TRANS("Remove"));
    close_.setButtonText(TRANS("Close"));
    close_.onClick = [this] {
        if (onClose_) onClose_();
    };
    addChildComponent(close_);
    add_.setTextWhenNothingSelected(TRANS("Add section..."));
    preset_.setTextWhenNothingSelected(TRANS("Preset..."));
    key_.setTextWhenNothingSelected(TRANS("No key"));
    preset_.addItemList({"BROADCAST", "CALLS", "CLEAN"}, 1);
    add_.onChange = [this] {
        const int i = add_.getSelectedItemIndex();
        if (i >= 0 && static_cast<size_t>(i) < modifierIds_.size() && target())
            model_.addSection(target(), modifierIds_[static_cast<size_t>(i)]);
        add_.setSelectedId(0, dontSendNotification);
    };
    preset_.onChange = [this] {
        if (preset_.getSelectedId() > 0 && target()) model_.applyPreset(target(), preset_.getText().toStdString());
        preset_.setSelectedId(0, dontSendNotification);
    };
    key_.onChange = [this] {
        const int i = key_.getSelectedItemIndex();
        if (!target() || i < 0) return;
        if (i == 0) model_.clearKey(target());
        else model_.setKey(static_cast<uint32_t>(std::stoul(keyIds_[static_cast<size_t>(i - 1)])), target());
    };
    remove_.onClick = [this] {
        if (target()) model_.removeNode(target());
    };
    for (Component* c : std::initializer_list<Component*>{&add_, &preset_, &key_, &remove_}) addAndMakeVisible(c);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);
    rebuild();
    startTimerHz(15);
}

StackView::~StackView() { model_.removeChangeListener(this); }

void StackView::setOnClose(std::function<void()> close) {
    onClose_ = std::move(close);
    close_.setVisible(onClose_ != nullptr);
    resized();
}

void StackView::rebuild() {
    const uint32_t node = target();
    const auto n = node ? model_.node(node) : std::nullopt;
    const bool hasStack = n && (*n)["kind"] != "source";
    Json stack = hasStack ? model_.stack(node) : Json::object();
    const Json slots = stack.value("slots", Json::array());

    std::string shape = std::to_string(node) + ":";
    for (const Json& s : slots) shape += s["modifier"].get<std::string>() + (s["bypassed"].get<bool>() ? "-" : "+");
    if (n) shape += "/" + (*n)["name"].get<std::string>() + "/" + model_.graph()["edges"].dump();
    const auto mods = model_.modifiers();
    shape += "/" + std::to_string(mods.size());
    if (shape == shape_) return;
    shape_ = shape;

    title_.setText(n ? str(*n, "name") + "  (" + TRANS(str(*n, "kind")) + ")" : TRANS("Select a strip"), dontSendNotification);
    for (Component* c : std::initializer_list<Component*>{&add_, &preset_, &key_}) c->setEnabled(hasStack);
    remove_.setEnabled(n.has_value());

    add_.clear(dontSendNotification);
    modifierIds_.clear();
    for (const Json& m : mods) {
        add_.addItem(str(m, "name") + (m.value("builtin", true) ? "" : "  [" + str(m, "format") + "]"), static_cast<int>(modifierIds_.size()) + 1);
        modifierIds_.push_back(m["id"]);
    }
    key_.clear(dontSendNotification);
    keyIds_.clear();
    key_.addItem(TRANS("No key"), 1);
    for (const Json& other : model_.graph()["nodes"])
        if (other["id"] != node && other["kind"] != "output") {
            key_.addItem(TRANS("Key:") + " " + str(other, "name"), static_cast<int>(keyIds_.size()) + 2);
            keyIds_.push_back(other["id"].dump());
        }
    if (auto key = n ? model_.keyOf(node) : std::nullopt) {
        for (size_t i = 0; i < keyIds_.size(); ++i)
            if (keyIds_[i] == std::to_string(*key)) key_.setSelectedItemIndex(static_cast<int>(i) + 1, dontSendNotification);
    } else {
        key_.setSelectedItemIndex(0, dontSendNotification);
    }

    slots_.clear();
    for (size_t i = 0; i < slots.size(); ++i) {
        const Json& s = slots[i];
        auto slot = std::make_unique<Slot>();
        slot->index = static_cast<uint32_t>(i);
        slot->title.setText(TRANS(str(s, "name")), dontSendNotification);
        slot->title.setFont(Font(FontOptions(15.0f, Font::bold)));
        slot->in.setToggleState(!s["bypassed"].get<bool>(), dontSendNotification);
        const uint32_t index = slot->index;
        slot->in.onClick = [this, index, b = &slot->in] { model_.setBypassed(target(), index, !b->getToggleState()); };
        slot->up.onClick = [this, index] { model_.moveSection(target(), index, -1); };
        slot->down.onClick = [this, index] { model_.moveSection(target(), index, +1); };
        slot->remove.onClick = [this, index] { model_.removeSection(target(), index); };
        slot->hasEditor = s.value("editor", false);
        if (slot->hasEditor) {
            slot->edit.onClick = [this, index, name = str(s, "name")] {
                const auto n = model_.node(target());
                editors_->open(target(), index, (n ? str(*n, "name") + ": " : String()) + name);
            };
            slot->edit.setColour(TextButton::buttonColourId, colours::accent.darker(0.3f));
            slot->addAndMakeVisible(slot->edit);
            slot->placeholder.setText(str(s, "vendor"), dontSendNotification);
            slot->placeholder.setColour(Label::textColourId, colours::dim);
            slot->addAndMakeVisible(slot->placeholder);
        }
        for (Component* c : std::initializer_list<Component*>{&slot->title, &slot->in, &slot->up, &slot->down, &slot->remove, &slot->meter})
            slot->addAndMakeVisible(c);
        for (const Json& p : s["params"]) {
            if (slot->hasEditor) break;  // (its window has them)
            Slot::Control c;
            c.param = p["id"];
            c.readOnly = p.value("readOnly", false);
            c.min = p["min"];
            c.max = p["max"];
            String unit = str(p, "unit");
            c.label = std::make_unique<Label>();
            c.label->setText(TRANS(str(p, "name")), dontSendNotification);
            c.label->setColour(Label::textColourId, colours::dim);
            slot->addAndMakeVisible(*c.label);
            const uint32_t param = c.param;
            if (c.readOnly) {
                c.reading = std::make_unique<Label>();
                c.reading->setColour(Label::textColourId, colours::accent);
                slot->addAndMakeVisible(*c.reading);
            } else if (p.contains("choices")) {
                c.choice = std::make_unique<ComboBox>();
                int item = 1;
                for (const Json& label : p["choices"]) c.choice->addItem(TRANS(String::fromUTF8(label.get<std::string>().c_str())), item++);
                c.choice->setSelectedItemIndex(static_cast<int>(std::lround(p["value"].get<float>() - c.min)), dontSendNotification);
                c.choice->onChange = [this, index, param, min = c.min, box = c.choice.get()] {
                    model_.setParam(target(), index, param, min + static_cast<float>(box->getSelectedItemIndex()));
                };
                slot->addAndMakeVisible(*c.choice);
            } else if (p.value("switch", false)) {
                c.toggle = std::make_unique<ToggleButton>();
                c.toggle->setToggleState(p["value"].get<float>() >= 0.5f, dontSendNotification);
                c.toggle->onClick = [this, index, param, t = c.toggle.get()] {
                    model_.setParam(target(), index, param, t->getToggleState() ? 1.0f : 0.0f);
                };
                slot->addAndMakeVisible(*c.toggle);
            } else {
                c.slider = std::make_unique<Slider>(Slider::LinearHorizontal, Slider::TextBoxRight);
                c.slider->setRange(c.min, c.max, p.value("stepped", false) ? 1.0 : 0.0);
                if (unit == "Hz" && c.min > 0.0f) c.slider->setSkewFactorFromMidPoint(std::sqrt(static_cast<double>(c.min) * c.max));
                c.slider->setValue(p["value"].get<float>(), dontSendNotification);
                c.slider->setDoubleClickReturnValue(true, p["default"].get<float>());
                if (unit.isNotEmpty()) c.slider->setTextValueSuffix(" " + unit);
                c.slider->setNumDecimalPlacesToDisplay(p.value("stepped", false) ? 0 : 1);
                c.slider->setTextBoxStyle(Slider::TextBoxRight, false, 80, 20);
                c.slider->onValueChange = [this, index, param, sl = c.slider.get()] {
                    model_.setParam(target(), index, param, static_cast<float>(sl->getValue()));
                };
                slot->addAndMakeVisible(*c.slider);
            }
            slot->controls.push_back(std::move(c));
        }
        content_.addAndMakeVisible(*slot);
        slots_.push_back(std::move(slot));
    }
    resized();
}

void StackView::resized() {
    auto b = getLocalBounds().reduced(8);
    auto head = b.removeFromTop(28);
    if (close_.isVisible()) {
        close_.setBounds(head.removeFromRight(70));
        head.removeFromRight(6);
    }
    remove_.setBounds(head.removeFromRight(110));
    title_.setBounds(head);
    auto row = b.removeFromTop(30).reduced(0, 3);
    const int w = row.getWidth() / 3;
    add_.setBounds(row.removeFromLeft(w).reduced(2, 0));
    preset_.setBounds(row.removeFromLeft(w).reduced(2, 0));
    key_.setBounds(row.reduced(2, 0));
    viewport_.setBounds(b);
    int y = 0;
    const int width = std::max(200, viewport_.getMaximumVisibleWidth());
    for (auto& s : slots_) {
        s->setBounds(0, y, width, s->heightNeeded());
        y += s->heightNeeded() + 4;
    }
    content_.setSize(width, std::max(y, 1));
}

void StackView::paint(Graphics& g) { g.fillAll(colours::panel); }

void StackView::changeListenerCallback(ChangeBroadcaster*) { rebuild(); }

void StackView::timerCallback() {
    if (!target() || slots_.empty() || (getPeer() != nullptr && !isShowing())) return;
    const Json stack = model_.stack(target());
    const Json slots = stack.value("slots", Json::array());
    for (auto& s : slots_) {
        if (s->index >= slots.size()) continue;
        const Json& js = slots[s->index];
        s->meter.setLevel(js.value("level", 0.0f));
        for (auto& c : s->controls) {
            for (const Json& p : js["params"]) {
                if (p["id"] != c.param) continue;
                const float v = p["value"].get<float>();
                // Changed elsewhere (undo, MIDI, OSC, a scene): followed, unless it's in hand.
                if (c.reading)
                    c.reading->setText(p.contains("text") ? TRANS(str(p, "text")) : String(v, 1) + " " + str(p, "unit"), dontSendNotification);
                if (c.slider && !c.slider->isMouseButtonDown() && std::fabs(c.slider->getValue() - v) > 1.0e-4)
                    c.slider->setValue(v, dontSendNotification);
                if (c.toggle) c.toggle->setToggleState(v >= 0.5f, dontSendNotification);
                if (c.choice && !c.choice->isPopupActive()) c.choice->setSelectedItemIndex(static_cast<int>(std::lround(v - c.min)), dontSendNotification);
            }
        }
    }
}

Slider* StackView::paramSlider(uint32_t slot, uint32_t param) {
    for (auto& s : slots_)
        if (s->index == slot)
            for (auto& c : s->controls)
                if (c.param == param) return c.slider.get();
    return nullptr;
}

ComboBox* StackView::paramChoice(uint32_t slot, uint32_t param) {
    for (auto& s : slots_)
        if (s->index == slot)
            for (auto& c : s->controls)
                if (c.param == param) return c.choice.get();
    return nullptr;
}

Button* StackView::editButton(uint32_t slot) {
    for (auto& s : slots_)
        if (s->index == slot && s->hasEditor) return &s->edit;
    return nullptr;
}

Button* StackView::bypassButton(uint32_t slot) {
    for (auto& s : slots_)
        if (s->index == slot) return &s->in;
    return nullptr;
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
    model_.addChangeListener(this);
    refresh();
    startTimer(2000);
}

DevicesView::~DevicesView() { model_.removeChangeListener(this); }

void DevicesView::changeListenerCallback(ChangeBroadcaster*) {
    // Windows said its devices changed: read them again now rather than at the next tick.
    if (model_.deviceChanges() == seenChanges_) return;
    seenChanges_ = model_.deviceChanges();
    refresh();
}

void DevicesView::refresh() {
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
            r->on.onClick = [this, id, b = &r->on] { model_.run(Json{{"cmd", "setEnabled"}, {"device", id}, {"enabled", b->getToggleState()}}); refresh(); };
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
    viewport_.setBounds(getLocalBounds().reduced(8).withTrimmedTop(34));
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
const char* const kMidiActions[] = {"fader", "pan", "mute", "bypass", "param", "pad"};
enum { kFader, kPan, kMute, kBypass, kParam, kPad };

String midiSourceText(const Json& s) {
    return (s.value("kind", "cc") == "note" ? TRANS("Note") : String("CC")) + " " + String(s.value("number", 0)) +
           (s.value("channel", 0) ? ", " + TRANS("channel %1").replace("%1", String(s.value("channel", 0))) : String()) +
           (s.contains("device") ? "  (" + str(s, "device") + ")" : String());
}
}  // namespace

MidiView::MidiView(Model& model) : model_(model) {
    action_.addItemList({TRANS("Fader"), TRANS("Pan"), TRANS("Mute"), TRANS("Section in/out"), TRANS("Parameter"), TRANS("Pad")}, 1);
    action_.setSelectedId(1, dontSendNotification);
    node_.setTextWhenNothingSelected(TRANS("Strip..."));
    slot_.setTextWhenNothingSelected(TRANS("Section..."));
    param_.setTextWhenNothingSelected(TRANS("Parameter..."));
    node_.onChange = [this] { fillSlots(); };
    action_.onChange = [this] { fillTargets(); };  // (a pad's list is the Pads sources)
    slot_.onChange = [this] { fillSlots(); };
    learn_.onClick = [this] {
        if (learning_) return cancelLearn();  // (Learn again: cancelled)
        const int n = node_.getSelectedItemIndex(), a = std::max(0, action_.getSelectedItemIndex());
        if (n < 0) return model_.report((a == kPad ? TRANS("choose a Pads source") : TRANS("choose a strip")).toStdString());
        Json target = {{"action", kMidiActions[a]}, {"node", nodeIds_[static_cast<size_t>(n)]}};
        if (a == kBypass || a == kParam) target["slot"] = std::max(0, slot_.getSelectedItemIndex());
        if (a == kParam || a == kPad) {
            if (param_.getSelectedItemIndex() < 0) return model_.report((a == kPad ? TRANS("choose a pad") : TRANS("choose a parameter")).toStdString());
            target["param"] = paramIds_[static_cast<size_t>(param_.getSelectedItemIndex())];
        }
        model_.run(Json{{"cmd", "midiLearn"}, {"target", target}});
        grabKeyboardFocus();  // (so Esc cancels)
        refresh();
    };
    clear_.onClick = [this] { clearAll(); };
    map_.setTooltip("Ctrl+L");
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
    const bool pads = action_.getSelectedItemIndex() == kPad;
    const auto before = nodeIds_;
    node_.clear(dontSendNotification);
    nodeIds_.clear();
    for (const Json& n : model_.graph()["nodes"])
        if (pads ? n["kind"] == "source" && n.value("device", "") == "pads" : n["kind"] != "source") {
            nodeIds_.push_back(n["id"]);
            node_.addItem(str(n, "name"), static_cast<int>(nodeIds_.size()));
        }
    node_.setTextWhenNothingSelected(pads ? TRANS("Pads...") : TRANS("Strip..."));
    if (was >= 0 && nodeIds_ == before && was < static_cast<int>(nodeIds_.size())) node_.setSelectedItemIndex(was, dontSendNotification);
    else if (pads && nodeIds_.size() == 1) node_.setSelectedItemIndex(0, dontSendNotification);
    fillSlots();
}

void MidiView::fillSlots() {
    const int a = action_.getSelectedItemIndex();
    const bool needsSlot = a == kBypass || a == kParam, needsParam = a == kParam || a == kPad;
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
    param_.setTextWhenNothingSelected(TRANS("Parameter..."));
    if (n < 0) return;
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
    for (const Json& m : list) shape.push_back({m["source"], m["target"]});
    clear_.setEnabled(!list.empty());
    if (shape.dump() != shape_) {
        shape_ = shape.dump();
        rows_.clear();
        for (size_t i = 0; i < list.size(); ++i) {
            const Json& m = list[i];
            auto row = std::make_unique<Row>();
            const Json& t = m["target"];
            String target = TRANS(str(t, "action")) + ": ";
            if (auto n = model_.node(t["node"])) target += str(*n, "name");
            if (t.contains("slot")) target += ", " + TRANS("section %1").replace("%1", String(t["slot"].get<int>() + 1));
            if (t["action"] == "pad") target += ", " + TRANS("Pad %1").replace("%1", String(t.value("param", 0) + 1));
            else if (t.contains("param")) target += ", " + TRANS("parameter %1").replace("%1", String(t["param"].get<int>()));
            row->text.setText(midiSourceText(m["source"]) + "  ->  " + target, dontSendNotification);
            row->remove.onClick = [this, i] {
                model_.run(Json{{"cmd", "midiUnmap"}, {"index", i}});
                refresh();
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
                menu.showMenuAsync(PopupMenu::Options(), [this, pad](int r) {
                    if (r == 2) model_.run(Json{{"cmd", "padStop"}, {"node", node()}, {"pad", pad}});
                    if (r != 1) return;
                    chooser_ = std::make_unique<FileChooser>(TRANS("Pad %1 sound").replace("%1", String(pad + 1)), File(), "*.wav;*.mp3;*.m4a;*.flac;*.aac;*.wma;*.ogg");
                    chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this, pad](const FileChooser& fc) {
                        if (fc.getResult() != File())
                            model_.run(Json{{"cmd", "padLoad"}, {"node", node()}, {"pad", pad}, {"path", fc.getResult().getFullPathName().toStdString()}});
                        refresh();
                        selectPad(pad);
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
    model_.addChangeListener(this);
    refresh();
    startTimer(33);
}

TapeView::~TapeView() {
    model_.removeChangeListener(this);
    for (Button* b : {&add_, &play_, &pause_, &next_, &clear_}) b->setLookAndFeel(nullptr);
}

void TapeView::timerCallback() {
    if (!isShowing()) return;  // (a page not on screen isn't read again: some reads are slow)
    if (++ticks_ % 8 == 0) refresh();
    if (playing_) {
        reel_ = std::fmod(reel_ + 0.11f, MathConstants<float>::twoPi);
        repaint(window_);
    }
}

void TapeView::refresh() {
    const bool there = model_.node(node_).has_value();
    for (Button* b : {&add_, &play_, &pause_, &next_, &clear_}) b->setEnabled(there);
    if (!there) {
        show(Json{{"playlist", Json::array()}});
        return;
    }
    show(model_.controller().handle(Json{{"cmd", "tape"}, {"node", node()}}));
}

void TapeView::show(const Json& t) {
    const Json list = t.value("playlist", Json::array());
    playing_ = t.value("playing", false);
    current_ = t.value("current", -1);
    count_ = list.size();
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
            auto label = std::make_unique<Label>();
            const bool now = static_cast<int>(i) == current_;
            label->setText(String(static_cast<int>(i) + 1) + ".  " + File(String::fromUTF8(list[i].get<std::string>().c_str())).getFileName(),
                           dontSendNotification);
            label->setFont(FontOptions(14.0f, now ? Font::bold : Font::plain));
            label->setColour(Label::textColourId, now ? kRed : kInk);
            addAndMakeVisible(*label);
            items_.push_back(std::move(label));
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
    b.removeFromTop(14);
    card_ = b;
    auto rows = card_.reduced(18, 10).withTrimmedLeft(16);
    for (auto& l : items_) {
        l->setVisible(rows.getHeight() >= 22);
        l->setBounds(rows.removeFromTop(22));
    }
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
}

// ---------------------------------------------------------------- AudioView

namespace {
void sectionTitle(Label& l, const String& text) {
    l.setText(text, dontSendNotification);
    l.setFont(Font(FontOptions(12.0f, Font::bold)));
    l.setColour(Label::textColourId, colours::dim);
}
}  // namespace

AudioView::AudioView(AudioSystem& system) : system_(system) {
    sectionTitle(clockTitle_, TRANS("CLOCK"));
    sectionTitle(streamsTitle_, TRANS("STREAMS"));
    sectionTitle(cableTitle_, TRANS("VB-CABLE"));
    rateLabel_.setText(TRANS("Rate"), dontSendNotification);
    blockLabel_.setText(TRANS("Block"), dontSendNotification);
    asioLabel_.setText(TRANS("Buffer"), dontSendNotification);
    for (Label* l : {&rateLabel_, &blockLabel_, &asioLabel_}) l->setJustificationType(Justification::centredRight);
    note_.setColour(Label::textColourId, colours::dim);
    cableNote_.setColour(Label::textColourId, colours::dim);

    fillClocks();
    for (int r : {44100, 48000, 88200, 96000}) rate_.addItem(String(r) + " Hz", r);
    for (int b : {64, 128, 256, 480, 512, 1024}) block_.addItem(String(b), b);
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

    for (Component* c : std::initializer_list<Component*>{&clockTitle_, &streamsTitle_, &cableTitle_, &note_, &cableNote_, &rateLabel_, &blockLabel_,
                                                          &asioLabel_, &clock_, &rate_, &block_, &asioBuffer_, &cableRate_, &cableLatency_, &panel_,
                                                          &restart_, &cableApply_})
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
    if (++ticks_ % 4 == 0 && !clock_.isPopupActive()) {  // (every 2 s) devices connected or gone
        const int before = clock_.getNumItems();
        fillClocks();
        if (clock_.getNumItems() != before) refresh();
    }
}

void AudioView::resized() {
    auto b = getLocalBounds().reduced(12);
    clockTitle_.setBounds(b.removeFromTop(18));
    auto row = b.removeFromTop(28);
    clock_.setBounds(row.removeFromLeft(380));
    row.removeFromLeft(8);
    if (rate_.isVisible()) {
        rateLabel_.setBounds(row.removeFromLeft(50));
        rate_.setBounds(row.removeFromLeft(110));
        blockLabel_.setBounds(row.removeFromLeft(56));
        block_.setBounds(row.removeFromLeft(80));
    }
    if (asioBuffer_.isVisible()) {
        asioLabel_.setBounds(row.removeFromLeft(60));
        asioBuffer_.setBounds(row.removeFromLeft(170));
        row.removeFromLeft(8);
        panel_.setBounds(row.removeFromLeft(170));
    }
    b.removeFromTop(4);
    auto noteRow = b.removeFromTop(26);
    if (restart_.isVisible()) restart_.setBounds(noteRow.removeFromRight(120));
    note_.setBounds(noteRow);
    b.removeFromTop(10);
    // VB-CABLE at the bottom; the streams fill what's between.
    auto cable = b.removeFromBottom(58);
    cableTitle_.setBounds(cable.removeFromTop(18));
    auto crow = cable.removeFromTop(28);
    cableRate_.setBounds(crow.removeFromLeft(130));
    crow.removeFromLeft(6);
    cableLatency_.setBounds(crow.removeFromLeft(170));
    crow.removeFromLeft(6);
    cableApply_.setBounds(crow.removeFromLeft(90));
    crow.removeFromLeft(10);
    cableNote_.setBounds(crow);
    b.removeFromBottom(10);
    streamsTitle_.setBounds(b.removeFromTop(18));
    streamsArea_ = b;
}

void AudioView::paint(Graphics& g) {
    g.fillAll(colours::background);
    // The streams: each open device, which way, how its buffer is doing.
    auto area = streamsArea_;
    g.setColour(colours::panel);
    g.fillRoundedRectangle(area.toFloat(), 4.0f);
    area.reduce(8, 4);
    const std::pair<String, int> columns[] = {{TRANS("Stream"), 200}, {TRANS("Device"), 250}, {TRANS("Dir"), 50},
                                              {TRANS("Drift"), 90},   {TRANS("Under / over / resync"), 170}, {TRANS("State"), 0}};
    auto rowAt = [&](int r) { return Rectangle<int>(area.getX(), area.getY() + r * 22, area.getWidth(), 22); };
    auto cells = [&](Rectangle<int> row, const std::array<String, 6>& texts) {
        for (size_t c = 0; c < 6; ++c) {
            const int w = columns[c].second ? columns[c].second : row.getWidth();
            g.drawText(texts[c], row.removeFromLeft(w).reduced(2, 0), Justification::centredLeft, true);
        }
    };
    g.setFont(Font(FontOptions(12.0f, Font::bold)));
    g.setColour(colours::dim);
    cells(rowAt(0), {columns[0].first, columns[1].first, columns[2].first, columns[3].first, columns[4].first, columns[5].first});
    g.setFont(Font(FontOptions(13.0f)));
    if (streams_.empty()) {
        g.drawText(TRANS("No active streams"), rowAt(1), Justification::centredLeft);
        return;
    }
    int r = 1;
    for (const auto& s : streams_) {
        const bool trouble = !s.open || s.lost || s.underruns || s.overruns || s.resyncs;
        g.setColour(trouble ? colours::hot : colours::text);
        const String state = !s.open ? String::fromUTF8(s.error.c_str()) : s.lost ? TRANS("lost") : s.direct ? TRANS("clock") : TRANS("ok");
        cells(rowAt(r++), {String::fromUTF8(s.name.c_str()), String::fromUTF8(s.device.c_str()), s.input ? TRANS("in") : TRANS("out"),
                           s.direct || !s.open ? String() : String(s.ppm, 1) + " ppm",
                           s.direct || !s.open ? String()
                                               : String(static_cast<int>(s.underruns)) + " / " + String(static_cast<int>(s.overruns)) + " / " +
                                                     String(static_cast<int>(s.resyncs)),
                           state});
        if (rowAt(r).getBottom() > area.getBottom()) break;
    }
}

// ---------------------------------------------------------------- HotkeysView

namespace {
const char* const kHotkeyActions[] = {"mute", "talk", "cut", "scene", "pad", "macro", "overlay", "mini", "replay"};
String hotkeyActionName(const std::string& a) {
    if (a == "mute") return TRANS("Mute");
    if (a == "talk") return TRANS("Hold to talk");
    if (a == "cut") return TRANS("Hold to mute");
    if (a == "scene") return TRANS("Scene");
    if (a == "pad") return TRANS("Pad");
    if (a == "macro") return TRANS("Macro");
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
    std::string shape = list.dump() + model_.graph()["nodes"].dump() + scenes.dump() + std::to_string(capturing_) +
                        model_.controller().handle(Json{{"cmd", "macros"}}).value("macros", Json::array()).dump();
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
            refresh();
            grabKeyboardFocus();
        };
        int item = 1;
        for (const char* a : kHotkeyActions) {
            r->action.addItem(hotkeyActionName(a), item);
            if (action == a) r->action.setSelectedId(item, dontSendNotification);
            ++item;
        }
        // What it acts on: a strip (mute, talk, cut), a scene, or a pads source and a pad.
        const bool onStrip = action == "mute" || action == "talk" || action == "cut";
        item = 1;
        if (onStrip || action == "pad") {
            for (const Json& n : model_.graph()["nodes"]) {
                const bool fits = onStrip ? n["kind"] != "source" : n.value("device", "") == "pads";
                if (!fits) continue;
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
        if (action == "macro")
            for (const Json& m : model_.controller().handle(Json{{"cmd", "macros"}}).value("macros", Json::array())) {
                r->target.addItem(str(m, "name"), item);
                r->targets.push_back(m["name"]);
                if (m["name"].get<std::string>() == h.value("macro", std::string())) r->target.setSelectedId(item, dontSendNotification);
                ++item;
            }
        r->target.setVisible(onStrip || action == "pad" || action == "scene" || action == "macro");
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
            refresh();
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
    const bool onStrip = action == "mute" || action == "talk" || action == "cut";
    const bool sameKind = list[index].value("action", "") == action ||
                          (onStrip && (list[index]["action"] == "mute" || list[index]["action"] == "talk" || list[index]["action"] == "cut"));
    const int t = sameKind ? r.target.getSelectedItemIndex() : -1;
    if (onStrip || action == "pad") {
        // (another kind of action: its first fitting target)
        Json node;
        if (t >= 0 && static_cast<size_t>(t) < r.targets.size()) node = r.targets[static_cast<size_t>(t)];
        else
            for (const Json& n : model_.graph()["nodes"])
                if (onStrip ? n["kind"] != "source" : n.value("device", "") == "pads") {
                    node = n["id"];
                    break;
                }
        if (node.is_null()) return model_.report((onStrip ? TRANS("No channels") : TRANS("No Pads source")).toStdString());
        h["node"] = node;
        if (action == "pad") h["pad"] = std::max(0, r.pad.getSelectedId() - 1);
    } else if (action == "scene") {
        const Json scenes = model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array());
        if (t >= 0 && static_cast<size_t>(t) < r.targets.size()) h["scene"] = r.targets[static_cast<size_t>(t)];
        else if (!scenes.empty()) h["scene"] = scenes[0];
        else return model_.report(TRANS("No scenes").toStdString());
    } else if (action == "macro") {
        const Json macros = model_.controller().handle(Json{{"cmd", "macros"}}).value("macros", Json::array());
        if (t >= 0 && static_cast<size_t>(t) < r.targets.size()) h["macro"] = r.targets[static_cast<size_t>(t)];
        else if (!macros.empty()) h["macro"] = macros[0]["name"];
        else return model_.report(TRANS("No macros").toStdString());
    }
    model_.run(Json{{"cmd", "hotkeySet"}, {"index", index}, {"hotkey", h}});
    refresh();
}

bool HotkeysView::keyPressed(const KeyPress& key) {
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
    });
}

void HotkeysView::resized() {
    auto b = getLocalBounds().reduced(12);
    add_.setBounds(b.removeFromTop(30).withWidth(150));
    b.removeFromTop(10);
    empty_.setBounds(b.removeFromTop(30));
    for (auto& r : rows_) r->setBounds(b.removeFromTop(38));
    fixedArea_ = b.removeFromBottom(26 + 20 * static_cast<int>(fixedKeys().size()));
}

const std::vector<std::pair<const char*, String>>& HotkeysView::fixedKeys() {
    // Faider's own keys, in its window (not global, not changeable).
    static const std::vector<std::pair<const char*, String>> keys = {
        {"Ctrl+K", TRANS("Find")}, {"Ctrl+L", TRANS("MIDI map")}, {"Ctrl+Z", TRANS("Undo")}, {"Ctrl+Y", TRANS("Redo")}};
    return keys;
}

void HotkeysView::paint(Graphics& g) {
    g.fillAll(colours::background);
    auto b = fixedArea_;
    g.setColour(colours::dim);
    g.setFont(FontOptions(13.0f, Font::bold));
    g.drawText(TRANS("In Faider"), b.removeFromTop(26), Justification::centredLeft);
    g.setFont(FontOptions(13.0f));
    for (const auto& [key, what] : fixedKeys()) {
        auto row = b.removeFromTop(20);
        g.drawText(key, row.removeFromLeft(110), Justification::centredLeft);
        g.drawText(what, row, Justification::centredLeft);
    }
}

Button* HotkeysView::keyButton(size_t row) { return row < rows_.size() ? &rows_[row]->key : nullptr; }
ComboBox* HotkeysView::actionBox(size_t row) { return row < rows_.size() ? &rows_[row]->action : nullptr; }
ComboBox* HotkeysView::targetBox(size_t row) { return row < rows_.size() ? &rows_[row]->target : nullptr; }
ComboBox* HotkeysView::padBox(size_t row) { return row < rows_.size() ? &rows_[row]->pad : nullptr; }
Label* HotkeysView::statusLabel(size_t row) { return row < rows_.size() ? &rows_[row]->status : nullptr; }

// ---------------------------------------------------------------- AutomationView

struct AutomationView::Row : Component {
    Label text;
    TextButton remove;
    Row() {
        remove.setButtonText(TRANS("Remove"));
        addAndMakeVisible(text);
        addAndMakeVisible(remove);
    }
    void resized() override {
        auto b = getLocalBounds();
        remove.setBounds(b.removeFromRight(80).reduced(0, 3));
        text.setBounds(b);
    }
};

AutomationView::AutomationView(Model& model) : model_(model) {
    for (auto [label, text] : {std::pair{&oscTitle_, "OSC"}, {&obsTitle_, "OBS"}}) {
        label->setText(text, dontSendNotification);
        label->setFont(Font(FontOptions(15.0f, Font::bold)));
    }
    for (auto [label, text] : {std::pair{&targetsTitle_, TRANS("Targets")}, {&monitorTitle_, TRANS("Received")}, {&rulesTitle_, TRANS("Rules")}}) {
        label->setText(text.toUpperCase(), dontSendNotification);
        label->setFont(Font(FontOptions(11.0f, Font::bold)));
        label->setColour(Label::textColourId, colours::dim);
    }
    portLabel_.setText(TRANS("Port"), dontSendNotification);
    port_.setInputRestrictions(5, "0123456789");
    applyPort_.setButtonText(TRANS("Apply"));
    applyPort_.onClick = [this] {
        const int p = port_.getText().getIntValue();
        if (p < 1 || p > 65535) return model_.report(TRANS("Port: 1-65535").toStdString());
        if (!setOscPort) return;
        if (const std::string why = setOscPort(p); !why.empty()) model_.report(why);
        refresh();
    };
    oscOn_.setButtonText(TRANS("On"));
    oscOn_.setToggleState(true, dontSendNotification);
    oscOn_.onClick = [this] {
        if (!setOscOn) return;
        if (const std::string why = setOscOn(oscOn_.getToggleState()); !why.empty()) model_.report(why);
        refresh();
    };
    addAndMakeVisible(oscOn_);
    network_.setButtonText(TRANS("From other devices"));
    network_.onClick = [this] {
        if (!setOscNetwork) return;
        if (const std::string why = setOscNetwork(network_.getToggleState()); !why.empty()) model_.report(why);
        refresh();
    };
    // This PC's addresses on the network: what a tablet sends to.
    StringArray addresses;
    for (const auto& a : IPAddress::getAllAddresses(false))
        if (a != IPAddress::local() && !a.toString().startsWith("169.254")) addresses.add(a.toString());
    address_.setText(addresses.isEmpty() ? String() : TRANS("This PC") + ": " + addresses.joinIntoString(", "), dontSendNotification);
    address_.setColour(Label::textColourId, colours::dim);
    host_.setTextToShowWhenEmpty(TRANS("Host"), colours::dim);
    host_.setText("127.0.0.1", dontSendNotification);
    targetPort_.setTextToShowWhenEmpty(TRANS("Port"), colours::dim);
    targetPort_.setInputRestrictions(5, "0123456789");
    meters_.addItemList({TRANS("No meters"), TRANS("Meters 10/s"), TRANS("Meters 30/s")}, 1);
    meters_.setSelectedId(1, dontSendNotification);
    addTarget_.setButtonText(TRANS("Add"));
    addTarget_.onClick = [this] {
        static const int rates[] = {0, 10, 30};
        if (model_.run(Json{{"cmd", "oscTargetAdd"}, {"host", host_.getText().trim().toStdString()}, {"port", targetPort_.getText().getIntValue()},
                            {"meters", rates[std::max(0, meters_.getSelectedItemIndex())]}}).empty())
            targetPort_.clear();
        refresh();
    };
    monitor_.setJustificationType(Justification::topLeft);
    monitor_.setFont(Font(FontOptions(Font::getDefaultMonospacedFontName(), 12.0f, Font::plain)));
    monitor_.setColour(Label::backgroundColourId, colours::panel);
    obsHost_.setTextToShowWhenEmpty(TRANS("Host"), colours::dim);
    obsPort_.setTextToShowWhenEmpty(TRANS("Port"), colours::dim);
    obsPort_.setInputRestrictions(5, "0123456789");
    obsPassword_.setTextToShowWhenEmpty(TRANS("Password"), colours::dim);
    obsPassword_.setPasswordCharacter(static_cast<juce_wchar>(0x2022));
    connect_.setButtonText(TRANS("Connect"));
    connect_.onClick = [this] {
        model_.run(Json{{"cmd", "obsConnect"}, {"host", obsHost_.getText().trim().toStdString()}, {"port", obsPort_.getText().getIntValue()},
                        {"password", obsPassword_.getText().toStdString()}});
        obsPassword_.clear();  // (never kept)
        refresh();
    };
    obsScene_.setTextToShowWhenEmpty(TRANS("OBS scene"), colours::dim);
    faiderScene_.setTextWhenNothingSelected(TRANS("Scene..."));
    addSceneRule_.setButtonText(TRANS("Add"));
    addSceneRule_.onClick = [this] {
        const String scene = obsScene_.getText().trim();
        if (scene.isEmpty() || faiderScene_.getSelectedId() <= 0) return model_.report(TRANS("choose a scene").toStdString());
        model_.run(Json{{"cmd", "obsRuleAdd"}, {"from", "obs"}, {"event", "CurrentProgramSceneChanged"}, {"match", {{"sceneName", scene.toStdString()}}},
                        {"command", {{"cmd", "sceneRecall"}, {"name", faiderScene_.getText().toStdString()}}}});
        obsScene_.clear();
        refresh();
    };
    strip_.setTextWhenNothingSelected(TRANS("Strip..."));
    obsInput_.setTextToShowWhenEmpty(TRANS("OBS input"), colours::dim);
    addMuteRule_.setButtonText(TRANS("Add"));
    addMuteRule_.onClick = [this] {
        const int s = strip_.getSelectedItemIndex();
        const String input = obsInput_.getText().trim();
        if (s < 0 || input.isEmpty()) return model_.report(TRANS("choose a strip").toStdString());
        model_.run(Json{{"cmd", "obsRuleAdd"}, {"from", "faider"}, {"match", {{"event", "mute"}, {"node", stripIds_[static_cast<size_t>(s)]}}},
                        {"request", "SetInputMute"}, {"data", {{"inputName", input.toStdString()}, {"inputMuted", "$muted"}}}});
        obsInput_.clear();
        refresh();
    };
    obsState_.setColour(Label::textColourId, colours::dim);
    for (TextEditor* e : {&port_, &host_, &targetPort_, &obsHost_, &obsPort_, &obsPassword_, &obsScene_, &obsInput_}) {
        e->setJustification(Justification::centredLeft);
        e->setIndents(8, 0);
    }
    for (Component* c : std::initializer_list<Component*>{&oscTitle_, &obsTitle_, &targetsTitle_, &monitorTitle_, &rulesTitle_, &portLabel_,
                                                          &monitor_, &obsState_, &network_, &address_, &port_, &host_, &targetPort_, &obsHost_, &obsPort_,
                                                          &obsPassword_, &obsScene_, &obsInput_, &applyPort_, &addTarget_, &connect_,
                                                          &addSceneRule_, &addMuteRule_, &meters_, &faiderScene_, &strip_})
        addAndMakeVisible(c);
    const Json status = model_.controller().handle(Json{{"cmd", "obsStatus"}});
    obsHost_.setText(String::fromUTF8(status.value("host", std::string("127.0.0.1")).c_str()), dontSendNotification);
    obsPort_.setText(String(status.value("port", 4455)), dontSendNotification);
    refresh();
    startTimer(250);
}

Button* AutomationView::removeTargetButton(size_t i) { return i < targets_.size() ? &targets_[i]->remove : nullptr; }
Button* AutomationView::removeRuleButton(size_t i) { return i < rules_.size() ? &rules_[i]->remove : nullptr; }
String AutomationView::ruleText(size_t i) const { return i < rules_.size() ? rules_[i]->text.getText() : String(); }

void AutomationView::refresh() {
    auto& c = model_.controller();
    if (oscPort && !port_.hasKeyboardFocus(false)) port_.setText(String(oscPort()), dontSendNotification);
    if (oscNetwork) network_.setToggleState(oscNetwork(), dontSendNotification);
    if (oscOn) oscOn_.setToggleState(oscOn(), dontSendNotification);
    address_.setVisible(network_.getToggleState() && oscOn_.getToggleState());
    const Json targets = c.handle(Json{{"cmd", "oscTargets"}}).value("targets", Json::array());
    const Json rules = c.handle(Json{{"cmd", "obsRules"}});
    const Json scenes = c.handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array());
    const Json nodes = model_.graph()["nodes"];
    const std::string shape = targets.dump() + rules.dump() + scenes.dump() + nodes.dump();
    if (shape != shape_) {
        shape_ = shape;
        auto nameOf = [&](uint32_t id) {
            for (const Json& n : nodes)
                if (n["id"].get<uint32_t>() == id) return str(n, "name");
            return String(static_cast<int>(id));
        };
        targets_.clear();
        for (size_t i = 0; i < targets.size(); ++i) {
            const Json& t = targets[i];
            auto row = std::make_unique<Row>();
            const int m = t.value("meters", 0);
            row->text.setText(String::fromUTF8(t.value("host", std::string()).c_str()) + ":" + String(t.value("port", 0)) +
                                  (m > 0 ? "   " + TRANS("Meters") + " " + String(m) + "/s" : String()),
                              dontSendNotification);
            row->remove.onClick = [this, i] {
                model_.run(Json{{"cmd", "oscTargetRemove"}, {"index", i}});
                refresh();
            };
            addAndMakeVisible(*row);
            targets_.push_back(std::move(row));
        }
        rules_.clear();
        auto addRule = [&](const String& text, const char* from, size_t index) {
            auto row = std::make_unique<Row>();
            row->text.setText(text, dontSendNotification);
            row->remove.onClick = [this, from, index] {
                model_.run(Json{{"cmd", "obsRuleRemove"}, {"from", from}, {"index", index}});
                refresh();
            };
            addAndMakeVisible(*row);
            rules_.push_back(std::move(row));
        };
        const String arrow = String::fromUTF8("  \xe2\x86\x92  ");
        const Json fromObs = rules.value("fromObs", Json::array()), fromFaider = rules.value("fromFaider", Json::array());
        for (size_t i = 0; i < fromObs.size(); ++i) {
            const Json& r = fromObs[i];
            const std::string event = r.value("event", "");
            const Json command = r.value("command", Json::object());
            const String text = event == "CurrentProgramSceneChanged" && command.value("cmd", "") == "sceneRecall"
                                    ? "OBS " + str(r.value("match", Json::object()), "sceneName") + arrow + str(command, "name")
                                    : "OBS " + String(event) + arrow + String(command.value("cmd", std::string()));
            addRule(text, "obs", i);
        }
        for (size_t i = 0; i < fromFaider.size(); ++i) {
            const Json& r = fromFaider[i];
            const Json match = r.value("match", Json::object());
            const String text = match.value("event", "") == "mute" && match.contains("node") && r.value("request", "") == "SetInputMute"
                                    ? nameOf(match["node"].get<uint32_t>()) + " " + TRANS("Mute") + arrow + "OBS " + str(r.value("data", Json::object()), "inputName")
                                    : String(match.value("event", std::string())) + arrow + "OBS " + String(r.value("request", std::string()));
            addRule(text, "faider", i);
        }
        const String scene = faiderScene_.getText();
        faiderScene_.clear(dontSendNotification);
        for (size_t i = 0; i < scenes.size(); ++i) {
            faiderScene_.addItem(String::fromUTF8(scenes[i].get<std::string>().c_str()), static_cast<int>(i) + 1);
            if (faiderScene_.getItemText(static_cast<int>(i)) == scene) faiderScene_.setSelectedId(static_cast<int>(i) + 1, dontSendNotification);
        }
        const int was = strip_.getSelectedItemIndex();
        strip_.clear(dontSendNotification);
        stripIds_.clear();
        for (const Json& n : nodes)
            if (n["kind"] != "source") {
                stripIds_.push_back(n["id"]);
                strip_.addItem(str(n, "name"), static_cast<int>(stripIds_.size()));
            }
        if (was >= 0 && was < static_cast<int>(stripIds_.size())) strip_.setSelectedItemIndex(was, dontSendNotification);
        resized();
    }
    // The last messages in, newest first.
    const Json log = c.handle(Json{{"cmd", "oscLog"}}).value("messages", Json::array());
    String text;
    for (size_t i = log.size(); i-- > 0 && log.size() - i <= 14;) {
        const Json& m = log[i];
        const std::string result = m.value("result", "");
        text << String::fromUTF8(m.value("address", std::string()).c_str()) << "  " << String::fromUTF8(m.value("args", std::string()).c_str())
             << (result == "ok" ? String() : "   (" + (result == "unknown" ? TRANS("unknown") : String::fromUTF8(result.c_str())) + ")") << "\n";
    }
    monitor_.setText(text, dontSendNotification);
    const bool connected = c.handle(Json{{"cmd", "obsStatus"}}).value("connected", false);
    obsState_.setText(connected ? TRANS("Connected") : TRANS("Not connected"), dontSendNotification);
    obsState_.setColour(Label::textColourId, connected ? colours::good : colours::dim);
}

void AutomationView::resized() {
    auto b = getLocalBounds().reduced(16, 14);
    auto left = b.removeFromLeft((b.getWidth() - 24) / 2);
    b.removeFromLeft(24);
    auto right = b;
    auto line = [](Rectangle<int>& col, int h = 30) {
        auto r = col.removeFromTop(h);
        col.removeFromTop(6);
        return r;
    };
    // OSC
    oscTitle_.setBounds(line(left, 24));
    auto r = line(left);
    oscOn_.setBounds(r.removeFromLeft(70));
    portLabel_.setBounds(r.removeFromLeft(50));
    port_.setBounds(r.removeFromLeft(90));
    r.removeFromLeft(8);
    applyPort_.setBounds(r.removeFromLeft(80));
    r = line(left);
    network_.setBounds(r.removeFromLeft(190));
    address_.setBounds(r);
    left.removeFromTop(6);
    targetsTitle_.setBounds(line(left, 18));
    for (auto& t : targets_) t->setBounds(line(left));
    r = line(left);
    host_.setBounds(r.removeFromLeft(140));
    r.removeFromLeft(6);
    targetPort_.setBounds(r.removeFromLeft(70));
    r.removeFromLeft(6);
    addTarget_.setBounds(r.removeFromRight(70));
    r.removeFromRight(6);
    meters_.setBounds(r);
    left.removeFromTop(6);
    monitorTitle_.setBounds(line(left, 18));
    monitor_.setBounds(left);
    // OBS
    obsTitle_.setBounds(line(right, 24));
    r = line(right);
    obsHost_.setBounds(r.removeFromLeft(130));
    r.removeFromLeft(6);
    obsPort_.setBounds(r.removeFromLeft(64));
    r.removeFromLeft(6);
    connect_.setBounds(r.removeFromRight(86));
    r.removeFromRight(6);
    obsPassword_.setBounds(r);
    obsState_.setBounds(line(right, 20));
    right.removeFromTop(6);
    rulesTitle_.setBounds(line(right, 18));
    for (auto& rule : rules_) rule->setBounds(line(right));
    r = line(right);
    obsScene_.setBounds(r.removeFromLeft(150));
    r.removeFromLeft(6);
    addSceneRule_.setBounds(r.removeFromRight(70));
    r.removeFromRight(6);
    faiderScene_.setBounds(r);
    r = line(right);
    strip_.setBounds(r.removeFromLeft(150));
    r.removeFromLeft(6);
    addMuteRule_.setBounds(r.removeFromRight(70));
    r.removeFromRight(6);
    obsInput_.setBounds(r);
}

void AutomationView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- MacrosView

namespace {
// The step kinds offered, and the trigger kinds ("on" values), in their boxes' order.
const char* const kStepKinds[] = {"scene", "mute", "unmute", "volume", "wait", "pad", "record", "stop", "macro"};
const char* const kTriggerKinds[] = {"appStart", "appStop", "deviceOn", "deviceOff", "loud", "silent", "time", "scene", "steamvrStart", "steamvrStop"};
}  // namespace

struct MacrosView::Row : Component {
    Label text;
    TextButton remove, up, down, edit;
    const bool moves;  // a step: Up, Down, Edit too
    explicit Row(bool steps = false) : moves(steps) {
        remove.setButtonText(TRANS("Remove"));
        up.setButtonText(String::fromUTF8("\xe2\x96\xb2"));
        down.setButtonText(String::fromUTF8("\xe2\x96\xbc"));
        edit.setButtonText(TRANS("Edit"));
        addAndMakeVisible(text);
        addAndMakeVisible(remove);
        if (moves)
            for (Component* c : std::initializer_list<Component*>{&up, &down, &edit}) addAndMakeVisible(c);
    }
    void resized() override {
        auto b = getLocalBounds();
        remove.setBounds(b.removeFromRight(80).reduced(0, 3));
        if (moves) {
            b.removeFromRight(6);
            edit.setBounds(b.removeFromRight(60).reduced(0, 3));
            b.removeFromRight(6);
            down.setBounds(b.removeFromRight(30).reduced(0, 3));
            b.removeFromRight(4);
            up.setBounds(b.removeFromRight(30).reduced(0, 3));
        }
        text.setBounds(b);
    }
};

// A step back in the boxes, to change it (Add becomes Save).
void MacrosView::editStep(size_t i) {
    const Json steps = stepsOf(selected_);
    if (i >= steps.size()) return;
    const Json& s = steps[i];
    const std::string cmd = s.value("cmd", "");
    std::string kind = s.contains("wait") ? "wait"
                     : cmd == "sceneRecall" ? "scene"
                     : cmd == "setMute"     ? (s.value("muted", false) ? "mute" : "unmute")
                     : cmd == "setFader"    ? "volume"
                     : cmd == "padTrigger"  ? "pad"
                     : cmd == "record"      ? "record"
                     : cmd == "recordStop"  ? "stop"
                     : cmd == "macroRun"    ? "macro"
                                            : "";
    const auto at = std::find_if(std::begin(kStepKinds), std::end(kStepKinds), [&](const char* k) { return kind == k; });
    if (at == std::end(kStepKinds)) return model_.report(TRANS("Not editable").toStdString());
    stepKind_.setSelectedItemIndex(static_cast<int>(at - std::begin(kStepKinds)), dontSendNotification);
    fillStepTargets();
    const Json target = s.contains("node") ? s["node"] : s.contains("name") ? s["name"] : Json();
    for (size_t t = 0; t < stepTargets_.size(); ++t)
        if (stepTargets_[t] == target) stepTarget_.setSelectedItemIndex(static_cast<int>(t), dontSendNotification);
    if (kind == "wait") stepValue_.setText(String(s["wait"].get<double>()), dontSendNotification);
    else if (kind == "volume")
        stepValue_.setText(String(roundToInt(control::Controller::dbToVolume(s.value("db", 0.0f)) * 100.0)), dontSendNotification);
    else if (kind == "pad") stepValue_.setText(String(s.value("pad", 0) + 1), dontSendNotification);
    else stepValue_.clear();
    editing_ = static_cast<int>(i);
    addStep_.setButtonText(TRANS("Save"));
}

void MacrosView::moveStep(size_t i, int by) {
    Json steps = stepsOf(selected_);
    const auto j = static_cast<std::ptrdiff_t>(i) + by;
    if (i >= steps.size() || j < 0 || j >= static_cast<std::ptrdiff_t>(steps.size())) return;
    std::swap(steps[i], steps[static_cast<size_t>(j)]);
    editing_ = -1;
    model_.run(Json{{"cmd", "macroSet"}, {"name", selected_}, {"steps", steps}});
    refresh();
}

int MacrosView::hotkeyIndex() const {
    const Json list = model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].value("action", "") == "macro" && list[i].value("macro", "") == selected_) return static_cast<int>(i);
    return -1;
}

bool MacrosView::keyPressed(const KeyPress& key) {
    if (!capturing_) return false;
    capturing_ = false;
    const int index = hotkeyIndex();
    if (key == KeyPress::escapeKey) {
    } else if (key == KeyPress::deleteKey || key == KeyPress::backspaceKey) {
        if (index >= 0) model_.run(Json{{"cmd", "hotkeyRemove"}, {"index", index}});
    } else if (!GlobalHotkeys::usable(key)) {
        capturing_ = true;
        model_.report(TRANS("Needs Ctrl, Alt or an F key").toStdString());
        return true;
    } else {
        const String text = key.getTextDescription();
        const Json list = model_.controller().handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
        for (size_t i = 0; i < list.size(); ++i)
            if (static_cast<int>(i) != index && String(list[i].value("key", "")).equalsIgnoreCase(text)) {
                const std::string what = list[i].value("action", "") == "macro" ? list[i].value("macro", "") : list[i].value("action", "");
                model_.report(TRANS("Same key as %1").replace("%1", String::fromUTF8(what.c_str())).toStdString());
                refresh();
                return true;
            }
        const Json h = {{"key", text.toStdString()}, {"action", "macro"}, {"macro", selected_}};
        if (index >= 0) model_.run(Json{{"cmd", "hotkeySet"}, {"index", index}, {"hotkey", h}});
        else model_.run(Json{{"cmd", "hotkeyAdd"}, {"hotkey", h}});
    }
    shape_.clear();
    refresh();
    return true;
}

void MacrosView::focusLost(FocusChangeType) {
    MessageManager::callAsync([self = SafePointer<MacrosView>(this)] {
        if (self && self->capturing_ && !self->hasKeyboardFocus(true)) {
            self->capturing_ = false;
            self->shape_.clear();
            self->refresh();
        }
    });
}

MacrosView::MacrosView(Model& model) : model_(model) {
    newName_.setTextToShowWhenEmpty(TRANS("Name"), colours::dim);
    add_.setButtonText(TRANS("New"));
    add_.onClick = [this] {
        const std::string name = newName_.getText().trim().toStdString();
        if (name.empty()) return;
        if (model_.run(Json{{"cmd", "macroSet"}, {"name", name}, {"steps", Json::array()}}).empty()) {
            newName_.clear();
            select(name);
        }
    };
    run_.setButtonText(TRANS("Run"));
    run_.onClick = [this] {
        if (!selected_.empty()) model_.run(Json{{"cmd", "macroRun"}, {"name", selected_}});
    };
    remove_.setButtonText(TRANS("Remove"));
    remove_.onClick = [this] {
        if (selected_.empty()) return;
        const std::string name = selected_;
        ask(this, TRANS("Remove %1?").replace("%1", String::fromUTF8(name.c_str())), TRANS("Remove"), [self = SafePointer<MacrosView>(this), name] {
            if (!self) return;
            self->model_.run(Json{{"cmd", "macroRemove"}, {"name", name}});
            if (self->selected_ == name) self->selected_.clear();
            self->refresh();
        });
    };
    title_.setFont(Font(FontOptions(16.0f, Font::bold)));
    title_.setEditable(false, true, false);  // double-click: rename
    title_.onTextChange = [this] {
        const std::string to = title_.getText().trim().toStdString();
        if (selected_.empty() || to == selected_) return;
        if (model_.run(Json{{"cmd", "macroRename"}, {"name", selected_}, {"to", to}}).empty()) selected_ = to;
        shape_.clear();
        refresh();
    };
    momentary_.setButtonText(TRANS("Momentary"));
    momentary_.onClick = [this] {
        if (selected_.empty()) return;
        model_.run(Json{{"cmd", "macroSet"}, {"name", selected_}, {"steps", stepsOf(selected_)}, {"momentary", momentary_.getToggleState()}});
        refresh();
    };
    hotkey_.onClick = [this] {
        capturing_ = !capturing_;
        if (capturing_) grabKeyboardFocus();
        shape_.clear();
        refresh();
    };
    setWantsKeyboardFocus(true);
    for (auto [label, text] : {std::pair{&stepsTitle_, TRANS("Steps")}, {&triggersTitle_, TRANS("Runs when")}}) {
        label->setText(text.toUpperCase(), dontSendNotification);
        label->setFont(Font(FontOptions(11.0f, Font::bold)));
        label->setColour(Label::textColourId, colours::dim);
    }
    empty_.setText(TRANS("No macros"), dontSendNotification);
    empty_.setColour(Label::textColourId, colours::dim);
    stepKind_.addItemList({TRANS("Scene"), TRANS("Mute"), TRANS("Unmute"), TRANS("Volume"), TRANS("Wait"), TRANS("Pad"), TRANS("Record"),
                           TRANS("Stop recording"), TRANS("Macro")},
                          1);
    stepKind_.setSelectedItemIndex(0, dontSendNotification);
    stepKind_.onChange = [this] { fillStepTargets(); };
    addStep_.setButtonText(TRANS("Add"));
    addStep_.onClick = [this] {
        if (selected_.empty()) return;
        const std::string kind = kStepKinds[std::max(0, stepKind_.getSelectedItemIndex())];
        const int t = stepTarget_.getSelectedItemIndex();
        const Json target = t >= 0 && static_cast<size_t>(t) < stepTargets_.size() ? stepTargets_[static_cast<size_t>(t)] : Json();
        const double value = stepValue_.getText().getDoubleValue();
        Json step;
        if (kind == "wait") step = {{"wait", value}};
        else if (target.is_null()) return model_.report(TRANS("No target").toStdString());
        else if (kind == "scene") step = {{"cmd", "sceneRecall"}, {"name", target}};
        else if (kind == "mute" || kind == "unmute") step = {{"cmd", "setMute"}, {"node", target}, {"muted", kind == "mute"}};
        else if (kind == "volume") step = {{"cmd", "setFader"}, {"node", target}, {"db", control::Controller::volumeToDb(value / 100.0)}};
        else if (kind == "pad") step = {{"cmd", "padTrigger"}, {"node", target}, {"pad", std::max(1, roundToInt(value)) - 1}};
        else if (kind == "record") step = {{"cmd", "record"}, {"node", target}};
        else if (kind == "stop") step = {{"cmd", "recordStop"}, {"node", target}};
        else step = {{"cmd", "macroRun"}, {"name", target}};
        Json steps = stepsOf(selected_);
        if (editing_ >= 0 && static_cast<size_t>(editing_) < steps.size()) steps[static_cast<size_t>(editing_)] = step;
        else steps.push_back(step);
        editing_ = -1;
        addStep_.setButtonText(TRANS("Add"));
        model_.run(Json{{"cmd", "macroSet"}, {"name", selected_}, {"steps", steps}});
        refresh();
    };
    trigKind_.addItemList({TRANS("App starts"), TRANS("App closes"), TRANS("Device connects"), TRANS("Device disconnects"), TRANS("Goes loud"),
                           TRANS("Goes silent"), TRANS("Time"), TRANS("Scene recalled"), TRANS("SteamVR starts"), TRANS("SteamVR stops")},
                          1);
    trigKind_.setSelectedItemIndex(0, dontSendNotification);
    trigKind_.onChange = [this] { fillTriggerTargets(); };
    addTrigger_.setButtonText(TRANS("Add"));
    addTrigger_.onClick = [this] {
        if (selected_.empty()) return;
        const std::string on = kTriggerKinds[std::max(0, trigKind_.getSelectedItemIndex())];
        const int t = trigTarget_.getSelectedItemIndex();
        const Json target = t >= 0 && static_cast<size_t>(t) < trigTargets_.size() ? trigTargets_[static_cast<size_t>(t)] : Json();
        const String value = trigValue_.getText().trim();
        Json trigger = {{"on", on}, {"macro", selected_}};
        if (on == "appStart" || on == "appStop") trigger["exe"] = value.toStdString();
        else if (on == "deviceOn" || on == "deviceOff") trigger["device"] = value.toStdString();
        else if (on == "time") trigger["at"] = value.toStdString();
        else if (on == "steamvrStart" || on == "steamvrStop") {}
        else if (target.is_null()) return model_.report(TRANS("No target").toStdString());
        else if (on == "scene") trigger["name"] = target;
        else {
            trigger["node"] = target;
            trigger["seconds"] = value.isEmpty() ? 1.0 : value.getDoubleValue();
        }
        if (model_.run(Json{{"cmd", "triggerAdd"}, {"trigger", trigger}}).empty()) trigValue_.clear();
        refresh();
    };
    for (TextEditor* e : {&newName_, &stepValue_, &trigValue_}) {
        e->setJustification(Justification::centredLeft);
        e->setIndents(8, 0);
    }
    for (Component* c : std::initializer_list<Component*>{&newName_, &add_, &run_, &remove_, &title_, &stepsTitle_, &triggersTitle_, &empty_,
                                                          &stepKind_, &stepTarget_, &stepValue_, &addStep_, &trigKind_, &trigTarget_,
                                                          &trigValue_, &addTrigger_, &momentary_, &hotkey_})
        addAndMakeVisible(c);
    refresh();
    startTimer(400);
}

Json MacrosView::stepsOf(const std::string& name) {
    for (const Json& m : model_.controller().handle(Json{{"cmd", "macros"}}).value("macros", Json::array()))
        if (m.value("name", "") == name) return m.value("steps", Json::array());
    return Json::array();
}

String MacrosView::nameOf(uint32_t node) const {
    if (auto n = model_.node(node)) return str(*n, "name");
    return String(static_cast<int>(node));
}

String MacrosView::describeStep(const Json& s) const {
    if (s.contains("wait")) return TRANS("Wait") + " " + String(s["wait"].get<double>(), 1) + " s";
    const std::string cmd = s.value("cmd", "");
    const uint32_t node = s.contains("node") && s["node"].is_number() ? s["node"].get<uint32_t>() : 0;
    if (cmd == "sceneRecall") return TRANS("Scene") + " " + str(s, "name");
    if (cmd == "setMute") return (s.value("muted", false) ? TRANS("Mute") : TRANS("Unmute")) + " " + nameOf(node);
    if (cmd == "setFader")
        return TRANS("Volume") + " " + nameOf(node) + " " + String(roundToInt(control::Controller::dbToVolume(s.value("db", 0.0f)) * 100.0)) + "%";
    if (cmd == "padTrigger") return TRANS("Pad") + " " + nameOf(node) + " " + String(s.value("pad", 0) + 1);
    if (cmd == "record") return TRANS("Record") + " " + nameOf(node);
    if (cmd == "recordStop") return TRANS("Stop recording") + " " + nameOf(node);
    if (cmd == "macroRun") return TRANS("Macro") + " " + str(s, "name");
    return String::fromUTF8(cmd.c_str());
}

String MacrosView::describeTrigger(const Json& t) const {
    const std::string on = t.value("on", "");
    const auto at = std::find_if(std::begin(kTriggerKinds), std::end(kTriggerKinds), [&](const char* k) { return on == k; });
    const String kind = at == std::end(kTriggerKinds) ? String(on) : trigKind_.getItemText(static_cast<int>(at - std::begin(kTriggerKinds)));
    if (on == "appStart" || on == "appStop") return kind + " " + str(t, "exe");
    if (on == "deviceOn" || on == "deviceOff") return kind + " " + str(t, "device");
    if (on == "time") return kind + " " + str(t, "at");
    if (on == "scene") return kind + " " + str(t, "name");
    if (on == "steamvrStart" || on == "steamvrStop") return kind;
    return kind + " " + nameOf(t.value("node", 0u)) + " " + String(t.value("seconds", 1.0), 1) + " s";
}

void MacrosView::fillStepTargets() {
    const std::string kind = kStepKinds[std::max(0, stepKind_.getSelectedItemIndex())];
    const int was = stepTarget_.getSelectedItemIndex();
    stepTarget_.clear(dontSendNotification);
    stepTargets_.clear();
    auto add = [&](const String& text, const Json& value) {
        stepTargets_.push_back(value);
        stepTarget_.addItem(text, static_cast<int>(stepTargets_.size()));
    };
    if (kind == "scene")
        for (const Json& s : model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array()))
            add(String::fromUTF8(s.get<std::string>().c_str()), s);
    else if (kind == "macro")
        for (const Json& m : model_.controller().handle(Json{{"cmd", "macros"}}).value("macros", Json::array())) add(str(m, "name"), m["name"]);
    else if (kind != "wait")
        for (const Json& n : model_.graph()["nodes"]) {
            const bool fits = kind == "pad" ? n.value("device", "") == "pads" : n["kind"] != "source";
            if (fits) add(str(n, "name"), n["id"]);
        }
    if (was >= 0 && was < stepTarget_.getNumItems()) stepTarget_.setSelectedItemIndex(was, dontSendNotification);
    stepTarget_.setVisible(kind != "wait");
    stepValue_.setVisible(kind == "wait" || kind == "volume" || kind == "pad");
    stepValue_.setTextToShowWhenEmpty(kind == "wait" ? TRANS("Seconds") : kind == "volume" ? "%" : TRANS("Pad"), colours::dim);
    resized();
}

void MacrosView::fillTriggerTargets() {
    const std::string on = kTriggerKinds[std::max(0, trigKind_.getSelectedItemIndex())];
    const int was = trigTarget_.getSelectedItemIndex();
    trigTarget_.clear(dontSendNotification);
    trigTargets_.clear();
    auto add = [&](const String& text, const Json& value) {
        trigTargets_.push_back(value);
        trigTarget_.addItem(text, static_cast<int>(trigTargets_.size()));
    };
    if (on == "scene")
        for (const Json& s : model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array()))
            add(String::fromUTF8(s.get<std::string>().c_str()), s);
    else if (on == "loud" || on == "silent")
        for (const Json& n : model_.graph()["nodes"]) add(str(n, "name"), n["id"]);
    if (was >= 0 && was < trigTarget_.getNumItems()) trigTarget_.setSelectedItemIndex(was, dontSendNotification);
    trigTarget_.setVisible(on == "scene" || on == "loud" || on == "silent");
    trigValue_.setVisible(on != "scene" && on != "steamvrStart" && on != "steamvrStop");
    trigValue_.setTextToShowWhenEmpty(on == "appStart" || on == "appStop" ? TRANS("Program name")
                                      : on == "deviceOn" || on == "deviceOff" ? TRANS("Device")
                                      : on == "time"                          ? "HH:MM"
                                                                              : TRANS("Seconds"),
                                      colours::dim);
    resized();
}

void MacrosView::select(const std::string& name) {
    selected_ = name;
    editing_ = -1;
    capturing_ = false;
    addStep_.setButtonText(TRANS("Add"));
    shape_.clear();
    refresh();
}

void MacrosView::refresh() {
    auto& c = model_.controller();
    const Json macros = c.handle(Json{{"cmd", "macros"}}).value("macros", Json::array());
    const Json triggers = c.handle(Json{{"cmd", "triggers"}}).value("triggers", Json::array());
    if (!selected_.empty() && std::none_of(macros.begin(), macros.end(), [&](const Json& m) { return m.value("name", "") == selected_; }))
        selected_.clear();
    if (selected_.empty() && !macros.empty()) selected_ = macros[0].value("name", "");
    const std::string shape = macros.dump() + triggers.dump() + selected_ + model_.graph()["nodes"].dump() +
                              c.handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array()).dump() +
                              c.handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array()).dump() + (capturing_ ? "k" : "");
    if (shape == shape_) return;
    shape_ = shape;
    list_.clear();
    for (const Json& m : macros) {
        auto b = std::make_unique<TextButton>(str(m, "name"));
        const std::string name = m.value("name", "");
        b->setColour(TextButton::buttonColourId, name == selected_ ? colours::accent.darker(0.35f) : colours::raised);
        b->onClick = [this, name] { select(name); };
        addAndMakeVisible(*b);
        list_.push_back(std::move(b));
    }
    steps_.clear();
    triggerRows_.clear();
    triggerIndex_.clear();
    title_.setText(String::fromUTF8(selected_.c_str()), dontSendNotification);
    if (!selected_.empty()) {
        for (const Json& m : macros)
            if (m.value("name", "") == selected_) momentary_.setToggleState(m.value("momentary", false), dontSendNotification);
        const int hk = hotkeyIndex();
        const Json keys = c.handle(Json{{"cmd", "hotkeys"}}).value("hotkeys", Json::array());
        const std::string key = hk >= 0 ? keys[static_cast<size_t>(hk)].value("key", "") : "";
        hotkey_.setButtonText(capturing_ ? TRANS("Press keys") : key.empty() ? TRANS("Set key") : String(key).toUpperCase());
        hotkey_.setColour(TextButton::buttonColourId, capturing_ ? colours::accent.darker(0.3f) : colours::raised);
        const Json steps = stepsOf(selected_);
        for (size_t i = 0; i < steps.size(); ++i) {
            auto row = std::make_unique<Row>(true);
            row->text.setText(String(static_cast<int>(i) + 1) + ".  " + describeStep(steps[i]), dontSendNotification);
            row->up.setEnabled(i > 0);
            row->down.setEnabled(i + 1 < steps.size());
            row->up.onClick = [this, i] { moveStep(i, -1); };
            row->down.onClick = [this, i] { moveStep(i, 1); };
            row->edit.onClick = [this, i] { editStep(i); };
            row->remove.onClick = [this, i] {
                Json now = stepsOf(selected_);
                if (i < now.size()) now.erase(now.begin() + static_cast<std::ptrdiff_t>(i));
                editing_ = -1;
                addStep_.setButtonText(TRANS("Add"));
                model_.run(Json{{"cmd", "macroSet"}, {"name", selected_}, {"steps", now}});
                refresh();
            };
            addAndMakeVisible(*row);
            steps_.push_back(std::move(row));
        }
        for (size_t i = 0; i < triggers.size(); ++i) {
            if (triggers[i].value("macro", "") != selected_) continue;
            auto row = std::make_unique<Row>();
            row->text.setText(describeTrigger(triggers[i]), dontSendNotification);
            row->remove.onClick = [this, i] {
                model_.run(Json{{"cmd", "triggerRemove"}, {"index", i}});
                refresh();
            };
            addAndMakeVisible(*row);
            triggerRows_.push_back(std::move(row));
            triggerIndex_.push_back(i);
        }
    }
    const bool any = !selected_.empty();
    for (Component* comp : std::initializer_list<Component*>{&run_, &remove_, &title_, &stepsTitle_, &triggersTitle_, &stepKind_, &addStep_,
                                                             &trigKind_, &addTrigger_, &momentary_, &hotkey_})
        comp->setVisible(any);
    empty_.setVisible(!any);
    fillStepTargets();
    fillTriggerTargets();
    if (!any) {
        for (Component* comp : std::initializer_list<Component*>{&stepTarget_, &stepValue_, &trigTarget_, &trigValue_}) comp->setVisible(false);
    }
    resized();
}

String MacrosView::stepText(size_t i) const { return i < steps_.size() ? steps_[i]->text.getText() : String(); }
Button* MacrosView::removeStepButton(size_t i) { return i < steps_.size() ? &steps_[i]->remove : nullptr; }
String MacrosView::triggerText(size_t i) const { return i < triggerRows_.size() ? triggerRows_[i]->text.getText() : String(); }
Button* MacrosView::removeTriggerButton(size_t i) { return i < triggerRows_.size() ? &triggerRows_[i]->remove : nullptr; }

void MacrosView::resized() {
    auto b = getLocalBounds().reduced(16, 14);
    auto left = b.removeFromLeft(220);
    b.removeFromLeft(24);
    auto line = [](Rectangle<int>& col, int h = 30) {
        auto r = col.removeFromTop(h);
        col.removeFromTop(6);
        return r;
    };
    auto r = line(left);
    add_.setBounds(r.removeFromRight(60));
    r.removeFromRight(6);
    newName_.setBounds(r);
    left.removeFromTop(6);
    for (auto& m : list_) m->setBounds(line(left));
    empty_.setBounds(b.withHeight(30));  // (in the title's place: shown only without macros)
    r = line(b, 30);
    remove_.setBounds(r.removeFromRight(80));
    r.removeFromRight(6);
    run_.setBounds(r.removeFromRight(80));
    title_.setBounds(r);
    r = line(b);
    momentary_.setBounds(r.removeFromLeft(140));
    r.removeFromLeft(6);
    hotkey_.setBounds(r.removeFromLeft(180));
    b.removeFromTop(6);
    stepsTitle_.setBounds(line(b, 18));
    for (auto& s : steps_) s->setBounds(line(b));
    r = line(b);
    stepKind_.setBounds(r.removeFromLeft(160));
    r.removeFromLeft(6);
    addStep_.setBounds(r.removeFromRight(70));
    r.removeFromRight(6);
    if (stepValue_.isVisible()) {
        stepValue_.setBounds(r.removeFromRight(90));
        r.removeFromRight(6);
    }
    stepTarget_.setBounds(r);
    b.removeFromTop(10);
    triggersTitle_.setBounds(line(b, 18));
    for (auto& t : triggerRows_) t->setBounds(line(b));
    r = line(b);
    trigKind_.setBounds(r.removeFromLeft(160));
    r.removeFromLeft(6);
    addTrigger_.setBounds(r.removeFromRight(70));
    r.removeFromRight(6);
    if (trigTarget_.isVisible() && trigValue_.isVisible()) {
        trigValue_.setBounds(r.removeFromRight(90));
        r.removeFromRight(6);
        trigTarget_.setBounds(r);
    } else {
        trigTarget_.setBounds(r);
        trigValue_.setBounds(r);
    }
}

void MacrosView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- MixView

struct MixView::Row : Component {
    Label text;
    TextButton first, second;
    void resized() override {
        auto b = getLocalBounds();
        if (second.isVisible()) {
            second.setBounds(b.removeFromRight(80).reduced(0, 3));
            b.removeFromRight(6);
        }
        first.setBounds(b.removeFromRight(80).reduced(0, 3));
        text.setBounds(b);
    }
};

MixView::MixView(Model& model) : model_(model) {
    for (auto [label, text] : {std::pair{&savedTitle_, TRANS("Saved")}, {&historyTitle_, TRANS("History")}}) {
        label->setText(text.toUpperCase(), dontSendNotification);
        label->setFont(Font(FontOptions(11.0f, Font::bold)));
        label->setColour(Label::textColourId, colours::dim);
    }
    name_.setTextToShowWhenEmpty(TRANS("Name"), colours::dim);
    name_.setJustification(Justification::centredLeft);
    name_.setIndents(8, 0);
    saveAs_.setButtonText(TRANS("Save as"));
    saveAs_.onClick = [this] {
        if (!store_ || name_.getText().trim().isEmpty()) return;
        if (store_->saveAs(model_.controller().session(), name_.getText())) name_.clear();
        else model_.report(TRANS("Not saved").toStdString());
        refresh();
    };
    export_.setButtonText(TRANS("Export..."));
    export_.onClick = [this] {
        const File where = File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("Faider mix.json");
        chooser_ = std::make_unique<FileChooser>(TRANS("Export..."), where, "*.json");
        chooser_->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
                              [this](const FileChooser& fc) {
                                  if (fc.getResult() == File()) return;
                                  if (const String why = exportTo(fc.getResult().withFileExtension("json")); why.isNotEmpty()) model_.report(why.toStdString());
                              });
    };
    import_.setButtonText(TRANS("Import..."));
    import_.onClick = [this] {
        chooser_ = std::make_unique<FileChooser>(TRANS("Import..."), File::getSpecialLocation(File::userDocumentsDirectory), "*.json");
        chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this](const FileChooser& fc) {
            if (fc.getResult() == File()) return;
            if (const String why = importFrom(fc.getResult()); why.isNotEmpty()) model_.report(why.toStdString());
        });
    };
    empty_.setText(TRANS("No saved mixes"), dontSendNotification);
    empty_.setColour(Label::textColourId, colours::dim);
    historyView_.setViewedComponent(&historyList_, false);
    historyView_.setScrollBarsShown(true, false);
    for (Component* c : std::initializer_list<Component*>{&savedTitle_, &historyTitle_, &empty_, &name_, &saveAs_, &export_, &import_, &historyView_})
        addAndMakeVisible(c);
    startTimer(1000);
}

String MixView::exportTo(const File& file) {
    return file.replaceWithText(String::fromUTF8(model_.controller().session().dump(2).c_str())) ? String() : TRANS("Not saved");
}

String MixView::importFrom(const File& file) {
    const auto json = store_ ? store_->read(file) : std::nullopt;
    if (!json) return TRANS("Not a mix");
    return String::fromUTF8(open(*json).c_str());  // (a refusal is in the event log too)
}

void MixView::setStore(SessionStore* store) {
    store_ = store;
    shape_.clear();
    refresh();
}

String MixView::savedName(size_t i) const { return i < saved_.size() ? saved_[i]->text.getText() : String(); }
Button* MixView::openButton(size_t i) { return i < saved_.size() ? &saved_[i]->first : nullptr; }
Button* MixView::removeButton(size_t i) { return i < saved_.size() ? &saved_[i]->second : nullptr; }
String MixView::versionText(size_t i) const { return i < history_.size() ? history_[i]->text.getText() : String(); }
Button* MixView::restoreButton(size_t i) { return i < history_.size() ? &history_[i]->first : nullptr; }

// Another mix in place of this one: this one kept as a version first.
std::string MixView::open(const Json& session) {
    if (!store_) return "no store";
    store_->keepVersion(model_.controller().session());
    const std::string why = model_.run(Json{{"cmd", "loadSession"}, {"session", session}});
    if (why.empty()) {
        store_->keepVersion(model_.controller().session());
        store_->save(model_.controller().session());
    }
    shape_.clear();
    refresh();
    return why;
}

void MixView::refresh() {
    if (!store_) return;
    const auto named = store_->named();
    const auto versions = store_->versions();
    std::string shape;
    for (const auto& f : named) shape += f.getFileName().toStdString() + ";";
    for (const auto& v : versions) shape += v.file.getFileName().toStdString() + ";";
    if (shape == shape_) return;
    shape_ = shape;
    saved_.clear();
    for (const File& f : named) {
        auto row = std::make_unique<Row>();
        row->text.setText(f.getFileNameWithoutExtension(), dontSendNotification);
        row->first.setButtonText(TRANS("Open"));
        row->first.onClick = [this, f] {
            if (auto json = store_->read(f)) open(*json);
            else model_.report(TRANS("Not a mix").toStdString());
        };
        row->second.setButtonText(TRANS("Remove"));
        row->second.onClick = [this, f] {
            ask(this, TRANS("Remove %1?").replace("%1", f.getFileNameWithoutExtension()), TRANS("Remove"), [self = SafePointer<MixView>(this), f] {
                f.deleteFile();
                if (self) self->refresh();
            });
        };
        for (Component* c : std::initializer_list<Component*>{&row->text, &row->first, &row->second}) row->addAndMakeVisible(c);
        addAndMakeVisible(*row);
        saved_.push_back(std::move(row));
    }
    history_.clear();
    const Time today = Time::getCurrentTime();
    for (const auto& v : versions) {
        auto row = std::make_unique<Row>();
        const bool sameDay = v.time.getYear() == today.getYear() && v.time.getDayOfYear() == today.getDayOfYear();
        row->text.setText(v.time.formatted(sameDay ? "%H:%M:%S" : "%Y-%m-%d %H:%M"), dontSendNotification);
        row->first.setButtonText(TRANS("Restore"));
        const File f = v.file;
        row->first.onClick = [this, f] {
            if (auto json = store_->read(f)) open(*json);
        };
        row->second.setVisible(false);
        row->addAndMakeVisible(row->text);
        row->addAndMakeVisible(row->first);
        historyList_.addAndMakeVisible(*row);
        history_.push_back(std::move(row));
    }
    empty_.setVisible(saved_.empty());
    resized();
}

void MixView::resized() {
    auto b = getLocalBounds().reduced(16, 14);
    auto left = b.removeFromLeft((b.getWidth() - 24) / 2);
    b.removeFromLeft(24);
    auto r = left.removeFromTop(30);
    left.removeFromTop(12);
    saveAs_.setBounds(r.removeFromRight(90));
    r.removeFromRight(6);
    name_.setBounds(r);
    r = left.removeFromTop(30);
    left.removeFromTop(12);
    export_.setBounds(r.removeFromLeft(110));
    r.removeFromLeft(6);
    import_.setBounds(r.removeFromLeft(110));
    savedTitle_.setBounds(left.removeFromTop(18));
    left.removeFromTop(6);
    empty_.setBounds(left.withHeight(30));
    for (auto& row : saved_) {
        row->setBounds(left.removeFromTop(30));
        left.removeFromTop(6);
    }
    historyTitle_.setBounds(b.removeFromTop(18));
    b.removeFromTop(6);
    historyView_.setBounds(b);
    const int w = b.getWidth() - historyView_.getScrollBarThickness() - 4;
    historyList_.setSize(w, static_cast<int>(history_.size()) * 36);
    int y = 0;
    for (auto& row : history_) {
        row->setBounds(0, y, w, 30);
        y += 36;
    }
}

void MixView::paint(Graphics& g) { g.fillAll(colours::background); }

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
        setSize(std::max(200, 12 + static_cast<int>(columns_.size()) * 78), 320);
        resized();
    }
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
        c->setBounds(b.removeFromLeft(72));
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
constexpr int kOverlayPad = 8, kOverlayRow = 26, kOverlayWidth = 240, kOverlayKey = 22;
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
    // Mic channels: those a source on an input device feeds (not pads, tape or an app).
    std::set<uint32_t> inputs;
    for (const Json& n : model_.graph()["nodes"])
        if (n["kind"] == "source") {
            const std::string d = n.value("device", "");
            if (!d.empty() && d != "pads" && d != "tape" && d.rfind("app:", 0) != 0) inputs.insert(n["id"].get<uint32_t>());
        }
    std::vector<uint32_t> mics;
    for (uint32_t id : model_.order())
        if (auto n = model_.node(id); n && (*n)["kind"] == "channel")
            for (const Json& e : model_.graph()["edges"])
                if (e["to"].get<uint32_t>() == id && inputs.count(e["from"].get<uint32_t>())) {
                    mics.push_back(id);
                    break;
                }
    const Json scenes = model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array());
    const std::string shape = Json(mics).dump() + scenes.dump();
    if (shape == shape_ && getWidth() > 0) {
        repaint();  // (a mute or a name)
        return;
    }
    shape_ = shape;
    mics_ = mics;
    levels_.assign(mics_.size(), 0.0f);
    shown_.assign(mics_.size(), -1);
    scenes_.clear();
    for (size_t i = 0; i < scenes.size() && i < 4; ++i) {
        auto k = std::make_unique<TextButton>(String::fromUTF8(scenes[i].get<std::string>().c_str()));
        k->setWantsKeyboardFocus(false);
        k->setMouseClickGrabsKeyboardFocus(false);
        k->onClick = [this, name = scenes[i].get<std::string>()] { model_.run(Json{{"cmd", "sceneRecall"}, {"name", name}}); };
        addAndMakeVisible(*k);
        scenes_.push_back(std::move(k));
    }
    const int rows = static_cast<int>(std::max<size_t>(1, mics_.size()));
    setSize(kOverlayWidth, top() + kOverlayPad + rows * (kOverlayRow + 4) + (scenes_.empty() ? 0 : kOverlayKey + 4));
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
        const int shown = roundToInt(jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f) * 200.0f) + (db > -40.0f ? 1000 : 0);
        if (i < shown_.size() && shown_[i] != shown) {
            shown_[i] = shown;
            changed = true;
        }
    }
    if (showLight_) {
        const Light l = Light::now(model_);
        changed = changed || !(l == light_);
        light_ = l;
    }
    // (a layered window on top: each repaint is copied to the screen whole, so only when it shows something new)
    if (changed) repaint();
}

int Overlay::top() const { return kOverlayPad + (showLight_ ? kOverlayRow + 4 : 0); }

void Overlay::setShowLight(bool on) {
    if (on == showLight_) return;
    showLight_ = on;
    shape_.clear();
    refresh();
}

void Overlay::paint(Graphics& g) {
    const auto r = getLocalBounds().toFloat();
    g.setColour(colours::panel.withAlpha(0.88f));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(colours::line);
    g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);
    if (showLight_) {
        auto row = Rectangle<int>(kOverlayPad, kOverlayPad, getWidth() - 2 * kOverlayPad, kOverlayRow);
        paintLight(g, row.removeFromLeft(kOverlayRow).toFloat().reduced(2.0f), light_);
        row.removeFromLeft(8);
        String words = light_.talking ? TRANS("Talking") : light_.live ? TRANS("Live") : TRANS("Off");
        if (light_.held) words << "  " << TRANS("Push to talk");
        if (light_.recording) words << "  " << TRANS("Recording");
        g.setColour(colours::text);
        g.setFont(Font(FontOptions(13.0f, Font::bold)));
        g.drawFittedText(words, row, Justification::centredLeft, 1, 0.8f);
    }
    if (mics_.empty()) {
        g.setColour(colours::dim);
        g.setFont(Font(FontOptions(12.0f)));
        g.drawText(TRANS("No mic channels"), Rectangle<int>(kOverlayPad, top(), getWidth() - 2 * kOverlayPad, kOverlayRow),
                   Justification::centredLeft);
        return;
    }
    int y = top();
    for (size_t i = 0; i < mics_.size(); ++i) {
        auto row = Rectangle<int>(kOverlayPad, y, getWidth() - 2 * kOverlayPad, kOverlayRow);
        y += kOverlayRow + 4;
        const auto n = model_.node(mics_[i]);
        if (!n) continue;
        const bool live = !n->value("muted", false);
        const float db = toDb(levels_[i]);
        const bool talking = db > -40.0f;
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
    auto b = Rectangle<int>(kOverlayPad, top() + rows * (kOverlayRow + 4), getWidth() - 2 * kOverlayPad, kOverlayKey);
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

void paintLight(Graphics& g, Rectangle<float> area, const Light& l) {
    const float d = std::min(area.getWidth(), area.getHeight());
    auto dot = area.withSizeKeepingCentre(d, d);
    if (l.recording) {
        g.setColour(colours::hot);
        g.drawEllipse(dot.reduced(1.0f), 2.5f);
    }
    dot = dot.reduced(d * 0.18f);
    g.setColour(l.talking ? colours::good : l.live ? colours::good.withAlpha(0.4f) : colours::dim.withAlpha(0.35f));
    g.fillEllipse(dot);
    if (l.held) {
        g.setColour(Colour(0xff4a90d9));
        g.fillEllipse(dot.withSizeKeepingCentre(dot.getWidth() * 0.4f, dot.getHeight() * 0.4f));
    }
}

bool lightSettings::screen() { return settings::getInt("light.screen", 0) != 0; }
bool lightSettings::tray() { return settings::getInt("light.tray", 1) != 0; }
bool lightSettings::vr() { return settings::getInt("light.vr", 1) != 0; }
String lightSettings::midiDevice() { return settings::get("light.midi"); }
int lightSettings::note(const char* signal) { return jlimit(-1, 127, settings::getInt("light.note." + String(signal), -1)); }

LightDot::LightDot(Model& model) : model_(model) {
    setOpaque(false);
    setAlwaysOnTop(true);
    setWantsKeyboardFocus(false);
    setSize(kSize, kSize);
    tick();
    startTimerHz(20);
}

void LightDot::tick() {
    const Light l = Light::now(model_);
    if (l == light_) return;
    light_ = l;
    repaint();  // (only when it changes: a layered window is copied whole)
}

void LightDot::paint(Graphics& g) {
    const auto r = getLocalBounds().toFloat();
    g.setColour(colours::panel.withAlpha(0.85f));
    g.fillEllipse(r);
    paintLight(g, r.reduced(2.0f), light_);
}

void LightDot::mouseDown(const MouseEvent& e) { dragger_.startDraggingComponent(this, e); }
void LightDot::mouseDrag(const MouseEvent& e) { dragger_.dragComponent(this, e, nullptr); }
void LightDot::mouseUp(const MouseEvent&) {
    if (onMoved) onMoved(getScreenPosition());
}

namespace {
const char* const kSignals[] = {"live", "talking", "recording", "held"};
}

LightView::LightView(Model& model) : model_(model) {
    title_.setFont(Font(FontOptions(15.0f, Font::bold)));
    showLabel_.setText(TRANS("Show"), dontSendNotification);
    midiLabel_.setText(TRANS("MIDI LEDs"), dontSendNotification);
    screen_.setButtonText(TRANS("On screen"));
    tray_.setButtonText(TRANS("Tray icon"));
    vr_.setButtonText(TRANS("In SteamVR"));
    screen_.setToggleState(lightSettings::screen(), dontSendNotification);
    tray_.setToggleState(lightSettings::tray(), dontSendNotification);
    vr_.setToggleState(lightSettings::vr(), dontSendNotification);
    screen_.onClick = [this] {
        settings::set("light.screen", screen_.getToggleState() ? 1 : 0);
        if (onScreen) onScreen(screen_.getToggleState());
    };
    tray_.onClick = [this] {
        settings::set("light.tray", tray_.getToggleState() ? 1 : 0);
        if (onTray) onTray();
    };
    vr_.onClick = [this] {
        settings::set("light.vr", vr_.getToggleState() ? 1 : 0);
        if (onVr) onVr();
    };
    midi_.onChange = [this] {
        settings::set("light.midi", midi_.getSelectedId() > 1 ? midi_.getText() : String());
        if (onMidi) onMidi();
    };
    const String names[] = {TRANS("Live"), TRANS("Talking"), TRANS("Recording"), TRANS("Push to talk")};
    for (size_t i = 0; i < 4; ++i) {
        noteLabels_[i] = std::make_unique<Label>(String(), names[i]);
        noteLabels_[i]->setJustificationType(Justification::centredRight);
        notes_[i] = std::make_unique<TextEditor>();
        auto& box = *notes_[i];
        box.setInputRestrictions(3, "0123456789");
        box.setJustification(Justification::centred);
        box.setTextToShowWhenEmpty(TRANS("Note"), colours::dim);
        const int n = lightSettings::note(kSignals[i]);
        if (n >= 0) box.setText(String(n), dontSendNotification);
        box.onTextChange = [this, i] {
            const String s = notes_[i]->getText().trim();
            settings::set("light.note." + String(kSignals[i]), s.isEmpty() ? -1 : jlimit(0, 127, s.getIntValue()));
            if (onMidi) onMidi();
        };
        addAndMakeVisible(*noteLabels_[i]);
        addAndMakeVisible(box);
    }
    for (Component* c : std::initializer_list<Component*>{&title_, &showLabel_, &midiLabel_, &screen_, &tray_, &vr_, &midi_}) addAndMakeVisible(c);
    refresh();
    startTimerHz(10);
}

void LightView::refresh() {
    midi_.clear(dontSendNotification);
    midi_.addItem(TRANS("None"), 1);
    const String chosen = lightSettings::midiDevice();
    int id = 2;
    bool found = chosen.isEmpty();
    for (const auto& name : midiOutputs ? midiOutputs() : std::vector<std::string>{}) {
        midi_.addItem(String::fromUTF8(name.c_str()), id);
        if (chosen == String::fromUTF8(name.c_str())) {
            midi_.setSelectedId(id, dontSendNotification);
            found = true;
        }
        ++id;
    }
    if (!found) {  // (saved, but not here now: kept)
        midi_.addItem(chosen, id);
        midi_.setSelectedId(id, dontSendNotification);
    }
    if (midi_.getSelectedId() == 0) midi_.setSelectedId(1, dontSendNotification);
    timerCallback();
}

void LightView::timerCallback() {
    if (!isShowing() && title_.getText().isNotEmpty()) return;
    const Light l = Light::now(model_);
    if (l == shown_ && title_.getText().isNotEmpty()) return;
    shown_ = l;
    String words = l.talking ? TRANS("Talking") : l.live ? TRANS("Live") : TRANS("Off");
    if (l.held) words << ", " << TRANS("Push to talk");
    if (l.recording) words << ", " << TRANS("Recording");
    title_.setText(words, dontSendNotification);
    repaint(preview_);
}

void LightView::resized() {
    auto b = getLocalBounds().reduced(12);
    auto row = b.removeFromTop(40);
    preview_ = row.removeFromLeft(40);
    row.removeFromLeft(12);
    title_.setBounds(row);
    b.removeFromTop(16);
    row = b.removeFromTop(30);
    showLabel_.setBounds(row.removeFromLeft(160));
    screen_.setBounds(row.removeFromLeft(150));
    tray_.setBounds(row.removeFromLeft(150));
    vr_.setBounds(row.removeFromLeft(150));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    midiLabel_.setBounds(row.removeFromLeft(160));
    midi_.setBounds(row.removeFromLeft(300));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    row.removeFromLeft(160);
    for (size_t i = 0; i < 4; ++i) {
        noteLabels_[i]->setBounds(row.removeFromLeft(i == 3 ? 110 : 90));
        row.removeFromLeft(6);
        notes_[i]->setBounds(row.removeFromLeft(56));
        row.removeFromLeft(10);
    }
}

void LightView::paint(Graphics& g) {
    g.fillAll(colours::background);
    paintLight(g, preview_.toFloat(), shown_);
}

// ---------------------------------------------------------------- SettingsView (General)

// ---------------------------------------------------------------- MixMinusView

MixMinusView::MixMinusView(Model& model) : model_(model) {
    mainLabel_.setText(TRANS("Main mix"), dontSendNotification);
    result_.setColour(Label::textColourId, colours::dim);
    build_.setButtonText(TRANS("Build"));
    build_.onClick = [this] {
        const int m = main_.getSelectedItemIndex();
        if (m < 0 || static_cast<size_t>(m) >= mains_.size()) return;
        Json minus = Json::array(), stems = {{"voice", Json::array()}, {"music", Json::array()}, {"game", Json::array()}};
        const char* kinds[] = {"", "voice", "music", "game"};
        for (const auto& r : rows_) {
            if (r->minus.getToggleState()) minus.push_back(r->node);
            if (const int k = r->stem.getSelectedItemIndex(); k > 0) stems[kinds[k]].push_back(r->node);
        }
        const std::string error = model_.run(Json{{"cmd", "mixMinus"}, {"main", mains_[static_cast<size_t>(m)]}, {"minus", minus}, {"stems", stems}});
        result_.setText(error.empty() ? TRANS("Built") : String::fromUTF8(error.c_str()), dontSendNotification);
    };
    for (Component* c : std::initializer_list<Component*>{&mainLabel_, &main_, &build_, &result_}) addAndMakeVisible(c);
    refresh();
}

void MixMinusView::setMain(uint32_t node) {
    for (size_t i = 0; i < mains_.size(); ++i)
        if (mains_[i] == node) main_.setSelectedItemIndex(static_cast<int>(i), dontSendNotification);
}

void MixMinusView::refresh() {
    const int was = main_.getSelectedItemIndex();
    main_.clear(dontSendNotification);
    mains_.clear();
    for (const char* kind : {"output", "bus"})
        for (const Json& n : model_.nodes(kind)) {
            mains_.push_back(n["id"]);
            main_.addItem(String::fromUTF8(n.value("name", "").c_str()), static_cast<int>(mains_.size()));
        }
    main_.setSelectedItemIndex(was >= 0 && was < main_.getNumItems() ? was : 0, dontSendNotification);
    rows_.clear();
    for (const char* kind : {"channel", "bus"})
        for (const Json& n : model_.nodes(kind)) {
            auto r = std::make_unique<Row>();
            r->node = n["id"];
            r->name.setText(String::fromUTF8(n.value("name", "").c_str()), dontSendNotification);
            r->minus.setButtonText(TRANS("Minus"));
            r->stem.addItemList({"-", TRANS("Voice"), TRANS("Music"), TRANS("Game")}, 1);
            r->stem.setSelectedItemIndex(0, dontSendNotification);
            for (Component* c : std::initializer_list<Component*>{&r->name, &r->minus, &r->stem}) addAndMakeVisible(c);
            rows_.push_back(std::move(r));
        }
    result_.setText({}, dontSendNotification);
    resized();
}

void MixMinusView::resized() {
    auto b = getLocalBounds().reduced(12);
    auto top = b.removeFromTop(28);
    mainLabel_.setBounds(top.removeFromLeft(120));
    main_.setBounds(top.removeFromLeft(240));
    auto bottom = b.removeFromBottom(30);
    build_.setBounds(bottom.removeFromLeft(140));
    result_.setBounds(bottom.withTrimmedLeft(12));
    b.removeFromTop(8);
    for (auto& r : rows_) {
        auto row = b.removeFromTop(28);
        r->name.setBounds(row.removeFromLeft(220));
        r->minus.setBounds(row.removeFromLeft(100));
        r->stem.setBounds(row.removeFromLeft(120).reduced(0, 2));
    }
}

void MixMinusView::paint(Graphics& g) { g.fillAll(colours::background); }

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
            run();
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

// ---------------------------------------------------------------- AppsView

struct AppsView::Row : Component {
    Label text;
    TextButton remove;
    void resized() override {
        auto b = getLocalBounds().reduced(4);
        remove.setBounds(b.removeFromRight(90));
        text.setBounds(b);
    }
};

AppsView::AppsView(Model& model) : model_(model) {
    add_.setButtonText(TRANS("Add rule"));
    add_.onClick = [this] { showAddMenu(); };
    addAndMakeVisible(add_);
    refresh();
    startTimer(2000);
}

void AppsView::refresh() {
    const Json rules = model_.controller().handle(Json{{"cmd", "appRules"}}).value("rules", Json::array());
    const Json apps = model_.controller().handle(Json{{"cmd", "apps"}}).value("apps", Json::array());
    std::vector<String> texts;
    for (const Json& r : rules) {
        const std::string exe = r.value("exe", "");
        String app = String::fromUTF8(exe.c_str());
        for (const Json& a : apps)
            if (String(a.value("exe", std::string())).equalsIgnoreCase(app) && !a.value("name", std::string()).empty())
                app = String::fromUTF8(a["name"].get<std::string>().c_str()) + "  (" + app + ")";
        String to = "?";
        for (const Json& n : model_.graph()["nodes"])
            if (n["id"] == r["to"]) to = String::fromUTF8(n["name"].get<std::string>().c_str());
        texts.push_back(app + String::fromUTF8("  \xe2\x86\x92  ") + to);
    }
    std::string shape;
    for (const auto& t : texts) shape += t.toStdString() + "\n";
    if (shape == shape_) return;
    shape_ = shape;
    rows_.clear();
    for (size_t i = 0; i < texts.size(); ++i) {
        auto r = std::make_unique<Row>();
        r->text.setText(texts[i], dontSendNotification);
        r->remove.setButtonText(TRANS("Remove"));
        r->remove.onClick = [this, i] {
            model_.run(Json{{"cmd", "appRuleRemove"}, {"index", i}});
            refresh();
        };
        r->addAndMakeVisible(r->text);
        r->addAndMakeVisible(r->remove);
        addAndMakeVisible(*r);
        rows_.push_back(std::move(r));
    }
    resized();
}

void AppsView::showAddMenu() {
    // A program playing now (or one with a source already), then where its channel goes.
    std::vector<std::pair<std::string, std::string>> apps;  // exe, name
    for (const Json& a : model_.controller().handle(Json{{"cmd", "apps"}}).value("apps", Json::array()))
        apps.emplace_back(a.value("exe", ""), a.value("name", ""));
    for (const Json& n : model_.graph()["nodes"]) {
        const std::string device = n.value("device", "");
        if (device.rfind("app:", 0) == 0 && device.size() > 4) apps.emplace_back(device.substr(4), n.value("name", ""));
    }
    std::sort(apps.begin(), apps.end(), [](const auto& a, const auto& b) { return String(a.first).compareIgnoreCase(String(b.first)) < 0; });
    apps.erase(std::unique(apps.begin(), apps.end(), [](const auto& a, const auto& b) { return String(a.first).equalsIgnoreCase(String(b.first)); }), apps.end());
    std::vector<std::pair<uint32_t, String>> targets;
    for (const char* kind : {"bus", "output"})
        for (const Json& n : model_.nodes(kind)) targets.emplace_back(n["id"].get<uint32_t>(), String::fromUTF8(n["name"].get<std::string>().c_str()));
    PopupMenu menu;
    std::vector<std::pair<std::string, uint32_t>> choices;
    for (const auto& [exe, name] : apps) {
        PopupMenu to;
        for (const auto& [id, label] : targets) {
            choices.emplace_back(exe, id);
            to.addItem(static_cast<int>(choices.size()), label);
        }
        menu.addSubMenu(String::fromUTF8((name.empty() ? exe : name + "  (" + exe + ")").c_str()), to, !targets.empty());
    }
    if (apps.empty()) menu.addItem(-1, TRANS("No apps playing"), false);
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&add_), [this, choices](int chosen) {
        if (chosen <= 0 || static_cast<size_t>(chosen) > choices.size()) return;
        const auto& [exe, to] = choices[static_cast<size_t>(chosen) - 1];
        model_.run(Json{{"cmd", "appRuleAdd"}, {"rule", {{"exe", exe}, {"to", to}}}});
        refresh();
    });
}

Button* AppsView::removeButton(size_t i) { return i < rows_.size() ? &rows_[i]->remove : nullptr; }
String AppsView::rowText(size_t i) const { return i < rows_.size() ? rows_[i]->text.getText() : String(); }

void AppsView::resized() {
    auto b = getLocalBounds().reduced(12);
    add_.setBounds(b.removeFromTop(28).removeFromLeft(120));
    b.removeFromTop(8);
    for (auto& r : rows_) r->setBounds(b.removeFromTop(34));
}

void AppsView::paint(Graphics& g) { g.fillAll(colours::background); }

SettingsView::SettingsView() {
    // Recording: the format recordings end up in (WAV while recording), and where ffmpeg is.
    recordLabel_.setText(TRANS("Recording format"), dontSendNotification);
    ffmpegLabel_.setText("FFmpeg", dontSendNotification);
    ffmpegState_.setColour(Label::textColourId, colours::dim);
    ffmpegState_.setMinimumHorizontalScale(0.6f);
    for (size_t i = 0; i < encode::formats().size(); ++i) recordFormat_.addItem(encode::formats()[i].label, static_cast<int>(i) + 1);
    {
        const auto* f = encode::find(settings::get("recordFormat", "wav"));
        recordFormat_.setSelectedId(f ? static_cast<int>(f - encode::formats().data()) + 1 : 1, dontSendNotification);
    }
    recordFormat_.onChange = [this] {
        const int i = recordFormat_.getSelectedId() - 1;
        if (i >= 0) settings::set("recordFormat", String(encode::formats()[static_cast<size_t>(i)].id));
    };
    pickFfmpeg_.setButtonText(TRANS("Pick..."));
    pickFfmpeg_.onClick = [this] {
        chooser_ = std::make_unique<FileChooser>("ffmpeg.exe", File(), "ffmpeg.exe");
        chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this](const FileChooser& fc) {
            if (fc.getResult().existsAsFile()) settings::set("ffmpeg", fc.getResult().getFullPathName());
            showFfmpeg();
        });
    };
    pathFfmpeg_.setButtonText(TRANS("Use PATH"));
    pathFfmpeg_.onClick = [this] {
        settings::set("ffmpeg", String());
        showFfmpeg();
    };
    for (Component* c : std::initializer_list<Component*>{&recordLabel_, &recordFormat_, &ffmpegLabel_, &ffmpegState_, &pickFfmpeg_, &pathFfmpeg_})
        addAndMakeVisible(c);
    showFfmpeg();

    // Updates.
    updateLabel_.setText(TRANS("Updates"), dontSendNotification);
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
                                      {"scenes", TRANS("Scenes")}, {"macros", TRANS("Macros")}, {"undo", TRANS("Undo and redo")}}) {
        auto* t = notices_.add(new ToggleButton(label));
        t->setToggleState(Notices::enabled(kind), dontSendNotification);
        t->onClick = [t, k = String(kind)] { Notices::enable(k, t->getToggleState()); };
        addAndMakeVisible(t);
    }

    themeLabel_.setText(TRANS("Theme"), dontSendNotification);
    {
        const String chosen = settings::get("theme", "dark");
        int id = 1;
        for (const auto& [key, name] : colours::themes()) {
            theme_.addItem(TRANS(name), id);
            if (chosen == key) theme_.setSelectedId(id, dontSendNotification);
            ++id;
        }
        if (theme_.getSelectedId() == 0) theme_.setSelectedId(1, dontSendNotification);
    }
    theme_.onChange = [this] {
        const int i = theme_.getSelectedItemIndex();
        if (i < 0) return;
        settings::set("theme", String(colours::themes()[static_cast<size_t>(i)].first));
        note_.setText(TRANS("Applies after restart"), dontSendNotification);
        restart_.setVisible(restartNow != nullptr);
    };
    tips_.setButtonText(TRANS("Tips"));
    tips_.setToggleState(tips::on(), dontSendNotification);
    tips_.onClick = [this] { tips::setOn(tips_.getToggleState()); };
    tipsAgain_.setButtonText(TRANS("Show again"));
    tipsAgain_.onClick = [this] {
        tips::showAgain();
        tips_.setToggleState(true, dontSendNotification);
    };
    for (Component* c : std::initializer_list<Component*>{&themeLabel_, &theme_, &tips_, &tipsAgain_}) addAndMakeVisible(c);
    zoomLabel_.setText(TRANS("Zoom"), dontSendNotification);
    for (int z : {75, 90, 100, 110, 125, 150, 175, 200}) zoom_.addItem(String(z) + "%", z);
    zoom_.setSelectedId(settings::getInt("zoom", 100), dontSendNotification);
    zoom_.onChange = [this] {
        settings::set("zoom", zoom_.getSelectedId());
        applyZoom();
    };
    startLabel_.setText(TRANS("Start with Windows"), dontSendNotification);
    startWithWindows_.setButtonText(TRANS("In the tray"));
    startWithWindows_.setToggleState(windows::startup::enabled(startupName), dontSendNotification);
    startWithWindows_.onClick = [this] {
        const String exe = File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
        const String command = "\"" + exe + "\" --tray";
        if (!windows::startup::set(startupName, command.toWideCharPointer(), startWithWindows_.getToggleState()))
            startWithWindows_.setToggleState(windows::startup::enabled(startupName), dontSendNotification);
    };
    steamVr_.setButtonText(TRANS("SteamVR overlay"));
    steamVr_.setToggleState(settings::getInt("steamvr", 1) != 0, dontSendNotification);
    steamVr_.onClick = [this] { settings::set("steamvr", steamVr_.getToggleState() ? 1 : 0); };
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
    for (Component* c : std::initializer_list<Component*>{&zoomLabel_, &zoom_, &startLabel_, &startWithWindows_, &steamVr_, &boostLabel_, &boostState_, &boost_, &unboost_, &pin_})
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

void SettingsView::applyZoom() {
    Desktop::getInstance().setGlobalScaleFactor(static_cast<float>(jlimit(75, 200, settings::getInt("zoom", 100))) / 100.0f);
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
    zoomLabel_.setBounds(row.removeFromLeft(160));
    zoom_.setBounds(row.removeFromLeft(120));
    row.removeFromLeft(40);
    themeLabel_.setBounds(row.removeFromLeft(70));
    theme_.setBounds(row.removeFromLeft(180));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    startLabel_.setBounds(row.removeFromLeft(160));
    startWithWindows_.setBounds(row.removeFromLeft(200));
    steamVr_.setBounds(row.removeFromLeft(200));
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
    recordLabel_.setBounds(row.removeFromLeft(160));
    recordFormat_.setBounds(row.removeFromLeft(240));
    b.removeFromTop(12);
    row = b.removeFromTop(30);
    ffmpegLabel_.setBounds(row.removeFromLeft(160));
    pathFfmpeg_.setBounds(row.removeFromRight(110));
    row.removeFromRight(8);
    pickFfmpeg_.setBounds(row.removeFromRight(90));
    ffmpegState_.setBounds(row.withTrimmedRight(8));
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

void SettingsView::showFfmpeg() {
    const File f = encode::ffmpeg();
    ffmpegState_.setText(f == File() ? TRANS("Not found") : f.getFullPathName(), dontSendNotification);
}

void SettingsView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- SettingsPanel

SettingsPanel::SettingsPanel() {
    missing_.setText(TRANS("Unavailable"), dontSendNotification);
    missing_.setColour(Label::textColourId, colours::dim);
    missing_.setJustificationType(Justification::centred);
    addChildComponent(missing_);
    addChildComponent(tip_);
    tip_.onChange = [this] { resized(); };
}

void SettingsPanel::addPage(const String& id, const String& title, Component* view) {
    Page p;
    p.id = id;
    p.title = title;
    p.view = view;
    p.button = std::make_unique<TextButton>(title);
    p.button->setClickingTogglesState(false);
    p.button->setColour(TextButton::buttonOnColourId, colours::accent.darker(0.35f));
    p.button->onClick = [this, id] { show(id); };
    addAndMakeVisible(*p.button);
    pages_.push_back(std::move(p));
    if (current_.isEmpty()) show(id);
    resized();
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
    auto side = b.removeFromLeft(170).reduced(10, 12);
    for (auto& p : pages_) {
        p.button->setBounds(side.removeFromTop(32));
        side.removeFromTop(6);
    }
    if (tip_.isVisible()) tip_.setBounds(b.removeFromBottom(TipBar::kHeight));
    for (auto& p : pages_)
        if (p.id == current_ && p.view) p.view->setBounds(b);
    missing_.setBounds(b);
}

void SettingsPanel::paint(Graphics& g) {
    g.fillAll(colours::background);
    g.setColour(colours::panel);
    g.fillRect(getLocalBounds().removeFromLeft(170));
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
    : model_(model), info_(std::move(info)), editors_(model), mixer_(model, &editors_), devices_(model),
      plugins_(model, std::move(scanTool)), midi_(model), hotkeys_(model), automation_(model), macros_(model), apps_(model), mixMinus_(model), preflight_(model), mix_(model), lightPage_(model) {
    // Settings: a page each (Audio arrives with what it works on: setAudioSystem).
    settingsPanel_.addPage("general", TRANS("General"), &settings_);
    settingsPanel_.addPage("preflight", TRANS("Check"), &preflight_);
    settingsPanel_.addPage("mixminus", TRANS("Mix-minus"), &mixMinus_);
    preflight_.openPage = [this](const String& page) { openTool(page); };
    settingsPanel_.addPage("audio", TRANS("Audio"), nullptr);
    settingsPanel_.addPage("devices", TRANS("Devices"), &devices_);
    settingsPanel_.addPage("plugins", TRANS("Plugins"), &plugins_);
    settingsPanel_.addPage("midi", TRANS("MIDI"), &midi_);
    midi_.onMap = [this] {
        mixer_.setMapping(true);
        if (auto* top = getTopLevelComponent()) top->toFront(true);
    };
    settingsPanel_.addPage("hotkeys", TRANS("Hotkeys"), &hotkeys_);
    settingsPanel_.addPage("light", TRANS("Light"), &lightPage_);
    settingsPanel_.addPage("automation", TRANS("Automation"), &automation_);
    settingsPanel_.addPage("macros", TRANS("Macros"), &macros_);
    settingsPanel_.addPage("apps", TRANS("Apps"), &apps_);
    settingsPanel_.addPage("mix", TRANS("Mix"), &mix_);
    settingsPanel_.setSize(toolSize("settings").getWidth(), toolSize("settings").getHeight());
    mixer_.onTool = [this](const String& tool) {
        if (tool == "manual") {  // (the manual's page, in the browser)
            URL(kManualUrl).launchInDefaultBrowser();
            return;
        }
        if (tool.startsWith("mixminus:")) {  // (from an output's menu: that output as the main mix)
            openTool("mixminus");
            mixMinus_.setMain(static_cast<uint32_t>(tool.fromFirstOccurrenceOf(":", false, false).getIntValue()));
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
    if (page == "automation") automation_.refresh();
    if (page == "macros") macros_.refresh();
    if (page == "mix") mix_.refresh();
    if (page == "light") lightPage_.refresh();
    if (page == "apps") apps_.refresh();
    if (page == "mixminus") mixMinus_.refresh();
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
    if (shown_.size() > 4) shown_.erase(shown_.begin());
    setVisible(true);
    if (auto* p = getParentComponent()) p->resized();
    repaint();
    startTimer(250);
}

void Notices::timerCallback() {
    const uint32 now = Time::getMillisecondCounter();
    const size_t before = shown_.size();
    std::erase_if(shown_, [&](const Shown& s) { return now - s.at > 4000; });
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
    struct Page {
        const char* id;
        String title;
        const char* words;
    };
    for (const Page& p : {Page{"general", TRANS("General"), "language settings file warn muted talking notices"},
                          Page{"preflight", TRANS("Check"), "pre-flight preflight problems fix defaults cable solo"},
                          Page{"mixminus", TRANS("Mix-minus"), "mix minus stems guest call feed voice music game"},
                          Page{"audio", TRANS("Audio"), "clock asio buffer rate sample built-in streams drift vb-cable cable restart"},
                          Page{"devices", TRANS("Devices"), "volume mute default format sync rate sample windows"},
                          Page{"plugins", TRANS("Plugins"), "scan vst3 clap lv2 folders"},
                          Page{"midi", TRANS("MIDI"), "controller learn mapping"},
                          Page{"hotkeys", TRANS("Hotkeys"), "keys keyboard push to talk global"},
                          Page{"automation", TRANS("Automation"), "osc obs tablet websocket rules port"},
                          Page{"macros", TRANS("Macros"), "triggers steps"},
                          Page{"apps", TRANS("Apps"), "app rules program discord spotify game"},
                          Page{"mix", TRANS("Mix"), "save history sessions autosave versions"}})
        add(settingsWord + ": " + p.title, p.words, [this, id = String(p.id)] { openTool(id); });
    add(TRANS("Mini mixer"), "tray window", [this] { if (onWindow) onWindow("mini"); });
    add(TRANS("Overlay"), "game window", [this] { if (onWindow) onWindow("overlay"); });
    add(TRANS("Manual"), "help guide", [] { URL(kManualUrl).launchInDefaultBrowser(); });
    add(TRANS("MIDI map"), "midi learn controller ctrl+l", [this] { mixer_.setMapping(!mixer_.mapping()); });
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
    const Json macros = model_.controller().handle(Json{{"cmd", "macros"}}).value("macros", Json::array());
    for (const Json& m : macros) {
        const std::string name = m.value("name", "");
        add(TRANS("Macro") + ": " + String::fromUTF8(name.c_str()), "run", [this, name] { model_.run(Json{{"cmd", "macroRun"}, {"name", name}}); });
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
    const auto mods = key.getModifiers();
    if (!mods.isCommandDown()) return false;
    const int code = key.getKeyCode();
    if (code == 'K' || code == 'k' || ((code == 'P' || code == 'p') && mods.isShiftDown())) {
        openPalette();
        return true;
    }
    if (code == 'L' || code == 'l') {
        mixer_.setMapping(!mixer_.mapping());
        return true;
    }
    if ((code == 'Z' || code == 'z') && !mods.isShiftDown()) {
        model_.undo();
        return true;
    }
    if (code == 'Y' || code == 'y' || ((code == 'Z' || code == 'z') && mods.isShiftDown())) {
        model_.redo();
        return true;
    }
    return false;
}

}  // namespace faider::ui
