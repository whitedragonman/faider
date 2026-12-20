#include "Frames.h"
#include "Views.h"

#include "faider/modifiers/Stack.h"

#include <juce_gui_extra/juce_gui_extra.h>

#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

#include <algorithm>
#include <optional>

using namespace juce;

namespace faider::ui {

namespace {
COLORREF colorRef(Colour c) { return RGB(c.getRed(), c.getGreen(), c.getBlue()); }

String str(const Json& j, const char* key) { return String::fromUTF8(j.value(key, std::string()).c_str()); }

void useSoftwareRenderer(ComponentPeer* peer) {
    if (!peer) return;
    if (const int software = peer->getAvailableRenderingEngines().indexOf("Software Renderer"); software >= 0) peer->setCurrentRenderingEngine(software);
}

// The plugin's view goes into a native window of its own, a child of the plugin window (as JUCE's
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

void themeTitleBar(Component& window) {
    auto* peer = window.getPeer();
    if (!peer) return;
    const HWND hwnd = static_cast<HWND>(peer->getNativeHandle());
    const BOOL dark = colours::background.getPerceivedBrightness() < 0.5f;
    const COLORREF caption = colorRef(colours::background), text = colorRef(colours::text), border = colorRef(colours::line);
    // (the attribute numbers: older SDKs don't name them; an older Windows ignores what it lacks)
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof(text));
}

// ---------------------------------------------------------------- one plugin window

struct PluginWindows::Window : DocumentWindow, private Timer {
    static constexpr int kHeader = 34, kMinWidth = 380;

    // What the plugin works on, along the top.
    struct Header : Component {
        Colour colour = colours::channel;
        Label strip, place, name;
        ToggleButton in{TRANS("In")};
        LedMeter meter;
        Header() {
            strip.setFont(Font(FontOptions(15.0f, Font::bold)));
            name.setFont(Font(FontOptions(15.0f)));
            place.setFont(Font(FontOptions(12.0f)));
            place.setColour(Label::textColourId, colours::dim);
            for (Component* c : std::initializer_list<Component*>{&strip, &place, &name, &in, &meter}) addAndMakeVisible(c);
        }
        void paint(Graphics& g) override {
            g.fillAll(colours::panel);
            g.setColour(colour);
            g.fillRect(0, 0, 5, getHeight());
            g.setColour(colours::line);
            g.drawHorizontalLine(getHeight() - 1, 0.0f, static_cast<float>(getWidth()));
        }
        void resized() override {
            auto b = getLocalBounds().reduced(8, 5).withTrimmedLeft(5);
            meter.setBounds(b.removeFromRight(14));
            b.removeFromRight(6);
            in.setBounds(b.removeFromRight(52));
            const auto width = [](const Label& l) {
                return GlyphArrangement::getStringWidthInt(l.getFont(), l.getText()) + 10;
            };
            strip.setBounds(b.removeFromLeft(std::min(width(strip), b.getWidth() / 2)));
            place.setBounds(b.removeFromLeft(std::min(width(place), b.getWidth() / 3)));
            name.setBounds(b);
        }
    };
    struct Body : Component {
        Header header;
        PluginHolder holder;
        juce::Rectangle<int> plugin;  // the plugin's size (logical)
        Body() {
            setOpaque(true);
            addAndMakeVisible(header);
            addAndMakeVisible(holder);
        }
        void paint(Graphics& g) override { g.fillAll(colours::background); }
        void resized() override {
            auto b = getLocalBounds();
            header.setBounds(b.removeFromTop(kHeader));
            holder.setBounds(b.removeFromLeft(std::max(1, plugin.getWidth())).withHeight(std::max(1, plugin.getHeight())));
        }
    };

    Model& model;
    const uint32_t node;
    const uint64_t tag;
    uint32_t slot;
    modifiers::Modifier* modifier = nullptr;  // (whose editor is in it; compared, never used once replaced)
    Body body;
    std::pair<int, int> physical{0, 0};  // the plugin's window, in pixels, when last fitted
    std::function<void()> onClose;
    bool closing = false;  // (closed: shut, hidden, and taken away soon)
    std::optional<std::pair<bool, uint32_t>> set_;  // In as just set from here, and when
    // In as the section is now, or as just set here while the audio thread catches up (half a second).
    void showIn(bool in) {
        if (set_) {
            if (set_->first == in || Time::getMillisecondCounter() - set_->second > 500) set_.reset();
            else in = set_->first;
        }
        body.header.in.setToggleState(in, dontSendNotification);
    }

    Window(Model& m, uint32_t n, uint64_t t, uint32_t s, bool shown)
        : DocumentWindow({}, colours::background, DocumentWindow::closeButton | DocumentWindow::minimiseButton), model(m), node(n), tag(t), slot(s) {
        setUsingNativeTitleBar(true);
        body.plugin = {0, 0, kMinWidth, 200};
        body.setSize(kMinWidth, 200 + kHeader);
        setContentNonOwned(&body, true);
        centreWithSize(getWidth(), getHeight());
        themeTitleBar(*this);
        if (shown) setVisible(true);
        useSoftwareRenderer(getPeer());
        body.header.in.onClick = [this] {
            // (the toggle has flipped: that's the section's state from now; the audio thread takes
            // it at its next block, so the model may say the old state for a moment)
            const bool in = body.header.in.getToggleState();
            set_ = {in, Time::getMillisecondCounter()};
            model.setBypassed(node, slot, !in);
        };
        startTimerHz(20);
    }
    ~Window() override { shut(); }
    // Its editor shut, if it's still the section's (a replaced one was shut by the controller).
    void shut() {
        if (auto* now = model.controller().modifier(node, slot); now && now == modifier && now->editorOpen()) now->closeEditor();
        modifier = nullptr;
    }
    void closeButtonPressed() override {
        if (onClose) onClose();
    }

    // To its section again: where it is now, what it's called, its strip's name and colour. The
    // section rebuilt (moved, or the strip's sections edited): its editor opened again here. False:
    // the section's gone, or its editor wouldn't open.
    bool follow() {
        if (closing) return true;  // (going anyway)
        const auto n = model.node(node);
        if (!n) return false;
        const Json slots = model.stack(node).value("slots", Json::array());
        std::optional<uint32_t> at;
        for (size_t i = 0; i < slots.size(); ++i)
            if (slots[i].value("tag", uint64_t{0}) == tag) at = static_cast<uint32_t>(i);
        if (!at) return false;
        slot = *at;
        const Json& s = slots[slot];
        auto& h = body.header;
        h.colour = colours::forNode(*n);
        h.strip.setText(str(*n, "name"), dontSendNotification);
        h.place.setText(TRANS("%1 of %2").replace("%1", String(slot + 1)).replace("%2", String(static_cast<int>(slots.size()))), dontSendNotification);
        h.name.setText(str(s, "name"), dontSendNotification);
        showIn(!s.value("bypassed", false));
        h.resized();
        h.repaint();
        setName(str(*n, "name") + String::fromUTF8(" \xe2\x80\xba ") + str(s, "name"));
        auto* now = model.controller().modifier(node, slot);
        if (!now) return false;
        if (now == modifier && now->editorOpen()) return true;
        modifier = now;
        uint32_t w = 0, h2 = 0;
        if (!body.holder.handle() || !now->openEditor(body.holder.handle(), w, h2)) {
            modifier = nullptr;
            return false;
        }
        if (w > 0 && h2 > 0) fit(static_cast<int>(w), static_cast<int>(h2));
        return true;
    }

    // The window round the plugin's editor (its size in pixels: the screen's scale taken off).
    void fit(int width, int height) {
        float scale = Component::getApproximateScaleFactorForComponent(&body);
        if (!(scale > 0.0f)) scale = 1.0f;
        body.plugin = {0, 0, roundToInt(static_cast<float>(width) / scale), roundToInt(static_cast<float>(height) / scale)};
        body.setSize(std::max(body.plugin.getWidth(), kMinWidth), body.plugin.getHeight() + kHeader);
        setContentNonOwned(&body, true);
        body.resized();
        body.holder.updateHWNDBounds();
        physical = clientSize();
    }
    std::pair<int, int> clientSize() const {
        RECT r{};
        if (!body.holder.handle() || !GetClientRect(static_cast<HWND>(body.holder.handle()), &r)) return {0, 0};
        return {r.right - r.left, r.bottom - r.top};
    }

    void timerCallback() override {
        if (closing) return;
        auto* now = model.controller().modifier(node, slot);
        if (now && now == modifier) {
            body.header.meter.setLevel(now->level());
            showIn(!now->bypassed.load(std::memory_order_relaxed));  // (switched from the desk, MIDI or a hotkey too)
        }
        // The plugin resized its window (its size menu or corner grip): this one follows.
        if (const auto size = clientSize(); modifier && size.first > 0 && size.second > 0 && size != physical) fit(size.first, size.second);
    }
};

// ---------------------------------------------------------------- the windows

PluginWindows::PluginWindows(Model& model, bool shown) : model_(model), shown_(shown) { model_.addChangeListener(this); }

PluginWindows::~PluginWindows() {
    model_.removeChangeListener(this);
    windows_.clear();
}

void PluginWindows::closeAll() { windows_.clear(); }

bool PluginWindows::open(uint32_t node, uint32_t slot) {
    const Json slots = model_.stack(node).value("slots", Json::array());
    if (slot >= slots.size() || !slots[slot].value("editor", false)) {
        model_.report("no plugin window there");
        return false;
    }
    const uint64_t tag = slots[slot].value("tag", uint64_t{0});
    for (auto& w : windows_)
        if (w->node == node && w->tag == tag && !w->closing) {
            if (shown_) {
                w->setMinimised(false);
                w->toFront(true);
            }
            return true;
        }
    auto window = std::make_unique<Window>(model_, node, tag, slot, shown_);
    if (!window->follow()) {
        model_.report(TRANS("%1: window failed").replace("%1", str(slots[slot], "name")).toStdString());
        return false;
    }
    Window* raw = window.get();
    window->onClose = [this, raw, alive = std::weak_ptr<int>(alive_)] {
        // Its editor shut and the window hidden now (so it can be opened again at once), taken away
        // once out of its own handler.
        raw->closing = true;
        raw->shut();
        raw->setVisible(false);
        MessageManager::callAsync([this, raw, alive] {  // (not while in its own handler)
            if (alive.expired()) return;
            std::erase_if(windows_, [raw](const auto& w) { return w.get() == raw; });
        });
    };
    windows_.push_back(std::move(window));
    return true;
}

void PluginWindows::follow() {
    // A section gone (or its editor won't open again): its window goes too.
    std::erase_if(windows_, [](const auto& w) { return !w->follow(); });
}

String PluginWindows::title(size_t i) const { return i < windows_.size() ? windows_[i]->getName() : String(); }

String PluginWindows::header(size_t i) const {
    if (i >= windows_.size()) return {};
    const auto& h = windows_[i]->body.header;
    return h.strip.getText() + "  " + h.place.getText() + "  " + h.name.getText();
}

uint32_t PluginWindows::slot(size_t i) const { return i < windows_.size() ? windows_[i]->slot : 0; }

Component* PluginWindows::content(size_t i) { return i < windows_.size() ? &windows_[i]->body : nullptr; }

Button* PluginWindows::inButton(size_t i) { return i < windows_.size() ? &windows_[i]->body.header.in : nullptr; }

}  // namespace faider::ui
