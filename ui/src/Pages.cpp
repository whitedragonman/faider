// The Settings window's Appearance, Recording and Advanced pages.

#include "Views.h"

#include "Encode.h"
#include "Settings.h"
#include "Tuning.h"

namespace faider::ui {

using namespace juce;

namespace {
// A choice kept as a word in the settings.
void keep(ComboBox& box, const char* key, std::initializer_list<std::pair<const char*, String>> list, std::function<void()> then) {
    StringArray words;
    for (const auto& [word, label] : list) {
        words.add(word);
        box.addItem(label, words.size());
    }
    box.setSelectedId(std::max(0, words.indexOf(settings::get(key, words[0]))) + 1, dontSendNotification);
    box.onChange = [&box, key, words, then = std::move(then)] {
        settings::set(key, words[box.getSelectedId() - 1]);
        then();
    };
}
Rectangle<int> nextRow(Rectangle<int>& b, Label& label) {
    auto row = b.removeFromTop(30);
    b.removeFromTop(12);
    label.setBounds(row.removeFromLeft(160));
    return row;
}
}  // namespace

// ---------------------------------------------------------------- AppearanceView

AppearanceView::AppearanceView() {
    themeLabel_.setText(TRANS("Theme"), dontSendNotification);
    zoomLabel_.setText(TRANS("Zoom"), dontSendNotification);
    widthLabel_.setText(TRANS("Strip width"), dontSendNotification);
    panelLabel_.setText(TRANS("Plugin panel"), dontSendNotification);
    showLabel_.setText(TRANS("Strips show"), dontSendNotification);
    note_.setColour(Label::textColourId, colours::dim);
    const String chosen = settings::get("theme", "dark");
    int id = 1;
    for (const auto& [key, name] : colours::themes()) {
        theme_.addItem(TRANS(name), id);
        if (chosen == key) theme_.setSelectedId(id, dontSendNotification);
        ++id;
    }
    if (theme_.getSelectedId() == 0) theme_.setSelectedId(1, dontSendNotification);
    theme_.onChange = [this] {
        const int i = theme_.getSelectedItemIndex();
        if (i < 0) return;
        settings::set("theme", String(colours::themes()[static_cast<size_t>(i)].first));
        note_.setText(TRANS("Applies after restart"), dontSendNotification);
        restart_.setVisible(restartNow != nullptr);
    };
    restart_.setButtonText(TRANS("Restart now"));
    restart_.onClick = [this] {
        if (restartNow) restartNow();
    };
    for (int z : {75, 90, 100, 110, 125, 150, 175, 200}) zoom_.addItem(String(z) + "%", z);
    zoom_.setSelectedId(settings::getInt("zoom", 100), dontSendNotification);
    zoom_.onChange = [this] {
        settings::set("zoom", zoom_.getSelectedId());
        applyZoom();
    };
    auto desk = [this] {
        if (onDesk) onDesk();
    };
    keep(width_, "stripWidth", {{"auto", TRANS("Auto")}, {"narrow", TRANS("Narrow")}, {"medium", TRANS("Medium")}, {"wide", TRANS("Wide")}}, desk);
    keep(panel_, "panelHeight", {{"auto", TRANS("Auto")}, {"small", TRANS("Small")}, {"medium", TRANS("Medium")}, {"large", TRANS("Large")}}, desk);
    for (const auto& [part, label] : {std::pair<const char*, String>{"plugins", TRANS("Plugins")}, {"pan", TRANS("Pan")}, {"solo", TRANS("Solo")},
                                      {"record", TRANS("Record")}, {"loudness", TRANS("Loudness")}}) {
        auto* t = show_.add(new ToggleButton(label));
        t->setComponentID(part);
        const String key = "show." + String(part);
        t->setToggleState(settings::getInt(key, 1) != 0, dontSendNotification);
        t->onClick = [t, key, desk] {
            settings::set(key, t->getToggleState() ? 1 : 0);
            desk();
        };
        addAndMakeVisible(t);
    }
    for (Component* c : std::initializer_list<Component*>{&themeLabel_, &theme_, &note_, &zoomLabel_, &zoom_, &widthLabel_, &width_, &panelLabel_, &panel_, &showLabel_})
        addAndMakeVisible(c);
    addChildComponent(restart_);
}

ToggleButton* AppearanceView::showButton(const String& part) {
    for (auto* t : show_)
        if (t->getComponentID() == part) return t;
    return nullptr;
}

void AppearanceView::applyZoom() {
    Desktop::getInstance().setGlobalScaleFactor(static_cast<float>(jlimit(75, 200, settings::getInt("zoom", 100))) / 100.0f);
}

void AppearanceView::resized() {
    auto b = getLocalBounds().reduced(12);
    auto row = nextRow(b, themeLabel_);
    theme_.setBounds(row.removeFromLeft(240));
    row.removeFromLeft(12);
    if (restart_.isVisible() || restartNow) restart_.setBounds(row.removeFromLeft(130));
    note_.setBounds(row.withTrimmedLeft(8));
    zoom_.setBounds(nextRow(b, zoomLabel_).removeFromLeft(240));
    width_.setBounds(nextRow(b, widthLabel_).removeFromLeft(240));
    panel_.setBounds(nextRow(b, panelLabel_).removeFromLeft(240));
    row = nextRow(b, showLabel_);
    for (auto* t : show_) t->setBounds(row.removeFromLeft(130));
}

void AppearanceView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- RecordingView

namespace {
// The names a recording can have; the list shows each as it would be.
const char* const kNames[] = {"{strip} {date} {time}", "{date} {time} {strip}", "{date}\\{strip} {time}", "{strip}\\{date} {time}"};
constexpr int kOwnName = 90, kOtherName = 91;
String exampleName(const String& pattern) {
    return pattern.replace("{strip}", TRANS("Voice")).replace("{date}", "2026-01-31").replace("{time}", "20-15-00");
}
}  // namespace

File RecordingView::folder() {
    const String kept = settings::get("recordFolder");
    return File::isAbsolutePath(kept) ? File(kept) : File::getSpecialLocation(File::userMusicDirectory).getChildFile("Faider");
}

void RecordingView::apply(control::Controller& controller) {
    controller.setRecordFolder(folder().getFullPathName().toStdString());
    controller.setRecordName(settings::get("recordName", kNames[0]).toStdString());
}

RecordingView::RecordingView(Model& model) : model_(model) {
    folderLabel_.setText(TRANS("Folder"), dontSendNotification);
    nameLabel_.setText(TRANS("File name"), dontSendNotification);
    formatLabel_.setText(TRANS("Recording format"), dontSendNotification);
    ffmpegLabel_.setText("FFmpeg", dontSendNotification);
    for (Label* l : {&folderState_, &ffmpegState_}) {
        l->setColour(Label::textColourId, colours::dim);
        l->setMinimumHorizontalScale(0.6f);
    }
    folderState_.setText(folder().getFullPathName(), dontSendNotification);
    pickFolder_.setButtonText(TRANS("Pick..."));
    pickFolder_.onClick = [this] {
        chooser_ = std::make_unique<FileChooser>(TRANS("Folder"), folder());
        chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories, [this](const FileChooser& fc) {
            if (fc.getResult().isDirectory()) setFolder(fc.getResult());
        });
    };
    openFolder_.setButtonText(TRANS("Open folder"));
    openFolder_.onClick = [] {
        folder().createDirectory();
        folder().startAsProcess();
    };
    fillNames();
    name_.onChange = [this] {
        const int id = name_.getSelectedId();
        if (id >= 1 && id <= numElementsInArray(kNames)) return setName(kNames[id - 1]);
        if (id == kOtherName)
            askText(TRANS("File name") + " ({strip} {date} {time})", settings::get("recordName", kNames[0]), [self = SafePointer<RecordingView>(this)](const String& said) {
                if (self) self->setName(said);
            });
        fillNames();  // (as it is, until something's typed)
    };
    // The format recordings end up in (WAV while recording), and where ffmpeg is.
    for (size_t i = 0; i < encode::formats().size(); ++i) format_.addItem(encode::formats()[i].label, static_cast<int>(i) + 1);
    const auto* f = encode::find(settings::get("recordFormat", "wav"));
    format_.setSelectedId(f ? static_cast<int>(f - encode::formats().data()) + 1 : 1, dontSendNotification);
    format_.onChange = [this] {
        const int i = format_.getSelectedId() - 1;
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
    for (Component* c : std::initializer_list<Component*>{&folderLabel_, &folderState_, &pickFolder_, &openFolder_, &nameLabel_, &name_, &formatLabel_, &format_,
                                                          &ffmpegLabel_, &ffmpegState_, &pickFfmpeg_, &pathFfmpeg_})
        addAndMakeVisible(c);
    showFfmpeg();
}

void RecordingView::fillNames() {
    const String now = settings::get("recordName", kNames[0]);
    name_.clear(dontSendNotification);
    int chosen = kOwnName;
    for (int i = 0; i < numElementsInArray(kNames); ++i) {
        name_.addItem(exampleName(kNames[i]), i + 1);
        if (now == kNames[i]) chosen = i + 1;
    }
    if (chosen == kOwnName) name_.addItem(exampleName(now), kOwnName);
    name_.addItem(TRANS("Other..."), kOtherName);
    name_.setSelectedId(chosen, dontSendNotification);
}

void RecordingView::setName(const String& pattern) {
    // Each folder and the name, without what Windows won't have in one.
    StringArray parts = StringArray::fromTokens(pattern.replaceCharacter('/', '\\'), "\\", "");
    for (auto& s : parts) s = s.removeCharacters("<>:\"|?*").trim().trimCharactersAtEnd(". ");
    parts.removeEmptyStrings();
    const String name = parts.joinIntoString("\\");
    if (name.isNotEmpty()) settings::set("recordName", name);
    fillNames();
    apply(model_.controller());
}

void RecordingView::setFolder(const File& f) {
    settings::set("recordFolder", f.getFullPathName());
    folderState_.setText(folder().getFullPathName(), dontSendNotification);
    apply(model_.controller());
}

void RecordingView::showFfmpeg() {
    const File f = encode::ffmpeg();
    ffmpegState_.setText(f == File() ? TRANS("Not found") : f.getFullPathName(), dontSendNotification);
}

void RecordingView::resized() {
    auto b = getLocalBounds().reduced(12);
    auto two = [](Rectangle<int> row, Label& state, Component& first, Component& second, int width) {
        second.setBounds(row.removeFromRight(width));
        row.removeFromRight(8);
        first.setBounds(row.removeFromRight(90));
        state.setBounds(row.withTrimmedRight(8));
    };
    two(nextRow(b, folderLabel_), folderState_, pickFolder_, openFolder_, 150);
    name_.setBounds(nextRow(b, nameLabel_).removeFromLeft(320));
    format_.setBounds(nextRow(b, formatLabel_).removeFromLeft(320));
    two(nextRow(b, ffmpegLabel_), ffmpegState_, pickFfmpeg_, pathFfmpeg_, 150);
}

void RecordingView::paint(Graphics& g) { g.fillAll(colours::background); }

// ---------------------------------------------------------------- AdvancedView

AdvancedView::AdvancedView() {
    closeLabel_.setText(TRANS("Close button"), dontSendNotification);
    trayLabel_.setText(TRANS("Tray icon"), dontSendNotification);
    auto changed = [this] {
        if (onChange) onChange();
    };
    keep(close_, "closeTo", {{"tray", TRANS("To the tray")}, {"quit", TRANS("Quit")}}, changed);
    keep(tray_, "trayClick", {{"mini", TRANS("Mini mixer")}, {"main", TRANS("Open")}, {"overlay", TRANS("Overlay")}}, changed);
    for (Component* c : std::initializer_list<Component*>{&closeLabel_, &close_, &trayLabel_, &tray_, &defaults_}) addAndMakeVisible(c);
    for (const auto& i : tuning::items()) {
        auto* l = labels_.add(new Label({}, TRANS(i.label)));
        auto* s = sliders_.add(new Slider(Slider::LinearHorizontal, Slider::TextBoxRight));
        s->setTextBoxStyle(Slider::TextBoxRight, false, 72, 22);
        s->setRange(i.low, i.high, i.step);
        s->setTextValueSuffix(i.unit);
        s->setDoubleClickReturnValue(true, i.usual);
        s->setScrollWheelEnabled(false);
        s->setChangeNotificationOnlyOnRelease(true);  // (not each value passed on the way)
        s->onValueChange = [s, id = i.id, changed] {
            tuning::set(id, s->getValue());
            changed();
        };
        addAndMakeVisible(l);
        addAndMakeVisible(s);
    }
    defaults_.setButtonText(TRANS("Defaults"));
    defaults_.onClick = [this, changed] {
        for (const auto& i : tuning::items()) tuning::set(i.id, i.usual);
        for (const char* key : {"closeTo", "trayClick"}) settings::set(key, var());
        show();
        changed();
    };
    show();
}

void AdvancedView::show() {
    for (const auto& i : tuning::items()) sliders_[static_cast<int>(i.id)]->setValue(tuning::get(i.id), dontSendNotification);
    close_.setSelectedId(settings::get("closeTo") == "quit" ? 2 : 1, dontSendNotification);
    const String tray = settings::get("trayClick");
    tray_.setSelectedId(tray == "main" ? 2 : tray == "overlay" ? 3 : 1, dontSendNotification);
}

void AdvancedView::apply(control::Controller& controller) {
    control::Controller::Warnings w;
    w.talkDb = static_cast<float>(tuning::get(Tune::TalkLevel));
    w.talkAfter = tuning::get(Tune::TalkAfter);
    w.talkEvery = tuning::get(Tune::TalkEvery);
    w.clipEvery = tuning::get(Tune::ClipEvery);
    controller.setWarnings(w);
    controller.setSceneGlide(tuning::get(Tune::SceneGlide));
    controller.setDeviceGrace(std::chrono::milliseconds(static_cast<int64>(tuning::get(Tune::DeviceGrace) * 1000.0)));
}

void AdvancedView::resized() {
    // Two columns: the groups down the first until it has half of them, then the second.
    auto b = getLocalBounds().reduced(12);
    defaults_.setBounds(b.removeFromBottom(30).removeFromRight(120));
    b.removeFromBottom(8);
    auto left = b.removeFromLeft((b.getWidth() - 32) / 2);
    b.removeFromLeft(32);
    headings_.clear();
    auto heading = [&](Rectangle<int>& column, const String& name) {
        if (column.getY() > getLocalBounds().getY() + 12) column.removeFromTop(10);
        headings_.push_back({name, column.removeFromTop(26).getPosition()});
    };
    auto place = [](Rectangle<int>& column, Label& label, Component& control) {
        auto row = column.removeFromTop(30);
        label.setBounds(row.removeFromLeft(160));
        control.setBounds(row.reduced(0, 2));
    };
    heading(left, TRANS("Window"));
    place(left, closeLabel_, close_);
    place(left, trayLabel_, tray_);
    Rectangle<int>* column = &left;
    String group;
    for (const auto& i : tuning::items()) {
        if (group != i.group) {
            group = i.group;
            if (i.id == Tune::SceneGlide) column = &b;
            heading(*column, TRANS(group));
        }
        place(*column, *labels_[static_cast<int>(i.id)], *sliders_[static_cast<int>(i.id)]);
    }
}

void AdvancedView::paint(Graphics& g) {
    g.fillAll(colours::background);
    g.setColour(colours::dim);
    g.setFont(FontOptions(14.0f, Font::bold));
    for (const auto& [name, at] : headings_) g.drawText(name, at.x + 4, at.y, 300, 26, Justification::centredLeft);
}

}  // namespace faider::ui
