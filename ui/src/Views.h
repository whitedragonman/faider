#pragma once

// The console's views. Each reads the Model and changes things only through it.

#include "Model.h"
#include "Update.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <atomic>
#include <map>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace faider::ui {

// The manual, on the project's page.
inline constexpr const char* kManualUrl = "https://whitedragonman.github.io/faider/";

namespace colours {
// (set by the theme before any window is made: useTheme)
inline juce::Colour background{0xff1c1e20}, panel{0xff282b2e}, raised{0xff3b4045}, line{0xff555b61};
inline juce::Colour text{0xfff1f0ec}, dim{0xffb0b4b8}, accent{0xffe9e4d6};
inline const juce::Colour good{0xff5fbf8f}, warn{0xffe6c65a}, hot{0xffea5f4e};
// The themes (id, name), and putting one in force (an unknown id: the first, Dark).
const std::vector<std::pair<const char*, const char*>>& themes();
void useTheme(const juce::String& id);
// A node's colour: the one chosen for it, else its own by its place (channels and mixes each have a
// row of colours; a source is grey).
juce::Colour forNode(const Json& node);
// Text on a colour: dark on a light one, light on a dark one.
juce::Colour on(juce::Colour c);
// The colours a strip can be given (name, "#rrggbb").
const std::vector<std::pair<const char*, const char*>>& palette();
}  // namespace colours

// A short tip about each page ("mixer" and the settings pages), the first time it's shown;
// Settings > General: Tips (on or off), Show again.
namespace tips {
juce::String text(const juce::String& page);  // translated; empty: none
const std::vector<juce::String>& pages();
bool on();
void setOn(bool on);
bool seen(const juce::String& page);
void markSeen(const juce::String& page);
void showAgain();  // each page's tip once more
}  // namespace tips

// A tip in a strip along the bottom, with a close button.
class TipBar : public juce::Component {
public:
    TipBar();
    bool offer(const juce::String& page);  // the page's tip if due (then marked seen); else hidden
    void dismiss();
    juce::String text() const { return text_.getText(); }
    juce::Button& closeButton() { return close_; }
    std::function<void()> onChange;  // shown or hidden: the owner lays out again
    void resized() override;
    void paint(juce::Graphics&) override;
    static constexpr int kHeight = 34;

private:
    juce::Label text_;
    juce::TextButton close_;
};

// A number or words asked for (then runs with what was typed; Cancel or Esc: not).
void askText(const juce::String& title, const juce::String& now, std::function<void(const juce::String&)> then);

// A yes-or-no question before something that can't be undone: then runs if the answer is the
// button named yes (Cancel or Esc: not). Checks set answer, so nothing opens.
void ask(juce::Component* owner, const juce::String& question, const juce::String& yes, std::function<void()> then);
inline std::function<bool(const juce::String& question)> answer;

class Look : public juce::LookAndFeel_V4 {
public:
    Look();
    void applyColours();  // (again after a theme is chosen)
    juce::Typeface::Ptr getTypefaceForFont(const juce::Font&) override;  // (Barlow Semi Condensed, built in)
    juce::Font getTextButtonFont(juce::TextButton&, int height) override;
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    int getSliderThumbRadius(juce::Slider&) override;
    void drawCallOutBoxBackground(juce::CallOutBox&, juce::Graphics&, const juce::Path& outline, juce::Image&) override;
    void drawLinearSlider(juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                          juce::Slider::SliderStyle, juce::Slider&) override;

private:
    juce::Typeface::Ptr regular_, bold_;
};

// A button with a drawn icon (its words are its name for screen readers, or beside the icon).
class IconKey : public juce::TextButton {
public:
    enum Kind { Undo, Redo, Plus, Search, Sliders, Mic, More, Close, Down, Left, Right };
    explicit IconKey(Kind k) : kind_(k) {}
    void kind(Kind k) {
        kind_ = k;
        repaint();
    }
    bool words = false, filled = false, dashed = false;
    int widthNeeded() const;
    void paintButton(juce::Graphics&, bool over, bool down) override;

private:
    Kind kind_;
};
void drawIcon(juce::Graphics& g, IconKey::Kind kind, juce::Rectangle<float> area);  // in the colour set

// A column (or row) of round LEDs on a dB scale: green to -18, yellow to -6, red above.
class LedMeter : public juce::Component {
public:
    void setLevel(float gain);
    void paint(juce::Graphics&) override;
    float level() const { return level_; }

private:
    float level_ = 0.0f;
};

// A strip's meter: a bar on a dB scale (-60 to 0 dBFS; more room near the top), green, yellow and
// red from where Settings > Advanced says (-18 and -6); two side by side for a stereo strip (after its pan, so panning shows);
// the scale's marks beside them; each side's peak held (1.5 s); a clip light each (0 dBFS) that
// stays lit; the highest peak since, as a number. A click on it clears the lights and the number.
class StripMeter : public juce::Component {
public:
    void setLevel(float gain) { setLevels(gain, gain, false); }  // mono: one bar
    void setLevels(float left, float right, bool stereo = true);
    float level() const { return std::max(level_[0], level_[1]); }
    float side(int i) const { return level_[i & 1]; }
    bool stereo() const { return stereo_; }
    float maxDb() const { return maxDb_; }  // the highest since a reset (-120: none)
    bool clipped() const { return clipped_[0] || clipped_[1]; }
    bool clipped(int i) const { return clipped_[i & 1]; }
    void reset();
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override { reset(); }
    // Where a level sits on the bar: 0 (the bottom, -60 dB) .. 1 (the top, 0 dB).
    static float position(float db);
    static constexpr int kWidth = 46;  // the bars and their scale

private:
    float level_[2] = {0.0f, 0.0f}, holdDb_[2] = {-120.0f, -120.0f}, maxDb_ = -120.0f;
    juce::uint32 holdAt_[2] = {0, 0};
    bool clipped_[2] = {false, false}, stereo_ = false;
};
// The desk: the whole console on one page. Inputs on the left, mixes on the right. An input, top to
// bottom: its source, plugins, fader and mixes; a mix: its device, plugins, fader and inputs. (An input
// is a channel with its source; a mix is a bus with the output only it plays to, or an output.) Each
// mix has a line straight along the strips into it, with a node on each input to press. A strip's
// plugins are along the bottom, always there in Pro. Settings and the other windows are in the Tools menu.
class StackView;

class MixerView : public juce::Component, public juce::DragAndDropContainer, private juce::ChangeListener, private juce::Timer {
public:
    explicit MixerView(Model& model);
    ~MixerView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void rebuild();

    // ---- adding sections ----
    // The Sections list, opened beside the strips: every built-in, extension and plugin Faider knows.
    // Click one, or drag it onto a strip, and it's added as that strip's last section. Plugin files
    // (.vst3, .clap, .lv2) dropped from Explorer onto a strip are scanned (out of process), listed, and
    // added to it; onto the list, they're only listed.
    void showList(bool on);
    bool listShown() const;
    std::string dropSection(uint32_t node, const std::string& modifierId);
    void addPluginFiles(uint32_t node, const juce::StringArray& files);
    // Finished scans of dropped files are taken in (the view's timer does it); true while any runs.
    void pollScans();
    bool scanning() const;
    juce::DragAndDropTarget* dropTarget(uint32_t node);
    juce::FileDragAndDropTarget* fileTarget(uint32_t node);
    juce::TextEditor& searchBox();
    std::vector<std::string> listedSections() const;  // the list's modifier ids, as filtered
    std::string scanTool;              // faider-scan.exe
    std::function<void()> onScan;      // the list's Scan button

    // ---- the strips (null for a node without one of its own) ----
    juce::Slider* fader(uint32_t node);
    juce::Slider* pan(uint32_t node);
    juce::Button* mute(uint32_t node);
    juce::Button* solo(uint32_t node);
    StripMeter* meter(uint32_t node);
    juce::Label* loudness(uint32_t node);
    juce::String endText(uint32_t node) const;  // an input's source, or what a mix plays on, and any word on it
    juce::String inputsText(uint32_t node) const;  // what feeds a mix, by name
    int sectionRows(uint32_t node) const;       // how many sections it lists
    std::vector<uint32_t> stripOrder() const;   // left to right (channels, then buses, then outputs)
    std::vector<uint32_t> sourceOrder() const;
    // Moves a strip to a place among its own kind (0: leftmost), as dragging it there does.
    void moveStrip(uint32_t node, int index);
    // Where a node is drawn (in the view); a channel's source: its strip's Source. Empty: nowhere.
    juce::Rectangle<int> nodeBounds(uint32_t node) const;
    // A strip's or source's menu (right-click on it); an input's Source or a mix's Device; a mix's Inputs.
    void showStripMenu(uint32_t node);
    void showEndMenu(uint32_t node);
    void showInputsMenu(uint32_t node);
    // Ducking from the strip menu: target down while key sounds (again: not), and how deep.
    void toggleDuck(uint32_t key, uint32_t target);
    void setDuckDepth(uint32_t target, float db);
    void showDuckSettings(uint32_t target);  // (a DuckView, by the strip)
    // Meters and loudness read again (the view's timer does it 30 times a second).
    void updateMeters();

    // ---- routing and adding ----
    // A route made, or taken away if it's there, as its node does. Returns the model's error, if any.
    std::string route(uint32_t from, uint32_t to);
    std::string setLevel(uint32_t from, uint32_t to, float db);  // a strip's level in a mix (the route made, if it wasn't)
    juce::Button* routeButton(uint32_t from, uint32_t to);  // (a strip's node on a mix's line; null: none)
    // An output shown as a strip of its own, or as part of the only mix that plays to it.
    void setSeparate(uint32_t output, bool separate);
    void showAddMenu(bool mix);  // (+ Input, or + Mix)
    // A source with a channel of its own; or for a channel here, in place of the one it had.
    std::string addSource(const std::string& name, const std::string& device, uint32_t channel = 0);
    std::string setSource(uint32_t channel, uint32_t source);  // (0: none)
    std::string giveChannel(uint32_t source);
    std::string removeStrip(uint32_t node);
    // The apps using audio now, as the add menu lists them: (name, exe), one each, by name.
    std::vector<std::pair<std::string, std::string>> appChoices();

    // ---- a strip's sections ----
    // Along the bottom, always there in Pro (none in Simple): one strip's at a time, the strip last
    // pressed.
    void openSections(uint32_t node);
    StackView* drawer() { return drawer_.get(); }  // (null: Simple, or no strip has any)
    uint32_t drawerNode() const { return drawerNode_; }

    // ---- the bar ----
    juce::Button& undoButton() { return undo_; }
    juce::Button& redoButton() { return redo_; }
    juce::Button& toolsButton() { return tools_; }
    juce::Button& micButton() { return mic_; }
    juce::Button& simpleButton() { return simpleKey_; }
    juce::Button& proButton() { return proKey_; }
    // A scene is a key: a press recalls it, a right-click has the rest (save over it, glide, delete).
    const std::vector<std::string>& scenes() const { return sceneNames_; }
    juce::Button* sceneKey(size_t i) { return i < sceneKeys_.size() ? sceneKeys_[i].get() : nullptr; }
    size_t scenesShown() const { return scenesShown_; }  // (the rest are behind the arrow)
    const std::string& scene() const { return scene_; }  // the one last recalled or saved
    void showScene(const std::string& name);             // (recalled elsewhere: a hotkey, MIDI)
    void saveScene(const std::string& name);
    void recallScene(const std::string& name);
    void deleteScene(const std::string& name);  // (asked first)
    void refreshScenes();
    // Simple: each strip only its volume (%), On/Off and the mixes' nodes; no sections, pan,
    // recording or adding. Pro: the whole desk. Kept in settings ("mode").
    void setSimple(bool simple);
    void applyLook();  // the Appearance page's choices, read again
    bool simple() const { return simple_; }

    // A Pads or Tape source's controls in a window of their own (one per source: again, to the
    // front; closed when the source goes; where it was is kept for next time).
    void openPlayer(uint32_t node);
    juce::Button* playerButton(uint32_t node);
    size_t playerWindows() const { return players_.size(); }
    void closePlayer(uint32_t node);
    // How a player is shown (its own window by default; checks catch it instead, so nothing opens).
    std::function<void(std::unique_ptr<juce::Component>, juce::Rectangle<int> screenArea)> showPopout;
    // What the Tools menu opens ("devices", "plugins", "midi", "settings").
    std::function<void(const juce::String& tool)> onTool;

    // MIDI map mode (Ctrl+L): over the desk, click a fader, pan or mute, then move a control; the
    // same again or Esc cancels learning, right-click clears, Esc (or Ctrl+L) ends it.
    void setMapping(bool on);
    bool mapping() const { return map_ != nullptr; }
    void mapPick(uint32_t node, const std::string& action, bool menu = false);  // (as a click there)
    size_t mapTargets() const;                                                  // the controls outlined

private:
    struct Strip;
    struct Desk;
    struct Lines;
    struct Palette;
    struct Scan;
    struct MapOverlay;
    struct PlayerWindow;
    struct Choice;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    std::vector<uint32_t> ofKind(const std::string& kind) const;  // in the desk's order
    std::vector<uint32_t> targets(uint32_t node) const;           // what it feeds (not keys)
    std::vector<uint32_t> feeds(uint32_t node) const;             // what feeds it (not its key)
    uint32_t sourceOf(uint32_t channel) const;
    uint32_t ownOutput(uint32_t bus) const;
    void findJoins();
    juce::String deviceName(const std::string& id);
    juce::String deviceLabel(const Json& node);
    std::vector<Choice> choices(const std::string& kind);
    static void fill(juce::PopupMenu& menu, const std::vector<Choice>& list, int first);
    void take(const Choice& c, uint32_t beside);
    std::unique_ptr<Strip> makeStrip(uint32_t id, const std::string& kind);
    void update(Strip& s, const Json& node);
    Strip* strip(uint32_t node) const;           // its own
    juce::Component* view(uint32_t node) const;  // its own, or the one it's shown on
    bool setSections(uint32_t node);
    void showSendMenu(uint32_t from, uint32_t to);
    void keepSections();
    void showSceneMenu(const std::string& name);
    void showMic();
    void updateHistory();
    void applyMode();  // shows and hides what the mode has
    void readLook();
    struct Look {
        juce::String width, panel;  // "auto", "narrow", "medium", "wide"; "auto", "small", "medium", "large"
        bool plugins = true, pan = true, solo = true, record = true, loudness = true;
    } look_;
    void styleMute(Strip& s);
    void layOut();
    void layOutBar();

    Model& model_;
    std::unique_ptr<Desk> desk_;
    std::unique_ptr<Lines> lines_;
    juce::Viewport viewport_;
    juce::Rectangle<int> area_, modeWell_, inputsHead_, mixesHead_;  // (the groups' headings: on the desk)
    std::vector<std::unique_ptr<Strip>> strips_;
    std::map<uint32_t, uint32_t> joins_;  // a bus: the output shown as part of it
    std::string joinsFor_;                // (the routing they were worked out from)
    uint32_t forceJoin_ = 0;
    std::map<std::string, juce::String> deviceNames_;
    bool devicesRead_ = false;
    uint64_t devicesAt_ = 0;

    std::unique_ptr<MapOverlay> map_;
    std::map<uint32_t, std::unique_ptr<PlayerWindow>> players_;
    std::unique_ptr<Palette> palette_;
    std::unique_ptr<StackView> drawer_;
    uint32_t drawerNode_ = 0;
    std::vector<std::unique_ptr<Scan>> scans_;

    juce::TextButton simpleKey_, proKey_, addInput_, addMix_;
    IconKey undo_{IconKey::Undo}, redo_{IconKey::Redo}, saveScene_{IconKey::Plus}, moreScenes_{IconKey::Down},
        mic_{IconKey::Mic}, find_{IconKey::Search}, tools_{IconKey::Sliders};
    juce::Label sceneLabel_;
    std::vector<std::string> sceneNames_;
    std::vector<std::unique_ptr<juce::TextButton>> sceneKeys_;
    size_t scenesShown_ = 0;
    std::string scene_;
    bool simple_ = false;
    std::unique_ptr<juce::FileChooser> chooser_;  // (an AutoEq file for Headphone EQ)
};

// A strip's sections, side by side along the bottom: a card each, with its switch, what it does
// drawn, and its controls (a plugin's too; one with its own editor also has a Window button, the
// model's openWindow).
class StackView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    StackView(Model& model, uint32_t node);
    ~StackView() override;
    uint32_t target() const { return node_; }
    void resized() override;
    void paint(juce::Graphics&) override;
    void rebuild();
    std::function<void()> onAdd;  // the add button: the Sections list
    // For checks.
    juce::Button& addButton() { return add_; }
    juce::ComboBox& presetBox() { return preset_; }
    juce::Slider* paramSlider(uint32_t slot, uint32_t param);
    juce::ComboBox* paramChoice(uint32_t slot, uint32_t param);
    juce::Button* bypassButton(uint32_t slot);
    juce::Button* windowButton(uint32_t slot);  // (null: none)
    juce::Button* moreButton(uint32_t slot);    // the rest of its controls (null: they all fit)
    size_t slotCount() const { return slots_.size(); }

private:
    struct Slot;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    std::unique_ptr<Slot> makeSlot(const Json& section, uint32_t index);
    void showSlotMenu(uint32_t index);
    Model& model_;
    uint32_t node_;
    juce::Colour colour_;
    juce::Label title_;
    juce::ComboBox preset_, key_;
    IconKey add_{IconKey::Plus};
    juce::Viewport viewport_;
    juce::Component content_;
    std::vector<std::unique_ptr<Slot>> slots_;
    std::set<uint64_t> open_;  // the sections showing all their controls (by tag)
    std::vector<uint32_t> keyIds_;
    std::string shape_;
};

// Every playback and recording device Windows has (switched-off ones too): volume, mute, default,
// format, and switching it on or off.
class DevicesView : public juce::Component, private juce::Timer, private juce::ChangeListener {
public:
    explicit DevicesView(Model& model);
    ~DevicesView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    size_t rows() const { return rows_.size(); }
    juce::ToggleButton& syncAllButton() { return syncAll_; }  // (for checks)
    // The event log's last lines, shown live along the bottom (as the original's Devices tab had it).
    std::function<juce::StringArray(int lines)> logTail;
    juce::String logText() const { return log_.getText(); }

private:
    struct Row;
    void timerCallback() override {
        if (isShowing()) refresh();  // (a page not on screen isn't read again: some reads are slow)
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void showSync();  // the Sync toggles, from the controller
    Model& model_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string shape_;
    uint64_t seenChanges_ = 0;
    juce::ToggleButton syncAll_;  // every device at the clock's rate (each row has its own Sync)
    juce::ToggleButton auto_;     // the mix follows devices (autoDevices)
    juce::Label clockRate_, logTitle_;
    juce::TextEditor log_;
    juce::Viewport viewport_;
    juce::Component content_;
};

class PluginsView : public juce::Component, private juce::Timer {
public:
    PluginsView(Model& model, std::string scanTool);
    ~PluginsView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    // Scans the standard folders out of process, in the background; results arrive on the
    // message thread.
    void scan();
    const std::vector<hosts::PluginInfo>& found() const { return found_; }
    const std::string& tool() const { return tool_; }

private:
    void timerCallback() override;
    Model& model_;
    std::string tool_;
    juce::TextButton scan_{TRANS("Scan for plugins")};
    juce::Label status_;
    juce::ListBox list_;
    struct Rows;
    std::unique_ptr<Rows> rows_;
    std::vector<hosts::PluginInfo> found_;
    std::vector<std::string> problems_;
    std::unique_ptr<juce::Thread> scanner_;
    std::mutex mutex_;
    std::vector<hosts::PluginInfo> incoming_;
    std::vector<std::string> incomingProblems_;
    std::atomic<bool> scanDone_{false};
};

// MIDI: the inputs, the mappings, and learning a new one (choose what it drives, then move a
// control; Learn again, Esc or leaving the page cancels).
class MidiView : public juce::Component, private juce::Timer, private juce::ChangeListener {
public:
    explicit MidiView(Model& model);
    ~MidiView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    // For checks.
    juce::ComboBox& nodeBox() { return node_; }
    juce::ComboBox& actionBox() { return action_; }
    juce::ComboBox& slotBox() { return slot_; }
    juce::ComboBox& paramBox() { return param_; }
    juce::Button& learnButton() { return learn_; }
    juce::Button& clearButton() { return clear_; }
    size_t rows() const { return rows_.size(); }
    bool rowLit(size_t i) const;
    juce::String lastText() const { return last_.getText(); }
    size_t inputButtons() const { return inputButtons_.size(); }
    juce::Button& inputButton(size_t i) { return *inputButtons_[i]; }
    bool keyPressed(const juce::KeyPress& key) override;
    void cancelLearn();
    void clearAll(bool ask = true);

    // The MIDI inputs on this PC, and switching one on or off (the program's; unset: none shown).
    struct Input {
        std::string name;
        bool on = true, open = false;  // asked for; and opened (not busy elsewhere)
    };
    std::function<std::vector<Input>()> inputs;
    std::function<void(const std::string& name, bool on)> setInput;
    std::function<void()> reopenInputs;
    std::function<void()> onMap;  // MIDI map: map on the desk itself

private:
    void timerCallback() override {
        // Learning stops when the page goes (another page, or the window closed).
        if (!isShowing()) {
            if (learning_ && getTopLevelComponent()->getPeer() != nullptr) cancelLearn();
            return;  // (a page not on screen isn't read again: some reads are slow)
        }
        refresh();
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
        else if (learning_) cancelLearn();
    }
    void changeListenerCallback(juce::ChangeBroadcaster*) override { fillTargets(); }
    void fillTargets();
    void fillSlots();
    void fillInputs();
    Model& model_;
    juce::ComboBox node_, action_, slot_, param_;
    juce::TextButton learn_{TRANS("Learn")}, clear_{TRANS("Clear all")}, refreshInputs_{TRANS("Refresh")}, map_{TRANS("MIDI map")};
    juce::Label status_, last_;
    std::vector<std::unique_ptr<juce::ToggleButton>> inputButtons_;
    std::string inputsShape_;
    bool learning_ = false;
    std::vector<uint32_t> nodeIds_;
    std::vector<std::string> sceneNames_;  // (choosing a scene: in place of the strips)
    std::vector<uint32_t> paramIds_;
    struct Row;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string shape_;
};

// Pads: a 4x4 grid per bank (four banks, all 64 pads); click plays, right-click loads or stops.
// One Pads source's (it opens from the source on the desk).
class PadsView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    PadsView(Model& model, uint32_t node);
    ~PadsView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    juce::Button& pad(int i) { return *pads_[static_cast<size_t>(i)]; }
    void setBank(int bank);
    uint32_t node() const { return node_; }
    // The editor: the pad last clicked (mode, choke group, level, trim, fades, hotkey).
    void selectPad(uint32_t pad);
    int selectedPad() const { return selected_; }
    juce::ComboBox& modeBox() { return mode_; }
    juce::ComboBox& chokeBox() { return choke_; }
    juce::Slider& levelSlider() { return level_; }
    juce::Slider& startSlider() { return start_; }
    juce::Slider& endSlider() { return end_; }
    juce::Slider& fadeInSlider() { return fadeIn_; }
    juce::Slider& fadeOutSlider() { return fadeOut_; }
    juce::Button& hotkeyButton() { return hotkey_; }
    juce::Button& fromReplayButton() { return fromReplay_; }  // instant replay becomes the pad's sound
    bool keyPressed(const juce::KeyPress& key) override;
    void mouseUp(const juce::MouseEvent& e) override;  // (a hold pad let go)

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override {
        if (isShowing()) refresh();  // (a page not on screen isn't read again: some reads are slow)
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    void sendOptions();
    void showHotkey();
    Model& model_;
    uint32_t node_;
    juce::Label title_;
    std::array<std::unique_ptr<juce::TextButton>, 4> banks_;
    std::array<std::unique_ptr<juce::TextButton>, 16> pads_;
    int bank_ = 0;
    std::unique_ptr<juce::FileChooser> chooser_;
    int selected_ = -1;
    bool capturing_ = false;
    juce::Label editTitle_, modeLabel_, chokeLabel_, levelLabel_, startLabel_, endLabel_, fadeInLabel_, fadeOutLabel_, keyStatus_;
    juce::ComboBox mode_, choke_;
    juce::Slider level_, start_, end_, fadeIn_, fadeOut_;
    juce::TextButton hotkey_, fromReplay_;
};

// Tape: one Tape source's playlist and its transport (it opens from the source on the desk), drawn
// as a cassette deck: the cassette behind its window (reels turning at the speed it plays, the tape moving
// from one reel to the other along the playlist, the track on its label), a counter and a lamp, piano
// keys (eject adds files, play, pause, next, clear), how long it takes to start and stop and whether
// it loops, and the playlist on the cassette's card (double-click: played; right-click: its menu).
class TapeView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    TapeView(Model& model, uint32_t node);
    ~TapeView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    juce::Button& playButton() { return play_; }
    size_t items() const { return items_.size(); }
    uint32_t node() const { return node_; }
    juce::Slider& upSlider() { return up_; }
    juce::Slider& downSlider() { return down_; }
    juce::ToggleButton& loopButton() { return loop_; }
    void playItem(size_t i);
    void moveItem(size_t i, int by);
    void removeItem(size_t i);
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;  // (a long playlist)
    // For checks and pictures: shown as if the tape said this ({"playlist","playing","speed","current","position"}).
    void show(const Json& tape);

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    void paintCassette(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintCounter(juce::Graphics& g, juce::Rectangle<float> area) const;
    Model& model_;
    uint32_t node_;
    std::unique_ptr<juce::LookAndFeel> keys_;  // (before the keys: they let go of it first)
    juce::Label title_;
    juce::TextButton add_, play_, pause_, next_, clear_;
    juce::Label warning_, upLabel_, downLabel_;
    juce::Slider up_, down_;
    juce::ToggleButton loop_;
    struct Item;
    std::vector<std::unique_ptr<Item>> items_;
    void sendOptions();
    void showItemMenu(size_t i);
    void layOutItems();
    int first_ = 0, fit_ = 1;  // the card's top item, and how many it has room for
    std::string shape_;
    std::unique_ptr<juce::FileChooser> chooser_;
    bool playing_ = false;
    int current_ = -1, ticks_ = 0;
    size_t count_ = 0;
    double position_ = 0.0;
    float reel_ = 0.0f;  // the reels' turn (radians)
    float speed_ = 0.0f;  // the tape's, 0 to 1 (between two readings, run on as the player does)
    juce::String label_;  // on the cassette: the track heard
    juce::Rectangle<int> window_, counter_, lamp_, card_;
};
// What the Audio tool reads and changes on this machine (the console's start gives the real one,
// on Windows; checks give a stand-in).
struct AudioSystem {
    struct Clock {
        std::string key;    // "default", "device:<id>", "asio:<driver>", "builtin"
        std::string label;  // as the list shows it
    };
    struct Stream {
        std::string name, device;
        bool input = false, open = false, direct = false, lost = false;
        std::string error;
        uint32_t underruns = 0, overruns = 0, resyncs = 0;
        double ppm = 0.0;
    };
    struct Cable {
        bool installed = false;
        int sampleRate = 0, latency = 0;
    };
    virtual ~AudioSystem() = default;
    virtual std::vector<Clock> clocks() = 0;         // what can run the audio here
    virtual std::string clockKeyNow() = 0;           // what runs it now
    virtual std::string clockNow() = 0;              // the same, said plainly, with its rate and block
    struct Now {
        std::string name;  // the clock's
        bool running = false;
        int rate = 0, block = 0;
    };
    virtual Now now() = 0;                           // the same, in parts
    virtual std::vector<uint32_t> asioBufferSizes() = 0;  // ASIO's buffer sizes, while ASIO runs it
    virtual uint32_t asioBufferNow() = 0;
    virtual bool asioControlPanel() = 0;             // the ASIO driver's own settings window
    virtual std::vector<Stream> streams() = 0;
    virtual Cable cable() = 0;
    virtual bool applyCable(int sampleRate, int latency, bool& restarted, std::string& error) = 0;
    virtual void restart() = 0;                      // Faider closes (keeping the session) and starts again
};

// Audio: what runs it (the clock: a playback device, an ASIO interface, or the built-in clock) with
// its buffer, the driver's own settings, every stream's health, and VB-CABLE's settings. A new clock
// or buffer is used from the next start (Restart now does it at once).
class AudioView : public juce::Component, private juce::Timer {
public:
    explicit AudioView(AudioSystem& system);
    ~AudioView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void refresh();
    // For checks.
    juce::ComboBox& clockBox() { return clock_; }
    juce::ComboBox& rateBox() { return rate_; }
    juce::ComboBox& blockBox() { return block_; }
    juce::ComboBox& asioBufferBox() { return asioBuffer_; }
    juce::ToggleButton& asioAutoButton() { return asioAuto_; }
    juce::Button& controlPanelButton() { return panel_; }
    juce::Button& restartButton() { return restart_; }
    juce::Label& clockNote() { return note_; }
    juce::ComboBox& cableRateBox() { return cableRate_; }
    juce::ComboBox& cableLatencyBox() { return cableLatency_; }
    juce::Button& cableApplyButton() { return cableApply_; }
    juce::Label& cableNote() { return cableNote_; }
    size_t streamRows() const { return streams_.size(); }
    // A stream's colour on the desk, by its strip's name (the console's).
    std::function<juce::Colour(const juce::String& name)> colourOf;

private:
    void timerCallback() override;
    void choose();
    void updateCable();
    void fillClocks();  // (again whenever the connected devices change: only those are listed)
    AudioSystem& system_;
    int ticks_ = 0;
    std::vector<AudioSystem::Clock> clocks_;
    std::vector<AudioSystem::Stream> streams_;
    juce::Label clockLabel_, streamsTitle_, cableTitle_, note_, cableNote_, rateLabel_, blockLabel_, asioLabel_;
    AudioSystem::Now now_;
    juce::Rectangle<int> headArea_, cardArea_;
    juce::ComboBox clock_, rate_, block_, asioBuffer_, cableRate_, cableLatency_;
    juce::TextButton panel_, restart_, cableApply_;
    juce::ToggleButton asioAuto_;  // the default device through its ASIO driver, when it has one
    AudioSystem::Cable cable_;
    int cableChecks_ = 0;
    juce::Rectangle<int> streamsArea_;
    juce::ImageComponent asioLogo_;  // (Steinberg asks for it where ASIO is set up)
};

// Settings > Hotkeys: system-wide keys (they work while a game has focus), each with what it does
// and to which strip, scene or pad. Click a key, then press the combination (Esc: cancel).
class HotkeysView : public juce::Component, private juce::ChangeListener {
public:
    explicit HotkeysView(Model& model);
    ~HotkeysView() override;
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    bool keyPressed(const juce::KeyPress&) override;
    // Whether Windows took each hotkey (the console's: it registers them). Empty: nothing to say.
    std::function<juce::String(size_t index)> statusOf;
    // For checks.
    size_t rows() const { return rows_.size(); }
    juce::Button& addButton() { return add_; }
    juce::Button* keyButton(size_t row);
    juce::ComboBox* actionBox(size_t row);
    juce::ComboBox* targetBox(size_t row);
    juce::ComboBox* padBox(size_t row);
    juce::Label* statusLabel(size_t row);
    int capturing() const { return capturing_; }
    void focusLost(FocusChangeType) override;
    juce::Button* ownKeyButton(int id) { return ownKeys_[id]; }  // (Faider's own keys: ownkeys::Id)

private:
    struct Row;
    juce::Rectangle<int> ownArea_;
    juce::OwnedArray<juce::TextButton> ownKeys_;
    juce::Label ownStatus_;
    int capturingOwn_ = -1;
    void showOwnKeys();
    void takeOwnKey(const juce::KeyPress& key);
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void set(size_t index);  // the row's choices, to the controller
    Model& model_;
    juce::TextButton add_;
    juce::Label empty_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string shape_;
    int capturing_ = -1;
};

// The mini mixer (tray, hotkey or Tools): a fader, meter and mute for each strip ticked In mini
// mixer on its menu (the outputs if none). Open brings up the console; Pin keeps it on top.
class MiniMixer : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    explicit MiniMixer(Model& model);
    ~MiniMixer() override;
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    std::function<void()> onOpen;
    std::function<void(bool)> onPin;
    void setPinned(bool pinned);
    // The strips chosen for it (settings "mini"), and whether one is.
    static std::vector<uint32_t> chosen();
    static bool isChosen(uint32_t node);
    static void choose(uint32_t node, bool in);
    // For checks.
    size_t strips() const { return columns_.size(); }
    uint32_t stripId(size_t i) const;
    juce::Slider* fader(size_t i);
    juce::Button* mute(size_t i);
    LedMeter* meter(size_t i);
    juce::Button& openButton() { return open_; }
    juce::Button& pinButton() { return pin_; }
    void tick() { timerCallback(); }

private:
    struct Column;
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    Model& model_;
    juce::TextButton open_, pin_;
    std::vector<std::unique_ptr<Column>> columns_;
    std::string shape_;
};

// What the controller's "light" says of the microphones: one live, heard, a strip recording, push to
// talk held (the desk's mic key).
struct Light {
    bool live = false, talking = false, recording = false, held = false;
    static Light of(const Json& j);
    static Light now(Model& model);  // (asked of the controller)
    bool operator==(const Light&) const = default;
};
// The in-game overlay: on top of everything, never taking the keyboard from the game. Each mic
// channel (fed by an input device) with LIVE or MUTED, a light while you talk and its level; the
// first four scenes as keys. Drag to move. Put on screen by the console (it makes it no-activate).
class Overlay : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    explicit Overlay(Model& model);
    ~Overlay() override;
    void refresh();
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    std::function<void(juce::Point<int>)> onMoved;  // dragged: where it is now
    // For checks.
    const std::vector<uint32_t>& mics() const { return mics_; }
    size_t sceneKeys() const { return scenes_.size(); }
    juce::Button* sceneKey(size_t i);
    float talking(size_t i) const { return i < levels_.size() ? levels_[i] : 0.0f; }
    void tick() { readLevels(); }
private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    void readLevels();
    Model& model_;
    std::vector<uint32_t> mics_;
    std::vector<float> levels_;
    std::vector<int> shown_;  // (what each row's meter and dot show: repainted only when it changes)
    std::vector<std::unique_ptr<juce::TextButton>> scenes_;
    std::string shape_;
    juce::ComponentDragger dragger_;
};

// Settings > Check (pre-flight): what could stop the mix working, each with a fix. Also run a few
// seconds after start (shown then only if something's wrong).
class PreflightView : public juce::Component {
public:
    explicit PreflightView(Model& model);
    // Runs the checks; how many failed.
    int run();
    void resized() override;
    void paint(juce::Graphics&) override;
    std::function<void(const juce::String& page)> openPage;  // a fix that's a settings page
    std::function<Json()> moreChecks;                         // the console's own (an array, as preflight's)
    size_t rows() const { return rows_.size(); }
    juce::Button* fixButton(size_t i);
    juce::String rowText(size_t i) const;
    static bool atStart();

private:
    struct Row;
    Model& model_;
    juce::TextButton run_;
    juce::ToggleButton atStart_;
    std::vector<std::unique_ptr<Row>> rows_;
};

// How Faider looks: the theme and zoom, and on the desk how wide a strip is, how tall the plugin
// panel, and which of a strip's parts show.
class AppearanceView : public juce::Component {
public:
    AppearanceView();
    void resized() override;
    void paint(juce::Graphics&) override;
    std::function<void()> onDesk;      // the desk's choices changed
    std::function<void()> restartNow;  // (a theme applies from the next start)
    // Zoom (percent, from the settings), applied to every window.
    static void applyZoom();
    juce::ComboBox& themeBox() { return theme_; }
    juce::ComboBox& zoomBox() { return zoom_; }
    juce::ComboBox& widthBox() { return width_; }
    juce::ComboBox& panelBox() { return panel_; }
    juce::ToggleButton* showButton(const juce::String& part);  // "plugins", "pan", "solo", "record", "loudness"

private:
    juce::Label themeLabel_, zoomLabel_, widthLabel_, panelLabel_, showLabel_, note_;
    juce::ComboBox theme_, zoom_, width_, panel_;
    juce::TextButton restart_;
    juce::OwnedArray<juce::ToggleButton> show_;
};

// Recordings: the folder they go in, how they're named, and the format they end up in.
class RecordingView : public juce::Component {
public:
    explicit RecordingView(Model& model);
    void resized() override;
    void paint(juce::Graphics&) override;
    // The settings, handed to the controller (at the start, and as they change). The folder unset:
    // Music\Faider.
    static void apply(control::Controller& controller);
    static juce::File folder();
    void setFolder(const juce::File& folder);
    juce::ComboBox& nameBox() { return name_; }
    juce::ComboBox& recordFormatBox() { return format_; }
    juce::Label& folderLabel() { return folderState_; }
    juce::Label& ffmpegLabel() { return ffmpegState_; }
    void showFfmpeg();  // where ffmpeg is, or not found
    void setName(const juce::String& pattern);  // ({strip}, {date}, {time}; what a file can't be called left out)

private:
    Model& model_;
    void fillNames();
    juce::Label folderLabel_, folderState_, nameLabel_, formatLabel_, ffmpegLabel_, ffmpegState_;
    juce::ComboBox name_, format_;
    juce::TextButton pickFolder_, openFolder_, pickFfmpeg_, pathFfmpeg_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

// Settings > General: the interface's language (from the next start), and where the settings are kept.
class SettingsView : public juce::Component {
public:
    SettingsView();
    void resized() override;
    void paint(juce::Graphics&) override;
    juce::ComboBox& languageBox() { return language_; }
    juce::ToggleButton& warnMutedButton() { return warnMuted_; }
    juce::ToggleButton& startWithWindowsButton() { return startWithWindows_; }
    juce::Label& boostLabel() { return boostState_; }
    void showBoost();  // Windows audio's priority now
    // Updates: asks GitHub (quiet: only a newer version is said, and onNewVersion called).
    void checkUpdates(bool quiet);
    void showRelease(const update::Release& latest, const juce::String& error, bool quiet = false);
    std::function<void(const juce::String& version)> onNewVersion;
    juce::ToggleButton& updateCheckButton() { return updateCheck_; }
    juce::Label& updateLabel() { return updateState_; }
    juce::Button& downloadButton() { return download_; }
    // Restarting the console (the program's; unset: no Restart now after a language change).
    std::function<void()> restartNow;
    juce::Button& restartButton() { return restart_; }
    juce::ToggleButton& pinButton() { return pin_; }
    // A problem report: the last logs, the last crash, the settings and versions, zipped (empty:
    // saved; else why not). The session isn't in it.
    static juce::String saveReport(const juce::File& zip);
    // The Run value's name (a test uses its own).
    static inline std::wstring startupName = L"Faider Console";

private:
    juce::Label startLabel_, boostLabel_, boostState_;
    juce::ToggleButton tips_;
    juce::TextButton tipsAgain_;

public:
    juce::ToggleButton& tipsButton() { return tips_; }
    juce::Button& tipsAgainButton() { return tipsAgain_; }

private:
    juce::ToggleButton startWithWindows_;
    juce::TextButton boost_, unboost_, restart_, report_;
    juce::ToggleButton pin_;  // the boost holds audiodg to the last core too
    juce::Label reportLabel_, reportState_;
    juce::ToggleButton warnMuted_;  // talking into a muted mic: a notice
    juce::Label noticesLabel_;
    juce::OwnedArray<juce::ToggleButton> notices_;  // a switch per kind of corner notice
    juce::Label languageLabel_, note_, keptLabel_, kept_;
    juce::ComboBox language_;
    juce::TextButton openFolder_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::Label updateLabel_, updateState_;
    juce::ImageComponent asioLogo_;  // (and beside the version: Faider has no About box)
    juce::ToggleButton updateCheck_;
    juce::TextButton checkNow_, download_;
    update::Release latest_;
    update::Checker checker_;
};

// Every setting in one window, a page each, chosen on the left, in groups; the box above them finds
// a page by what's on it. The pages are the console's own views (kept while the window is shut).
class SettingsPanel : public juce::Component {
public:
    SettingsPanel();
    // A page: the group it's in, its id ("general", "audio"...), its title, what's on it (words to find
    // it by) and its view (null: not available here).
    void addPage(const juce::String& group, const juce::String& id, const juce::String& title, const juce::String& words, juce::Component* view);
    void setPageView(const juce::String& id, juce::Component* view);
    void show(const juce::String& id);
    juce::String page() const { return current_; }
    juce::Button* pageButton(const juce::String& id);
    TipBar& tip() { return tip_; }
    juce::TextEditor& findBox() { return find_; }
    // Each page's id, title and words (Find lists them too).
    std::vector<std::array<juce::String, 3>> pages() const;
    void resized() override;
    void paint(juce::Graphics&) override;

private:
    static constexpr int kSide = 200;
    TipBar tip_;
    juce::TextEditor find_;
    std::vector<std::pair<juce::String, int>> headings_;  // (each group's name, and where it is)
    struct Page {
        juce::String group, id, title, words;
        juce::Component* view = nullptr;
        std::unique_ptr<juce::TextButton> button;
    };
    std::vector<Page> pages_;
    juce::String current_;
    juce::Label missing_;
};
// Notices in the window's corner, each gone after a few seconds: a device connected or gone, a strip
// clipping, a scene recalled, a macro run, undo and redo. Each kind can be switched off
// (Settings > General); the event log has everything either way.
class Notices : public juce::Component, private juce::Timer {
public:
    Notices();
    // kind: "devices", "clip", "scenes", "undo" (its setting); problem: in red.
    void add(const juce::String& kind, const juce::String& text, bool problem = false);
    static bool enabled(const juce::String& kind);
    static void enable(const juce::String& kind, bool on);
    size_t count() const { return shown_.size(); }
    juce::String text(size_t i) const { return i < shown_.size() ? shown_[i].text : juce::String(); }
    void paint(juce::Graphics&) override;
    static constexpr int kHeight = 30;

private:
    void timerCallback() override;
    struct Shown {
        juce::String text;
        bool problem = false;
        juce::uint32 at = 0;
    };
    std::vector<Shown> shown_;
};

// Find (Ctrl+K): type, then Enter. Every settings page (by what's on it), the console's windows,
// Simple/Pro, undo and redo, scenes, macros, and muting, soloing or switching off any strip.
class Palette : public juce::Component, private juce::TextEditor::Listener {
public:
    struct Item {
        juce::String title, words;  // what it says; what else finds it
        std::function<void()> run;
    };
    Palette();
    void open(std::vector<Item> items);
    void close();
    // What's listed for the text typed now (all its words found in an item's title or words).
    const std::vector<size_t>& shown() const { return shown_; }
    const Item& item(size_t i) const { return items_[i]; }
    juce::TextEditor& box() { return box_; }
    void search(const juce::String& text) {  // (as typed, at once)
        box_.setText(text, false);
        filter();
    }
    void runSelected();  // (Enter)
    bool keyPressed(const juce::KeyPress&) override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent&) override;

private:
    void textEditorTextChanged(juce::TextEditor&) override { filter(); }
    void textEditorReturnKeyPressed(juce::TextEditor&) override { runSelected(); }
    void textEditorEscapeKeyPressed(juce::TextEditor&) override { close(); }
    void filter();
    static constexpr int kRow = 28, kMax = 12;
    juce::TextEditor box_;
    std::vector<Item> items_;
    std::vector<size_t> shown_;
    int selected_ = 0;
};

// How a strip ducks: how far, and from what level, how fast, how long it stays down and how it comes
// back. For everything it ducks under.
class DuckView : public juce::Component {
public:
    DuckView(Model& model, uint32_t target);
    void resized() override;
    void paint(juce::Graphics& g) override { g.fillAll(colours::panel); }
    juce::Slider& slider(int i) { return *sliders_[i]; }  // db, threshold, attack, hold, release
    static juce::Rectangle<int> size() { return {0, 0, 380, 5 * 32 + 16}; }

private:
    void send();
    Model& model_;
    uint32_t target_;
    juce::OwnedArray<juce::Label> labels_;
    juce::OwnedArray<juce::Slider> sliders_;
};

// Settings > Advanced: every number the console works by (Tuning.h), in groups, and what its window's
// close button and tray icon do.
class AdvancedView : public juce::Component {
public:
    AdvancedView();
    void resized() override;
    void paint(juce::Graphics&) override;
    juce::Slider& slider(int tune) { return *sliders_[tune]; }
    juce::ComboBox& closeBox() { return close_; }
    juce::ComboBox& trayBox() { return tray_; }
    juce::Button& defaultsButton() { return defaults_; }
    void show();  // the values as they are (one may have been changed elsewhere)
    // What the controller goes by, handed to it (at the start, and as it changes).
    static void apply(control::Controller& controller);
    std::function<void()> onChange;

private:
    juce::Label closeLabel_, trayLabel_;
    juce::ComboBox close_, tray_;
    juce::OwnedArray<juce::Label> labels_;
    juce::OwnedArray<juce::Slider> sliders_;
    juce::TextButton defaults_;
    std::vector<std::pair<juce::String, juce::Point<int>>> headings_;
};

// The console's window: the desk, and a status line. The tools open in windows of their own.
class MainComponent : public juce::Component, private juce::ChangeListener {
public:
    MainComponent(Model& model, std::string scanTool, std::string info);
    ~MainComponent() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    // Faider's own keys (ownkeys): find, MIDI map, undo, redo.
    bool keyPressed(const juce::KeyPress&) override;
    void openPalette();
    Palette& palette() { return palette_; }
    Notices& notices() { return notices_; }
    TipBar& tip() { return tip_; }  // the desk's tip ("mixer"), offered once the window shows
    MixerView& mixer() { return mixer_; }
    DevicesView& devices() { return devices_; }
    PluginsView& plugins() { return plugins_; }
    MidiView& midi() { return midi_; }
    SettingsView& settings() { return settings_; }
    AppearanceView& appearance() { return appearance_; }
    RecordingView& recording() { return recording_; }
    AdvancedView& advanced() { return advanced_; }
    SettingsPanel& settingsPanel() { return settingsPanel_; }
    HotkeysView& hotkeys() { return hotkeys_; }
    PreflightView& preflight() { return preflight_; }
    // The console's own windows from the Tools menu ("mini", "overlay").
    std::function<void(const juce::String& which)> onWindow;
    // The Audio tool, once given what it works on (the console's start does; without it there's no
    // such tool).
    void setAudioSystem(AudioSystem* system);
    AudioView* audio() { return audio_.get(); }
    // Opens the Settings window at a page ("general", "audio", "devices", "plugins", "midi";
    // "settings" is general), or brings it to the front. How it's shown can be replaced (checks
    // catch it, so nothing opens).
    void openTool(const juce::String& tool);
    std::function<void(juce::Component& view, const juce::String& title)> showTool;
    // A tool's size when it opens; and (for checks) the size its window really gives it.
    static juce::Rectangle<int> toolSize(const juce::String& tool);
    juce::Rectangle<int> toolWindowContentSize(const juce::String& tool);

private:
    struct ToolWindow;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    Model& model_;
    std::string info_;
    MixerView mixer_;
    DevicesView devices_;
    PluginsView plugins_;
    MidiView midi_;
    SettingsView settings_;
    AppearanceView appearance_;
    AdvancedView advanced_;
    RecordingView recording_;
    HotkeysView hotkeys_;
    PreflightView preflight_;
    std::unique_ptr<AudioView> audio_;
    SettingsPanel settingsPanel_;
    std::vector<std::unique_ptr<ToolWindow>> tools_;
    Palette palette_;
    Notices notices_;
    TipBar tip_;
    juce::Label status_;
    juce::TooltipWindow tooltips_{this, 600};
};
}  // namespace faider::ui
