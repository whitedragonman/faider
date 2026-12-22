#include "SteamVr.h"

#include "Settings.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#pragma warning(push, 0)
#include <openvr.h>
#pragma warning(pop)

namespace faider::ui {

using namespace juce;

namespace {
constexpr int kPanelW = 900, kPanelH = 560;

bool vrServerRunning() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry))
        found = _wcsicmp(entry.szExeFile, L"vrserver.exe") == 0;
    CloseHandle(snapshot);
    return found;
}

// openvr_api.dll beside this program (delay-loaded: a missing one mustn't take the console down).
bool openVrPresent() { return File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("openvr_api.dll").existsAsFile(); }

// VR_Init, where loading the DLL is what fails (damaged, or not a 64-bit one): the delay-load's
// structured exception is caught here, as no OpenVR, rather than ending Faider. (No C++ objects in
// this function: __try can't share one with them.)
bool tryVrInit(vr::EVRInitError* error) {
    __try {
        vr::VR_Init(error, vr::VRApplication_Overlay);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool g_vrBroken = false;  // (the DLL wouldn't load: not tried again this run)
}  // namespace

void renderRgba(Component& c, std::vector<uint8_t>& out) {
    const int w = c.getWidth(), h = c.getHeight();
    out.assign(static_cast<size_t>(std::max(0, w * h * 4)), 0);
    if (w <= 0 || h <= 0) return;
    Image image(Image::ARGB, w, h, true, SoftwareImageType());  // (a GPU image is read back slowly, on every frame)
    {
        Graphics g(image);
        c.paintEntireComponent(g, true);
    }
    const Image::BitmapData data(image, Image::BitmapData::readOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const Colour colour = data.getPixelColour(x, y);  // (not premultiplied)
            uint8_t* o = out.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
            o[0] = colour.getRed();
            o[1] = colour.getGreen();
            o[2] = colour.getBlue();
            o[3] = colour.getAlpha();
        }
}

// ---------------------------------------------------------------- VrBadge

VrBadge VrBadge::defaults(int anchor) {
    VrBadge b;
    b.anchor = jlimit(0, static_cast<int>(Off), anchor);
    if (b.anchor == LeftHand || b.anchor == RightHand) {  // just above the controller, facing you
        b.x = 0;
        b.y = 6;
        b.dist = -6;
        b.size = 10;
    }
    return b;
}

VrBadge VrBadge::load() {
    VrBadge b = defaults(settings::getInt("vrBadge", Head));
    b.x = settings::getInt("vrBadgeX", b.x);
    b.y = settings::getInt("vrBadgeY", b.y);
    b.dist = settings::getInt("vrBadgeDist", b.dist);
    b.size = settings::getInt("vrBadgeSize", b.size);
    b.clamp();
    return b;
}

void VrBadge::save() const {
    settings::set("vrBadge", anchor);
    settings::set("vrBadgeX", x);
    settings::set("vrBadgeY", y);
    settings::set("vrBadgeDist", dist);
    settings::set("vrBadgeSize", size);
}

void VrBadge::clamp() {
    anchor = jlimit(0, static_cast<int>(Off), anchor);
    x = jlimit(-100, 100, x);
    y = jlimit(-100, 100, y);
    dist = anchor == Head ? jlimit(20, 300, dist) : jlimit(-40, 40, dist);  // (on the head: never behind you)
    size = jlimit(4, 60, size);
}

std::array<float, 12> VrBadge::matrix() const {
    return {1, 0, 0, x / 100.0f, 0, 1, 0, y / 100.0f, 0, 0, 1, -dist / 100.0f};
}

String VrBadge::anchorName(int anchor) {
    switch (anchor) {
        case LeftHand: return TRANS("Left hand");
        case RightHand: return TRANS("Right hand");
        case Off: return TRANS("Off");
        default: return TRANS("Head");
    }
}

// ---------------------------------------------------------------- VrPanel

VrPanel::VrPanel(Model& model) : mixer_(model), mic_(model), badge_(VrBadge::load()) {
    mixer_.openButton().setVisible(false);
    mixer_.pinButton().setVisible(false);
    addAndMakeVisible(mixer_);
    addAndMakeVisible(mic_);
    badgeLabel_.setText(TRANS("Mic badge"), dontSendNotification);
    badgeLabel_.setJustificationType(Justification::centredRight);
    addAndMakeVisible(badgeLabel_);
    const String texts[] = {{}, String::fromUTF8("\xe2\x86\x90"), String::fromUTF8("\xe2\x86\x92"), String::fromUTF8("\xe2\x86\x91"),
                            String::fromUTF8("\xe2\x86\x93"), TRANS("Nearer"), TRANS("Farther"), TRANS("Smaller"), TRANS("Larger"), TRANS("Reset")};
    const std::function<void(VrBadge&)> changes[] = {
        [](VrBadge& b) { b = VrBadge::defaults((b.anchor + 1) % (VrBadge::Off + 1)); },
        [](VrBadge& b) { b.x -= 2; },
        [](VrBadge& b) { b.x += 2; },
        [](VrBadge& b) { b.y += 2; },
        [](VrBadge& b) { b.y -= 2; },
        [](VrBadge& b) { b.dist -= b.anchor == VrBadge::Head ? 5 : 2; },
        [](VrBadge& b) { b.dist += b.anchor == VrBadge::Head ? 5 : 2; },
        [](VrBadge& b) { b.size -= 2; },
        [](VrBadge& b) { b.size += 2; },
        [](VrBadge& b) { b = VrBadge::defaults(b.anchor); },
    };
    for (size_t i = 0; i < badgeButtons_.size(); ++i) {
        badgeButtons_[i] = std::make_unique<TextButton>(texts[i]);
        badgeButtons_[i]->onClick = [this, change = changes[i]] { changeBadge(change); };
        addAndMakeVisible(*badgeButtons_[i]);
    }
    badgeButtons_[0]->setButtonText(VrBadge::anchorName(badge_.anchor));
    setSize(kPanelW, kPanelH);
    setVisible(true);  // (off screen, but pointed at: hit tests skip what isn't visible)
}

void VrPanel::changeBadge(const std::function<void(VrBadge&)>& change) {
    change(badge_);
    badge_.clamp();
    badge_.save();
    badgeButtons_[0]->setButtonText(VrBadge::anchorName(badge_.anchor));
    for (size_t i = 1; i < badgeButtons_.size(); ++i) badgeButtons_[i]->setEnabled(badge_.anchor != VrBadge::Off);
    if (onBadge) onBadge();
}

void VrPanel::refresh() {
    mixer_.refresh();
    mic_.refresh();
    for (size_t i = 1; i < badgeButtons_.size(); ++i) badgeButtons_[i]->setEnabled(badge_.anchor != VrBadge::Off);
    resized();
}

void VrPanel::resized() {
    auto b = getLocalBounds();
    auto row = b.removeFromBottom(40).reduced(8, 4);
    badgeLabel_.setBounds(row.removeFromLeft(110));
    row.removeFromLeft(6);
    const int widths[] = {110, 40, 40, 40, 40, 80, 80, 80, 80, 80};
    for (size_t i = 0; i < badgeButtons_.size(); ++i) {
        badgeButtons_[i]->setBounds(row.removeFromLeft(widths[i]));
        row.removeFromLeft(i == 0 || i == 4 || i == 6 || i == 8 ? 10 : 2);
    }
    const int micH = mic_.getHeight();
    mic_.setTopLeftPosition((getWidth() - mic_.getWidth()) / 2, b.getBottom() - micH - 8);
    mixer_.setBounds(b.withTrimmedBottom(micH + 16));
}

void VrPanel::paint(Graphics& g) { g.fillAll(colours::background); }

const std::vector<uint8_t>& VrPanel::render() {
    mixer_.tick();
    mic_.tick();
    renderRgba(*this, rgba_);
    return rgba_;
}

void VrPanel::pointerDown(Point<float> at) {
    Component* hit = getComponentAt(at.toInt());
    if (auto* s = dynamic_cast<Slider*>(hit)) {
        dragging_ = s;
        pointerMove(at);
    } else {
        for (Component* c = hit; c && c != this; c = c->getParentComponent())
            if (auto* b = dynamic_cast<Button*>(c)) {
                if (!b->isEnabled() || !b->isVisible()) break;  // (at once, not posted: the panel isn't on screen)
                if (b->getClickingTogglesState()) b->setToggleState(!b->getToggleState(), sendNotificationSync);
                else if (b->onClick) b->onClick();
                break;
            }
    }
}

void VrPanel::pointerMove(Point<float> at) {
    if (!dragging_) return;
    Slider& s = *dragging_;
    const auto local = s.getLocalPoint(this, at);
    const bool vertical = s.isVertical();
    const double length = vertical ? s.getHeight() : s.getWidth();
    if (length <= 0) return;
    double proportion = vertical ? 1.0 - local.y / length : local.x / length;
    proportion = jlimit(0.0, 1.0, proportion);
    s.setValue(s.proportionOfLengthToValue(proportion), sendNotificationSync);
}

void VrPanel::pointerUp(Point<float> at) {
    pointerMove(at);
    dragging_ = nullptr;
}

// ---------------------------------------------------------------- SteamVr

bool SteamVr::enabled() { return settings::getInt("steamvr", 1) != 0; }
void SteamVr::enable(bool on) { settings::set("steamvr", on ? 1 : 0); }

SteamVr::SteamVr(Model& model) : model_(model), panel_(model), micView_(model) {
    panel_.onBadge = [this] {
        if (connected_) placeBadge();
    };
    startTimerHz(10);
}

SteamVr::~SteamVr() {
    stopTimer();
    disconnect();
}

bool SteamVr::connect() {
    vr::EVRInitError error = vr::VRInitError_None;
    if (g_vrBroken || !tryVrInit(&error)) {
        g_vrBroken = true;
        return false;
    }
    if (error != vr::VRInitError_None || !vr::VROverlay()) {
        if (error == vr::VRInitError_None) vr::VR_Shutdown();
        return false;
    }
    auto* overlay = vr::VROverlay();
    vr::VROverlayHandle_t dash = vr::k_ulOverlayHandleInvalid, thumb = vr::k_ulOverlayHandleInvalid, mic = vr::k_ulOverlayHandleInvalid;
    if (overlay->CreateDashboardOverlay("dev.faider.mixer", "Faider", &dash, &thumb) != vr::VROverlayError_None) {
        vr::VR_Shutdown();
        return false;
    }
    overlay->SetOverlayWidthInMeters(dash, 2.0f);
    overlay->SetOverlayInputMethod(dash, vr::VROverlayInputMethod_Mouse);
    vr::HmdVector2_t scale{{static_cast<float>(kPanelW), static_cast<float>(kPanelH)}};
    overlay->SetOverlayMouseScale(dash, &scale);
    // Its icon on the dashboard: an F.
    {
        Image icon(Image::ARGB, 64, 64, true, SoftwareImageType());
        Graphics g(icon);
        g.fillAll(colours::accent);
        g.setColour(Colours::white);
        g.setFont(FontOptions(44.0f, Font::bold));
        g.drawText("F", icon.getBounds(), Justification::centred);
        std::vector<uint8_t> rgba(64 * 64 * 4);
        const Image::BitmapData data(icon, Image::BitmapData::readOnly);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const Colour c = data.getPixelColour(x, y);
                uint8_t* o = rgba.data() + static_cast<size_t>(y * 64 + x) * 4;
                o[0] = c.getRed();
                o[1] = c.getGreen();
                o[2] = c.getBlue();
                o[3] = c.getAlpha();
            }
        overlay->SetOverlayRaw(thumb, rgba.data(), 64, 64, 4);
    }
    // The mic, small, always there: where the dashboard panel's Badge row put it.
    overlay->CreateOverlay("dev.faider.mic", "Faider mic", &mic);
    dash_ = dash;
    thumb_ = thumb;
    mic_ = mic;
    badgeOn_ = vr::k_unTrackedDeviceIndexInvalid;
    placeBadge();
    panel_.refresh();
    micView_.refresh();
    return true;
}

void SteamVr::placeBadge() {
    auto* overlay = vr::VROverlay();
    if (!overlay || mic_ == vr::k_ulOverlayHandleInvalid) return;
    const VrBadge& badge = panel_.badge();
    vr::TrackedDeviceIndex_t on = vr::k_unTrackedDeviceIndexInvalid;
    if (badge.anchor == VrBadge::Head) on = vr::k_unTrackedDeviceIndex_Hmd;
    else if (badge.anchor != VrBadge::Off && vr::VRSystem())
        on = vr::VRSystem()->GetTrackedDeviceIndexForControllerRole(badge.anchor == VrBadge::LeftHand ? vr::TrackedControllerRole_LeftHand
                                                                                                      : vr::TrackedControllerRole_RightHand);
    badgeOn_ = on;
    if (on == vr::k_unTrackedDeviceIndexInvalid) {  // off, or that hand's controller isn't on (looked for again)
        overlay->HideOverlay(mic_);
        return;
    }
    const auto m = badge.matrix();
    vr::HmdMatrix34_t at{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) at.m[r][c] = m[static_cast<size_t>(r * 4 + c)];
    overlay->SetOverlayWidthInMeters(mic_, badge.size / 100.0f);
    overlay->SetOverlayTransformTrackedDeviceRelative(mic_, on, &at);
    overlay->ShowOverlay(mic_);
}

void SteamVr::disconnect() {
    if (!connected_) return;
    if (auto* overlay = vr::VROverlay()) {
        if (mic_ != vr::k_ulOverlayHandleInvalid) overlay->DestroyOverlay(mic_);
        if (dash_ != vr::k_ulOverlayHandleInvalid) overlay->DestroyOverlay(dash_);
    }
    vr::VR_Shutdown();
    connected_ = false;
    dash_ = thumb_ = mic_ = 0;
    if (onRunning) onRunning(false);
}

void SteamVr::pump() {
    vr::VREvent_t event{};
    while (vr::VRSystem() && vr::VRSystem()->PollNextEvent(&event, sizeof(event)))
        if (event.eventType == vr::VREvent_Quit) {
            vr::VRSystem()->AcknowledgeQuit_Exiting();
            disconnect();
            return;
        }
    auto* overlay = vr::VROverlay();
    if (!overlay) return;
    while (overlay->PollNextOverlayEvent(dash_, &event, sizeof(event))) {
        const Point<float> at(event.data.mouse.x, static_cast<float>(kPanelH) - event.data.mouse.y);  // (SteamVR's y runs up)
        if (event.eventType == vr::VREvent_MouseButtonDown) panel_.pointerDown(at);
        else if (event.eventType == vr::VREvent_MouseMove) panel_.pointerMove(at);
        else if (event.eventType == vr::VREvent_MouseButtonUp) panel_.pointerUp(at);
    }
    if (overlay->IsOverlayVisible(dash_)) {
        panel_.refresh();
        const auto& rgba = panel_.render();
        overlay->SetOverlayRaw(dash_, const_cast<uint8_t*>(rgba.data()), static_cast<uint32_t>(panel_.getWidth()),
                               static_cast<uint32_t>(panel_.getHeight()), 4);
    }
    const int anchor = panel_.badge().anchor;
    if (mic_ != vr::k_ulOverlayHandleInvalid && (anchor == VrBadge::LeftHand || anchor == VrBadge::RightHand) && vr::VRSystem()) {
        const auto hand = vr::VRSystem()->GetTrackedDeviceIndexForControllerRole(anchor == VrBadge::LeftHand ? vr::TrackedControllerRole_LeftHand
                                                                                                            : vr::TrackedControllerRole_RightHand);
        if (hand != badgeOn_) placeBadge();  // (the controller came, went or swapped hands)
    }
    if (mic_ != vr::k_ulOverlayHandleInvalid && badgeOn_ != vr::k_unTrackedDeviceIndexInvalid) {
        micView_.refresh();
        micView_.tick();
        renderRgba(micView_, micRgba_);
        if (!micRgba_.empty())
            overlay->SetOverlayRaw(mic_, micRgba_.data(), static_cast<uint32_t>(micView_.getWidth()), static_cast<uint32_t>(micView_.getHeight()), 4);
    }
}

void SteamVr::timerCallback() {
    if (connected_) {
        pump();
        if (!enabled()) disconnect();
        // SteamVR gone without saying so (it crashed: no Quit event): let go, so it's connected
        // again when it's back. Looked for every 3 s.
        else if (++ticks_ >= 30) {
            ticks_ = 0;
            if (!vrServerRunning()) disconnect();
        }
        return;
    }
    // Looked for every 3 s: SteamVR running (never started from here), the overlay wanted.
    if (++ticks_ < 30) return;
    ticks_ = 0;
    if (!enabled() || !openVrPresent() || !vrServerRunning()) return;
    if (connect()) {
        connected_ = true;
        if (onRunning) onRunning(true);
    }
}

}  // namespace faider::ui
