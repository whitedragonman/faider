#pragma once

// A plugin's shared library, loaded once per path and kept while anything uses it.

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace faider::hosts {

inline std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

inline std::string narrow(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

// Ours into a plugin's inputs: each of its inputs takes ours (the last again if it has more); a mono
// plugin on a stereo strip hears both sides (their sum, halved), not the left alone.
inline void feedPlugin(const float* const* ours, uint32_t channels, float* const* theirs, uint32_t pluginIn, uint32_t frames) {
    if (pluginIn == 1 && channels > 1) {
        for (uint32_t f = 0; f < frames; ++f) {
            float sum = 0.0f;
            for (uint32_t c = 0; c < channels; ++c) sum += ours[c][f];
            theirs[0][f] = sum / static_cast<float>(channels);
        }
        return;
    }
    for (uint32_t p = 0; p < pluginIn; ++p) std::memcpy(theirs[p], ours[std::min(p, channels - 1)], sizeof(float) * frames);
}

// Paths from and to UTF-8 (Windows paths are UTF-16 underneath).
// A plugin's editor and the window it sits in (Faider's, an HWND). Its scale: the window's DPI over
// 96 (plugins size themselves in pixels). Resizing it: the plugin asked to be another size (its own
// size menu or corner grip); Faider's window watches this one's size and follows. Only on the
// thread that owns the window (else false: a plugin asking from another thread isn't resized).
inline double windowScale(void* window) {
    const UINT dpi = window ? GetDpiForWindow(static_cast<HWND>(window)) : 0;
    return dpi ? dpi / 96.0 : 1.0;
}
inline bool resizeWindow(void* window, uint32_t width, uint32_t height) {
    const HWND hwnd = static_cast<HWND>(window);
    if (!hwnd || GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) return false;
    return SetWindowPos(hwnd, nullptr, 0, 0, static_cast<int>(width), static_cast<int>(height), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0;
}

inline std::filesystem::path pathOf(const std::string& utf8) { return std::filesystem::path(widen(utf8)); }
inline std::string utf8Of(const std::filesystem::path& p) { return narrow(p.wstring().c_str()); }

class Library {
public:
    explicit Library(HMODULE module) : module_(module) {}
    ~Library() {
        if (onUnload) onUnload();
        if (module_) FreeLibrary(module_);
    }
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    template <class F>
    F symbol(const char* name) const {
        return reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(module_, name)));
    }
    std::function<void()> onUnload;  // the format's exit call, before the library goes

private:
    HMODULE module_;
};

// One Library per path, shared; `prepare` runs once when it's first loaded (the format's init).
template <class Tag>
std::shared_ptr<Library> loadLibrary(const std::string& path, std::string& error,
                                     const std::function<bool(Library&, std::string&)>& prepare) {
    static std::mutex mutex;
    static std::map<std::string, std::weak_ptr<Library>> loaded;
    std::lock_guard<std::mutex> lock(mutex);
    if (auto existing = loaded[path].lock()) return existing;
    HMODULE module = LoadLibraryExW(widen(path).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!module) {
        error = "couldn't load " + path + " (error " + std::to_string(GetLastError()) + ")";
        return nullptr;
    }
    auto library = std::make_shared<Library>(module);
    if (!prepare(*library, error)) return nullptr;
    loaded[path] = library;
    return library;
}

}  // namespace faider::hosts
