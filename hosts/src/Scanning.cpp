// Where plugins live, and scanning them in a separate process.

#include "faider/hosts/Catalog.h"
#include "faider/hosts/Extensions.h"

#include "Library.h"

#include <shlobj.h>

#include <filesystem>
#include <sstream>

namespace faider::hosts {

namespace fs = std::filesystem;

std::vector<std::string> standardFolders(Format format) {
    std::vector<std::string> out;
    auto known = [&](REFKNOWNFOLDERID id, const wchar_t* tail) {
        PWSTR base = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &base))) {
            out.push_back(narrow((std::wstring(base) + tail).c_str()));
            CoTaskMemFree(base);
        }
    };
    switch (format) {
        case Format::Clap:
            known(FOLDERID_ProgramFilesCommon, L"\\CLAP");
            known(FOLDERID_LocalAppData, L"\\Programs\\Common\\CLAP");
            break;
        case Format::Vst3:
            known(FOLDERID_ProgramFilesCommon, L"\\VST3");
            known(FOLDERID_LocalAppData, L"\\Programs\\Common\\VST3");
            break;
        case Format::Lv2:
            known(FOLDERID_ProgramFilesCommon, L"\\LV2");
            known(FOLDERID_RoamingAppData, L"\\LV2");
            break;
    }
    return out;
}

std::vector<std::string> findPlugins(Format format, const std::string& folder) {
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path root = pathOf(folder);
    if (!fs::is_directory(root, ec)) return out;
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        const std::string ext = lower(utf8Of(it->path().extension()));
        if (format == Format::Clap && ext == ".clap" && it->is_regular_file(ec)) out.push_back(utf8Of(it->path()));
        if (format == Format::Vst3 && ext == ".vst3") {
            // A bundle (a folder) or, older style, a single file; either way, not inside another bundle.
            out.push_back(utf8Of(it->path()));
            if (it->is_directory(ec)) it.disable_recursion_pending();
        }
        if (format == Format::Lv2 && ext == ".lv2" && it->is_directory(ec)) {
            out.push_back(utf8Of(it->path()));
            it.disable_recursion_pending();
        }
    }
    return out;
}

namespace {
std::vector<PluginInfo> runScanTool(const std::string& kind, Format format, const std::string& path, const std::string& tool,
                                    std::string& error, uint32_t timeoutMs) {
    std::vector<PluginInfo> out;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) {
        error = "couldn't make a pipe for the scan";
        return out;
    }
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    // What plugins print themselves (some log to stderr while they load) goes nowhere: only the
    // tool's own lines come back, whole.
    HANDLE nothing = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    std::wstring command = L"\"" + widen(tool) + L"\" " + widen(kind) + L" \"" + widen(path) + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writeEnd;
    si.hStdError = nothing != INVALID_HANDLE_VALUE ? nothing : writeEnd;
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(writeEnd);
    if (nothing != INVALID_HANDLE_VALUE) CloseHandle(nothing);
    if (!started) {
        CloseHandle(readEnd);
        error = "couldn't start " + tool + (GetFileAttributesW(widen(tool).c_str()) == INVALID_FILE_ATTRIBUTES ? " (it isn't there)" : "");
        return out;
    }
    // Read while it runs (a full pipe would stall it), up to the time limit.
    std::string text;
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    bool timedOut = false;
    for (;;) {
        DWORD available = 0;
        while (PeekNamedPipe(readEnd, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
            char buffer[4096];
            DWORD got = 0;
            if (!ReadFile(readEnd, buffer, std::min<DWORD>(available, sizeof buffer), &got, nullptr) || got == 0) break;
            text.append(buffer, got);
        }
        if (WaitForSingleObject(pi.hProcess, 20) == WAIT_OBJECT_0) break;
        if (GetTickCount64() > deadline) {
            TerminateProcess(pi.hProcess, 1);
            timedOut = true;
            break;
        }
    }
    DWORD available = 0;
    while (PeekNamedPipe(readEnd, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
        char buffer[4096];
        DWORD got = 0;
        if (!ReadFile(readEnd, buffer, std::min<DWORD>(available, sizeof buffer), &got, nullptr) || got == 0) break;
        text.append(buffer, got);
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(readEnd);

    // Lines: "plugin\t<id>\t<name>\t<vendor>\t<version>\t<inputs>\t<outputs>" or "error\t<why>"; then
    // "windows", and "nowindow\t<id>" for each that has none.
    std::istringstream lines(text);
    bool listed = false;  // (all said: a crash or a hang after that is only its window's)
    std::string line, trying;  // (the plugin being tried, until it's listed or said to fail)
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> f;
        std::stringstream fields(line);
        std::string part;
        while (std::getline(fields, part, '\t')) f.push_back(part);
        if (f.size() == 7 && f[0] == "plugin") {
            auto count = [](const std::string& s) -> uint32_t {
                try {
                    return static_cast<uint32_t>(std::stoul(s));
                } catch (...) {
                    return 0;  // (a garbled count: the plugin is still listed)
                }
            };
            PluginInfo info{format, path, f[1], f[2], f[3], f[4], count(f[5]), count(f[6])};
            out.push_back(std::move(info));
            trying.clear();
        } else if (f.size() >= 2 && f[0] == "error") {
            error = f[1];
            trying.clear();
        } else if (f.size() >= 2 && f[0] == "trying") {
            trying = f[1];
        } else if (!f.empty() && f[0] == "windows") {
            listed = true;
        } else if (f.size() == 2 && f[0] == "nowindow") {
            for (auto& p : out)
                if (p.id == f[1]) p.window = false;
        }
    }
    if (listed) return out;
    const std::string what = trying.empty() ? path : path + " (" + trying + ")";
    if (timedOut) error = what + " hung while being scanned";
    else if (code != 0 && code != 2) error = what + " crashed while being scanned (exit " + std::to_string(code) + ")";
    // A plugin listed had already run (silence through it, its state saved) and is kept; the one
    // that crashed or hung isn't. A Faider extension is all or nothing (its lines come before any run).
    if ((timedOut || (code != 0 && code != 2)) && kind == "faider") out.clear();
    return out;
}
}  // namespace

std::vector<PluginInfo> scanOutOfProcess(Format format, const std::string& path, const std::string& tool, std::string& error,
                                         uint32_t timeoutMs) {
    return runScanTool(toString(format), format, path, tool, error, timeoutMs);
}

bool Extensions::checkOutOfProcess(const std::string& path, const std::string& tool, std::string& error, uint32_t timeoutMs) {
    return !runScanTool("faider", Format::Clap, path, tool, error, timeoutMs).empty();
}

size_t Extensions::loadFolder(const std::string& folder, const std::string& tool, const std::function<void(const std::string&)>& log) {
    size_t loaded = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(pathOf(folder), ec)) {
        if (entry.path().extension() != ".dll") continue;
        const std::string path = utf8Of(entry.path());
        std::string error;
        if (!checkOutOfProcess(path, tool, error) || load(path, error).empty()) {
            if (log) log(path + ": not loaded (" + error + ")");
            continue;
        }
        ++loaded;
        if (log) log(path + ": loaded");
    }
    return loaded;
}

}  // namespace faider::hosts
