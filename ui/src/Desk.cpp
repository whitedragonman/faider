// The desk: inputs on the left, mixes on the right. An input, top to bottom: its source, plugins,
// fader and mixes; a mix: its device, plugins, fader and inputs. A line for each mix runs straight
// along the foot of the strips, with a node on each input (filled: it goes there), into the mix. A
// strip's plugins are along the bottom, always there in Pro.

#include "Views.h"

#include "Frames.h"
#include "Settings.h"
#include "Tuning.h"

// (the built-in sections' own filter designs, so a graph is the filter's real curve)
#include "../../core/src/modifiers/Dsp.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <optional>
#include <set>
#include <thread>

namespace faider::ui {

using namespace juce;

namespace {
String str(const Json& j, const char* key) {
    return j.contains(key) && j[key].is_string() ? String::fromUTF8(j[key].get<std::string>().c_str()) : String();
}

constexpr int kBar = 56;        // the bar along the top
constexpr int kPad = 16;        // round the strips
constexpr int kMinStrip = 132;  // a strip's width: as wide as the window allows, between these
constexpr int kMaxStrip = 232;
constexpr int kStripGap = 6;    // between strips
constexpr int kGroupGap = 36;   // between the inputs and the mixes
constexpr int kSpacer = 24;     // a spacer's gap after a strip
constexpr int kHeading = 52;    // over the strips: Inputs, Mixes, and their add buttons
constexpr int kName = 42;       // a strip's parts, top to bottom: its name
constexpr int kLabel = 28;      // each part's label, with the space over it
constexpr int kFrom = kLabel + 28;
constexpr int kRow = 23;        // each section's row in its list
constexpr int kPanRow = 26;
constexpr int kValues = 30;     // the fader's value, and an output's loudness
constexpr int kKeys = 34;       // M S R
constexpr int kListWidth = 250;

// The heights that don't stretch (the fader has the rest).
int stripFixed(bool pan) { return kName + kFrom + kLabel + (pan ? kPanRow : 4) + 6 + kValues + 4 + kKeys + 10; }
int listHeight(int rows) { return rows > 0 ? kLabel + rows * kRow + 8 : 0; }
int toHeight(int mixes, int row) { return kLabel + std::max(1, mixes) * row + 8; }

// The presets in a menu, from item `base`: a strip's (with the built-in ones) or, with a plugin's id,
// that plugin's; then saving and deleting them.
void presetMenu(PopupMenu& m, Model& model, const std::string& plugin, int base) {
    if (plugin.empty()) {
        int item = 1;
        for (const char* name : {"BROADCAST", "CALLS", "CLEAN"}) m.addItem(base + item++, name);
        m.addSeparator();
    }
    PopupMenu gone;
    int i = 0;
    for (const auto& name : model.presets(plugin)) {
        m.addItem(base + 100 + i, String::fromUTF8(name.c_str()));
        gone.addItem(base + 2000 + i++, String::fromUTF8(name.c_str()));
    }
    if (i) m.addSeparator();
    m.addItem(base + 1000, TRANS("Save preset..."));
    if (i) m.addSubMenu(TRANS("Delete preset"), gone);
}

// What one of its items does (`item` less the base). slot: the plugin's, or -1 for the strip's.
void choosePreset(Component* owner, Model& model, uint32_t node, int slot, const std::string& plugin, int item) {
    const auto names = model.presets(plugin);
    if (item >= 1 && item <= 3) {
        model.applyPreset(node, item == 1 ? "BROADCAST" : item == 2 ? "CALLS" : "CLEAN");
    } else if (item >= 100 && static_cast<size_t>(item - 100) < names.size()) {
        model.loadPreset(node, names[static_cast<size_t>(item - 100)], slot);
    } else if (item == 1000) {
        auto* w = new AlertWindow(TRANS("Save preset"), String(), MessageBoxIconType::NoIcon);
        const auto n = model.node(node);
        w->addTextEditor("name", plugin.empty() && n ? str(*n, "name") : String());
        w->addButton(TRANS("Save"), 1);
        w->addButton(TRANS("Cancel"), 0);
        w->enterModalState(true, ModalCallbackFunction::create([safe = Component::SafePointer<Component>(owner), &model, w, node, slot](int ok) {
            const std::string name = w->getTextEditorContents("name").trim().toStdString();
            if (ok && safe && !name.empty()) model.savePreset(node, name, slot);
        }), true);
    } else if (item >= 2000 && static_cast<size_t>(item - 2000) < names.size()) {
        const std::string name = names[static_cast<size_t>(item - 2000)];
        ask(owner, TRANS("Delete preset %1?").replace("%1", String::fromUTF8(name.c_str())), TRANS("Delete preset"), [&model, name, plugin] { model.deletePreset(name, plugin); });
    }
}
}  // namespace

// ---------------------------------------------------------------- IconKey

void drawIcon(Graphics& g, IconKey::Kind kind, Rectangle<float> area) {
    Path p;
    auto line = [&p](std::initializer_list<Point<float>> points) {
        bool first = true;
        for (const auto& at : points) {
            if (first) p.startNewSubPath(at);
            else p.lineTo(at);
            first = false;
        }
    };
    auto placed = AffineTransform::scale(area.getWidth() / 24.0f, area.getHeight() / 24.0f).translated(area.getX(), area.getY());
    switch (kind) {
        case IconKey::Redo:
        case IconKey::Undo:
            line({{9.0f, 14.0f}, {4.0f, 9.0f}, {9.0f, 4.0f}});
            line({{4.0f, 9.0f}, {14.5f, 9.0f}});
            p.cubicTo(17.5f, 9.0f, 20.0f, 11.5f, 20.0f, 14.5f);
            p.cubicTo(20.0f, 17.5f, 17.5f, 20.0f, 14.5f, 20.0f);
            p.lineTo(11.0f, 20.0f);
            if (kind == IconKey::Redo) placed = AffineTransform::scale(-1.0f, 1.0f).translated(24.0f, 0.0f).followedBy(placed);
            break;
        case IconKey::Plus:
            line({{12.0f, 5.0f}, {12.0f, 19.0f}});
            line({{5.0f, 12.0f}, {19.0f, 12.0f}});
            break;
        case IconKey::Search:
            p.addEllipse(4.0f, 4.0f, 13.0f, 13.0f);
            line({{15.5f, 15.5f}, {20.5f, 20.5f}});
            break;
        case IconKey::Sliders:
            for (const auto& [y, x] : {std::pair{6.0f, 15.0f}, std::pair{12.0f, 9.0f}, std::pair{18.0f, 15.0f}}) {
                line({{4.0f, y}, {x - 2.5f, y}});
                line({{x + 2.5f, y}, {20.0f, y}});
                p.addEllipse(x - 2.5f, y - 2.5f, 5.0f, 5.0f);
            }
            break;
        case IconKey::Mic:
            p.addRoundedRectangle(9.0f, 3.0f, 6.0f, 11.0f, 3.0f);
            p.startNewSubPath(5.5f, 11.0f);
            p.cubicTo(5.5f, 19.7f, 18.5f, 19.7f, 18.5f, 11.0f);
            line({{12.0f, 17.6f}, {12.0f, 21.0f}});
            break;
        case IconKey::More:
            for (const float y : {5.5f, 12.0f, 18.5f}) p.addEllipse(11.4f, y - 0.6f, 1.2f, 1.2f);
            break;
        case IconKey::Close:
            line({{6.0f, 6.0f}, {18.0f, 18.0f}});
            line({{18.0f, 6.0f}, {6.0f, 18.0f}});
            break;
        case IconKey::Down: line({{6.0f, 9.0f}, {12.0f, 15.0f}, {18.0f, 9.0f}}); break;
        case IconKey::Left: line({{15.0f, 6.0f}, {9.0f, 12.0f}, {15.0f, 18.0f}}); break;
        case IconKey::Right: line({{9.0f, 6.0f}, {15.0f, 12.0f}, {9.0f, 18.0f}}); break;
    }
    g.strokePath(p, PathStrokeType(1.8f, PathStrokeType::curved, PathStrokeType::rounded), placed);
}

void IconKey::paintButton(Graphics& g, bool over, bool down) {
    const auto box = getLocalBounds().toFloat().reduced(0.5f);
    const bool on = getToggleState();
    if (on || filled || over || down) {
        g.setColour(on ? findColour(TextButton::buttonOnColourId) : colours::raised.withMultipliedBrightness(down ? 1.25f : over ? 1.12f : 1.0f));
        g.fillRoundedRectangle(box, 4.0f);
    }
    if (dashed) {
        Path edge, dashes;
        edge.addRoundedRectangle(box.reduced(0.5f), 5.0f);
        const float lengths[] = {4.0f, 3.0f};
        PathStrokeType(1.0f).createDashedStroke(dashes, edge, lengths, 2);
        g.setColour(colours::dim);
        g.fillPath(dashes);
    }
    const Colour ink = on ? colours::on(findColour(TextButton::buttonOnColourId)) : colours::text;
    g.setColour(ink.withMultipliedAlpha(isEnabled() ? 1.0f : 0.35f));
    if (!words) {
        const float size = std::min({22.0f, box.getWidth() - 4.0f, box.getHeight() - 4.0f});
        drawIcon(g, kind_, box.withSizeKeepingCentre(size, size));
        return;
    }
    auto inside = getLocalBounds().reduced(10, 0);
    drawIcon(g, kind_, inside.removeFromLeft(20).toFloat().withSizeKeepingCentre(20.0f, 20.0f));
    inside.removeFromLeft(6);
    g.setFont(Font(FontOptions(15.0f, Font::bold)));
    g.drawFittedText(getButtonText(), inside, Justification::centredLeft, 1, 0.7f);
}

int IconKey::widthNeeded() const {
    return words ? 46 + GlyphArrangement::getStringWidthInt(Font(FontOptions(15.0f, Font::bold)), getButtonText()) + 2 : 38;
}

namespace {
// On or off: a round knob in a track, green when on.
struct Switch : Button {
    Switch() : Button({}) { setClickingTogglesState(true); }
    void paintButton(Graphics& g, bool over, bool) override {
        const auto track = getLocalBounds().toFloat().withSizeKeepingCentre(38.0f, 20.0f);
        const bool on = getToggleState();
        g.setColour((on ? colours::good.darker(0.2f) : colours::raised).withMultipliedBrightness(over ? 1.1f : 1.0f));
        g.fillRoundedRectangle(track, 10.0f);
        g.setColour(on ? Colours::white.withAlpha(0.92f) : colours::dim);
        g.fillEllipse(on ? track.getRight() - 18.0f : track.getX() + 2.0f, track.getY() + 2.0f, 16.0f, 16.0f);
    }
};

// A level as it's written: "-6.0 dB", "-inf".
String levelText(float db) { return db <= engine::kFaderMin ? String("-inf") : String(db, 1) + " dB"; }

// A mix in a strip's Mixes: its name, and the strip's level in it when that isn't 0 dB. Its line, and
// the strip's node on it, run along the row's foot (drawn over the strips: Lines). A press connects it,
// or takes it off; a drag up or down sets the level; a right-click has a list of levels.
struct SendRow : Button {
    uint32_t mix = 0;
    int row = 0;  // (from the top; a line keeps its row across the strips)
    float db = 0.0f;
    Colour colour;
    std::function<void(float)> onLevel;
    std::function<void()> onMenu;
    SendRow() : Button({}) { setMouseCursor(MouseCursor::PointingHandCursor); }
    float lineY() const { return static_cast<float>(getHeight() - foot(getHeight())) + 1.0f; }
    static int foot(int height) { return height < 30 ? 9 : 10; }  // (under the name)
    float nodeX() const { return static_cast<float>(getWidth()) - 9.0f; }
    void mouseDown(const MouseEvent& e) override {
        dragged_ = false;
        from_ = std::max(db, kLowest);
        if (e.mods.isPopupMenu()) {
            if (onMenu) onMenu();
            return;
        }
        Button::mouseDown(e);
    }
    void mouseDrag(const MouseEvent& e) override {
        if (e.mods.isPopupMenu() || !getToggleState()) return;
        const int up = -e.getDistanceFromDragStartY();
        if (!dragged_ && std::abs(up) < 4) return;
        dragged_ = true;
        const float to = std::round((from_ + static_cast<float>(up) * 0.25f) * 2.0f) * 0.5f;  // (half a dB each two pixels)
        if (onLevel) onLevel(to < kLowest ? engine::kFaderMin : std::min(to, engine::kFaderMax));
    }
    void mouseUp(const MouseEvent& e) override {
        if (e.mods.isPopupMenu()) return;
        if (dragged_) setState(buttonNormal);  // (let go after a drag: not a press)
        Button::mouseUp(e);
        dragged_ = false;
    }
    void paintButton(Graphics& g, bool over, bool) override {
        auto words = getLocalBounds().withTrimmedBottom(foot(getHeight()) + 5).withTrimmedRight(22);
        if (getToggleState() && (over || dragged_ || db != 0.0f)) {
            g.setColour(db != 0.0f ? colours::text : colours::dim);
            g.setFont(Font(FontOptions(13.0f)));
            const String level = levelText(db);
            g.drawText(level, words.removeFromRight(GlyphArrangement::getStringWidthInt(g.getCurrentFont(), level) + 2), Justification::centredRight, false);
            words.removeFromRight(6);
        }
        g.setColour(getToggleState() || over ? colours::text : colours::dim);
        g.setFont(Font(FontOptions(15.0f, Font::bold)));
        g.drawFittedText(getName(), words, Justification::centredLeft, 1, 0.7f);
    }

private:
    static constexpr float kLowest = -60.0f;  // (under it: silence)
    bool dragged_ = false;
    float from_ = 0.0f;
};

// A scene: a press recalls it, a right-click has its menu; outlined while it's the one in force.
struct SceneKey : TextButton {
    std::function<void()> onMenu;
    void mouseDown(const MouseEvent& e) override {
        if (!e.mods.isPopupMenu()) return TextButton::mouseDown(e);
        if (onMenu) onMenu();
    }
    void mouseUp(const MouseEvent& e) override {
        if (!e.mods.isPopupMenu()) TextButton::mouseUp(e);
    }
    void paintButton(Graphics& g, bool over, bool down) override {
        const auto box = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(getToggleState() ? colours::raised : over || down ? colours::raised.withAlpha(0.6f) : colours::panel);
        g.fillRoundedRectangle(box, 4.0f);
        g.setColour(getToggleState() ? colours::accent : colours::line);
        g.drawRoundedRectangle(box, 4.0f, 1.0f);
        g.setColour(colours::text);
        g.setFont(Font(FontOptions(15.0f, Font::bold)));
        g.drawFittedText(getButtonText(), getLocalBounds().reduced(8, 0), Justification::centred, 1, 0.7f);
    }
};
}  // namespace

// ---------------------------------------------------------------- MixerView (the desk)

// A strip: its name, then its parts. An input's: Source, Plugins, Fader (with pan, meter and keys),
// Mixes (a node on the line of each). A mix's: the Device it plays on, Plugins, Fader, Inputs (its line
// ends there; a node on the line of each mix it could go into). A source that feeds no channel is an
// input too, without a fader until it's given one. Click the strip: its plugins are shown; right-click: its
// menu; drag it sideways: it moves among its kind.
struct MixerView::Strip : Component, SettableTooltipClient, DragAndDropTarget, FileDragAndDropTarget {
    uint32_t id = 0;
    std::string kind;
    uint32_t feed = 0;    // a channel's source
    uint32_t joined = 0;  // a mix's output, shown as part of it
    bool source() const { return kind == "source"; }
    bool mix() const { return kind == "bus" || kind == "output"; }

    Colour colour;
    String name, title, detail;  // its own name; an input's source, or what a mix plays on, and a word on that
    String inputs;               // a mix: what feeds it
    bool notice = false;         // (the detail says something to look at)
    std::vector<std::unique_ptr<SendRow>> sends;  // an input's mixes; the mixes a mix could go into
    int own = 0;  // a mix: its own line's row
    struct Item {
        String name;
        bool on = true;
        uint32_t node = 0, slot = 0;
    };
    std::vector<Item> items;  // its sections (then its output's, when that's part of it)

    Slider pan{Slider::LinearHorizontal, Slider::NoTextBox}, fader{Slider::LinearVertical, Slider::NoTextBox};
    StripMeter meter;
    Label value, loudness;
    TextButton mute{"M"}, solo{"S"}, rec{"R"}, open, give;
    bool simple = false, panOn = true, selected = false, dragging = false, hover = false;
    int rows = 1, mixes = 0, sendRow = 34;  // the list's rows; the mixes on the desk, and each one's row
    Rectangle<int> plate, from, sections, list, level, panRow, to;

    std::function<void()> onFrom, onTo, onEndMenu, onMenu, onPlate, onPick;
    std::function<void(int row, bool square)> onRow;
    std::function<void(int x)> onDrag, onDrop;  // x in the strip's parent
    std::function<void(const std::string& modifierId)> onSection;  // dropped on it: a section from the list,
    std::function<void(const StringArray& files)> onFiles;         // or plugin files from Explorer

    Rectangle<int> ownRow() const { return to.withTrimmedTop(kLabel - 2 + own * sendRow).withHeight(sendRow); }
    void showValue() { value.setText(fader.getTextFromValue(fader.getValue()), dontSendNotification); }

    bool isInterestedInDragSource(const SourceDetails& d) override { return !source() && d.description.toString().startsWith("section:"); }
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

    void paint(Graphics& g) override {
        const auto whole = getLocalBounds().toFloat();
        g.setColour(selected ? colours::panel.interpolatedWith(colours::raised, 0.7f) : colours::panel);
        g.fillRoundedRectangle(whole, 6.0f);
        Path head;
        head.addRoundedRectangle(whole.getX(), whole.getY(), whole.getWidth(), static_cast<float>(plate.getHeight()), 6.0f, 6.0f, true, true, false, false);
        g.setColour(colour);
        g.fillPath(head);
        if (selected) {
            g.setColour(Colours::white);
            g.fillRect(plate.withTop(plate.getBottom() - 3));
        }
        g.setColour(colours::on(colour));
        g.setFont(Font(FontOptions(19.0f, Font::bold)));
        g.drawFittedText(name, plate.reduced(12, 0), Justification::centredLeft, 1, 0.7f);

        // A part: a line over it, its label, and a word at the label's right.
        auto part = [&](const Rectangle<int>& area, const String& label, const String& word = {}, bool warn = false) {
            if (area.isEmpty()) return;
            if (area.getY() > plate.getBottom()) {
                g.setColour(colours::background);
                g.fillRect(area.withHeight(1).expanded(12, 0));
            }
            auto row = area.withTrimmedTop(8).withHeight(16);
            g.setFont(Font(FontOptions(13.0f)));
            g.setColour(colours::dim);
            g.drawText(label, row, Justification::centredLeft, false);
            row.removeFromLeft(GlyphArrangement::getStringWidthInt(g.getCurrentFont(), label) + 10);
            g.setColour(warn ? colours::warn : colours::dim);
            g.drawFittedText(word, row, Justification::centredRight, 1, 0.75f);
        };
        // What's in it, with an arrow when a press chooses another.
        auto end = [&](const Rectangle<int>& area, const String& words, bool menu, int trim = 0) {
            auto row = area.withTrimmedTop(kLabel - 3).withHeight(24).withTrimmedRight(trim);
            if (menu) {
                g.setColour(colours::dim);
                drawIcon(g, IconKey::Down, row.removeFromRight(14).toFloat().withSizeKeepingCentre(14.0f, 14.0f));
                row.removeFromRight(4);
            }
            g.setColour(colours::text);
            g.setFont(Font(FontOptions(16.0f, Font::bold)));
            g.drawFittedText(words, row, Justification::centredLeft, 1, 0.7f);
        };
        part(from, mix() ? TRANS("Device") : TRANS("Source"), detail, notice);
        end(from, title, onFrom != nullptr, open.isVisible() ? 62 : 0);
        part(sections, source() ? String() : TRANS("Plugins"));
        part(level, TRANS("Fader"));
        part(to, mix() ? TRANS("Inputs") : TRANS("Mixes"));
        if (mix()) {
            g.setColour(colours::dim);
            drawIcon(g, IconKey::Down, to.withTrimmedTop(8).withHeight(16).removeFromRight(14).toFloat().withSizeKeepingCentre(14.0f, 14.0f));
            g.setColour(colours::text);
            g.setFont(Font(FontOptions(15.0f, Font::bold)));
            const auto row = ownRow();
            g.drawFittedText(inputs, row.withTrimmedBottom(SendRow::foot(row.getHeight()) + 5).withTrimmedRight(22), Justification::centredLeft, 1, 0.7f);
        } else if (sends.empty()) {
            g.setColour(colours::dim);
            g.setFont(Font(FontOptions(15.0f)));
            g.drawText("-", to.withTrimmedTop(kLabel - 3).withHeight(24), Justification::centredLeft, false);
        }
        // Its sections: a square each, lit when it's in.
        g.setFont(Font(FontOptions(15.0f)));
        for (int r = 0; r < rows && !source() && !list.isEmpty(); ++r) {
            const auto row = list.withHeight(kRow).translated(0, r * kRow);
            const size_t i = static_cast<size_t>(r);
            if (items.empty()) {
                g.setColour(colours::dim);
                if (r == 0) g.drawFittedText(TRANS("Add plugin..."), row.withTrimmedLeft(16), Justification::centredLeft, 1, 0.75f);
                break;
            }
            if (i >= items.size()) break;
            if (r == rows - 1 && items.size() > static_cast<size_t>(rows)) {
                g.setColour(colours::dim);
                g.drawText("+" + String(static_cast<int>(items.size()) - r), row.withTrimmedLeft(16), Justification::centredLeft);
                break;
            }
            g.setColour(items[i].on ? colour : colours::line);
            g.fillRoundedRectangle(row.withWidth(8).withSizeKeepingCentre(8, 8).toFloat(), 1.5f);
            g.setColour(items[i].on ? colours::text : colours::dim);
            g.drawFittedText(items[i].name, row.withTrimmedLeft(16), Justification::centredLeft, 1, 0.75f);
        }
        if (pan.isVisible()) {
            g.setFont(Font(FontOptions(13.0f)));
            g.setColour(colours::dim);
            g.drawText("L", panRow.withWidth(12), Justification::centredLeft, false);
            g.drawText("R", panRow.withLeft(panRow.getRight() - 12), Justification::centredRight, false);
        }
    }
    void paintOverChildren(Graphics& g) override {
        if (!hover && !dragging) return;
        if (hover) g.fillAll(colours::accent.withAlpha(0.1f));
        g.setColour(colours::accent);
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), 6.0f, 2.0f);
    }
    void resized() override {
        auto b = getLocalBounds();
        plate = b.removeFromTop(kName);
        b = b.reduced(12, 0);
        from = b.removeFromTop(kFrom);
        open.setBounds(from.withTrimmedTop(kLabel - 4).withHeight(26).withLeft(from.getRight() - 58));
        sections = b.removeFromTop(listHeight(rows));
        list = sections.withTrimmedTop(std::min(kLabel, sections.getHeight())).withTrimmedBottom(sections.isEmpty() ? 0 : 8);
        to = b.removeFromBottom(toHeight(mixes, sendRow));
        for (auto& s : sends) s->setBounds(to.withTrimmedTop(kLabel - 2 + s->row * sendRow).withHeight(sendRow));
        level = b;
        b.removeFromTop(kLabel);
        b.removeFromBottom(10);
        auto keys = b.removeFromBottom(kKeys);
        b.removeFromBottom(4);
        auto values = b.removeFromBottom(kValues);
        panRow = b.removeFromTop(panOn ? kPanRow : 4);
        pan.setBounds(panRow.reduced(14, 2));
        b.removeFromTop(6);
        give.setBounds(keys);
        // M S R: as many as it has.
        std::vector<TextButton*> shown;
        for (TextButton* k : {&mute, &solo, &rec})
            if (k->isVisible()) shown.push_back(k);
        for (size_t i = 0; i < shown.size(); ++i) {
            const int left = static_cast<int>(shown.size() - i);
            shown[i]->setBounds(keys.removeFromLeft((keys.getWidth() - 4 * (left - 1)) / left));
            keys.removeFromLeft(4);
        }
        if (loudness.isVisible() && loudness.getText().isNotEmpty()) {
            value.setBounds(values.removeFromLeft(values.getWidth() / 2));
            value.setJustificationType(Justification::centredRight);
            loudness.setBounds(values);
        } else {
            value.setBounds(values);
            value.setJustificationType(Justification::centred);
            loudness.setBounds(values.withWidth(0));
        }
        if (source()) {
            meter.setBounds(b.withSizeKeepingCentre(StripMeter::kWidth, b.getHeight()));
            return;
        }
        auto pair = b.withSizeKeepingCentre(std::min(b.getWidth(), 44 + 10 + StripMeter::kWidth), b.getHeight());
        meter.setBounds(pair.removeFromRight(StripMeter::kWidth));
        fader.setBounds(pair.removeFromLeft(44));
    }
    void mouseDown(const MouseEvent& e) override {
        if (!e.mods.isPopupMenu()) return;
        const auto& menu = onEndMenu && from.contains(e.getPosition()) ? onEndMenu : onMenu;
        if (menu) menu();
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
        if (!e.mouseWasClicked() || e.mods.isPopupMenu()) return;
        const auto at = e.getPosition();
        if (plate.contains(at) && onPlate) return onPlate();
        if (from.contains(at) && onFrom) return onFrom();
        if (to.contains(at) && onTo) return onTo();
        if (list.contains(at) && onRow) return onRow((at.y - list.getY()) / kRow, at.x < list.getX() + 14);
        if (sections.contains(at) && !source() && onPlate) return onPlate();
        if (onPick) onPick();
    }
    MouseCursor getMouseCursor() override {
        const auto at = getMouseXYRelative();
        const bool press = plate.contains(at) || (from.contains(at) && onFrom) || (to.contains(at) && onTo) || (sections.contains(at) && !source());
        return press ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor;
    }
};

// What the viewport scrolls: the strips, under their groups' headings.
struct MixerView::Desk : Component {
    MixerView& owner;
    explicit Desk(MixerView& o) : owner(o) {}
    static Font font() { return Font(FontOptions(20.0f, Font::bold)); }
    void paint(Graphics& g) override {
        g.fillAll(colours::background);
        g.setColour(colours::text);
        g.setFont(font());
        g.drawText(TRANS("Inputs"), owner.inputsHead_, Justification::centredLeft, false);
        g.drawText(TRANS("Mixes"), owner.mixesHead_, Justification::centredLeft, false);
    }
};

// The mixes' lines, drawn over the strips. Each runs straight along its row, from the first input to its
// own mix, and ends there in an arrow; bright from the first strip that goes to it.
struct MixerView::Lines : Component {
    MixerView& owner;
    explicit Lines(MixerView& o) : owner(o) { setInterceptsMouseClicks(false, false); }

    void paint(Graphics& g) override {
        for (auto& mix : owner.strips_) {
            if (!mix->mix()) continue;
            const auto own = getLocalArea(mix.get(), mix->ownRow()).toFloat();
            const float end = own.getRight() - 4.0f, y = own.getBottom() - static_cast<float>(SendRow::foot(mix->sendRow)) + 1.0f;
            float first = end, live = end, last = end;  // where it starts, and its sound; how far right it's joined
            struct Node {
                float x;
                bool on, over;
                float db;
            };
            std::vector<Node> nodes;
            for (auto& s : owner.strips_)
                for (auto& row : s->sends) {
                    if (row->mix != mix->id) continue;
                    const float x = getLocalPoint(row.get(), Point<float>(row->nodeX(), 0.0f)).x;
                    const bool on = row->getToggleState();
                    first = std::min(first, x);
                    last = std::max(last, x);
                    if (on) live = std::min(live, x);
                    nodes.push_back({x, on, row->isOver(), row->db});
                }
            const Colour quiet = mix->colour.interpolatedWith(colours::panel, 0.68f);
            const bool fed = live < end || last > end;
            auto line = [&](float from, float to, Colour c, float w) {
                g.setColour(c);
                g.fillRect(Rectangle<float>(from, y - w * 0.5f, to - from, w));
            };
            if (first < end) line(first, end - 6.0f, quiet, 2.0f);
            if (live < end) line(live, end - 6.0f, mix->colour, 3.0f);
            if (last > end) line(end - 6.0f, last, mix->colour, 3.0f);  // (a mix to its right goes into it)
            Path tip;
            tip.addTriangle(end - 11.0f, y - 7.0f, end - 11.0f, y + 7.0f, end, y);
            g.setColour(fed ? mix->colour : quiet);
            g.fillPath(tip);
            for (const auto& n : nodes) {
                auto dot = [&](float size) { return Rectangle<float>(size, size).withCentre({n.x, y}); };
                g.setColour(colours::panel);
                g.fillEllipse(dot(19.0f));
                g.setColour(n.on || n.over ? mix->colour : colours::dim);
                if (n.on && n.db >= 0.0f) g.fillEllipse(dot(15.0f));
                else if (n.on) {  // (turned down: the middle smaller, down to none at silence)
                    g.drawEllipse(dot(13.5f), 1.5f);
                    if (n.db > engine::kFaderMin) g.fillEllipse(dot(10.0f * std::max(0.35f, 1.0f + n.db / 60.0f)));
                }
                else g.drawEllipse(dot(11.0f), 2.0f);
                if (n.on && n.over) {
                    g.setColour(colours::text);
                    g.drawEllipse(dot(16.0f), 1.5f);
                }
            }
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

// The Sections list, beside the strips while it's open: what can go on a strip, searchable. A click
// adds one to the strip whose sections are open; dragged, it goes on the strip it's dropped on.
struct MixerView::Palette : Component, ListBoxModel, FileDragAndDropTarget {
    MixerView& owner;
    Label title;
    TextEditor search;
    TextButton scan;
    IconKey close{IconKey::Close};
    ListBox list;
    struct Item {
        std::string id;
        String name, tag;
    };
    std::vector<Item> all, shown;
    std::string signature;
    bool hover = false;

    explicit Palette(MixerView& o) : owner(o) {
        title.setText(TRANS("Add plugin..."), dontSendNotification);
        title.setFont(Font(FontOptions(17.0f, Font::bold)));
        title.setBorderSize({});
        close.setButtonText(TRANS("Close"));
        close.setTooltip(TRANS("Close"));
        close.onClick = [this] { owner.showList(false); };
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
        list.setRowHeight(30);
        list.setRowSelectedOnMouseDown(false);  // (a click adds on release: a drag doesn't)
        list.setColour(ListBox::backgroundColourId, colours::panel);
        for (Component* c : std::initializer_list<Component*>{&title, &close, &search, &scan, &list}) addAndMakeVisible(c);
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
        g.setColour(colours::dim);
        drawIcon(g, IconKey::Plus, Rectangle<float>(6.0f, static_cast<float>(h) * 0.5f - 7.0f, 14.0f, 14.0f));
        g.setColour(colours::text);
        g.setFont(Font(FontOptions(15.0f)));
        g.drawText(i.name, 28, 0, w - 78, h, Justification::centredLeft, true);
        g.setColour(colours::dim);
        g.setFont(Font(FontOptions(12.0f)));
        g.drawText(i.tag, w - 52, 0, 46, h, Justification::centredRight);
    }
    void listBoxItemClicked(int row, const MouseEvent& e) override {
        const uint32_t node = owner.drawerNode_ ? owner.drawerNode_ : owner.model_.selected();
        if (e.mods.isPopupMenu() || row < 0 || static_cast<size_t>(row) >= shown.size() || !node) return;
        owner.dropSection(node, shown[static_cast<size_t>(row)].id);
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
        g.fillAll(colours::panel);
        g.setColour(colours::background);
        g.fillRect(getLocalBounds().removeFromLeft(1));
    }
    void paintOverChildren(Graphics& g) override {
        if (!hover) return;
        g.setColour(colours::accent);
        g.drawRect(getLocalBounds(), 2);
    }
    void resized() override {
        auto b = getLocalBounds().reduced(12, 10);
        auto head = b.removeFromTop(30);
        close.setBounds(head.removeFromRight(30));
        title.setBounds(head);
        b.removeFromTop(6);
        search.setBounds(b.removeFromTop(30));
        b.removeFromTop(8);
        scan.setBounds(b.removeFromBottom(32));
        b.removeFromBottom(8);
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
        model_.report(TRANS("No plugins").toStdString());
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

DragAndDropTarget* MixerView::dropTarget(uint32_t node) { return strip(node); }

FileDragAndDropTarget* MixerView::fileTarget(uint32_t node) {
    if (node == 0) return palette_.get();
    return strip(node);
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
                    if (mappings_[i].value("target", Json()) == t.target) {
                        const Json s = mappings_[i].value("source", Json::object());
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

MixerView::MixerView(Model& model)
    : model_(model), desk_(std::make_unique<Desk>(*this)), lines_(std::make_unique<Lines>(*this)) {
    model_.addChangeListener(this);
    undo_.setButtonText(TRANS("Undo"));
    redo_.setButtonText(TRANS("Redo"));
    tools_.setButtonText(TRANS("Tools"));
    tools_.setTooltip(TRANS("Tools"));
    find_.setButtonText(TRANS("Find"));
    find_.setTooltip(TRANS("Find") + "  " + ownkeys::text(ownkeys::Find));
    saveScene_.setButtonText(TRANS("Save scene..."));
    saveScene_.setTooltip(TRANS("Save scene..."));
    moreScenes_.setButtonText(TRANS("Scenes"));
    moreScenes_.setTooltip(TRANS("Scenes"));
    addInput_.setButtonText(TRANS("+ Input"));
    addMix_.setButtonText(TRANS("+ Mix"));
    mic_.words = true;
    mic_.filled = true;
    mic_.setColour(TextButton::buttonOnColourId, colours::good);
    sceneLabel_.setText(TRANS("Scenes"), dontSendNotification);
    sceneLabel_.setColour(Label::textColourId, colours::dim);
    sceneLabel_.setFont(Font(FontOptions(15.0f)));
    saveScene_.onClick = [this] {
        auto* w = new AlertWindow(TRANS("Save scene"), String(), MessageBoxIconType::NoIcon);
        w->addTextEditor("name", TRANS("Scene") + " " + String(static_cast<int>(sceneNames_.size()) + 1));
        w->addButton(TRANS("Save"), 1);
        w->addButton(TRANS("Cancel"), 0);
        w->enterModalState(true, ModalCallbackFunction::create([self = SafePointer<MixerView>(this), w](int ok) {
            if (ok && self) self->saveScene(w->getTextEditorContents("name").toStdString());
        }), true);
    };
    moreScenes_.onClick = [this] {
        PopupMenu m;
        for (size_t i = scenesShown_; i < sceneNames_.size(); ++i)
            m.addItem(static_cast<int>(i) + 1, String::fromUTF8(sceneNames_[i].c_str()), true, sceneNames_[i] == scene_);
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(&moreScenes_), [self = SafePointer<MixerView>(this), names = sceneNames_](int r) {
            if (self && r > 0) self->recallScene(names[static_cast<size_t>(r - 1)]);
        });
    };
    mic_.onClick = [this] {
        // Live: every mic muted. Not: every mic unmuted.
        const bool live = Light::now(model_).live;
        for (uint32_t id : model_.micChannels())
            if (const auto n = model_.node(id); n && n->value("muted", false) != live) model_.setMute(id, live);
        showMic();
    };
    undo_.onClick = [this] { model_.undo(); };
    redo_.onClick = [this] { model_.redo(); };
    addInput_.onClick = [this] { showAddMenu(false); };
    addMix_.onClick = [this] { showAddMenu(true); };
    find_.onClick = [this] {
        if (onTool) onTool("find");
    };
    tools_.onClick = [this] {
        static const char* names[] = {"", "settings", "audio", "recording", "devices", "plugins", "hotkeys", "midi", "appearance", "mini", "overlay", "manual"};
        PopupMenu menu;
        menu.addItem(1, TRANS("Settings..."));
        menu.addItem(2, TRANS("Audio"));
        menu.addItem(3, TRANS("Recording"));
        menu.addItem(4, TRANS("Devices"));
        menu.addItem(5, TRANS("Plugins"));
        menu.addItem(6, TRANS("Hotkeys"));
        menu.addItem(7, TRANS("MIDI"));
        menu.addItem(8, TRANS("Appearance"));
        menu.addSeparator();
        menu.addItem(9, TRANS("Mini mixer"));
        menu.addItem(10, TRANS("Overlay"));
        PopupMenu::Item map(TRANS("MIDI map"));
        map.itemID = 20;
        map.shortcutKeyDescription = ownkeys::text(ownkeys::Map);
        menu.addItem(map);
        menu.addSeparator();
        menu.addItem(21, TRANS("Record all"));
        menu.addItem(22, TRANS("Stop all recordings"), !model_.controller().handle(Json{{"cmd", "recordings"}}).value("recordings", Json::array()).empty());
        menu.addSeparator();
        menu.addItem(11, TRANS("Manual"));
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&tools_), [self = SafePointer<MixerView>(this)](int r) {
            if (!self || r <= 0) return;
            if (r == 20) self->setMapping(true);
            else if (r == 21) self->model_.run(Json{{"cmd", "recordAll"}});
            else if (r == 22) self->model_.run(Json{{"cmd", "recordAllStop"}});
            else if (self->onTool) self->onTool(names[r]);
        });
    };
    simpleKey_.setButtonText(TRANS("Simple"));
    proKey_.setButtonText(TRANS("Pro"));
    for (TextButton* k : {&simpleKey_, &proKey_}) k->setColour(TextButton::buttonColourId, Colours::transparentBlack);  // (lit by setSimple: exactly one)
    simple_ = settings::get("mode") == "simple";
    readLook();
    simpleKey_.setToggleState(simple_, dontSendNotification);
    proKey_.setToggleState(!simple_, dontSendNotification);
    simpleKey_.onClick = [this] { setSimple(true); };
    proKey_.onClick = [this] { setSimple(false); };
    for (Component* c : std::initializer_list<Component*>{&simpleKey_, &proKey_, &undo_, &redo_, &sceneLabel_, &saveScene_, &find_, &tools_}) addAndMakeVisible(c);
    addChildComponent(moreScenes_);
    addChildComponent(mic_);
    viewport_.setViewedComponent(desk_.get(), false);
    viewport_.setScrollBarsShown(true, true);
    addAndMakeVisible(viewport_);
    desk_->addAndMakeVisible(addInput_);
    desk_->addAndMakeVisible(addMix_);
    desk_->addAndMakeVisible(*lines_);
    palette_ = std::make_unique<Palette>(*this);
    addChildComponent(*palette_);
    palette_->refresh();
    rebuild();
    startTimerHz(30);
}

MixerView::~MixerView() {
    players_.clear();
    map_.reset();
    model_.removeChangeListener(this);
    strips_.clear();
}

void MixerView::updateHistory() {
    const std::string u = model_.nextUndo(), r = model_.nextRedo();
    undo_.setEnabled(!u.empty());
    redo_.setEnabled(!r.empty());
    undo_.setTooltip(TRANS("Undo") + (u.empty() ? String() : ": " + TRANS(String::fromUTF8(u.c_str()))));
    redo_.setTooltip(TRANS("Redo") + (r.empty() ? String() : ": " + TRANS(String::fromUTF8(r.c_str()))));
}

std::vector<uint32_t> MixerView::stripOrder() const {
    std::vector<uint32_t> out;
    for (auto& s : strips_)
        if (!s->source()) out.push_back(s->id);
    return out;
}

std::vector<uint32_t> MixerView::ofKind(const std::string& kind) const {
    std::vector<uint32_t> out;
    for (uint32_t id : model_.order())
        if (const auto n = model_.node(id); n && (*n)["kind"] == kind) out.push_back(id);
    return out;
}

std::vector<uint32_t> MixerView::sourceOrder() const { return ofKind("source"); }

void MixerView::moveStrip(uint32_t node, int index) {
    const auto n = model_.node(node);
    if (!n) return;
    const std::string kind = (*n)["kind"];
    const std::vector<uint32_t> was = ofKind(kind);
    // The place asked for is among the strips on the desk; a node shown as part of another keeps its
    // place next to the one it follows.
    std::vector<uint32_t> shown;
    for (auto& s : strips_)
        if (s->kind == kind && s->id != node) shown.push_back(s->id);
    if (std::none_of(strips_.begin(), strips_.end(), [&](const auto& s) { return s->id == node; })) shown = was, std::erase(shown, node);
    index = std::clamp(index, 0, static_cast<int>(shown.size()));
    std::vector<uint32_t> same = was;
    std::erase(same, node);
    const auto before = index < static_cast<int>(shown.size()) ? std::find(same.begin(), same.end(), shown[static_cast<size_t>(index)]) : same.end();
    same.insert(before, node);
    if (same == was) return;
    std::vector<uint32_t> order;  // the whole order: each kind in turn, this kind's as moved
    for (const char* k : {"source", "channel", "bus", "output"}) {
        const auto ids = kind == k ? same : ofKind(k);
        order.insert(order.end(), ids.begin(), ids.end());
    }
    model_.setOrder(order);
}

std::string MixerView::route(uint32_t from, uint32_t to) { return model_.toggleRoute(from, to); }

Button* MixerView::routeButton(uint32_t from, uint32_t to) {
    if (Strip* s = strip(from))
        for (auto& row : s->sends)
            if (row->mix == to) return row.get();
    return nullptr;
}

std::vector<uint32_t> MixerView::targets(uint32_t node) const {
    std::vector<uint32_t> out;
    for (const Json& e : model_.graph()["edges"])
        if (e["from"] == node && !e.value("key", false)) out.push_back(e["to"]);
    return out;
}

std::vector<uint32_t> MixerView::feeds(uint32_t node) const {
    std::vector<uint32_t> out;
    for (const Json& e : model_.graph()["edges"])
        if (e["to"] == node && !e.value("key", false)) out.push_back(e["from"]);
    return out;
}

uint32_t MixerView::sourceOf(uint32_t channel) const {
    const auto in = feeds(channel);
    return in.empty() ? 0 : in.front();
}

// ---- outputs shown as part of their mix ----

namespace {
std::vector<uint32_t> splitOutputs() {  // (kept as strips of their own, by the menu)
    std::vector<uint32_t> out;
    for (const auto& id : StringArray::fromTokens(settings::get("splitOutputs"), ",", ""))
        if (id.trim().isNotEmpty()) out.push_back(static_cast<uint32_t>(id.trim().getLargeIntValue()));
    return out;
}
bool untouched(const Json& n) {  // (nothing on it a mix's strip wouldn't show)
    return std::fabs(n.value("fader", 0.0)) < 0.05 && std::fabs(n.value("pan", 0.0)) < 0.005 && !n.value("muted", false) && n.value("active", true);
}
}  // namespace

// The output a bus could be one strip with: the only place it goes, and nothing else goes there.
uint32_t MixerView::ownOutput(uint32_t bus) const {
    const auto n = model_.node(bus);
    const auto to = targets(bus);
    if (!n || (*n)["kind"] != "bus" || to.size() != 1 || feeds(to[0]).size() != 1) return 0;
    const auto out = model_.node(to[0]);
    return out && (*out)["kind"] == "output" ? to[0] : 0;
}

void MixerView::setSeparate(uint32_t output, bool separate) {
    auto list = splitOutputs();
    std::erase(list, output);
    if (separate) list.push_back(output);
    StringArray ids;
    for (auto id : list) ids.add(String(id));
    settings::set("splitOutputs", ids.joinIntoString(","));
    joins_.clear();
    joinsFor_.clear();
    if (!separate) forceJoin_ = output;
    model_.sync();
}

// Worked out again only when the routing changes, so a strip never folds away under a hand on its
// fader. An output with a level, pan or mute of its own stays a strip.
void MixerView::findJoins() {
    const auto split = splitOutputs();
    std::string now = Json(split).dump();
    for (const Json& n : model_.graph()["nodes"]) now += n["id"].dump() + ",";
    now += model_.graph().value("edges", Json::array()).dump();
    if (now == joinsFor_) return;
    joinsFor_ = now;
    const auto before = joins_;
    joins_.clear();
    for (uint32_t bus : ofKind("bus")) {
        const uint32_t out = ownOutput(bus);
        if (!out || std::find(split.begin(), split.end(), out) != split.end()) continue;
        const auto was = before.find(bus);
        const auto n = model_.node(out);
        if ((was != before.end() && was->second == out) || out == forceJoin_ || (n && untouched(*n))) joins_[bus] = out;
    }
    forceJoin_ = 0;
}

// ---- names ----

// A device's name, from Windows (read once, and again when devices change: it's slow).
String MixerView::deviceName(const std::string& id) {
    if (!devicesRead_ || devicesAt_ != model_.deviceChanges()) {
        devicesRead_ = true;
        devicesAt_ = model_.deviceChanges();
        deviceNames_.clear();
        for (const Json& d : model_.devices()) deviceNames_[d.value("id", std::string())] = str(d, "name");
    }
    const auto it = deviceNames_.find(id);
    return it == deviceNames_.end() ? TRANS("Unavailable") : it->second;
}

String MixerView::deviceLabel(const Json& node) {
    const std::string d = node.value("device", std::string());
    if (d.empty()) return {};
    if (d == "default") return TRANS("Default device");
    if (d == "master") return TRANS("Master");
    if (d == "pads") return TRANS("Pads");
    if (d == "tape") return TRANS("Tape");
    if (d.rfind("app:", 0) == 0) return String::fromUTF8(d.substr(4).c_str());
    return deviceName(d.rfind("loopback:", 0) == 0 ? d.substr(9) : d);
}

// ---- menus ----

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
    if (kind != "source") {
        std::vector<uint32_t> same;
        for (auto& s : strips_)
            if (s->kind == kind) same.push_back(s->id);
        const auto at = static_cast<int>(std::find(same.begin(), same.end(), node) - same.begin());
        menu.addItem(2, TRANS("Move left"), at > 0);
        menu.addItem(3, TRANS("Move right"), at + 1 < static_cast<int>(same.size()));
        menu.addItem(10, TRANS("Space after"), true, n->value("spacer", false));
    }
    menu.addSeparator();
    // Where its sound can go (the mixes' buttons on the strip do the usual ones).
    std::vector<uint32_t> sendIds;
    if (kind != "output") {
        PopupMenu send;
        for (const char* to : {"channel", "bus", "output"}) {
            if (kind != "source" && std::string(to) == "channel") continue;
            for (uint32_t id : ofKind(to)) {
                if (id == node) continue;
                sendIds.push_back(id);
                send.addItem(5000 + static_cast<int>(sendIds.size()) - 1, str(*model_.node(id), "name"), true, model_.connected(node, id));
            }
        }
        menu.addSubMenu(TRANS("Send to"), send, !sendIds.empty());
    }
    std::vector<uint32_t> keyIds, duckKeys;
    if (kind != "source") {
        // A sidechain key: any other node's sound into this one's detectors (an output's: what the
        // speakers play, for Echo cancel).
        const auto key = model_.keyOf(node);
        keys.addItem(5, TRANS("No key"), true, !key);
        keys.addSeparator();
        for (const Json& other : model_.graph()["nodes"])
            if (other["id"].get<uint32_t>() != node) {
                keyIds.push_back(other["id"]);
                keys.addItem(1000 + static_cast<int>(keyIds.size()) - 1, str(other, "name"), true, key && *key == keyIds.back());
            }
        menu.addSubMenu(TRANS("Sidechain"), keys, !keyIds.empty());
        {  // A combinator: one more path.
            const Json combinators = model_.controller().handle(Json{{"cmd", "combinators"}}).value("combinators", Json::array());
            if (std::any_of(combinators.begin(), combinators.end(), [&](const Json& k) { return k["node"].get<uint32_t>() == node; }))
                menu.addItem(11, TRANS("Add path"));
        }
        // Ducking: this strip down while another sounds, and by how much.
        PopupMenu duck;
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
                duck.addItem(2000 + static_cast<int>(duckKeys.size()) - 1, str(other, "name"), true, on);
            }
        duck.addSeparator();
        for (int a = 0; a < 4; ++a) duck.addItem(3000 + a, String(-6 * (a + 1)) + " dB", duckDb < 0.0f, duckDb == -6.0f * static_cast<float>(a + 1));
        duck.addItem(3010, TRANS("Settings..."), duckDb < 0.0f);
        menu.addSubMenu(TRANS("Duck under"), duck, !duckKeys.empty());
        menu.addSeparator();
        PopupMenu presets;
        presetMenu(presets, model_, {}, 6000);
        menu.addSubMenu(TRANS("Preset"), presets);
        if (kind == "output") menu.addItem(13, TRANS("Headphone EQ..."));
        menu.addSeparator();
        {  // Instant replay: the last while of this strip kept, saved on request.
            const Json replay = model_.controller().handle(Json{{"cmd", "replay"}});
            const bool here = replay.value("armed", false) && replay.value("node", 0u) == node;
            const double keeps = here ? replay.value("seconds", 0.0) : 0.0;
            PopupMenu instant;
            instant.addItem(4000, TRANS("Off"), true, !here);
            const std::pair<int, String> lengths[] = {{30, "30 s"}, {60, "1 min"}, {120, "2 min"}, {300, "5 min"}, {600, "10 min"}};
            for (const auto& [sec, label] : lengths) instant.addItem(4000 + sec, label, true, here && keeps == sec);
            const bool other = here && std::none_of(std::begin(lengths), std::end(lengths), [&](const auto& l) { return keeps == l.first; });
            instant.addItem(4998, other ? TRANS("Other...") + "  " + String(keeps) + " s" : TRANS("Other..."), true, other);
            instant.addSeparator();
            instant.addItem(4999, TRANS("Save instant replay"), here);
            menu.addSubMenu(TRANS("Instant replay"), instant);
        }
        if (kind == "output") menu.addItem(4, TRANS("Reset loudness"));
        menu.addItem(8, TRANS("In mini mixer"), true, MiniMixer::isChosen(node));
        menu.addItem(9, n->value("active", true) ? TRANS("Switch off") : TRANS("Switch on"));
    } else if (n->value("device", "") == "pads" || n->value("device", "") == "tape") {
        menu.addItem(6, TRANS("Open..."));
    }
    menu.addSeparator();
    menu.addItem(7, TRANS("Remove"));
    menu.showMenuAsync(PopupMenu::Options(), [this, node, keyIds, duckKeys, sendIds](int r) {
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
        } else if (r == 4998) {
            const Json now = model_.controller().handle(Json{{"cmd", "replay"}});
            askText(TRANS("Instant replay") + " (5 - 600 s)", String(now.value("seconds", 60.0)), [self = SafePointer<MixerView>(this), node](const String& said) {
                if (self) self->model_.run(Json{{"cmd", "replayArm"}, {"node", node}, {"seconds", jlimit(5.0, 600.0, said.getDoubleValue())}});
            });
        } else if (r == 4000) {
            model_.run(Json{{"cmd", "replayDisarm"}});
        } else if (r > 4000 && r < 4999) {
            model_.run(Json{{"cmd", "replayArm"}, {"node", node}, {"seconds", r - 4000}});
        } else if (r == 11) {
            model_.run(Json{{"cmd", "combinatorPath"}, {"node", node}});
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
            removeStrip(node);
        } else if (r >= 5000 && r < 6000 && static_cast<size_t>(r - 5000) < sendIds.size()) {
            route(node, sendIds[static_cast<size_t>(r - 5000)]);
        } else if (r > 6000) {
            choosePreset(this, model_, node, -1, {}, r - 6000);
        } else if (r == 100) {
            model_.setColour(node, "");
        } else if (r > 100 && r <= 100 + static_cast<int>(colours::palette().size())) {
            model_.setColour(node, colours::palette()[static_cast<size_t>(r - 101)].second);
        } else if (r >= 1000 && r < 2000 && static_cast<size_t>(r - 1000) < keyIds.size()) {
            model_.setKey(keyIds[static_cast<size_t>(r - 1000)], node);
        } else if (r >= 2000 && r < 3000 && static_cast<size_t>(r - 2000) < duckKeys.size()) {
            toggleDuck(duckKeys[static_cast<size_t>(r - 2000)], node);
        } else if (r == 3010) {
            showDuckSettings(node);
        } else if (r >= 3000 && r < 3004) {
            setDuckDepth(node, -6.0f * static_cast<float>(r - 2999));
        }
    });
}

void MixerView::toggleDuck(uint32_t key, uint32_t target) {
    const Json ducks = model_.controller().handle(Json{{"cmd", "ducks"}}).value("ducks", Json::array());
    Json made = {{"db", -12.0f}};  // (as its other ducks are, if it has any)
    for (size_t i = 0; i < ducks.size(); ++i) {
        if (ducks[i]["target"].get<uint32_t>() != target) continue;
        if (ducks[i]["key"].get<uint32_t>() == key) {
            model_.run(Json{{"cmd", "duckRemove"}, {"index", i}});
            return;
        }
        made = ducks[i];
    }
    made["key"] = key;
    made["target"] = target;
    model_.run(Json{{"cmd", "duckAdd"}, {"duck", made}});
}

void MixerView::showDuckSettings(uint32_t target) {
    auto content = std::make_unique<DuckView>(model_, target);
    content->setSize(DuckView::size().getWidth(), DuckView::size().getHeight());
    Rectangle<int> area;
    if (auto* v = view(target)) area = v->getScreenBounds();
    if (showPopout) return showPopout(std::move(content), area);
    CallOutBox::launchAsynchronously(std::move(content), area, nullptr);
}

void MixerView::setDuckDepth(uint32_t target, float db) {
    const Json ducks = model_.controller().handle(Json{{"cmd", "ducks"}}).value("ducks", Json::array());
    for (size_t i = 0; i < ducks.size(); ++i)
        if (ducks[i]["target"].get<uint32_t>() == target) {
            Json d = ducks[i];
            d["db"] = db;
            model_.run(Json{{"cmd", "duckSet"}, {"index", i}, {"duck", d}});
        }
}

// ---------------------------------------------------------------- DuckView

namespace {
const struct {
    const char *key, *label, *unit;
    double low, high, step, usual;
} kDuck[] = {{"db", NEEDS_TRANS("Amount"), " dB", -60, 0, 0.5, -12},
             {"threshold", NEEDS_TRANS("Threshold"), " dB", -60, 0, 1, -40},
             {"attack", NEEDS_TRANS("Attack"), " s", 0, 2, 0.01, 0},
             {"hold", NEEDS_TRANS("Hold"), " s", 0, 5, 0.05, 0.3},
             {"release", NEEDS_TRANS("Release"), " s", 0, 10, 0.05, 1}};
}  // namespace

DuckView::DuckView(Model& model, uint32_t target) : model_(model), target_(target) {
    Json now = Json::object();
    for (const Json& d : model_.controller().handle(Json{{"cmd", "ducks"}}).value("ducks", Json::array()))
        if (d["target"].get<uint32_t>() == target_) now = d;
    for (const auto& k : kDuck) {
        auto* l = labels_.add(new Label({}, TRANS(k.label)));
        auto* s = sliders_.add(new Slider(Slider::LinearHorizontal, Slider::TextBoxRight));
        s->setTextBoxStyle(Slider::TextBoxRight, false, 72, 22);
        s->setRange(k.low, k.high, k.step);
        s->setTextValueSuffix(k.unit);
        s->setDoubleClickReturnValue(true, k.usual);
        s->setValue(now.value(k.key, k.usual), dontSendNotification);
        s->onValueChange = [this] { send(); };
        addAndMakeVisible(l);
        addAndMakeVisible(s);
    }
}

void DuckView::send() {
    const Json ducks = model_.controller().handle(Json{{"cmd", "ducks"}}).value("ducks", Json::array());
    for (size_t i = 0; i < ducks.size(); ++i) {
        if (ducks[i]["target"].get<uint32_t>() != target_) continue;
        Json d = ducks[i];
        for (int k = 0; k < sliders_.size(); ++k) d[kDuck[k].key] = sliders_[k]->getValue();
        model_.run(Json{{"cmd", "duckSet"}, {"index", i}, {"duck", d}});
    }
}

void DuckView::resized() {
    auto b = getLocalBounds().reduced(8);
    for (int i = 0; i < sliders_.size(); ++i) {
        auto row = b.removeFromTop(32);
        labels_[i]->setBounds(row.removeFromLeft(110));
        sliders_[i]->setBounds(row.reduced(0, 3));
    }
}

// ---- adding ----

// Something the menus can add.
struct MixerView::Choice {
    String label;      // what the menu says
    std::string name;  // the new node's name
    std::string kind, device;
    uint32_t channels = 2;
    bool app = false;  // (in the apps submenu)
};

std::vector<MixerView::Choice> MixerView::choices(const std::string& kind) {
    std::vector<Choice> out;
    auto device = [](const Json& d) { return d["name"].get<std::string>(); };
    auto utf8 = [](const std::string& s) { return String::fromUTF8(s.c_str()); };
    if (kind == "source") {
        out.push_back({TRANS("Microphone"), TRANS("Microphone").toStdString(), kind, "default"});
        out.push_back({TRANS("Pads"), TRANS("Pads").toStdString(), kind, "pads"});
        out.push_back({TRANS("Tape"), TRANS("Tape").toStdString(), kind, "tape"});
        for (const Json& d : model_.devices())
            if (d.value("present", false))
                out.push_back({utf8(device(d)), device(d), kind, (d["flow"] == "recording" ? "" : "loopback:") + d["id"].get<std::string>()});
        // The apps using audio now, by name; or one typed (an app that isn't running yet).
        for (const auto& [name, exe] : appChoices()) out.push_back({utf8(name) + "   (" + utf8(exe) + ")", name, kind, "app:" + exe, 2, true});
        out.push_back({TRANS("Other..."), "", kind, "app:", 2, true});
    } else if (kind == "output") {
        out.push_back({TRANS("Master"), TRANS("Master").toStdString(), kind, "master"});
        for (const Json& d : model_.devices())
            if (d.value("present", false) && d["flow"] == "playback") out.push_back({utf8(device(d)), device(d), kind, d["id"]});
    } else {
        const bool channel = kind == "channel";
        const std::string n = (channel ? TRANS("Input %1") : TRANS("Mix %1")).replace("%1", String(static_cast<int>(model_.nodes(kind).size() + (channel ? 0 : model_.nodes("output").size())) + 1)).toStdString();
        out.push_back({channel ? TRANS("Empty stereo input") : TRANS("Empty stereo mix"), n, kind, "", 2});
        out.push_back({channel ? TRANS("Empty mono input") : TRANS("Empty mono mix"), n, kind, "", 1});
        // (parallel paths, each with its own sections, summed)
        if (!channel) out.push_back({TRANS("Combinator"), TRANS("Combinator").toStdString(), kind, "combinator", 2});
    }
    return out;
}

// Choices in a menu, numbered from `first`; the apps in a submenu of their own.
void MixerView::fill(PopupMenu& menu, const std::vector<Choice>& list, int first) {
    PopupMenu apps;
    bool any = false;
    for (size_t i = 0; i < list.size(); ++i) {
        const int id = first + static_cast<int>(i);
        if (!list[i].app) {
            menu.addItem(id, list[i].label);
            continue;
        }
        if (list[i].device == "app:") {
            if (apps.getNumItems() == 0) apps.addItem(-1, TRANS("No apps playing audio"), false);
            apps.addSeparator();
        }
        apps.addItem(id, list[i].label);
        any = true;
    }
    if (any) menu.addSubMenu(TRANS("An app"), apps);
}

// One of them added; `beside`: the channel a source is for, or the mix an output is for (0: none).
void MixerView::take(const Choice& c, uint32_t beside) {
    if (c.device == "app:") {
        auto* w = new AlertWindow(TRANS("App"), TRANS("Program name"), MessageBoxIconType::NoIcon);
        w->addTextEditor("exe", "Spotify.exe");
        w->addButton(TRANS("Add"), 1);
        w->addButton(TRANS("Cancel"), 0);
        w->enterModalState(true, ModalCallbackFunction::create([self = SafePointer<MixerView>(this), w, beside](int ok) {
            const std::string exe = w->getTextEditorContents("exe").trim().toStdString();
            if (self && ok && !exe.empty()) self->addSource(exe, "app:" + exe, beside);
        }), true);
        return;
    }
    if (c.kind == "source") {
        addSource(c.name, c.device, beside);
    } else if (c.device == "combinator") {
        model_.run(Json{{"cmd", "combinatorAdd"}, {"name", c.name}, {"paths", 2}});
    } else {
        const uint32_t id = model_.nextId();
        if (model_.addNode(c.kind, c.name, c.channels, c.device).empty() && beside) model_.toggleRoute(beside, id);
    }
}

std::string MixerView::addSource(const std::string& name, const std::string& device, uint32_t channel) {
    const uint32_t id = model_.nextId();
    Json edits = Json::array();
    edits.push_back(Json{{"op", "addNode"}, {"id", id}, {"kind", "source"}, {"name", name}, {"channels", 2}, {"device", device}});
    uint32_t to = channel;
    if (!channel) {  // (a strip of its own)
        to = id + 1;
        edits.push_back(Json{{"op", "addNode"}, {"id", to}, {"kind", "channel"}, {"name", name}, {"channels", 2}});
    } else if (const uint32_t was = sourceOf(channel)) {
        edits.push_back(Json{{"op", "disconnect"}, {"from", was}, {"to", channel}});
    }
    edits.push_back(Json{{"op", "connect"}, {"from", id}, {"to", to}});
    const std::string why = model_.run(Json{{"cmd", "apply"}, {"edits", edits}});
    if (why.empty()) model_.select(to);
    return why;
}

std::string MixerView::setSource(uint32_t channel, uint32_t source) {
    const uint32_t was = sourceOf(channel);
    if (was == source) return {};
    Json edits = Json::array();
    if (was) edits.push_back(Json{{"op", "disconnect"}, {"from", was}, {"to", channel}});
    if (source) edits.push_back(Json{{"op", "connect"}, {"from", source}, {"to", channel}});
    return model_.run(Json{{"cmd", "apply"}, {"edits", edits}});
}

// A source with no channel, given one: a fader and sections, on its way to the same mixes.
std::string MixerView::giveChannel(uint32_t source) {
    const auto n = model_.node(source);
    if (!n) return "no such node";
    const uint32_t id = model_.nextId();
    Json edits = Json::array();
    edits.push_back(Json{{"op", "addNode"}, {"id", id}, {"kind", "channel"}, {"name", (*n)["name"]}, {"channels", n->value("channels", 2)}});
    for (uint32_t to : targets(source)) {  // (it goes where it went, through its fader now)
        edits.push_back(Json{{"op", "disconnect"}, {"from", source}, {"to", to}});
        edits.push_back(Json{{"op", "connect"}, {"from", id}, {"to", to}, {"db", model_.send(source, to)}});
    }
    edits.push_back(Json{{"op", "connect"}, {"from", source}, {"to", id}});
    const std::string why = model_.run(Json{{"cmd", "apply"}, {"edits", edits}});
    if (why.empty()) model_.select(id);
    return why;
}

// A strip taken out whole: a channel with its source (unless that's used elsewhere), a mix with
// the output that's part of it. One step.
std::string MixerView::removeStrip(uint32_t node) {
    Json edits = Json::array();
    edits.push_back(Json{{"op", "removeNode"}, {"id", node}});
    if (const auto n = model_.node(node); n && (*n)["kind"] == "channel") {
        const uint32_t source = sourceOf(node);
        bool elsewhere = false;
        for (const Json& e : model_.graph()["edges"]) elsewhere = elsewhere || (e["from"] == source && e["to"] != node);
        if (source && !elsewhere) edits.push_back(Json{{"op", "removeNode"}, {"id", source}});
    }
    if (const auto it = joins_.find(node); it != joins_.end()) edits.push_back(Json{{"op", "removeNode"}, {"id", it->second}});
    return model_.run(Json{{"cmd", "apply"}, {"edits", edits}});
}

void MixerView::showAddMenu(bool mix) {
    PopupMenu menu;
    std::vector<Choice> all = choices(mix ? "output" : "source");
    fill(menu, all, 1);
    menu.addSeparator();
    const auto empty = choices(mix ? "bus" : "channel");
    fill(menu, empty, static_cast<int>(all.size()) + 1);
    all.insert(all.end(), empty.begin(), empty.end());
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(mix ? &addMix_ : &addInput_), [self = SafePointer<MixerView>(this), all](int r) {
        if (self && r > 0) self->take(all[static_cast<size_t>(r - 1)], 0);
    });
}

// An input's From: which source feeds it. A mix's To: what it plays on, or the mixes it goes into.
void MixerView::showEndMenu(uint32_t node) {
    const auto n = model_.node(node);
    if (!n) return;
    const bool channel = (*n)["kind"] == "channel";
    PopupMenu menu, fresh;
    std::vector<uint32_t> ids;
    const uint32_t now = channel ? sourceOf(node) : 0;
    auto list = [&](const char* kind) {
        for (uint32_t id : ofKind(kind)) {
            if (id == node) continue;
            ids.push_back(id);
            menu.addItem(100 + static_cast<int>(ids.size()) - 1, str(*model_.node(id), "name"), true, channel ? id == now : model_.connected(node, id));
        }
    };
    if (channel) {
        menu.addItem(1, TRANS("No source"), true, now == 0);
        list("source");
    } else {
        list("output");
        if (model_.nodes("bus").size() > 1) menu.addSeparator();
        list("bus");
    }
    menu.addSeparator();
    const std::vector<Choice> more = choices(channel ? "source" : "output");
    fill(fresh, more, 1000);
    menu.addSubMenu(channel ? TRANS("+ Source") : TRANS("+ Device"), fresh);
    const uint32_t own = channel ? 0 : ownOutput(node);
    const bool joined = joins_.count(node) > 0;
    if (own) {
        menu.addSeparator();
        menu.addItem(2, TRANS("Separate device strip"), true, !joined);
    }
    menu.showMenuAsync(PopupMenu::Options(), [self = SafePointer<MixerView>(this), node, channel, ids, more, own, joined](int r) {
        if (!self || r <= 0) return;
        if (r == 1) self->setSource(node, 0);
        else if (r == 2) self->setSeparate(own, joined);
        else if (r >= 1000) self->take(more[static_cast<size_t>(r - 1000)], node);
        else if (channel) self->setSource(node, ids[static_cast<size_t>(r - 100)]);
        else self->route(node, ids[static_cast<size_t>(r - 100)]);
    });
}

// A mix's From: everything on the desk that can feed it, ticked when it does.
// A strip's level in a mix, from a list (and the route made, if it wasn't).
void MixerView::showSendMenu(uint32_t from, uint32_t to) {
    static constexpr float kLevels[] = {6.0f, 3.0f, 0.0f, -3.0f, -6.0f, -9.0f, -12.0f, -18.0f, -24.0f, -36.0f, engine::kFaderMin};
    PopupMenu menu;
    const bool on = model_.connected(from, to);
    const float now = model_.send(from, to);
    int item = 1;
    for (const float db : kLevels) menu.addItem(item++, levelText(db), true, on && std::fabs(db - now) < 0.05f);
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(routeButton(from, to)), [self = SafePointer<MixerView>(this), from, to](int r) {
        if (self && r > 0) self->setLevel(from, to, kLevels[r - 1]);
    });
}

std::string MixerView::setLevel(uint32_t from, uint32_t to, float db) {
    if (model_.connected(from, to)) return model_.setSend(from, to, db);
    return model_.run(Json{{"cmd", "apply"}, {"edits", {{{"op", "connect"}, {"from", from}, {"to", to}, {"db", db}}}}});
}

void MixerView::showInputsMenu(uint32_t node) {
    PopupMenu menu;
    std::vector<uint32_t> ids;
    for (auto& s : strips_) {
        if (s->id == node || s->kind == "output") continue;
        ids.push_back(s->id);
        menu.addItem(static_cast<int>(ids.size()), s->name, true, model_.connected(s->id, node));
    }
    menu.showMenuAsync(PopupMenu::Options(), [self = SafePointer<MixerView>(this), node, ids](int r) {
        if (self && r > 0) self->route(ids[static_cast<size_t>(r - 1)], node);
    });
}

std::vector<std::pair<std::string, std::string>> MixerView::appChoices() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const Json& a : model_.controller().handle(Json{{"cmd", "apps"}}).value("apps", Json::array()))
        out.push_back({a.value("name", a.value("exe", "")), a.value("exe", "")});
    return out;
}

// ---- scenes ----

void MixerView::saveScene(const std::string& name) {
    if (!model_.run(Json{{"cmd", "sceneSave"}, {"name", name}}).empty()) return;
    refreshScenes();
    showScene(name);
}

void MixerView::recallScene(const std::string& name) {
    if (model_.run(Json{{"cmd", "sceneRecall"}, {"name", name}, {"glide", tuning::get(Tune::SceneGlide)}}).empty()) showScene(name);
}

void MixerView::deleteScene(const std::string& name) {
    ask(this, TRANS("Delete scene %1?").replace("%1", String::fromUTF8(name.c_str())), TRANS("Delete scene"), [self = SafePointer<MixerView>(this), name] {
        if (!self) return;
        self->model_.run(Json{{"cmd", "sceneDelete"}, {"name", name}});
        self->refreshScenes();
    });
}

void MixerView::showScene(const std::string& name) {
    scene_ = name;
    for (size_t i = 0; i < sceneKeys_.size(); ++i) sceneKeys_[i]->setToggleState(sceneNames_[i] == name, dontSendNotification);
}

void MixerView::showSceneMenu(const std::string& name) {
    PopupMenu m;
    m.addItem(1, TRANS("Recall"));
    m.addItem(2, TRANS("Save"));
    m.addSeparator();
    const double glide = tuning::get(Tune::SceneGlide);
    const std::pair<int, String> glides[] = {{0, TRANS("At once")}, {1, TRANS("Glide 1 s")}, {3, TRANS("Glide 3 s")}, {5, TRANS("Glide 5 s")}};
    for (const auto& [seconds, label] : glides) m.addItem(10 + seconds, label, true, glide == seconds);
    const bool other = std::none_of(std::begin(glides), std::end(glides), [&](const auto& g) { return glide == g.first; });
    m.addItem(20, other ? TRANS("Other...") + "  " + String(glide) + " s" : TRANS("Other..."), true, other);
    m.addSeparator();
    m.addItem(3, TRANS("Delete scene"));
    m.showMenuAsync(PopupMenu::Options(), [self = SafePointer<MixerView>(this), name](int r) {
        if (!self || r <= 0) return;
        if (r == 1) self->recallScene(name);
        else if (r == 2) self->saveScene(name);
        else if (r == 3) self->deleteScene(name);
        else if (r == 20) askText(TRANS("Glide") + " (0 - 60 s)", String(tuning::get(Tune::SceneGlide)), [self](const String& said) {
            tuning::set(Tune::SceneGlide, said.getDoubleValue());
            if (self) AdvancedView::apply(self->model_.controller());
        });
        else {
            tuning::set(Tune::SceneGlide, r - 10);
            AdvancedView::apply(self->model_.controller());
        }
    });
}

void MixerView::refreshScenes() {
    std::vector<std::string> now;
    for (const Json& n : model_.controller().handle(Json{{"cmd", "scenes"}}).value("scenes", Json::array())) now.push_back(n);
    if (now == sceneNames_ && sceneKeys_.size() == now.size()) return;
    sceneNames_ = now;
    sceneKeys_.clear();
    for (const std::string& name : sceneNames_) {
        auto k = std::make_unique<SceneKey>();
        k->setButtonText(String::fromUTF8(name.c_str()));
        k->onClick = [this, name] { recallScene(name); };
        k->onMenu = [this, name] { showSceneMenu(name); };
        k->setToggleState(name == scene_, dontSendNotification);
        addChildComponent(*k);
        sceneKeys_.push_back(std::move(k));
    }
    layOutBar();
}

// ---- the strips ----

std::unique_ptr<MixerView::Strip> MixerView::makeStrip(uint32_t id, const std::string& kind) {
    auto made = std::make_unique<Strip>();
    Strip* s = made.get();
    s->id = id;
    s->kind = kind;
    s->onPick = [this, id] {
        openSections(id);
    };
    s->onPlate = [this, id] { openSections(id); };
    s->onMenu = [this, id] { showStripMenu(id); };
    s->onEndMenu = [this, s] { showStripMenu(s->feed ? s->feed : s->joined ? s->joined : s->id); };
    s->onDrag = [s](int x) { s->setTopLeftPosition(x - s->getWidth() / 2, s->getY()); };
    s->onDrop = [this, s](int x) {
        // (among its kind: past how many of their middles it was let go)
        int to = 0;
        for (auto& other : strips_)
            if (other->kind == s->kind && other.get() != s && x > other->getBounds().getCentreX()) ++to;
        const uint32_t node = s->id;
        layOut();
        moveStrip(node, to);
    };
    s->open.setButtonText(TRANS("Open..."));
    s->open.onClick = [this, s] { openPlayer(s->source() ? s->id : s->feed); };
    s->addChildComponent(s->open);
    s->addAndMakeVisible(s->meter);
    if (s->source()) {
        s->give.setButtonText(TRANS("+ Fader"));
        s->give.onClick = [this, id] { giveChannel(id); };
        s->addAndMakeVisible(s->give);
        return made;
    }
    if (kind == "channel") s->onFrom = [this, id] { showEndMenu(id); };
    else s->onTo = [this, id] { showInputsMenu(id); };
    if (kind == "bus") s->onFrom = [this, id] { showEndMenu(id); };
    s->onRow = [this, s, id](int row, bool square) {
        const size_t i = static_cast<size_t>(row);
        const bool more = row == s->rows - 1 && s->items.size() > static_cast<size_t>(s->rows);
        if (i < s->items.size() && !more) {
            const auto item = s->items[i];
            if (square) model_.setBypassed(item.node, item.slot, item.on);
            else openSections(item.node);
            return;
        }
        openSections(id);
        if (s->items.empty()) showList(true);
    };
    s->onSection = [this, id](const std::string& section) { dropSection(id, section); };
    s->onFiles = [this, id](const StringArray& files) { addPluginFiles(id, files); };

    s->pan.setRange(-1.0, 1.0, 0.01);
    s->pan.setDoubleClickReturnValue(true, 0.0);
    s->pan.setTooltip(TRANS("Pan"));
    s->pan.onValueChange = [this, id, p = &s->pan] { model_.setPan(id, static_cast<float>(p->getValue())); };
    s->fader.setRange(engine::kFaderMin, engine::kFaderMax, 0.1);
    s->fader.setSkewFactorFromMidPoint(-12.0);
    s->fader.setDoubleClickReturnValue(true, 0.0);
    s->fader.setTextValueSuffix(" dB");
    s->fader.onValueChange = [this, s, id] {
        s->showValue();
        model_.setFader(id, static_cast<float>(s->fader.getValue()));
    };
    s->value.setFont(Font(FontOptions(19.0f, Font::bold)));
    s->value.setMinimumHorizontalScale(0.7f);
    s->value.setBorderSize({});
    s->value.setEditable(true, true);
    s->value.onTextChange = [s] {
        s->fader.setValue(s->fader.getValueFromText(s->value.getText()), sendNotificationSync);
        s->showValue();
    };
    s->loudness.setFont(Font(FontOptions(13.0f)));
    s->loudness.setMinimumHorizontalScale(0.7f);
    s->loudness.setJustificationType(Justification::centred);
    s->loudness.setBorderSize({});
    s->loudness.setColour(Label::textColourId, colours::dim);
    s->loudness.setInterceptsMouseClicks(false, false);
    s->mute.setClickingTogglesState(true);
    s->mute.onClick = [this, s, id] {
        model_.setMute(id, s->mute.getToggleState());
        styleMute(*s);
    };
    s->solo.setClickingTogglesState(true);
    s->solo.setColour(TextButton::buttonOnColourId, colours::warn);
    s->solo.setColour(TextButton::textColourOnId, colours::on(colours::warn));
    s->solo.onClick = [this, id, b = &s->solo] { model_.run(Json{{"cmd", "setSolo"}, {"node", id}, {"solo", b->getToggleState()}}); };
    s->rec.setClickingTogglesState(true);
    s->rec.setColour(TextButton::buttonOnColourId, colours::hot);
    s->rec.setColour(TextButton::textColourOnId, colours::on(colours::hot));
    s->rec.onClick = [this, s, id] {
        if (!s->rec.getToggleState()) {
            model_.run(Json{{"cmd", "recordStop"}, {"node", id}});
            return;
        }
        if (!model_.run(Json{{"cmd", "record"}, {"node", id}}).empty())
            s->rec.setToggleState(false, dontSendNotification);
    };
    for (Component* c : std::initializer_list<Component*>{&s->pan, &s->fader, &s->value, &s->loudness, &s->mute, &s->solo, &s->rec}) s->addAndMakeVisible(c);
    return made;
}

// A strip as its node is now (a control isn't moved under a drag).
void MixerView::update(Strip& s, const Json& n) {
    const Colour colour = colours::forNode(n);
    s.name = str(n, "name");
    s.selected = model_.selected() == s.id || (s.joined && model_.selected() == s.joined);
    s.setAlpha(n.value("active", true) ? 1.0f : 0.4f);  // (switched off: dim)
    if (s.colour != colour) {
        s.colour = colour;
        s.fader.setColour(Slider::thumbColourId, colour);
    }
    s.setTooltip(TRANS("Node %1").replace("%1", String(s.id)));

    if (s.mix()) {
        StringArray names;
        for (uint32_t in : feeds(s.id))
            if (const auto from = model_.node(in)) names.add(str(*from, "name"));
        s.inputs = names.isEmpty() ? TRANS("No inputs") : names.joinIntoString(", ");
    }

    // Its end: what feeds an input; what a mix plays on.
    s.feed = s.kind == "channel" ? sourceOf(s.id) : 0;
    s.notice = false;
    s.detail = {};
    std::string player;
    if (s.source() || s.kind == "output") {
        s.title = deviceLabel(n);
        if (s.title.isEmpty()) s.title = s.name;
        player = n.value("device", std::string());
    } else if (const auto end = model_.node(s.kind == "channel" ? s.feed : s.joined)) {
        s.title = str(*end, "name");
        s.detail = deviceLabel(*end);
        if (s.detail == s.title) s.detail = {};
        player = end->value("device", std::string());
        if (s.joined && !untouched(*end)) {  // (its output isn't at its plain setting: said here)
            s.notice = true;
            s.detail = end->value("muted", false) || !end->value("active", true) ? s.title + ": " + TRANS("Off")
                                                                              : s.title + ": " + String(end->value("fader", 0.0), 1) + " dB";
        }
    } else if (s.kind == "channel") {
        s.title = TRANS("No source");
    } else {
        StringArray names;
        for (uint32_t to : targets(s.id))
            if (const auto t = model_.node(to)) names.add(str(*t, "name"));
        s.title = names.isEmpty() ? TRANS("No device") : names.joinIntoString(", ");
    }
    s.open.setVisible(player == "pads" || player == "tape");
    if (s.source()) return;

    if (!s.fader.isMouseButtonDown()) s.fader.setValue(n.value("fader", 0.0), dontSendNotification);
    if (!s.pan.isMouseButtonDown()) s.pan.setValue(n.value("pan", 0.0), dontSendNotification);
    s.pan.setEnabled(n.value("channels", 2) == 2);  // (balance: stereo only)
    s.mute.setToggleState(n.value("muted", false), dontSendNotification);
    s.solo.setToggleState(n.value("solo", false), dontSendNotification);
    s.items.clear();
    for (uint32_t node : {s.id, s.joined}) {
        if (!node) continue;
        uint32_t slot = 0;
        for (const Json& x : model_.stack(node).value("slots", Json::array()))
            s.items.push_back({TRANS(str(x, "name")), !x.value("bypassed", false), node, slot++});
    }
}

void MixerView::rebuild() {
    updateHistory();
    if (palette_) palette_->refresh();
    refreshScenes();
    findJoins();

    // The strips: sources that feed no channel, channels, buses, outputs, each kind in its order.
    std::vector<Json> nodes;
    for (uint32_t id : ofKind("source")) {
        const auto to = targets(id);
        if (std::none_of(to.begin(), to.end(), [&](uint32_t t) { return model_.node(t)->value("kind", "") == "channel"; })) nodes.push_back(*model_.node(id));
    }
    std::set<uint32_t> inside;
    for (const auto& [bus, out] : joins_) inside.insert(out);
    for (const char* kind : {"channel", "bus", "output"})
        for (uint32_t id : ofKind(kind))
            if (!inside.count(id)) nodes.push_back(*model_.node(id));

    std::vector<std::unique_ptr<Strip>> was = std::move(strips_);
    strips_.clear();
    for (const Json& n : nodes) {
        const uint32_t id = n["id"];
        auto it = std::find_if(was.begin(), was.end(), [&](const auto& s) { return s && s->id == id && s->kind == n["kind"].get<std::string>(); });
        std::unique_ptr<Strip> s = it != was.end() ? std::move(*it) : makeStrip(id, n["kind"]);
        const auto join = joins_.find(id);
        s->joined = join != joins_.end() ? join->second : 0;
        update(*s, n);
        if (s->getParentComponent() == nullptr) desk_->addAndMakeVisible(*s);
        strips_.push_back(std::move(s));
    }
    was.clear();
    // Each strip's nodes: an input's on every mix's line; a mix's on the lines that pass it (those of the
    // mixes to its right), and on any other it goes into.
    // Made again only when those have changed.
    std::vector<const Strip*> mixes;
    for (auto& s : strips_)
        if (s->mix()) mixes.push_back(s.get());
    for (auto& s : strips_) {
        std::vector<std::pair<const Strip*, int>> on;
        bool passed = !s->mix();
        for (size_t i = 0; i < mixes.size(); ++i) {
            if (mixes[i] == s.get()) {
                s->own = static_cast<int>(i);
                passed = s->kind == "bus";  // (an output goes nowhere else)
            } else if (passed || model_.connected(s->id, mixes[i]->id)) {
                on.push_back({mixes[i], static_cast<int>(i)});
            }
        }
        const bool same = s->sends.size() == on.size() &&
                          std::equal(on.begin(), on.end(), s->sends.begin(), [](const auto& m, const auto& row) { return m.first->id == row->mix; });
        if (!same) {
            s->sends.clear();
            for (const auto& [m, r] : on) {
                auto row = std::make_unique<SendRow>();
                row->mix = m->id;
                row->onClick = [this, from = s->id, to = m->id] { route(from, to); };
                row->onLevel = [this, from = s->id, to = m->id](float db) { model_.setSend(from, to, db); };
                row->onMenu = [this, from = s->id, to = m->id] { showSendMenu(from, to); };
                s->addAndMakeVisible(*row);
                s->sends.push_back(std::move(row));
            }
        }
        for (size_t i = 0; i < on.size(); ++i) {
            const auto& [m, r] = on[i];
            SendRow& row = *s->sends[i];
            row.row = r;
            row.setName((s->mix() ? String::fromUTF8("\xe2\x86\x92 ") : String()) + m->name);  // (an arrow: among what feeds a mix, where it goes)
            row.colour = m->colour;
            row.setTitle(s->name + String::fromUTF8(" \xe2\x80\xba ") + m->name);
            row.setTooltip(row.getTitle());
            row.setToggleState(model_.connected(s->id, m->id), dontSendNotification);
            row.db = model_.send(s->id, m->id);
            row.repaint();
        }
    }
    applyMode();
    keepSections();
    layOut();
}

void MixerView::readLook() {
    look_.width = settings::get("stripWidth", "auto");
    look_.panel = settings::get("panelHeight", "auto");
    look_.plugins = settings::getInt("show.plugins", 1) != 0;
    look_.pan = settings::getInt("show.pan", 1) != 0;
    look_.solo = settings::getInt("show.solo", 1) != 0;
    look_.record = settings::getInt("show.record", 1) != 0;
    look_.loudness = settings::getInt("show.loudness", 1) != 0;
}

void MixerView::applyLook() {
    readLook();
    applyMode();
    resized();
}

void MixerView::setSimple(bool simple) {
    simple_ = simple;
    settings::set("mode", simple ? "simple" : "pro");
    simpleKey_.setToggleState(simple, dontSendNotification);
    proKey_.setToggleState(!simple, dontSendNotification);
    if (simple) palette_->setVisible(false);
    applyMode();
    keepSections();
    resized();
}

void MixerView::styleMute(Strip& s) {
    if (simple_) {
        // On (not muted) lit; Off dark.
        s.mute.setButtonText(s.mute.getToggleState() ? TRANS("Off") : TRANS("On"));
        s.mute.setColour(TextButton::buttonColourId, colours::good);
        s.mute.setColour(TextButton::buttonOnColourId, colours::raised);
        s.mute.setColour(TextButton::textColourOffId, colours::on(colours::good));
        s.mute.setColour(TextButton::textColourOnId, colours::dim);
    } else {
        s.mute.setButtonText("M");
        s.mute.removeColour(TextButton::buttonColourId);
        s.mute.setColour(TextButton::buttonOnColourId, colours::hot);
        s.mute.removeColour(TextButton::textColourOffId);
        s.mute.setColour(TextButton::textColourOnId, colours::on(colours::hot));
    }
}

void MixerView::applyMode() {
    addInput_.setVisible(!simple_);
    addMix_.setVisible(!simple_);
    for (auto& s : strips_) {
        s->give.setVisible(!simple_ && s->source());
        if (!s->source()) {
            // What the Appearance page leaves out isn't there; but a key that's on stays until it's off.
            s->panOn = !simple_ && look_.pan;
            s->pan.setVisible(s->panOn);
            s->solo.setVisible(!simple_ && s->kind != "output" && (look_.solo || s->solo.getToggleState()));  // (an output is what you hear: not soloed)
            s->rec.setVisible(!simple_ && (look_.record || s->rec.getToggleState()));
            s->loudness.setVisible(!simple_ && look_.loudness);
            if (s->simple != simple_ || s->value.getText().isEmpty()) {
                if (simple_) {
                    // The volume as the fader's place along its travel.
                    s->fader.textFromValueFunction = [f = &s->fader](double v) { return String(roundToInt(f->valueToProportionOfLength(v) * 100.0)) + "%"; };
                    s->fader.valueFromTextFunction = [f = &s->fader](const String& text) {
                        return f->proportionOfLengthToValue(jlimit(0.0, 1.0, text.retainCharacters("0123456789.").getDoubleValue() / 100.0));
                    };
                    s->fader.setTextValueSuffix({});  // (JUCE adds it after the text function too)
                } else {
                    s->fader.textFromValueFunction = nullptr;
                    s->fader.valueFromTextFunction = nullptr;
                    s->fader.setTextValueSuffix(" dB");
                }
            }
            if (!s->value.isBeingEdited()) s->showValue();
            styleMute(*s);
        }
        s->simple = simple_;
    }
    updateMeters();
}

// Everything under the bar: the strips as wide and tall as the window gives them, and in Pro one
// strip's plugins along the bottom, always there: nothing moves when another strip's are shown. The
// strips list their own plugins too, as many as there's room for (none in a
// short window), however many there are: adding one moves nothing.
void MixerView::layOut() {
    const int half = std::max(180, area_.getHeight() / 2);
    const int dock = simple_ ? 0 : look_.panel == "small" ? 180 : look_.panel == "medium" ? std::min(half, 250) : look_.panel == "large" ? std::min(half, 340)
                                 : jlimit(180, 290, area_.getHeight() * 30 / 100);
    viewport_.setBounds(area_.withTrimmedBottom(dock));
    if (drawer_) drawer_->setBounds(area_.withTop(area_.getBottom() - dock));

    int ins = 0, mixes = 0, spaces = 0;
    for (auto& s : strips_) {
        ++(s->mix() ? mixes : ins);
        if (const auto n = model_.node(s->id); n && n->value("spacer", false)) ++spaces;
    }
    const int count = std::max(1, ins + mixes), viewW = viewport_.getWidth();
    const int gaps = 2 * kPad + kGroupGap + spaces * kSpacer;
    const int width = look_.width == "narrow" ? kMinStrip : look_.width == "medium" ? 180 : look_.width == "wide" ? kMaxStrip
                      : jlimit(kMinStrip, kMaxStrip, (viewW - gaps) / count - kStripGap);
    const int across = gaps + count * (width + kStripGap);

    const int room = viewport_.getHeight() - kHeading - 12 - (across > viewW ? viewport_.getScrollBarThickness() : 0);
    const int fixed = stripFixed(!simple_ && look_.pan);
    int send = 36;
    for (const int h : {36, 33, 30, 27}) {
        send = h;
        if (fixed + toHeight(mixes, h) + 130 <= room) break;
    }
    const int to = toHeight(mixes, send);
    const int rows = simple_ || !look_.plugins ? 0 : jlimit(0, 5, (room - fixed - to - 130 - listHeight(1) + kRow) / kRow);
    const int height = std::max(room, fixed + listHeight(rows) + to + (simple_ ? 110 : 76));

    // A group's heading, with its add button after it: how far it reaches.
    auto heading = [&](Rectangle<int>& head, TextButton& add, const String& text, int x) {
        head = {x, 12, GlyphArrangement::getStringWidthInt(Desk::font(), text) + 4, 30};
        add.setBounds(head.getRight() + 10, 12, add.getBestWidthForHeight(30) + 4, 30);
        return simple_ ? head.getRight() : add.getRight();
    };
    int x = kPad;
    const int least = heading(inputsHead_, addInput_, TRANS("Inputs"), x);
    bool started = false;
    int reach = 0;
    auto startMixes = [&] {
        started = true;
        x = std::max(ins ? x - kStripGap : 0, least) + kGroupGap;
        reach = heading(mixesHead_, addMix_, TRANS("Mixes"), x);
    };
    for (auto& s : strips_) {
        if (s->mix() && !started) startMixes();
        s->rows = rows;
        s->mixes = mixes;
        s->sendRow = send;
        const Rectangle<int> at(x, kHeading, width, height);
        const bool sized = s->getWidth() != at.getWidth() || s->getHeight() != at.getHeight();
        s->setBounds(at);
        if (!sized) s->resized();  // (its rows may have changed all the same)
        s->repaint();
        x += width + kStripGap;
        if (const auto n = model_.node(s->id); n && n->value("spacer", false)) x += kSpacer;
    }
    if (!started) startMixes();
    desk_->setSize(std::max(std::max(x, reach) + kPad - kStripGap, viewport_.getMaximumVisibleWidth()),
                   std::max(kHeading + height + 12, viewport_.getMaximumVisibleHeight()));
    lines_->setBounds(desk_->getLocalBounds());
    lines_->toFront(false);
    desk_->repaint();
}

Component* MixerView::view(uint32_t node) const {
    if (Strip* s = strip(node)) return s;
    for (auto& s : strips_)
        if (node && (s->joined == node || s->feed == node)) return s.get();
    return nullptr;
}

MixerView::Strip* MixerView::strip(uint32_t node) const {
    for (auto& s : strips_)
        if (s->id == node) return s.get();
    return nullptr;
}

Rectangle<int> MixerView::nodeBounds(uint32_t node) const {
    auto* s = static_cast<Strip*>(view(node));
    if (!s) return {};
    return getLocalArea(s, s->feed == node ? s->from : s->getLocalBounds());  // (a channel's source: its From)
}

Button* MixerView::playerButton(uint32_t node) {
    auto* s = static_cast<Strip*>(view(node));
    return s && s->open.isVisible() ? &s->open : nullptr;
}

// ---- a strip's sections, along the bottom ----

void MixerView::openSections(uint32_t node) {
    model_.select(node);
    if (simple_ || !setSections(node)) return;
    layOut();
    if (auto* v = view(node))  // (its strip whole in view)
        if (v->getRight() > viewport_.getViewPositionX() + viewport_.getViewWidth() || v->getX() < viewport_.getViewPositionX())
            viewport_.setViewPosition(std::max(0, v->getX() - kPad), viewport_.getViewPositionY());
}

// The panel on this strip. False: it has none (a source), or it's on it already.
bool MixerView::setSections(uint32_t node) {
    const auto n = model_.node(node);
    if (!n || (*n)["kind"] == "source" || (drawer_ && drawerNode_ == node)) return false;
    drawer_ = std::make_unique<StackView>(model_, node);
    drawer_->onAdd = [this] { showList(!listShown()); };
    drawerNode_ = node;
    addAndMakeVisible(*drawer_);
    if (map_) map_->toFront(false);
    return true;
}

// In Pro the panel is always on some strip: the one it was on; that gone, the one selected, or the
// first. None in Simple.
void MixerView::keepSections() {
    if (!simple_ && drawer_ && model_.node(drawerNode_)) return;
    drawer_.reset();
    drawerNode_ = 0;
    if (simple_ || setSections(model_.selected())) return;
    for (auto& s : strips_)
        if (setSections(s->id)) return;
}

void MixerView::showList(bool on) {
    if (on == palette_->isVisible() || (on && simple_)) return;
    palette_->setVisible(on);
    resized();
}

bool MixerView::listShown() const { return palette_->isVisible(); }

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
        themeTitleBar(*this);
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
        content->setSize(640, 560);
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

// ---- the bar ----

void MixerView::layOutBar() {
    auto bar = Rectangle<int>(0, 0, getWidth(), kBar).reduced(kPad, 9);
    // Buttons as wide as their words (they're longer in some languages).
    auto fit = [&](TextButton& t, int least) { return std::max(least, t.getBestWidthForHeight(bar.getHeight()) + 4); };
    auto modes = bar.removeFromLeft(fit(simpleKey_, 70) + fit(proKey_, 54) + 6);
    modeWell_ = modes;
    modes = modes.reduced(3);
    proKey_.setBounds(modes.removeFromRight(fit(proKey_, 54)));
    simpleKey_.setBounds(modes);
    bar.removeFromLeft(18);
    for (IconKey* k : {&undo_, &redo_}) {
        k->setBounds(bar.removeFromLeft(38));
        bar.removeFromLeft(6);
    }
    tools_.setBounds(bar.removeFromRight(38));
    bar.removeFromRight(6);
    find_.setBounds(bar.removeFromRight(38));
    bar.removeFromRight(16);
    if (mic_.isVisible()) {
        mic_.setBounds(bar.removeFromRight(mic_.widthNeeded()));
        bar.removeFromRight(16);
    }
    bar.removeFromLeft(12);
    // The scenes that fit, a key each; the rest behind the arrow.
    const int label = GlyphArrangement::getStringWidthInt(sceneLabel_.getFont(), sceneLabel_.getText()) + 14;
    sceneLabel_.setVisible(bar.getWidth() > label + 300);
    if (sceneLabel_.isVisible()) sceneLabel_.setBounds(bar.removeFromLeft(label));
    const Font font(FontOptions(15.0f, Font::bold));
    scenesShown_ = 0;
    bool full = false;
    for (size_t i = 0; i < sceneKeys_.size(); ++i) {
        const int w = jlimit(56, 150, GlyphArrangement::getStringWidthInt(font, sceneKeys_[i]->getButtonText()) + 30);
        const int after = 40 + (i + 1 < sceneKeys_.size() ? 40 : 0);  // (the arrow's and the save key's room)
        full = full || w + after > bar.getWidth();
        sceneKeys_[i]->setVisible(!full);
        if (full) continue;
        sceneKeys_[i]->setBounds(bar.removeFromLeft(w));
        bar.removeFromLeft(6);
        ++scenesShown_;
    }
    moreScenes_.setVisible(full);
    if (full) moreScenes_.setBounds(bar.removeFromLeft(38));
    saveScene_.setBounds(bar.removeFromLeft(38));
}

void MixerView::resized() {
    layOutBar();
    area_ = getLocalBounds().withTrimmedTop(kBar);
    if (palette_->isVisible()) palette_->setBounds(area_.removeFromRight(kListWidth));
    layOut();
    if (map_) map_->setBounds(viewport_.getBounds());
}

void MixerView::paint(Graphics& g) {
    g.fillAll(colours::background);
    g.setColour(colours::panel);
    g.fillRect(getLocalBounds().removeFromTop(kBar));
    g.setColour(colours::background);
    g.fillRoundedRectangle(modeWell_.toFloat(), 5.0f);
}

// Whether a mic can be heard now; a press mutes them all, or unmutes them.
void MixerView::showMic() {
    const bool any = !model_.micChannels().empty(), live = any && Light::now(model_).live;
    const String text = live ? TRANS("Mic live") : TRANS("Mic off");
    if (any == mic_.isVisible() && live == mic_.getToggleState() && text == mic_.getButtonText()) return;
    mic_.setVisible(any);
    mic_.setToggleState(live, dontSendNotification);
    mic_.setButtonText(text);
    layOutBar();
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

void MixerView::changeListenerCallback(ChangeBroadcaster*) {
    std::erase_if(players_, [this](const auto& p) { return !model_.node(p.first); });  // (its source gone: its window too)
    rebuild();
}

void MixerView::timerCallback() {
    // A scene gliding moves faders the model hasn't seen: read them again while it does.
    if (model_.controller().handle(Json{{"cmd", "scenes"}}).value("gliding", false)) model_.sync();
    pollScans();
    if (getPeer() != nullptr && !isShowing()) return;  // (minimised or in the tray: no meters to draw)
    updateMeters();
}

void MixerView::updateMeters() {
    showMic();
    const Json meters = model_.meters();
    for (auto& s : strips_) {
        const std::string key = std::to_string(s->id);
        // Two sides for a stereo strip (after its pan), one for mono.
        const Json m = meters.contains(key) ? meters[key] : Json::object();
        const auto n = model_.node(s->id);
        if (n && n->value("channels", 2) >= 2 && m.contains("left")) s->meter.setLevels(m.value("left", 0.0f), m.value("right", 0.0f));
        else s->meter.setLevel(m.value("level", 0.0f));
        // An output's loudness: short-term on the strip; momentary and integrated in its tooltip.
        const std::string out = s->joined ? std::to_string(s->joined) : key;
        if (s->source() || !meters.contains(out) || !meters[out].contains("loudness")) {
            if (s->loudness.getText().isNotEmpty()) {  // (its output is a strip of its own again)
                s->loudness.setText({}, dontSendNotification);
                s->resized();
            }
            continue;
        }
        const Json& l = meters[out]["loudness"];
        auto text = [](float lufs) { return lufs <= -119.0f ? String("-inf") : String(lufs, 1); };
        const float s3 = l.value("shortTerm", -120.0f);
        const bool first = s->loudness.getText().isEmpty();
        s->loudness.setText(text(s3) + " LUFS", dontSendNotification);
        s->loudness.setColour(Label::textColourId, s3 > -9.0f ? colours::hot : s3 > -14.0f ? colours::warn : colours::dim);
        s->setTooltip(TRANS("Node %1").replace("%1", String(s->id)) + "   " + TRANS("Loudness") + ": M " + text(l.value("momentary", -120.0f)) + "  S " + text(s3) +
                      "  I " + text(l.value("integrated", -120.0f)) + " LUFS");
        if (first) s->resized();
    }
}

// (for a node with a strip of its own; a source's has none of these)
Slider* MixerView::fader(uint32_t node) {
    Strip* s = strip(node);
    return s && !s->source() ? &s->fader : nullptr;
}
Slider* MixerView::pan(uint32_t node) {
    Strip* s = strip(node);
    return s && !s->source() ? &s->pan : nullptr;
}
Label* MixerView::loudness(uint32_t node) {
    Strip* s = strip(node);
    return s && !s->source() ? &s->loudness : nullptr;
}
Button* MixerView::mute(uint32_t node) {
    Strip* s = strip(node);
    return s && !s->source() ? &s->mute : nullptr;
}
Button* MixerView::solo(uint32_t node) {
    Strip* s = strip(node);
    return s && !s->source() ? &s->solo : nullptr;
}
StripMeter* MixerView::meter(uint32_t node) {
    Strip* s = strip(node);
    return s ? &s->meter : nullptr;
}
String MixerView::inputsText(uint32_t node) const {
    const Strip* s = strip(node);
    return s ? s->inputs : String();
}
String MixerView::endText(uint32_t node) const {
    const Strip* s = strip(node);
    return s ? s->title + (s->detail.isEmpty() ? String() : "\n" + s->detail) : String();
}
int MixerView::sectionRows(uint32_t node) const {
    const Strip* s = strip(node);
    return s ? static_cast<int>(s->items.size()) : 0;
}

// ---------------------------------------------------------------- StackView (a strip's sections)

namespace {
// What a section does, drawn: a filter's response, a compressor's or gate's in and out; for any
// other section, its level over the last few seconds. Its level now at the right.
struct Graph : Component {
    std::string id;
    Colour colour;
    std::map<uint32_t, float> values;
    float level = 0.0f;
    std::vector<float> past;  // (levels, newest last)
    static constexpr size_t kPast = 60;

    static bool among(const std::string& id, std::initializer_list<const char*> list) {
        return std::any_of(list.begin(), list.end(), [&](const char* x) { return id == x; });
    }
    bool response() const { return among(id, {"dev.faider.eq", "dev.faider.filters", "dev.faider.headphone", "dev.faider.deesser"}); }
    bool transfer() const { return among(id, {"dev.faider.gate", "dev.faider.compressor", "dev.faider.buscomp", "dev.faider.limiter"}); }
    float at(uint32_t p) const {
        const auto it = values.find(p);
        return it != values.end() ? it->second : 0.0f;
    }

    static float soft(float over, float knee, float slope) {
        if (over >= knee * 0.5f) return slope * over;
        if (over > -knee * 0.5f) return slope * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
        return 0.0f;
    }
    // Out for in, both dB.
    float through(float in) const {
        auto squeezed = [&](float threshold, float knee, float slope, float makeup, float mix, float range = 60.0f) {
            const float g = 1.0f - mix + mix * dsp::dbToGain(std::max(-range, soft(in - threshold, knee, slope)) + makeup);
            return in + dsp::gainToDb(g);
        };
        if (id == "dev.faider.gate") {  // threshold, range; 6: expander
            if (in >= at(0)) return in;
            const float range = at(1) <= -80.0f ? -200.0f : at(1);
            return in + (at(6) >= 0.5f ? std::max(range, in - at(0)) : range);
        }
        if (id == "dev.faider.compressor") {  // threshold, ratio, makeup; 5: knee, 6: mix, 7: automatic make-up
            const float slope = at(1) >= 20.0f ? -1.0f : 1.0f / std::max(1.0f, at(1)) - 1.0f;
            return squeezed(at(0), at(5), slope, at(7) >= 0.5f ? std::min(24.0f, -slope * std::max(0.0f, -18.0f - at(0))) : at(2), at(6) * 0.01f, at(14));
        }
        if (id == "dev.faider.buscomp") {  // threshold, ratio (2, 4, 10); 4: makeup, 5: mix
            static const float ratios[] = {2.0f, 4.0f, 10.0f};
            return squeezed(at(0), 6.0f, 1.0f / ratios[jlimit(0, 2, roundToInt(at(1)))] - 1.0f, at(4), at(5) * 0.01f);
        }
        return std::min(in + at(3), at(0));  // the limiter's input and ceiling
    }
    // Gain at each frequency, dB: the filters as the section designs them.
    std::vector<float> gains(const std::vector<double>& hz) const {
        namespace design = dsp::design;
        constexpr double rate = 48000.0;
        using Complex = std::complex<double>;
        auto of = [](const dsp::BiquadCoefficients& c, double f) {
            const Complex z = std::polar(1.0, -2.0 * dsp::kPi * f / rate);
            return (c.b0 + c.b1 * z + c.b2 * z * z) / (1.0 + c.a1 * z + c.a2 * z * z);
        };
        std::vector<dsp::BiquadCoefficients> chain;
        double flat = 0.0;  // dB
        const bool deesser = id == "dev.faider.deesser";
        if (id == "dev.faider.eq") {
            flat = at(15);
            const bool classic = at(12) >= 0.5f;
            const double shelf = classic ? 1.1 : 0.7, mid = at(3);
            chain.push_back(at(2) >= 0.5f ? design::peak(rate, at(1), at(13), at(0)) : design::lowShelf(rate, at(1), shelf, at(0)));
            chain.push_back(design::peak(rate, at(4), !classic ? at(5) : mid >= 0.0 ? 0.7 + 0.13 * mid : 0.7 - 0.04 * mid, mid));
            chain.push_back(design::peak(rate, at(7), at(8), at(6)));
            chain.push_back(at(11) >= 0.5f ? design::peak(rate, at(10), at(14), at(9)) : design::highShelf(rate, at(10), shelf, at(9)));
        } else if (id == "dev.faider.filters") {
            if (at(0) >= 0.5f) {
                const bool classic = at(3) >= 0.5f, steep = at(2) >= 0.5f;
                chain.push_back(design::highPass(rate, at(1), classic ? 1.0 : steep ? 0.5412 : 0.7071));
                if (classic) chain.push_back(design::highPass1(rate, at(1)));
                else if (steep) chain.push_back(design::highPass(rate, at(1), 1.3066));
            }
            if (at(4) >= 0.5f) {
                const bool steep = at(6) >= 0.5f;
                const double top = std::min<double>(at(5), rate * 0.45);
                chain.push_back(design::lowPass(rate, top, steep ? 0.5412 : 0.7071));
                if (steep) chain.push_back(design::lowPass(rate, top, 1.3066));
            }
        } else if (id == "dev.faider.headphone") {
            flat = at(0);
            for (uint32_t b = 0; b < 10; ++b) {
                const uint32_t first = 1 + 4 * b;
                const int type = roundToInt(at(first));
                const double f = at(first + 1), gain = at(first + 2), q = at(first + 3);
                if (type == 1) chain.push_back(design::peak(rate, f, q, gain));
                else if (type == 2) chain.push_back(design::lowShelf(rate, f, q, gain));
                else if (type == 3) chain.push_back(design::highShelf(rate, f, q, gain));
            }
        }
        std::vector<float> out;
        for (const double f : hz) {
            Complex h = 1.0;
            for (const auto& c : chain) h *= of(c, f);
            if (deesser) {  // the highs down by its reduction now
                const double split = std::min<double>(at(1), rate * 0.45) * 0.7;
                const Complex low = of(design::lowPass(rate, split, 0.7071), f), high = of(design::highPass(rate, split, 0.7071), f);
                h = low * low + high * high * static_cast<double>(dsp::dbToGain(at(2)));
            }
            out.push_back(static_cast<float>(20.0 * std::log10(std::max(1.0e-6, std::abs(h))) + flat));
        }
        return out;
    }

    void take(const std::map<uint32_t, float>& now, float levelNow) {
        const bool moved = now != values || std::fabs(levelNow - level) > 1.0e-4f;
        values = now;
        level = levelNow;
        if (!response() && !transfer()) {
            past.push_back(level);
            if (past.size() > kPast) past.erase(past.begin());
            repaint();
        } else if (moved) {
            repaint();
        }
    }
    void paint(Graphics& g) override {
        g.fillAll(colours::background);
        auto b = getLocalBounds().toFloat();
        auto side = b.removeFromRight(6.0f).reduced(1.0f, 0.0f);
        g.setColour(colours::line.withAlpha(0.5f));
        for (int i = 1; i < 4; ++i) g.fillRect(b.getX() + b.getWidth() * static_cast<float>(i) * 0.25f, b.getY(), 1.0f, b.getHeight());
        g.fillRect(b.getX(), b.getCentreY(), b.getWidth(), 1.0f);

        std::vector<float> ys;  // 0 (the bottom) .. 1
        if (response()) {
            std::vector<double> hz;
            for (int i = 0; i <= 80; ++i) hz.push_back(20.0 * std::pow(1000.0, i / 80.0));
            for (const float db : gains(hz)) ys.push_back((db + 18.0f) / 36.0f);
        } else if (transfer()) {
            for (int i = 0; i <= 80; ++i) ys.push_back((through(-60.0f + 0.75f * static_cast<float>(i)) + 60.0f) / 60.0f);
        } else {
            ys.assign(kPast - past.size(), 0.0f);
            for (const float l : past) ys.push_back(StripMeter::position(dsp::gainToDb(l)));
        }
        Path curve;
        for (size_t i = 0; i < ys.size(); ++i) {
            const Point<float> at(b.getX() + b.getWidth() * static_cast<float>(i) / static_cast<float>(ys.size() - 1),
                                  b.getBottom() - 1.0f - jlimit(0.0f, 1.0f, ys[i]) * (b.getHeight() - 2.0f));
            if (i == 0) curve.startNewSubPath(at);
            else curve.lineTo(at);
        }
        Path under = curve;
        under.lineTo(b.getBottomRight());
        under.lineTo(b.getBottomLeft());
        under.closeSubPath();
        g.setColour(colour.withAlpha(0.22f));
        g.fillPath(under);
        g.setColour(colour);
        g.strokePath(curve, PathStrokeType(2.0f));
        // The level after it.
        const float db = dsp::gainToDb(level);
        g.setColour(db > -6.0f ? colours::hot : db > -18.0f ? colours::warn : colours::good);
        g.fillRect(side.withTop(side.getBottom() - side.getHeight() * StripMeter::position(db)));
    }
};

constexpr int kCard = 236, kControl = 28, kCardHead = 34, kGraph = 84;

// The controls a section shows first, when that isn't its own order.
std::vector<uint32_t> firstControls(const std::string& id) {
    if (id == "dev.faider.eq") return {0, 3, 6, 9};  // (each band's gain)
    return {};
}
}  // namespace

// A section: its name, a switch, its graph, and its controls; those that don't fit under the graph
// open to the right.
struct StackView::Slot : Component {
    uint32_t index = 0;
    uint64_t tag = 0;
    Label title;
    Switch in;
    IconKey menu{IconKey::More}, more{IconKey::Right};
    TextButton window;
    bool hasWindow = false;  // (a plugin with its own editor)
    bool open = false;
    Graph graph;
    struct Control {
        uint32_t param = 0;
        bool readOnly = false;
        float min = 0.0f, max = 1.0f;
        std::unique_ptr<Label> label;
        std::unique_ptr<Slider> slider;
        std::unique_ptr<Switch> toggle;
        std::unique_ptr<ComboBox> choice;
        std::unique_ptr<Label> reading;
        Component* view() const {
            return slider ? static_cast<Component*>(slider.get()) : toggle ? static_cast<Component*>(toggle.get())
                   : choice ? static_cast<Component*>(choice.get()) : static_cast<Component*>(reading.get());
        }
    };
    std::vector<Control> controls;  // in the order shown

    static int under(int height) { return std::max(1, (height - 20 - kCardHead - kGraph - 6) / kControl); }
    static int column(int height) { return std::max(1, (height - 20 - kCardHead) / kControl); }
    bool spills(int height) const { return static_cast<int>(controls.size()) > under(height); }
    int widthNeeded(int height) const {
        if (!open || !spills(height)) return kCard;
        const int rest = static_cast<int>(controls.size()) - under(height);
        return kCard + (kCard - 12) * ((rest + column(height) - 1) / column(height));
    }
    void paint(Graphics& g) override {
        g.fillAll(colours::panel.interpolatedWith(colours::raised, 0.35f));
    }
    void resized() override {
        auto b = getLocalBounds().reduced(12, 10);
        auto head = b.removeFromTop(kCardHead).withWidth(kCard - 24).withTrimmedBottom(8);
        const int height = getHeight();
        menu.setBounds(head.removeFromRight(22));
        head.removeFromRight(2);
        in.setBounds(head.removeFromRight(40));
        head.removeFromRight(6);
        if (hasWindow) window.setBounds(head.removeFromRight(64));
        title.setBounds(head);
        auto first = b.removeFromLeft(kCard - 24);
        graph.setBounds(first.removeFromTop(kGraph));
        first.removeFromTop(6);
        const bool spill = spills(height);
        more.setVisible(spill);
        if (spill) more.setBounds(getLocalBounds().removeFromTop(kCardHead + 10 + kGraph + 6 + under(height) * kControl).withLeft(kCard - 13).withWidth(13).withTrimmedTop(kCardHead + 10 + kGraph + 6));
        const int fits = under(height);
        for (size_t i = 0; i < controls.size(); ++i) {
            const int n = static_cast<int>(i);
            const bool shown = n < fits || open;
            Control& c = controls[i];
            c.label->setVisible(shown);
            c.view()->setVisible(shown);
            if (!shown) continue;
            Rectangle<int> row;
            if (n < fits) {
                row = first.withHeight(kControl).translated(0, n * kControl);
            } else {
                const int rest = n - fits, rows = column(height);
                row = Rectangle<int>(kCard + (rest / rows) * (kCard - 12), 10 + kCardHead + (rest % rows) * kControl, kCard - 24, kControl);
            }
            if (spill && n < fits && !c.slider) row.removeFromRight(8);  // (clear of the arrow)
            c.label->setBounds(row.removeFromLeft(82));
            if (c.toggle) c.toggle->setBounds(row.removeFromRight(40));
            else if (c.choice) c.choice->setBounds(row.reduced(0, 2));
            else c.view()->setBounds(row);
        }
    }
};

StackView::StackView(Model& model, uint32_t node) : model_(model), node_(node) {
    model_.addChangeListener(this);
    title_.setFont(Font(FontOptions(21.0f, Font::bold)));
    title_.setMinimumHorizontalScale(0.6f);
    title_.setBorderSize({});
    preset_.setTextWhenNothingSelected(TRANS("Preset..."));
    preset_.onChange = [this] {
        const int item = preset_.getSelectedId();
        preset_.setSelectedId(0, dontSendNotification);
        if (item > 0) choosePreset(this, model_, node_, -1, {}, item);
    };
    key_.setTextWhenNothingSelected(TRANS("No key"));
    key_.onChange = [this] {
        const int i = key_.getSelectedItemIndex();
        if (i < 0) return;
        if (i == 0) model_.clearKey(node_);
        else model_.setKey(keyIds_[static_cast<size_t>(i - 1)], node_);
    };
    add_.setButtonText(TRANS("Add plugin..."));
    add_.setTooltip(TRANS("Add plugin..."));
    add_.dashed = true;
    add_.onClick = [this] {
        if (onAdd) onAdd();
    };
    for (Component* c : std::initializer_list<Component*>{&title_, &preset_, &key_}) addAndMakeVisible(c);
    content_.addAndMakeVisible(add_);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(false, true, false, true);
    addAndMakeVisible(viewport_);
    rebuild();
    startTimerHz(15);
}

StackView::~StackView() { model_.removeChangeListener(this); }

void StackView::rebuild() {
    const auto n = model_.node(node_);
    if (!n) return;
    const Json slots = model_.stack(node_).value("slots", Json::array());

    std::string shape;
    for (const Json& s : slots) shape += s.value("modifier", std::string()) + (s.value("bypassed", false) ? "-" : "+");
    shape += "/" + n->value("name", std::string()) + "/" + n->value("colour", std::string()) + "/";
    for (const Json& other : model_.graph()["nodes"]) shape += other["id"].dump() + other["name"].dump();
    for (const Json& e : model_.graph().value("edges", Json::array()))
        if (e.value("key", false)) shape += e.dump();
    shape += (model_.openWindow ? "w" : "");
    for (const auto& p : model_.presets()) shape += "/" + p;
    if (shape == shape_) return;
    shape_ = shape;
    colour_ = colours::forNode(*n);
    title_.setText(str(*n, "name"), dontSendNotification);

    preset_.clear(dontSendNotification);
    presetMenu(*preset_.getRootMenu(), model_, {}, 0);
    key_.clear(dontSendNotification);
    keyIds_.clear();
    key_.addItem(TRANS("No key"), 1);
    for (const Json& other : model_.graph()["nodes"])
        if (other["id"] != node_ && other["kind"] != "output") {
            key_.addItem(TRANS("Key:") + " " + str(other, "name"), static_cast<int>(keyIds_.size()) + 2);
            keyIds_.push_back(other["id"]);
        }
    const auto key = model_.keyOf(node_);
    const auto at = key ? std::find(keyIds_.begin(), keyIds_.end(), *key) : keyIds_.end();
    if (key && at == keyIds_.end()) {  // (an output's sound: chosen from the strip's menu)
        const auto from = model_.node(*key);
        key_.addItem(TRANS("Key:") + " " + (from ? str(*from, "name") : String()), static_cast<int>(keyIds_.size()) + 2);
        keyIds_.push_back(*key);
        key_.setSelectedItemIndex(static_cast<int>(keyIds_.size()), dontSendNotification);
    } else {
        key_.setSelectedItemIndex(key ? static_cast<int>(at - keyIds_.begin()) + 1 : 0, dontSendNotification);
    }

    slots_.clear();
    for (size_t i = 0; i < slots.size(); ++i) slots_.push_back(makeSlot(slots[i], static_cast<uint32_t>(i)));
    for (auto& s : slots_) content_.addAndMakeVisible(*s);
    resized();
    repaint();
}

std::unique_ptr<StackView::Slot> StackView::makeSlot(const Json& s, uint32_t index) {
    auto slot = std::make_unique<Slot>();
    slot->index = index;
    slot->tag = s.value("tag", uint64_t{0});
    slot->open = open_.count(slot->tag) > 0;
    slot->title.setText(TRANS(str(s, "name")), dontSendNotification);
    slot->title.setFont(Font(FontOptions(16.0f, Font::bold)));
    slot->title.setMinimumHorizontalScale(0.65f);
    slot->title.setBorderSize({});
    slot->graph.id = s.value("modifier", std::string());
    slot->graph.colour = s.value("bypassed", false) ? colours::dim : colour_;
    slot->in.setToggleState(!s.value("bypassed", false), dontSendNotification);
    slot->in.onClick = [this, index, b = &slot->in] { model_.setBypassed(node_, index, !b->getToggleState()); };
    slot->menu.onClick = [this, index] { showSlotMenu(index); };
    slot->more.setToggleState(false, dontSendNotification);
    slot->more.kind(slot->open ? IconKey::Left : IconKey::Right);
    slot->more.filled = true;
    slot->more.onClick = [this, raw = slot.get()] {
        raw->open = !raw->open;
        if (raw->open) open_.insert(raw->tag);
        else open_.erase(raw->tag);
        raw->more.kind(raw->open ? IconKey::Left : IconKey::Right);
        resized();
    };
    slot->hasWindow = s.value("editor", false) && model_.openWindow != nullptr;
    if (slot->hasWindow) {
        slot->window.setButtonText(TRANS("Window"));
        slot->window.onClick = [this, index] {
            if (model_.openWindow) model_.openWindow(node_, index);
        };
        slot->addAndMakeVisible(slot->window);
    }
    for (Component* c : std::initializer_list<Component*>{&slot->title, &slot->in, &slot->menu, &slot->graph}) slot->addAndMakeVisible(c);
    slot->addChildComponent(slot->more);

    std::map<uint32_t, float> values;
    for (const Json& p : s["params"]) {
        Slot::Control c;
        c.param = p["id"];
        c.readOnly = p.value("readOnly", false);
        c.min = p["min"];
        c.max = p["max"];
        const float value = p["value"].get<float>();
        values[c.param] = value;
        const String unit = str(p, "unit");
        const bool stepped = p.value("stepped", false);
        c.label = std::make_unique<Label>();
        c.label->setText(TRANS(str(p, "name")), dontSendNotification);
        c.label->setFont(Font(FontOptions(14.0f)));
        c.label->setMinimumHorizontalScale(0.6f);
        c.label->setBorderSize({});
        c.label->setColour(Label::textColourId, colours::dim);
        const uint32_t param = c.param;
        if (c.readOnly) {
            c.reading = std::make_unique<Label>();
            c.reading->setJustificationType(Justification::centredRight);
            c.reading->setFont(Font(FontOptions(14.0f)));
            c.reading->setBorderSize({});
            c.reading->setText(p.contains("text") ? TRANS(str(p, "text")) : String(value, 1) + " " + unit, dontSendNotification);
        } else if (p.contains("choices")) {
            c.choice = std::make_unique<ComboBox>();
            int item = 1;
            for (const Json& label : p["choices"]) c.choice->addItem(TRANS(String::fromUTF8(label.get<std::string>().c_str())), item++);
            c.choice->setSelectedItemIndex(static_cast<int>(std::lround(value - c.min)), dontSendNotification);
            c.choice->onChange = [this, index, param, min = c.min, box = c.choice.get()] {
                model_.setParam(node_, index, param, min + static_cast<float>(box->getSelectedItemIndex()));
            };
        } else if (p.value("switch", false)) {
            c.toggle = std::make_unique<Switch>();
            c.toggle->setToggleState(value >= 0.5f, dontSendNotification);
            c.toggle->onClick = [this, index, param, t = c.toggle.get()] { model_.setParam(node_, index, param, t->getToggleState() ? 1.0f : 0.0f); };
        } else {
            c.slider = std::make_unique<Slider>(Slider::LinearHorizontal, Slider::TextBoxRight);
            c.slider->setRange(c.min, c.max, stepped ? 1.0 : 0.0);
            if (unit == "Hz" && c.min > 0.0f) c.slider->setSkewFactorFromMidPoint(std::sqrt(static_cast<double>(c.min) * c.max));
            c.slider->setValue(value, dontSendNotification);
            c.slider->setDoubleClickReturnValue(true, p["default"].get<float>());
            if (unit.isNotEmpty()) c.slider->setTextValueSuffix((unit.startsWithChar(':') ? "" : " ") + unit);
            c.slider->setNumDecimalPlacesToDisplay(stepped || c.max >= 1000.0f ? 0 : 1);
            c.slider->setTextBoxStyle(Slider::TextBoxRight, false, 62, 22);
            c.slider->setColour(Slider::textBoxOutlineColourId, Colours::transparentBlack);
            c.slider->setColour(Slider::thumbColourId, colour_);
            c.slider->onValueChange = [this, index, param, sl = c.slider.get()] { model_.setParam(node_, index, param, static_cast<float>(sl->getValue())); };
        }
        slot->addAndMakeVisible(*c.label);
        slot->addAndMakeVisible(*c.view());
        slot->controls.push_back(std::move(c));
    }
    slot->graph.take(values, s.value("level", 0.0f));
    const auto first = firstControls(slot->graph.id);
    std::stable_sort(slot->controls.begin(), slot->controls.end(), [&](const auto& a, const auto& b) {
        return std::find(first.begin(), first.end(), a.param) - first.begin() < std::find(first.begin(), first.end(), b.param) - first.begin();
    });
    return slot;
}

void StackView::showSlotMenu(uint32_t index) {
    const auto slot = std::find_if(slots_.begin(), slots_.end(), [&](const auto& s) { return s->index == index; });
    if (slot == slots_.end()) return;
    const std::string plugin = (*slot)->graph.id;
    PopupMenu m, presets;
    presetMenu(presets, model_, plugin, 10000);
    m.addSubMenu(TRANS("Preset"), presets);
    m.addItem(4, TRANS("Reset"));
    m.addSeparator();
    m.addItem(1, TRANS("Move left"), index > 0);
    m.addItem(2, TRANS("Move right"), index + 1 < slots_.size());
    m.addSeparator();
    m.addItem(3, TRANS("Remove"));
    m.showMenuAsync(PopupMenu::Options(), [self = SafePointer<StackView>(this), index, plugin](int r) {
        if (!self) return;
        if (r == 1) self->model_.moveSection(self->node_, index, -1);
        else if (r == 2) self->model_.moveSection(self->node_, index, +1);
        else if (r == 3) self->model_.removeSection(self->node_, index);
        else if (r == 4) self->model_.resetSection(self->node_, index);
        else if (r > 10000) choosePreset(self, self->model_, self->node_, static_cast<int>(index), plugin, r - 10000);
    });
}

void StackView::resized() {
    auto b = getLocalBounds().withTrimmedTop(4);  // (its strip's colour along the top)
    auto side = b.removeFromLeft(160).reduced(kPad, 12);
    side.removeFromTop(16);  // ("Plugins")
    title_.setBounds(side.removeFromTop(30));
    side.removeFromTop(6);
    preset_.setBounds(side.removeFromTop(32));
    side.removeFromTop(8);
    key_.setBounds(side.removeFromTop(32));
    viewport_.setBounds(b);
    // The cards as tall as fits above the scroll bar, when there's one.
    auto across = [&](int height) {
        int w = 64;
        for (auto& s : slots_) w += s->widthNeeded(height) + 1;
        return w;
    };
    int height = b.getHeight();
    if (across(height) > b.getWidth()) height -= viewport_.getScrollBarThickness();
    int x = 0;
    for (auto& s : slots_) {
        const Rectangle<int> to(x, 0, s->widthNeeded(height), std::max(1, height));
        const bool sized = s->getWidth() != to.getWidth() || s->getHeight() != to.getHeight();
        s->setBounds(to);
        if (!sized) s->resized();
        x = to.getRight() + 1;
    }
    add_.setBounds(Rectangle<int>(x, 0, 64, std::max(1, height)).withSizeKeepingCentre(44, 44));
    content_.setSize(x + 64, std::max(1, height));
}

void StackView::paint(Graphics& g) {
    g.fillAll(colours::panel);
    g.setColour(colour_);
    g.fillRect(getLocalBounds().removeFromTop(4));
    g.setColour(colours::dim);
    g.setFont(Font(FontOptions(13.0f)));
    g.drawText(TRANS("Plugins"), kPad, 14, 128, 16, Justification::centredLeft, false);
}

void StackView::changeListenerCallback(ChangeBroadcaster*) { rebuild(); }

void StackView::timerCallback() {
    if (slots_.empty() || (getPeer() != nullptr && !isShowing())) return;
    const Json slots = model_.stack(node_).value("slots", Json::array());
    for (auto& s : slots_) {
        if (s->index >= slots.size()) continue;
        const Json& js = slots[s->index];
        std::map<uint32_t, float> values;
        for (const Json& p : js["params"]) {
            const float v = p["value"].get<float>();
            const uint32_t id = p["id"];
            values[id] = v;
            const auto it = std::find_if(s->controls.begin(), s->controls.end(), [&](const auto& c) { return c.param == id; });
            if (it == s->controls.end()) continue;
            // Changed elsewhere (undo, MIDI, a scene): followed, unless it's in hand.
            if (it->reading) it->reading->setText(p.contains("text") ? TRANS(str(p, "text")) : String(v, 1) + " " + str(p, "unit"), dontSendNotification);
            if (it->slider && !it->slider->isMouseButtonDown() && std::fabs(it->slider->getValue() - v) > 1.0e-4) it->slider->setValue(v, dontSendNotification);
            if (it->toggle) it->toggle->setToggleState(v >= 0.5f, dontSendNotification);
            if (it->choice && !it->choice->isPopupActive()) it->choice->setSelectedItemIndex(static_cast<int>(std::lround(v - it->min)), dontSendNotification);
        }
        s->graph.take(values, js.value("level", 0.0f));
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

Button* StackView::windowButton(uint32_t slot) {
    for (auto& s : slots_)
        if (s->index == slot) return s->hasWindow ? &s->window : nullptr;
    return nullptr;
}

Button* StackView::bypassButton(uint32_t slot) {
    for (auto& s : slots_)
        if (s->index == slot) return &s->in;
    return nullptr;
}

Button* StackView::moreButton(uint32_t slot) {
    for (auto& s : slots_)
        if (s->index == slot) return s->more.isVisible() ? &s->more : nullptr;
    return nullptr;
}

}  // namespace faider::ui
