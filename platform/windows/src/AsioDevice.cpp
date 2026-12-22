#include "faider/windows/AsioDevice.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

#if FAIDER_HAS_ASIO
#include "asiosys.h"
#include "asio.h"
#include "iasiodrv.h"
#endif

namespace faider::windows {

std::vector<AsioDriverInfo> asioDrivers() {
    std::vector<AsioDriverInfo> out;
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ, &root) != ERROR_SUCCESS) return out;
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD length = 256;
        if (RegEnumKeyExW(root, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        wchar_t clsid[64];
        DWORD size = sizeof(clsid);
        if (RegGetValueW(root, name, L"CLSID", RRF_RT_REG_SZ, nullptr, clsid, &size) != ERROR_SUCCESS) continue;
        auto narrow = [](const wchar_t* w) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
            std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
            if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
            return s;
        };
        out.push_back({narrow(name), narrow(clsid)});
    }
    RegCloseKey(root);
    return out;
}

namespace {
std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::string w;
    auto flush = [&] {
        static const char* generic[] = {"asio", "audio", "driver", "device", "2.0"};
        if (!w.empty() && std::none_of(std::begin(generic), std::end(generic), [&](const char* g) { return w == g; })) out.push_back(w);
        w.clear();
    };
    for (char ch : s) {
        if (ch == ' ' || ch == '(' || ch == ')' || ch == '-' || ch == '_') flush();
        else w += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    flush();
    return out;
}
}  // namespace

bool asioMatchesAdapter(const std::string& driverName, const std::string& adapter) {
    const auto driver = words(driverName), hardware = words(adapter);
    if (driver.empty() || hardware.empty()) return false;
    return std::all_of(driver.begin(), driver.end(),
                       [&](const std::string& w) { return std::find(hardware.begin(), hardware.end(), w) != hardware.end(); });
}

uint32_t asioFirstChannel(const std::string& endpointName) {
    const std::string own = endpointName.substr(0, endpointName.find(" ("));  // (not the adapter's name after it)
    for (size_t i = 0; i < own.size(); ++i)
        if (std::isdigit(static_cast<unsigned char>(own[i]))) {
            const unsigned long n = std::strtoul(own.c_str() + i, nullptr, 10);
            return n > 0 && n < 1000 ? static_cast<uint32_t>(n - 1) : 0;
        }
    return 0;
}

#if FAIDER_HAS_ASIO

namespace {

constexpr uint32_t kMaxAsioChannels = 64;

// One open device's state, reached from ASIO's context-free callbacks.
struct Session {
    IASIO* driver = nullptr;
    std::vector<ASIOBufferInfo> buffers;  // inputs first, then outputs
    std::vector<ASIOSampleType> types;
    uint32_t inputs = 0, outputs = 0, frames = 0;
    std::vector<float> scratch;  // (inputs + outputs) x frames
    std::vector<const float*> in;
    std::vector<float*> out;
    AsioDevice::Callback callback;
    bool postOutput = false;
    std::atomic<uint64_t> callbacks{0};
    std::atomic<bool> reset{false};
    bool comMine = false;
};
Session* g_session = nullptr;

float readSample(const void* data, ASIOSampleType type, uint32_t i) {
    const auto* b = static_cast<const uint8_t*>(data);
    switch (type) {
        case ASIOSTInt16LSB: return static_cast<const int16_t*>(data)[i] / 32768.0f;
        case ASIOSTInt24LSB: {
            const uint8_t* p = b + 3 * i;
            const int32_t v = static_cast<int32_t>((static_cast<uint32_t>(p[0]) << 8) | (static_cast<uint32_t>(p[1]) << 16) |
                                                   (static_cast<uint32_t>(p[2]) << 24)) >> 8;
            return v / 8388608.0f;
        }
        case ASIOSTInt32LSB: return static_cast<float>(static_cast<const int32_t*>(data)[i] / 2147483648.0);
        // 32-bit containers with the sample in the low 16, 18, 20 or 24 bits (sign-extended).
        case ASIOSTInt32LSB16: return static_cast<float>(static_cast<const int32_t*>(data)[i] / 32768.0);
        case ASIOSTInt32LSB18: return static_cast<float>(static_cast<const int32_t*>(data)[i] / 131072.0);
        case ASIOSTInt32LSB20: return static_cast<float>(static_cast<const int32_t*>(data)[i] / 524288.0);
        case ASIOSTInt32LSB24: return static_cast<float>(static_cast<const int32_t*>(data)[i] / 8388608.0);
        case ASIOSTFloat32LSB: return static_cast<const float*>(data)[i];
        case ASIOSTFloat64LSB: return static_cast<float>(static_cast<const double*>(data)[i]);
        default: return 0.0f;
    }
}

void writeSample(void* data, ASIOSampleType type, uint32_t i, float v) {
    v = std::clamp(v, -1.0f, 1.0f);
    switch (type) {
        case ASIOSTInt16LSB: static_cast<int16_t*>(data)[i] = static_cast<int16_t>(std::lround(v * 32767.0f)); break;
        case ASIOSTInt24LSB: {
            const int32_t s = static_cast<int32_t>(std::lround(v * 8388607.0f));
            uint8_t* p = static_cast<uint8_t*>(data) + 3 * i;
            p[0] = static_cast<uint8_t>(s);
            p[1] = static_cast<uint8_t>(s >> 8);
            p[2] = static_cast<uint8_t>(s >> 16);
            break;
        }
        case ASIOSTInt32LSB: static_cast<int32_t*>(data)[i] = static_cast<int32_t>(std::llround(v * 2147483647.0)); break;
        case ASIOSTInt32LSB16: static_cast<int32_t*>(data)[i] = static_cast<int32_t>(std::lround(v * 32767.0f)); break;
        case ASIOSTInt32LSB18: static_cast<int32_t*>(data)[i] = static_cast<int32_t>(std::lround(v * 131071.0f)); break;
        case ASIOSTInt32LSB20: static_cast<int32_t*>(data)[i] = static_cast<int32_t>(std::lround(v * 524287.0f)); break;
        case ASIOSTInt32LSB24: static_cast<int32_t*>(data)[i] = static_cast<int32_t>(std::llround(v * 8388607.0)); break;
        case ASIOSTFloat32LSB: static_cast<float*>(data)[i] = v; break;
        case ASIOSTFloat64LSB: static_cast<double*>(data)[i] = v; break;
        default: break;  // (an unsupported type stays as the driver left it)
    }
}

void bufferSwitch(ASIOInt32 index, ASIOBool) {
    Session* s = g_session;
    if (!s || !s->callback) return;
    const uint32_t n = s->frames;
    for (uint32_t c = 0; c < s->inputs; ++c) {
        float* dst = s->scratch.data() + static_cast<size_t>(c) * n;
        for (uint32_t i = 0; i < n; ++i) dst[i] = readSample(s->buffers[c].buffers[index], s->types[c], i);
    }
    for (uint32_t c = 0; c < s->outputs; ++c) std::fill_n(s->out[c], n, 0.0f);
    s->callback(s->in.data(), s->inputs, s->out.data(), s->outputs, n);
    for (uint32_t c = 0; c < s->outputs; ++c) {
        const uint32_t b = s->inputs + c;
        for (uint32_t i = 0; i < n; ++i) writeSample(s->buffers[b].buffers[index], s->types[b], i, s->out[c][i]);
    }
    if (s->postOutput) s->driver->outputReady();
    ++s->callbacks;
}

ASIOTime* bufferSwitchTimeInfo(ASIOTime* time, ASIOInt32 index, ASIOBool processNow) {
    bufferSwitch(index, processNow);
    return time;
}

void sampleRateChanged(ASIOSampleRate) {
    if (g_session) g_session->reset = true;
}

ASIOInt32 asioMessage(ASIOInt32 selector, ASIOInt32 value, void*, double*) {
    switch (selector) {
        case kAsioSelectorSupported:
            return value == kAsioResetRequest || value == kAsioEngineVersion || value == kAsioResyncRequest ||
                   value == kAsioLatenciesChanged || value == kAsioSupportsTimeInfo;
        case kAsioEngineVersion: return 2;
        case kAsioResetRequest:
            if (g_session) g_session->reset = true;
            return 1;
        case kAsioResyncRequest:
        case kAsioLatenciesChanged: return 1;
        case kAsioSupportsTimeInfo: return 0;  // the plain bufferSwitch
        default: return 0;
    }
}

ASIOCallbacks g_callbacks = {bufferSwitch, sampleRateChanged, asioMessage, bufferSwitchTimeInfo};

}  // namespace

bool AsioDevice::available() { return true; }

bool AsioDevice::open(const std::string& driverName, std::string& error, uint32_t bufferFrames) {
    close();
    if (g_session) {
        error = "another ASIO driver is open";
        return false;
    }
    const auto drivers = asioDrivers();
    auto it = std::find_if(drivers.begin(), drivers.end(), [&](const AsioDriverInfo& d) { return d.name == driverName; });
    if (it == drivers.end()) {
        error = "no ASIO driver called " + driverName;
        return false;
    }
    auto session = std::make_unique<Session>();
    session->comMine = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    auto fail = [&](const std::string& why) {
        if (session->driver) session->driver->Release();
        if (session->comMine) CoUninitialize();
        error = why;
        return false;
    };
    CLSID clsid{};
    std::wstring wide(it->clsid.begin(), it->clsid.end());
    if (FAILED(CLSIDFromString(wide.c_str(), &clsid))) return fail("the driver's CLSID is unreadable");
    // ASIO's convention: the CLSID is also the interface id.
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, clsid, reinterpret_cast<void**>(&session->driver))))
        return fail("the driver wouldn't load");
    if (!session->driver->init(GetDesktopWindow())) {
        char message[128] = {};
        session->driver->getErrorMessage(message);
        return fail(std::string("the driver wouldn't start: ") + message);
    }
    ASIOInt32 ins = 0, outs = 0, minSize = 0, maxSize = 0, preferred = 0, granularity = 0;
    ASIOSampleRate rate = 0;
    if (session->driver->getChannels(&ins, &outs) != ASE_OK ||
        session->driver->getBufferSize(&minSize, &maxSize, &preferred, &granularity) != ASE_OK ||
        session->driver->getSampleRate(&rate) != ASE_OK || preferred <= 0)
        return fail("the driver didn't report its channels, buffer or rate");

    session->inputs = std::min<uint32_t>(static_cast<uint32_t>(ins), kMaxAsioChannels);
    session->outputs = std::min<uint32_t>(static_cast<uint32_t>(outs), kMaxAsioChannels);
    // The sizes it takes: min..max, by its step (-1: powers of two; 0: only the preferred).
    sizes_.clear();
    if (granularity == 0 || minSize == maxSize) {
        sizes_.push_back(static_cast<uint32_t>(preferred));
    } else if (granularity < 0) {
        for (ASIOInt32 s = minSize; s <= maxSize && s > 0; s *= 2) sizes_.push_back(static_cast<uint32_t>(s));
    } else {
        for (ASIOInt32 s = minSize; s <= maxSize; s += granularity) sizes_.push_back(static_cast<uint32_t>(s));
    }
    preferred_ = static_cast<uint32_t>(preferred);
    const bool taken = bufferFrames && std::find(sizes_.begin(), sizes_.end(), bufferFrames) != sizes_.end();
    session->frames = taken ? bufferFrames : static_cast<uint32_t>(preferred);
    const uint32_t total = session->inputs + session->outputs;
    session->buffers.resize(total);
    for (uint32_t c = 0; c < total; ++c) {
        session->buffers[c].isInput = c < session->inputs ? ASIOTrue : ASIOFalse;
        session->buffers[c].channelNum = static_cast<ASIOInt32>(c < session->inputs ? c : c - session->inputs);
    }
    g_session = session.get();
    if (session->driver->createBuffers(session->buffers.data(), static_cast<ASIOInt32>(total), static_cast<ASIOInt32>(session->frames), &g_callbacks) != ASE_OK) {
        g_session = nullptr;
        return fail("the driver wouldn't make its buffers");
    }
    session->types.resize(total);
    for (uint32_t c = 0; c < total; ++c) {
        ASIOChannelInfo info{};
        info.channel = session->buffers[c].channelNum;
        info.isInput = session->buffers[c].isInput;
        session->driver->getChannelInfo(&info);
        session->types[c] = info.type;
    }
    session->postOutput = session->driver->outputReady() == ASE_OK;
    session->scratch.assign(static_cast<size_t>(total) * session->frames, 0.0f);
    for (uint32_t c = 0; c < session->inputs; ++c) session->in.push_back(session->scratch.data() + static_cast<size_t>(c) * session->frames);
    for (uint32_t c = 0; c < session->outputs; ++c)
        session->out.push_back(session->scratch.data() + static_cast<size_t>(session->inputs + c) * session->frames);

    rate_ = rate;
    frames_ = session->frames;
    inputs_ = session->inputs;
    outputs_ = session->outputs;
    session.release();  // g_session owns it until close()
    open_ = true;
    return true;
}

bool AsioDevice::start(Callback callback, std::string& error) {
    if (!open_ || !g_session) {
        error = "not open";
        return false;
    }
    g_session->callback = std::move(callback);
    if (g_session->driver->start() != ASE_OK) {
        error = "the driver wouldn't start streaming";
        return false;
    }
    running_ = true;
    return true;
}

void AsioDevice::close() {
    if (!open_ || !g_session) return;
    Session* s = g_session;
    if (running_) s->driver->stop();
    s->driver->disposeBuffers();
    g_session = nullptr;
    s->driver->Release();
    if (s->comMine) CoUninitialize();
    delete s;
    open_ = running_ = false;
}

uint64_t AsioDevice::callbacks() const { return g_session ? g_session->callbacks.load() : 0; }
bool AsioDevice::controlPanel() { return open_ && g_session && g_session->driver->controlPanel() == ASE_OK; }
bool AsioDevice::resetRequested() const { return g_session && g_session->reset.load(); }

#else  // built without the ASIO SDK

bool AsioDevice::available() { return false; }
bool AsioDevice::controlPanel() { return false; }
bool AsioDevice::open(const std::string&, std::string& error, uint32_t) {
    error = "built without the ASIO SDK";
    return false;
}
bool AsioDevice::start(Callback, std::string& error) {
    error = "built without the ASIO SDK";
    return false;
}
void AsioDevice::close() {}
uint64_t AsioDevice::callbacks() const { return 0; }
bool AsioDevice::resetRequested() const { return false; }

#endif

}  // namespace faider::windows
