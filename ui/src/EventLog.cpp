#include "EventLog.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#pragma comment(lib, "dbghelp.lib")

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <exception>

namespace faider::ui {

using namespace juce;

EventLog::EventLog(File folder) : folder_(std::move(folder)) {}

void EventLog::keepDays(int days) {
    const Time cutoff = Time::getCurrentTime() - RelativeTime::days(days);
    for (const auto& f : folder_.findChildFiles(File::findFiles, false, "faider-*.log"))
        if (f.getLastModificationTime() < cutoff) f.deleteFile();
}

File EventLog::today() const { return folder_.getChildFile("faider-" + Time::getCurrentTime().formatted("%Y-%m-%d") + ".log"); }

void EventLog::load() const {
    const String day = Time::getCurrentTime().formatted("%Y-%m-%d");
    if (day == day_) return;
    day_ = day;
    recent_.clear();
    StringArray all;
    all.addLines(today().loadFileAsString());
    all.removeEmptyStrings();
    for (int i = std::max(0, all.size() - kKept); i < all.size(); ++i) recent_.push_back(all[i]);
}

void EventLog::add(const String& text, bool problem) {
    const String line = Time::getCurrentTime().formatted("%H:%M:%S") + (problem ? "  ! " : "  ") + text.replaceCharacters("\r\n", "  ");
    const ScopedLock hold(lock_);
    load();
    const File f = today();
    f.getParentDirectory().createDirectory();
    FileOutputStream out(f);  // (appends)
    if (out.openedOk()) {
        out << line << "\r\n";
        out.flush();
    }
    recent_.push_back(line);
    while (static_cast<int>(recent_.size()) > kKept) recent_.pop_front();
}

StringArray EventLog::tail(int lines) const {
    const ScopedLock hold(lock_);
    load();
    StringArray out;
    for (size_t i = recent_.size() > static_cast<size_t>(std::max(lines, 0)) ? recent_.size() - static_cast<size_t>(lines) : 0; i < recent_.size(); ++i)
        out.add(recent_[i]);
    return out;
}

namespace crash {

namespace {
// Where dumps go, made once at install: the crashing process allocates nothing (its heap may be
// what's broken), so the path is built in a fixed buffer.
wchar_t g_dir[1024] = {};

void rawDump(EXCEPTION_POINTERS* info) {
    if (!g_dir[0]) return;
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t path[1200];
    swprintf_s(path, L"%s\\crash-%04u-%02u-%02u %02u-%02u-%02u.dmp", g_dir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    HANDLE out = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return;
    MINIDUMP_EXCEPTION_INFORMATION exception{GetCurrentThreadId(), info, FALSE};
    MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), out,
                      static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory), info ? &exception : nullptr, nullptr,
                      nullptr);
    CloseHandle(out);
}

LONG WINAPI onCrash(EXCEPTION_POINTERS* info) {
    rawDump(info);  // then Windows' usual handling
    return EXCEPTION_CONTINUE_SEARCH;
}
// The ends an exception filter never sees: an uncaught C++ exception (std::terminate), and a pure
// virtual call.
void onTerminate() {
    rawDump(nullptr);
    std::abort();
}
void onPureCall() {
    rawDump(nullptr);
    std::abort();
}
}  // namespace

void install(const File& folder) {
    wcsncpy_s(g_dir, folder.getFullPathName().toWideCharPointer(), _TRUNCATE);
    folder.createDirectory();
    // The newest five kept.
    auto dumps = folder.findChildFiles(File::findFiles, false, "crash-*.dmp");
    std::sort(dumps.begin(), dumps.end(), [](const File& a, const File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
    for (int i = 5; i < dumps.size(); ++i) dumps.getReference(i).deleteFile();
    SetUnhandledExceptionFilter(onCrash);
    std::set_terminate(onTerminate);
    _set_purecall_handler(onPureCall);
}

bool writeDump(const File& file, void* exceptionPointers) {
    file.getParentDirectory().createDirectory();
    HANDLE out = CreateFileW(file.getFullPathName().toWideCharPointer(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    MINIDUMP_EXCEPTION_INFORMATION exception{};
    exception.ThreadId = GetCurrentThreadId();
    exception.ExceptionPointers = static_cast<EXCEPTION_POINTERS*>(exceptionPointers);
    exception.ClientPointers = FALSE;
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), out,
                                      static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory), exceptionPointers ? &exception : nullptr,
                                      nullptr, nullptr);
    CloseHandle(out);
    return ok == TRUE;
}

File newest(const File& folder) {
    File best;
    for (const auto& f : folder.findChildFiles(File::findFiles, false, "crash-*.dmp"))
        if (best == File() || f.getLastModificationTime() > best.getLastModificationTime()) best = f;
    return best;
}

}  // namespace crash

}  // namespace faider::ui
