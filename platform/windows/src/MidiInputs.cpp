#include "faider/windows/MidiInputs.h"

#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
namespace faider::windows {

namespace {
std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
}  // namespace

struct MidiInputs::Open {
    MidiInputs* owner;
    std::string name;
    HMIDIIN handle = nullptr;
};

struct Callback {
    static void CALLBACK onMessage(HMIDIIN, UINT message, DWORD_PTR instance, DWORD_PTR param1, DWORD_PTR) {
        if (message != MIM_DATA) return;
        auto* open = reinterpret_cast<MidiInputs::Open*>(instance);
        const auto packed = static_cast<uint32_t>(param1);
        MidiIn in{open->name, static_cast<uint8_t>(packed & 0xFF), static_cast<uint8_t>((packed >> 8) & 0x7F),
                  static_cast<uint8_t>((packed >> 16) & 0x7F)};
        std::lock_guard<std::mutex> lock(open->owner->mutex_);
        if (open->owner->queue_.size() < 4096) open->owner->queue_.push_back(std::move(in));
    }
};

std::vector<std::string> MidiInputs::devices() {
    std::vector<std::string> out;
    const UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n; ++i) {
        MIDIINCAPSW caps{};
        if (midiInGetDevCapsW(i, &caps, sizeof caps) == MMSYSERR_NOERROR) out.push_back(narrow(caps.szPname));
    }
    return out;
}

std::vector<std::string> MidiInputs::openAll(const std::vector<std::string>& skip) {
    close();
    std::vector<std::string> names;
    const UINT n = midiInGetNumDevs();
    for (UINT i = 0; i < n; ++i) {
        MIDIINCAPSW caps{};
        if (midiInGetDevCapsW(i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
        if (std::find(skip.begin(), skip.end(), narrow(caps.szPname)) != skip.end()) continue;
        auto* open = new Open{this, narrow(caps.szPname)};
        if (midiInOpen(&open->handle, i, reinterpret_cast<DWORD_PTR>(&Callback::onMessage), reinterpret_cast<DWORD_PTR>(open),
                       CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
            delete open;
            continue;
        }
        midiInStart(open->handle);
        open_.push_back(open);
        names.push_back(open->name);
    }
    return names;
}

void MidiInputs::close() {
    for (Open* open : open_) {
        midiInStop(open->handle);
        midiInReset(open->handle);
        midiInClose(open->handle);
        delete open;
    }
    open_.clear();
}

std::vector<MidiIn> MidiInputs::take() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<MidiIn> out;
    out.swap(queue_);
    return out;
}

}  // namespace faider::windows
