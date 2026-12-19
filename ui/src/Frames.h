#pragma once

// Faider's own top-level windows: the title bar in Faider's colours, and plugin windows.

#include "Model.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace faider::ui {

// A window's title bar (Windows' own, so snapping and its buttons work as anywhere) in the theme's
// colours: dark, the background colour behind the title (Windows 11; Windows 10 gets dark only).
// Again after the theme changes, or if the window's native handle is made anew.
void themeTitleBar(juce::Component& window);

// A plugin's own editor in a window of its own. Along its top, what it works on: the strip (in
// its colour), the section and its place in the strip ("3 of 5"), In (bypass), and the level
// after it. The window's title says the same ("Voice › Pro-Q 3"). It follows its section: moved,
// or the strip's other sections changed, it stays open on it; the section removed, or its strip
// gone, it closes. The plugin may resize it (its own size menu or corner grip).
class PluginWindows : private juce::ChangeListener {
public:
    // shown false: the windows are made but never put on screen (for checks: nothing takes focus).
    explicit PluginWindows(Model& model, bool shown = true);
    ~PluginWindows() override;
    // Opens (or brings to the front) the editor of a strip's section. False, with the model's
    // error, if it didn't open.
    bool open(uint32_t node, uint32_t slot);
    void closeAll();
    // Each window to its section again (the model calls this when anything changes).
    void follow();

    // For checks.
    size_t count() const { return windows_.size(); }
    juce::String title(size_t i) const;
    juce::String header(size_t i) const;  // "Voice  3 of 5  Big Plugin"
    uint32_t slot(size_t i) const;
    juce::Button* inButton(size_t i);
    juce::Component* content(size_t i);  // (what's inside its title bar)

private:
    struct Window;
    void changeListenerCallback(juce::ChangeBroadcaster*) override { follow(); }
    Model& model_;
    bool shown_;
    std::vector<std::unique_ptr<Window>> windows_;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);  // (a window closed: taken away later, if these still are)
};

}  // namespace faider::ui
