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
inline juce::Colour background{0xff16181c}, panel{0xff1f2228}, raised{0xff2a2e36}, line{0xff3a3f49};
inline juce::Colour text{0xffdfe3ea}, dim{0xff8b93a1}, accent{0xffe8b04a};
inline const juce::Colour good{0xff4cc38a}, warn{0xffe8c84a}, hot{0xffe5534b};
// The themes (id, name), and putting one in force (an unknown id: the first, Dark).
const std::vector<std::pair<const char*, const char*>>& themes();
void useTheme(const juce::String& id);
inline const juce::Colour source{0xff4a90d9}, channel{0xffe8b04a}, bus{0xffa274e0}, output{0xff4cc38a};
juce::Colour forKind(const std::string& kind);
// A node's colour: the one chosen for it, else its kind's.
juce::Colour forNode(const Json& node);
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

// A yes-or-no question before something that can't be undone: then runs if the answer is the
// button named yes (Cancel or Esc: not). Checks set answer, so nothing opens.
void ask(juce::Component* owner, const juce::String& question, const juce::String& yes, std::function<void()> then);
inline std::function<bool(const juce::String& question)> answer;

// Plugin editor windows, each on its own: they stay open whatever popout or page they were opened
// from, and close when their section goes (removed, or its stack rebuilt) or Faider closes.
class Editors : private juce::ChangeListener {
public:
    explicit Editors(Model& model);
    ~Editors() override;
    // Opens (or brings to the front) the editor of a section. False, with the model's error, if
    // it couldn't open.
    bool open(uint32_t node, uint32_t slot, const juce::String& title);
    size_t count() const { return windows_.size(); }
    bool isOpen(uint32_t node, uint32_t slot) const;
    void closeAll();

private:
    struct Window;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    Model& model_;
    std::vector<std::unique_ptr<Window>> windows_;
};

class Look : public juce::LookAndFeel_V4 {
public:
    Look();
    void applyColours();  // (again after a theme is chosen)
    void drawLinearSlider(juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                          juce::Slider::SliderStyle, juce::Slider&) override;
    // A knob: a ring, lit from its middle (a pan's centre) to where it points.
    void drawRotarySlider(juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
};

// A column (or row) of round LEDs on a dB scale: green to -18, yellow to -6, red above.
class LedMeter : public juce::Component {
public:
    void setLevel(float gain);
    void paint(juce::Graphics&) override;
    float level() const { return level_; }

private:
    float level_ = 0.0f;
};

// A strip's meter: a bar on a dB scale (-60 to 0 dBFS; more room near the top), green to -18,
// yellow to -6, red above; two side by side for a stereo strip (after its pan, so panning shows);
// the scale's marks beside them; each side's peak held 1.5 s; a clip light each (0 dBFS) that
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
    static constexpr int kWidth = 38;  // the bars and their scale

private:
    float level_[2] = {0.0f, 0.0f}, holdDb_[2] = {-120.0f, -120.0f}, maxDb_ = -120.0f;
    juce::uint32 holdAt_[2] = {0, 0};
    bool clipped_[2] = {false, false}, stereo_ = false;
};
// The desk: the whole console on one page, in the order sound flows. Sources on the left, then the
// channel strips, the buses and the outputs, with the routes between them drawn as wires. Click a
// source (or a strip's output jack), then the strip it should feed: the route is made (or, if it's
// there already, taken away). Each strip's sections open from its FX button, and a Pads or Tape
// source's controls open from the source. The tools (devices, plugins, MIDI, settings) are in the
// Tools menu.
class StackView;

class MixerView : public juce::Component, public juce::DragAndDropContainer, private juce::ChangeListener, private juce::Timer {
public:
    explicit MixerView(Model& model, Editors* editors = nullptr);
    // ---- adding sections by drag and drop ----
    // The Sections list beside the desk: every built-in, extension and plugin Faider knows. Drag one
    // onto a strip and it's added as that strip's last section. Plugin files (.vst3, .clap, .lv2)
    // dropped from Explorer onto a strip are scanned (out of process), listed, and added to it; onto
    // the list, they're only listed.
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
    ~MixerView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void rebuild();
    // For checks: the strip controls by node.
    juce::Slider* fader(uint32_t node);
    juce::Slider* pan(uint32_t node);
    juce::Button* mute(uint32_t node);
    juce::Button* solo(uint32_t node);
    StripMeter* meter(uint32_t node);
    juce::Label* loudness(uint32_t node);
    juce::ComboBox& sceneBox() { return scene_; }
    juce::Button* fxButton(uint32_t node);
    juce::Button& undoButton() { return undo_; }
    juce::Button& redoButton() { return redo_; }
    // The strips left to right (channels, then buses, then outputs).
    std::vector<uint32_t> stripOrder() const;
    // The sources top to bottom.
    std::vector<uint32_t> sourceOrder() const;
    // Moves a strip (or a source) to a place among its own kind (0: leftmost, or topmost), as
    // dragging it there does.
    void moveStrip(uint32_t node, int index);
    // The track a route's wire runs along above the strips (0: the lowest), or -1. Wires whose
    // stretches overlap get tracks of their own, so none lies on another.
    int trackOf(uint32_t from, uint32_t to) const;
    // A strip's or source's menu (right-click on it).
    void showStripMenu(uint32_t node);
    // Ducking from the strip menu: target down while key sounds (again: not), and how deep.
    void toggleDuck(uint32_t key, uint32_t target);
    void setDuckDepth(uint32_t target, float db);
    // Meters and loudness read again (the view's timer does it 30 times a second).
    void updateMeters();
    // A strip's features: its sections slide out beside it, inside the desk (the strips to its right
    // move over); pressing FX again, or Close, slides them back. One strip's at a time.
    void openSections(uint32_t node);
    void closeSections();
    StackView* drawer() { return drawer_.get(); }  // the sections slid out, or null
    uint32_t drawerNode() const { return drawerNode_; }
    void settle();  // the slide finished at once (checks; the timer otherwise does it over ~150 ms)
    // A Pads or Tape source's controls in a window of their own (one per source: again, to the
    // front; closed when the source goes; where it was is kept for next time).
    void openPlayer(uint32_t node);
    size_t playerWindows() const { return players_.size(); }
    void closePlayer(uint32_t node);
    // How a player is shown (its own window by default; checks catch it instead, so nothing opens).
    std::function<void(std::unique_ptr<juce::Component>, juce::Rectangle<int> screenArea)> showPopout;
    // What the Tools menu opens ("devices", "plugins", "midi", "settings").
    std::function<void(const juce::String& tool)> onTool;
    // Routing by clicks: the first click arms a node (a source, or a strip's output jack), the
    // second (on another) makes or takes away the route between them; the armed one again disarms.
    // Returns the model's error, if any.
    std::string click(uint32_t node);
    uint32_t armed() const { return armed_; }
    // Where a node is drawn (in the view), for checks; empty if it isn't.
    juce::Rectangle<int> nodeBounds(uint32_t node) const;
    juce::Button* playerButton(uint32_t node);
    juce::Button& toolsButton() { return tools_; }
    void showAddMenu(const std::string& kind);
    // The apps using audio now, as the add menu lists them: (name, exe), one each, by name.
    std::vector<std::pair<std::string, std::string>> appChoices();
    juce::ComboBox& glideBox() { return glide_; }
    juce::Button& recallButton() { return recall_; }
    void saveScene(const std::string& name);
    void deleteScene(const std::string& name);  // asked first (right-click Recall, or Find)
    void refreshScenes();
    void mouseDown(const juce::MouseEvent&) override;
    // Simple: each strip only On/Off, its volume (%) and what it's doing; wires lit while they carry
    // sound; no sections, pan, recording or routing. Pro: the whole desk. Kept in settings ("mode").
    void setSimple(bool simple);
    bool simple() const { return simple_; }
    juce::Button& simpleButton() { return simpleKey_; }
    juce::Button& proButton() { return proKey_; }
    // What a node is doing ("Playing", "Silent", "Off": muted), and whether a route carries sound,
    // from the last meter reading.
    juce::String activity(uint32_t node) const;
    bool carrying(uint32_t from) const;
    juce::Label* stateLabel(uint32_t node);
    // MIDI map mode (Ctrl+L): over the desk, click a fader, pan or mute, then move a control; the
    // same again or Esc cancels learning, right-click clears, Esc (or Ctrl+L) ends it.
    void setMapping(bool on);
    bool mapping() const { return map_ != nullptr; }
    void mapPick(uint32_t node, const std::string& action, bool menu = false);  // (as a click there)
    size_t mapTargets() const;                                                  // the controls outlined

private:
    struct Strip;
    struct Source;
    struct Desk;
    struct Wires;
    struct Palette;
    struct Scan;
    struct MapOverlay;
    std::unique_ptr<MapOverlay> map_;
    struct PlayerWindow;
    std::map<uint32_t, std::unique_ptr<PlayerWindow>> players_;
    std::unique_ptr<Palette> palette_;
    std::unique_ptr<StackView> drawer_;
    uint32_t drawerNode_ = 0;
    float drawerShown_ = 0.0f, drawerTarget_ = 0.0f;  // 0 shut .. 1 open
    void stepDrawer(float by);
    std::vector<std::unique_ptr<Scan>> scans_;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void updateSections(Strip& s);
    void updateHistory();
    void layOut();
    juce::Component* view(uint32_t node) const;
    juce::Point<float> outPoint(uint32_t node) const;
    juce::Point<float> inPoint(uint32_t node) const;
    juce::Path wirePath(uint32_t from, uint32_t to) const;
    std::map<std::pair<uint32_t, uint32_t>, int> tracks_;
    std::map<uint32_t, int> risers_;  // a source's: the x its wires go up at
    int stripTop_ = 64;
    Model& model_;
    Editors* editors_;
    std::unique_ptr<Desk> desk_;
    std::unique_ptr<Wires> wires_;
    juce::Viewport viewport_;
    std::vector<std::unique_ptr<Source>> sources_;
    std::vector<std::unique_ptr<Strip>> strips_;
    std::string shape_;  // what the strips were built from
    uint32_t armed_ = 0;
    juce::ComboBox scene_, glide_;
    juce::TextButton save_, recall_, undo_, redo_, tools_;
    juce::TextButton addSource_, addChannel_, addBus_, addOutput_;
    juce::TextButton simpleKey_, proKey_;
    bool simple_ = false;
    std::map<uint32_t, float> levels_;  // each node's last level (gain)
    std::string activity_;               // what was lit (wires drawn again when it changes)
    void applyMode();                    // shows and hides what the mode has
    void styleMute(Strip& s);
    std::unique_ptr<juce::FileChooser> chooser_;  // (an AutoEq file for Headphone EQ)
};
class StackView : public juce::Component, private juce::ChangeListener, private juce::Timer {
public:
    // node 0: whichever strip is selected; otherwise always that one (a strip's popout). Editors:
    // where plugin windows go (they outlive this view); null: its own (closed with it).
    explicit StackView(Model& model, uint32_t node = 0, Editors* editors = nullptr);
    uint32_t target() const { return fixed_ ? fixed_ : model_.selected(); }
    ~StackView() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void rebuild();
    // For checks.
    juce::ComboBox& addBox() { return add_; }
    juce::ComboBox& presetBox() { return preset_; }
    juce::Slider* paramSlider(uint32_t slot, uint32_t param);
    juce::ComboBox* paramChoice(uint32_t slot, uint32_t param);
    juce::Button* bypassButton(uint32_t slot);
    juce::Button* editButton(uint32_t slot);
    size_t slotCount() const { return slots_.size(); }
    size_t editorsOpen() const { return editors_->count(); }
    void closeEditors() { editors_->closeAll(); }
    // A Close button in its header, for when it slides out of the desk.
    void setOnClose(std::function<void()> close);
    juce::Button& closeButton() { return close_; }

private:
    struct Slot;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    Model& model_;
    uint32_t fixed_ = 0;
    std::unique_ptr<Editors> ownEditors_;
    Editors* editors_;
    juce::Label title_;
    juce::ComboBox add_, preset_, key_;
    juce::TextButton remove_, close_;
    std::function<void()> onClose_;
    juce::Viewport viewport_;
    juce::Component content_;
    std::vector<std::unique_ptr<Slot>> slots_;
    std::vector<std::string> modifierIds_, keyIds_;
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
    juce::Label clockRate_;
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

// Tape: one Tape source's playlist and its transport (it opens from the source on the desk).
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

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override {
        if (isShowing()) refresh();  // (a page not on screen isn't read again: some reads are slow)
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    Model& model_;
    uint32_t node_;
    juce::Label title_;
    juce::TextButton add_{TRANS("Add files...")}, play_{TRANS("Play")}, pause_{TRANS("Pause")}, next_{TRANS("Next")}, clear_{TRANS("Clear")};
    juce::Label position_;
    std::vector<std::unique_ptr<juce::Label>> items_;
    std::string shape_;
    std::unique_ptr<juce::FileChooser> chooser_;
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
    juce::Button& controlPanelButton() { return panel_; }
    juce::Button& restartButton() { return restart_; }
    juce::Label& clockNote() { return note_; }
    juce::ComboBox& cableRateBox() { return cableRate_; }
    juce::ComboBox& cableLatencyBox() { return cableLatency_; }
    juce::Button& cableApplyButton() { return cableApply_; }
    juce::Label& cableNote() { return cableNote_; }
    size_t streamRows() const { return streams_.size(); }

private:
    void timerCallback() override;
    void choose();
    void updateCable();
    void fillClocks();  // (again whenever the connected devices change: only those are listed)
    AudioSystem& system_;
    int ticks_ = 0;
    std::vector<AudioSystem::Clock> clocks_;
    std::vector<AudioSystem::Stream> streams_;
    juce::Label clockTitle_, streamsTitle_, cableTitle_, note_, cableNote_, rateLabel_, blockLabel_, asioLabel_;
    juce::ComboBox clock_, rate_, block_, asioBuffer_, cableRate_, cableLatency_;
    juce::TextButton panel_, restart_, cableApply_;
    AudioSystem::Cable cable_;
    int cableChecks_ = 0;
    juce::Rectangle<int> streamsArea_;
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
    static const std::vector<std::pair<const char*, juce::String>>& fixedKeys();

private:
    struct Row;
    juce::Rectangle<int> fixedArea_;
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void set(size_t index);  // the row's choices, to the controller
    Model& model_;
    juce::TextButton add_;
    juce::Label empty_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string shape_;
    int capturing_ = -1;
};

// Settings > Automation. OSC: the port Faider listens on, where changes go (with meters if wanted),
// what came in. OBS: the connection (the password is never kept) and its rules, with forms for the
// two common ones (an OBS scene recalls a Faider scene; a strip's mute mutes an OBS input).
class AutomationView : public juce::Component, private juce::Timer {
public:
    explicit AutomationView(Model& model);
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    // The console's: the OSC port now, and changing it (empty: done; else why not).
    std::function<int()> oscPort;
    std::function<std::string(int port)> setOscPort;
    // And whether other devices (a tablet) may send it OSC, and changing that.
    std::function<bool()> oscNetwork;
    std::function<std::string(bool on)> setOscNetwork;
    // And whether OSC is listening at all, and switching it.
    std::function<bool()> oscOn;
    std::function<std::string(bool on)> setOscOn;
    juce::ToggleButton& oscOnToggle() { return oscOn_; }
    juce::ToggleButton& networkToggle() { return network_; }
    juce::String addressText() const { return address_.getText(); }
    // For checks.
    juce::TextEditor& portBox() { return port_; }
    juce::Button& applyPortButton() { return applyPort_; }
    juce::TextEditor& targetHostBox() { return host_; }
    juce::TextEditor& targetPortBox() { return targetPort_; }
    juce::ComboBox& metersBox() { return meters_; }
    juce::Button& addTargetButton() { return addTarget_; }
    size_t targets() const { return targets_.size(); }
    juce::Button* removeTargetButton(size_t i);
    juce::String monitorText() const { return monitor_.getText(); }
    juce::TextEditor& obsHostBox() { return obsHost_; }
    juce::TextEditor& obsPasswordBox() { return obsPassword_; }
    juce::Label& obsStateLabel() { return obsState_; }
    juce::TextEditor& obsSceneBox() { return obsScene_; }
    juce::ComboBox& faiderSceneBox() { return faiderScene_; }
    juce::Button& addSceneRuleButton() { return addSceneRule_; }
    juce::ComboBox& stripBox() { return strip_; }
    juce::TextEditor& obsInputBox() { return obsInput_; }
    juce::Button& addMuteRuleButton() { return addMuteRule_; }
    size_t rules() const { return rules_.size(); }
    juce::String ruleText(size_t i) const;
    juce::Button* removeRuleButton(size_t i);

private:
    struct Row;
    void timerCallback() override {
        if (isShowing()) refresh();  // (a page not on screen isn't read again: some reads are slow)
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    Model& model_;
    juce::Label oscTitle_, obsTitle_, targetsTitle_, monitorTitle_, rulesTitle_, portLabel_, monitor_, obsState_, address_;
    juce::ToggleButton network_, oscOn_;
    juce::TextEditor port_, host_, targetPort_, obsHost_, obsPort_, obsPassword_, obsScene_, obsInput_;
    juce::TextButton applyPort_, addTarget_, connect_, addSceneRule_, addMuteRule_;
    juce::ComboBox meters_, faiderScene_, strip_;
    std::vector<std::unique_ptr<Row>> targets_, rules_;
    std::vector<uint32_t> stripIds_;
    std::string shape_;
};

// Settings > Macros: each macro's steps (scene, mute, volume, wait, pad, record, another macro) and
// what runs it besides its Run button (an app, a device, a level held, a time, a scene).
class MacrosView : public juce::Component, private juce::Timer {
public:
    explicit MacrosView(Model& model);
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    void select(const std::string& name);
    const std::string& selected() const { return selected_; }
    // For checks.
    juce::TextEditor& nameBox() { return newName_; }
    juce::Button& newButton() { return add_; }
    size_t macros() const { return list_.size(); }
    juce::Button& runButton() { return run_; }
    juce::Button& removeButton() { return remove_; }
    juce::ComboBox& stepKindBox() { return stepKind_; }
    juce::ComboBox& stepTargetBox() { return stepTarget_; }
    juce::TextEditor& stepValueBox() { return stepValue_; }
    juce::Button& addStepButton() { return addStep_; }
    size_t steps() const { return steps_.size(); }
    juce::String stepText(size_t i) const;
    juce::Button* removeStepButton(size_t i);
    juce::ComboBox& triggerKindBox() { return trigKind_; }
    juce::ComboBox& triggerTargetBox() { return trigTarget_; }
    juce::TextEditor& triggerValueBox() { return trigValue_; }
    juce::Button& addTriggerButton() { return addTrigger_; }
    size_t triggers() const { return triggerRows_.size(); }
    juce::String triggerText(size_t i) const;
    juce::Button* removeTriggerButton(size_t i);
    juce::Label& titleLabel() { return title_; }  // double-click: rename
    juce::ToggleButton& momentaryButton() { return momentary_; }
    juce::Button& hotkeyButton() { return hotkey_; }
    void editStep(size_t i);           // back in the boxes; Add becomes Save
    void moveStep(size_t i, int by);   // up (-1) or down (1)
    bool keyPressed(const juce::KeyPress& key) override;  // the hotkey, while capturing

private:
    struct Row;
    void timerCallback() override {
        if (isShowing()) refresh();  // (a page not on screen isn't read again: some reads are slow)
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    void focusLost(FocusChangeType) override;
    int hotkeyIndex() const;  // the selected macro's hotkey in the controller's list, or -1
    int editing_ = -1;        // the step being changed
    bool capturing_ = false;
    juce::ToggleButton momentary_;
    juce::TextButton hotkey_;
    void fillStepTargets();
    void fillTriggerTargets();
    Json stepsOf(const std::string& name);
    juce::String describeStep(const Json& step) const;
    juce::String describeTrigger(const Json& trigger) const;
    juce::String nameOf(uint32_t node) const;
    Model& model_;
    std::string selected_, shape_;
    std::vector<std::unique_ptr<juce::TextButton>> list_;
    juce::TextEditor newName_, stepValue_, trigValue_;
    juce::TextButton add_, run_, remove_, addStep_, addTrigger_;
    juce::Label title_, stepsTitle_, triggersTitle_, empty_;
    juce::ComboBox stepKind_, stepTarget_, trigKind_, trigTarget_;
    std::vector<Json> stepTargets_, trigTargets_;  // what each target item stands for
    std::vector<std::unique_ptr<Row>> steps_, triggerRows_;
    std::vector<size_t> triggerIndex_;  // each row's place in the controller's list
};

class SessionStore;

// Settings > Mix: save the mix by name; open a saved one; go back to an earlier version (the mix as
// it is is kept as a version first, so that can be undone the same way).
class MixView : public juce::Component, private juce::Timer {
public:
    explicit MixView(Model& model);
    void setStore(SessionStore* store);  // the console's (without one there's nothing to show)
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    // For checks.
    juce::TextEditor& nameBox() { return name_; }
    juce::Button& saveAsButton() { return saveAs_; }
    size_t savedMixes() const { return saved_.size(); }
    juce::String savedName(size_t i) const;
    juce::Button* openButton(size_t i);
    juce::Button* removeButton(size_t i);
    size_t versions() const { return history_.size(); }
    juce::String versionText(size_t i) const;
    juce::Button* restoreButton(size_t i);
    // The mix as a file anywhere (Export...), and a mix from one (Import...: this one kept as a
    // version first). Empty: done; else why not.
    juce::String exportTo(const juce::File& file);
    juce::String importFrom(const juce::File& file);

private:
    struct Row;
    void timerCallback() override {
        if (isShowing()) refresh();  // (a page not on screen isn't read again: some reads are slow)
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    std::string open(const Json& session);  // empty: opened; else why not
    Model& model_;
    SessionStore* store_ = nullptr;
    juce::Label savedTitle_, historyTitle_, empty_;
    juce::TextEditor name_;
    juce::TextButton saveAs_, export_, import_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::vector<std::unique_ptr<Row>> saved_, history_;
    juce::Component historyList_;
    juce::Viewport historyView_;
    std::string shape_;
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

// The activation light (the controller's "light"): grey off, dim green with a mic live, bright
// green while talking; a red ring while recording, a blue centre while push to talk is held.
struct Light {
    bool live = false, talking = false, recording = false, held = false;
    static Light of(const Json& j);
    static Light now(Model& model);  // (asked of the controller)
    bool operator==(const Light&) const = default;
};
void paintLight(juce::Graphics& g, juce::Rectangle<float> area, const Light& light);
namespace lightSettings {  // where it shows (Settings > Light)
bool screen();
bool tray();
bool vr();
juce::String midiDevice();
int note(const char* signal);  // "live", "talking", "recording", "held": 0..127, or -1 (none)
}  // namespace lightSettings

// The light on screen: a small dot on top of everything, never taking the keyboard. Drag to move.
class LightDot : public juce::Component, private juce::Timer {
public:
    explicit LightDot(Model& model);
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    std::function<void(juce::Point<int>)> onMoved;
    const Light& light() const { return light_; }
    void tick();  // read it now (the timer does, 20 times a second)
    static constexpr int kSize = 30;

private:
    void timerCallback() override { tick(); }
    Model& model_;
    Light light_;
    juce::ComponentDragger dragger_;
};

// Settings > Light: where the light shows, and a controller's LEDs for each signal.
class LightView : public juce::Component, private juce::Timer {
public:
    explicit LightView(Model& model);
    void refresh();  // (the MIDI outputs listed again)
    void resized() override;
    void paint(juce::Graphics&) override;
    std::function<void(bool on)> onScreen;  // the dot shown or hidden
    std::function<void()> onTray, onVr, onMidi;  // changed: applied
    std::function<std::vector<std::string>()> midiOutputs;
    juce::ToggleButton& screenButton() { return screen_; }
    juce::ToggleButton& trayButton() { return tray_; }
    juce::ToggleButton& vrButton() { return vr_; }
    juce::ComboBox& midiBox() { return midi_; }
    juce::TextEditor& noteBox(size_t i) { return *notes_[i]; }

private:
    void timerCallback() override;
    Model& model_;
    Light shown_;
    juce::Label title_, showLabel_, midiLabel_;
    juce::ToggleButton screen_, tray_, vr_;
    juce::ComboBox midi_;
    std::array<std::unique_ptr<juce::Label>, 4> noteLabels_;
    std::array<std::unique_ptr<juce::TextEditor>, 4> notes_;
    juce::Rectangle<int> preview_;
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
    // The activation light in a row at the top (the SteamVR badge's, with Settings > Light: In SteamVR).
    void setShowLight(bool on);
    bool showsLight() const { return showLight_; }

private:
    bool showLight_ = false;
    Light light_;
    int top() const;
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

// Settings > Apps: app rules. A program that plays without a channel gets one, routed to the bus or
// output its rule names.
class AppsView : public juce::Component, private juce::Timer {
public:
    explicit AppsView(Model& model);
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    size_t rows() const { return rows_.size(); }
    juce::Button& addButton() { return add_; }
    juce::Button* removeButton(size_t i);
    juce::String rowText(size_t i) const;

private:
    struct Row;
    void timerCallback() override {
        if (isShowing()) refresh();  // (a page not on screen isn't read again: some reads are slow)
    }
    void visibilityChanged() override {
        if (isShowing()) refresh();
    }
    void showAddMenu();
    Model& model_;
    juce::TextButton add_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string shape_;
};

// Settings > Mix-minus: the main mix; per strip, Minus (an output with the main mix but that guest,
// for their call) and a stem (Voice, Music or Game: an output each). Build makes the outputs.
class MixMinusView : public juce::Component {
public:
    explicit MixMinusView(Model& model);
    void refresh();
    void resized() override;
    void paint(juce::Graphics&) override;
    void setMain(uint32_t node);
    // For checks.
    size_t rows() const { return rows_.size(); }
    juce::ToggleButton& minus(size_t i) { return rows_[i]->minus; }
    juce::ComboBox& stem(size_t i) { return rows_[i]->stem; }
    uint32_t rowNode(size_t i) const { return rows_[i]->node; }
    juce::Button& buildButton() { return build_; }
    juce::Label& resultLabel() { return result_; }

private:
    struct Row {
        uint32_t node = 0;
        juce::Label name;
        juce::ToggleButton minus;
        juce::ComboBox stem;
    };
    Model& model_;
    juce::Label mainLabel_, result_;
    juce::ComboBox main_;
    std::vector<uint32_t> mains_;
    std::vector<std::unique_ptr<Row>> rows_;
    juce::TextButton build_;
};

// Settings > Setup: four answers (where you listen, your microphones, the cable apps hear you on,
// programs), then Build adds that mix.
class SetupView : public juce::Component {
public:
    explicit SetupView(Model& model);
    void refresh();  // what's connected and playing now
    void resized() override;
    void paint(juce::Graphics&) override;
    juce::Button& buildButton() { return build_; }
    juce::Label& resultLabel() { return result_; }
    // For checks: column 0..3, its choices.
    size_t choices(int column) const { return columns_[column].size(); }
    juce::ToggleButton& choice(int column, size_t i) { return *columns_[column][i].button; }

private:
    struct Choice {
        std::unique_ptr<juce::ToggleButton> button;
        std::string id, name;  // a device's id, or an app's exe; its name
    };
    Model& model_;
    juce::Label titles_[4], result_;
    std::vector<Choice> columns_[4];
    juce::TextButton build_;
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

// Settings > General: the interface's language (from the next start), and where the settings are kept.
class SettingsView : public juce::Component {
public:
    SettingsView();
    void resized() override;
    void paint(juce::Graphics&) override;
    juce::ComboBox& languageBox() { return language_; }
    juce::ToggleButton& warnMutedButton() { return warnMuted_; }
    juce::ComboBox& zoomBox() { return zoom_; }
    juce::ToggleButton& startWithWindowsButton() { return startWithWindows_; }
    juce::ToggleButton& steamVrButton() { return steamVr_; }
    juce::Label& boostLabel() { return boostState_; }
    void showBoost();  // Windows audio's priority now
    juce::ComboBox& recordFormatBox() { return recordFormat_; }
    juce::Label& ffmpegLabel() { return ffmpegState_; }
    void showFfmpeg();  // where ffmpeg is, or not found
    // Updates: asks GitHub (quiet: only a newer version is said, and onNewVersion called).
    void checkUpdates(bool quiet);
    void showRelease(const update::Release& latest, const juce::String& error, bool quiet = false);
    std::function<void(const juce::String& version)> onNewVersion;
    juce::ToggleButton& updateCheckButton() { return updateCheck_; }
    juce::Label& updateLabel() { return updateState_; }
    juce::Button& downloadButton() { return download_; }
    // Zoom (percent, from the settings), applied to every window.
    static void applyZoom();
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
    juce::Label zoomLabel_, startLabel_, boostLabel_, boostState_;
    juce::ComboBox zoom_, theme_;
    juce::Label themeLabel_;
    juce::ToggleButton tips_;
    juce::TextButton tipsAgain_;

public:
    juce::ComboBox& themeBox() { return theme_; }
    juce::ToggleButton& tipsButton() { return tips_; }
    juce::Button& tipsAgainButton() { return tipsAgain_; }

private:
    juce::ToggleButton startWithWindows_, steamVr_;
    juce::TextButton boost_, unboost_, restart_, report_;
    juce::ToggleButton pin_;  // the boost holds audiodg to the last core too
    juce::Label reportLabel_, reportState_;
    juce::ToggleButton warnMuted_;  // talking into a muted mic: a notice
    juce::Label noticesLabel_;
    juce::OwnedArray<juce::ToggleButton> notices_;  // a switch per kind of corner notice
    juce::Label languageLabel_, note_, keptLabel_, kept_;
    juce::ComboBox language_;
    juce::TextButton openFolder_;
    juce::Label recordLabel_, ffmpegLabel_, ffmpegState_;
    juce::ComboBox recordFormat_;
    juce::TextButton pickFfmpeg_, pathFfmpeg_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::Label updateLabel_, updateState_;
    juce::ToggleButton updateCheck_;
    juce::TextButton checkNow_, download_;
    update::Release latest_;
    update::Checker checker_;
};

// Every setting in one window, a page each, chosen on the left: General, Audio, Devices, Plugins,
// MIDI. The pages are the console's own views (kept while the window is shut).
class SettingsPanel : public juce::Component {
public:
    SettingsPanel();
    // A page: its id ("general", "audio"...), its title, and its view (null: not available here).
    void addPage(const juce::String& id, const juce::String& title, juce::Component* view);
    void setPageView(const juce::String& id, juce::Component* view);
    void show(const juce::String& id);
    juce::String page() const { return current_; }
    juce::Button* pageButton(const juce::String& id);
    TipBar& tip() { return tip_; }
    void resized() override;
    void paint(juce::Graphics&) override;

private:
    TipBar tip_;
    struct Page {
        juce::String id, title;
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
    // kind: "devices", "clip", "scenes", "macros", "undo" (its setting); problem: in red.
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

// The console's window: the desk, and a status line. The tools open in windows of their own.
class MainComponent : public juce::Component, private juce::ChangeListener {
public:
    MainComponent(Model& model, std::string scanTool, std::string info);
    ~MainComponent() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    // Ctrl+Z undo, Ctrl+Y or Ctrl+Shift+Z redo, Ctrl+K find.
    bool keyPressed(const juce::KeyPress&) override;
    void openPalette();
    Palette& palette() { return palette_; }
    Notices& notices() { return notices_; }
    TipBar& tip() { return tip_; }  // the desk's tip ("mixer"), offered once the window shows
    MixerView& mixer() { return mixer_; }
    Editors& editors() { return editors_; }
    DevicesView& devices() { return devices_; }
    PluginsView& plugins() { return plugins_; }
    MidiView& midi() { return midi_; }
    SettingsView& settings() { return settings_; }
    SettingsPanel& settingsPanel() { return settingsPanel_; }
    HotkeysView& hotkeys() { return hotkeys_; }
    AutomationView& automation() { return automation_; }
    MacrosView& macros() { return macros_; }
    AppsView& apps() { return apps_; }
    SetupView& setup() { return setup_; }
    MixMinusView& mixMinus() { return mixMinus_; }
    PreflightView& preflight() { return preflight_; }
    MixView& mix() { return mix_; }
    LightView& lightPage() { return lightPage_; }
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
    Editors editors_;
    MixerView mixer_;
    DevicesView devices_;
    PluginsView plugins_;
    MidiView midi_;
    SettingsView settings_;
    HotkeysView hotkeys_;
    AutomationView automation_;
    MacrosView macros_;
    AppsView apps_;
    SetupView setup_;
    MixMinusView mixMinus_;
    PreflightView preflight_;
    MixView mix_;
    LightView lightPage_;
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
