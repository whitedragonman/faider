#include "faider/windows/WindowsDevices.h"

#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ks.h>
#include <ksmedia.h>

#include <algorithm>
#include <atomic>
#include <utility>

namespace {

// Windows' own interface behind the Sound settings: choosing the default device. It isn't in the
// SDK's headers (sound utilities use it widely); its layout has been the same since Windows 7.
struct DECLSPEC_UUID("f8679f50-850a-41cf-9c72-430f290290c8") IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR deviceId, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR deviceId, INT visible) = 0;
};
class DECLSPEC_UUID("870af99c-171d-4f9e-af0d-e63df40c2bc9") CPolicyConfigClient;

template <typename T>
struct Com {  // releases on the way out
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

struct ComThread {
    const bool mine;
    ComThread() : mine(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {}
    ~ComThread() {
        if (mine) CoUninitialize();
    }
};

std::string narrow(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

bool enumerator(Com<IMMDeviceEnumerator>& e) {
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                      reinterpret_cast<void**>(&e)));
}

std::string idOf(IMMDevice* device) {
    LPWSTR id = nullptr;
    if (FAILED(device->GetId(&id))) return {};
    std::string s = narrow(id);
    CoTaskMemFree(id);
    return s;
}

std::string textOf(IMMDevice* device, const PROPERTYKEY& key) {
    Com<IPropertyStore> props;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props))) return {};
    PROPVARIANT v;
    PropVariantInit(&v);
    std::string text;
    if (SUCCEEDED(props->GetValue(key, &v)) && v.vt == VT_LPWSTR) text = narrow(v.pwszVal);
    PropVariantClear(&v);
    return text;
}
std::string nameOf(IMMDevice* device) { return textOf(device, PKEY_Device_FriendlyName); }

bool open(const std::string& id, Com<IMMDevice>& device) {
    Com<IMMDeviceEnumerator> e;
    if (!enumerator(e)) return false;
    const std::wstring w = widen(id);
    return SUCCEEDED(e->GetDevice(w.c_str(), &device));
}

bool volumeOf(const std::string& id, Com<IAudioEndpointVolume>& volume) {
    Com<IMMDevice> device;
    if (!open(id, device)) return false;
    DWORD state = 0;
    if (FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) return false;
    return SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume)));
}

EDataFlow flowOf(IMMDevice* device) {
    Com<IMMEndpoint> endpoint;
    EDataFlow flow = eRender;
    if (SUCCEEDED(device->QueryInterface(__uuidof(IMMEndpoint), reinterpret_cast<void**>(&endpoint))))
        endpoint->GetDataFlow(&flow);
    return flow;
}

constexpr ERole kRoles[] = {eConsole, eMultimedia, eCommunications};  // devices::Role's order

}  // namespace

namespace faider::windows {

std::vector<devices::DeviceInfo> WindowsDevices::list() const {
    const ComThread com;
    std::vector<devices::DeviceInfo> out;
    Com<IMMDeviceEnumerator> e;
    if (!enumerator(e)) return out;
    Com<IMMDeviceCollection> collection;
    if (FAILED(e->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE | DEVICE_STATE_DISABLED | DEVICE_STATE_UNPLUGGED, &collection)))
        return out;
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> device;
        if (FAILED(collection->Item(i, &device))) continue;
        DWORD state = 0;
        device->GetState(&state);
        out.push_back({idOf(device.p), nameOf(device.p),
                       flowOf(device.p) == eCapture ? devices::Flow::Capture : devices::Flow::Render,
                       state == DEVICE_STATE_ACTIVE, state != DEVICE_STATE_DISABLED,
                       textOf(device.p, PKEY_DeviceInterface_FriendlyName)});
    }
    return out;
}

namespace {

bool policy(Com<IPolicyConfig>& p) {
    return SUCCEEDED(CoCreateInstance(__uuidof(CPolicyConfigClient), nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig), reinterpret_cast<void**>(&p)));
}

std::optional<devices::DeviceFormat> formatOf(const WAVEFORMATEX* w) {
    if (!w) return std::nullopt;
    devices::DeviceFormat f{w->nSamplesPerSec, w->wBitsPerSample, w->nChannels, w->wFormatTag == WAVE_FORMAT_IEEE_FLOAT};
    if (w->wFormatTag == WAVE_FORMAT_EXTENSIBLE && w->cbSize >= 22) {
        const auto* x = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(w);
        f.floating = x->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        if (x->Samples.wValidBitsPerSample) f.bits = x->Samples.wValidBitsPerSample;
    }
    return f;
}

// The format as Windows writes it for a device: extensible, the channel mask of the usual layout.
WAVEFORMATEXTENSIBLE waveOf(const devices::DeviceFormat& f) {
    WAVEFORMATEXTENSIBLE x{};
    x.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    x.Format.nChannels = static_cast<WORD>(f.channels);
    x.Format.nSamplesPerSec = f.sampleRate;
    x.Format.wBitsPerSample = static_cast<WORD>(f.bits == 24 ? 24 : f.bits);
    x.Format.nBlockAlign = static_cast<WORD>(f.channels * x.Format.wBitsPerSample / 8);
    x.Format.nAvgBytesPerSec = f.sampleRate * x.Format.nBlockAlign;
    x.Format.cbSize = 22;
    x.Samples.wValidBitsPerSample = static_cast<WORD>(f.bits);
    static const DWORD masks[] = {0, SPEAKER_FRONT_CENTER, KSAUDIO_SPEAKER_STEREO, 0x7, KSAUDIO_SPEAKER_QUAD, 0x37, KSAUDIO_SPEAKER_5POINT1,
                                  0x13F, KSAUDIO_SPEAKER_7POINT1_SURROUND};
    x.dwChannelMask = f.channels < 9 ? masks[f.channels] : 0;
    x.SubFormat = f.floating ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
    return x;
}

}  // namespace

std::optional<devices::DeviceFormat> WindowsDevices::format(const std::string& id) const {
    const ComThread com;
    Com<IPolicyConfig> p;
    if (!policy(p)) return std::nullopt;
    WAVEFORMATEX* w = nullptr;
    const std::wstring wid = widen(id);
    if (FAILED(p->GetDeviceFormat(wid.c_str(), FALSE, &w)) || !w) return std::nullopt;
    auto f = formatOf(w);
    CoTaskMemFree(w);
    return f;
}

std::vector<devices::DeviceFormat> WindowsDevices::formats(const std::string& id) const {
    // What Sound settings offers: each common rate and depth the device takes in exclusive mode,
    // at its present channel count. Asking (IsFormatSupported) opens nothing.
    const ComThread com;
    std::vector<devices::DeviceFormat> out;
    const auto now = format(id);
    if (!now) return out;
    Com<IMMDevice> device;
    if (!open(id, device)) return out;
    Com<IAudioClient> client;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)))) return out;
    for (uint32_t rate : {44100u, 48000u, 88200u, 96000u, 176400u, 192000u})
        for (auto [bits, floating] : {std::pair{16u, false}, std::pair{24u, false}, std::pair{32u, false}, std::pair{32u, true}}) {
            const devices::DeviceFormat f{rate, bits, now->channels, floating};
            WAVEFORMATEXTENSIBLE x = waveOf(f);
            if (client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &x.Format, nullptr) == S_OK) out.push_back(f);
        }
    // (Its present format is always among them, even if the driver won't say so for exclusive use.)
    if (std::find(out.begin(), out.end(), *now) == out.end()) out.insert(out.begin(), *now);
    return out;
}

bool WindowsDevices::setFormat(const std::string& id, const devices::DeviceFormat& f) {
    const ComThread com;
    Com<IPolicyConfig> p;
    if (!policy(p)) return false;
    WAVEFORMATEXTENSIBLE x = waveOf(f);
    // The second is the shared-mode mix format: Windows mixes in 32-bit float at the device's rate
    // and channels, whatever the device's own format.
    devices::DeviceFormat mixF = f;
    mixF.bits = 32;
    mixF.floating = true;
    WAVEFORMATEXTENSIBLE mix = waveOf(mixF);
    const std::wstring wid = widen(id);
    return SUCCEEDED(p->SetDeviceFormat(wid.c_str(), &x.Format, &mix.Format));
}

namespace {

class Notifications : public IMMNotificationClient {
public:
    std::atomic<bool> dirty{false};
    std::atomic<uint64_t> count{0};

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return raise(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return raise(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return raise(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return raise(); }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }  // (names, formats: frequent, not routing)

private:
    HRESULT raise() {
        ++count;
        dirty = true;
        return S_OK;
    }
    std::atomic<ULONG> refs_{1};
};

}  // namespace

struct DeviceWatcher::Impl {
    bool com = false;
    Com<IMMDeviceEnumerator> source;
    Notifications* client = nullptr;
    Impl() {
        com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        if (!enumerator(source)) return;
        client = new Notifications();
        if (FAILED(source->RegisterEndpointNotificationCallback(client))) {
            client->Release();
            client = nullptr;
        }
    }
    ~Impl() {
        if (client) {
            source->UnregisterEndpointNotificationCallback(client);
            client->Release();
        }
        if (source.p) {  // (before COM goes)
            source.p->Release();
            source.p = nullptr;
        }
        if (com) CoUninitialize();
    }
};

DeviceWatcher::DeviceWatcher() : impl_(std::make_unique<Impl>()) {}
DeviceWatcher::~DeviceWatcher() = default;
bool DeviceWatcher::watching() const { return impl_->client != nullptr; }
bool DeviceWatcher::take() { return impl_->client && impl_->client->dirty.exchange(false); }
uint64_t DeviceWatcher::notifications() const { return impl_->client ? impl_->client->count.load() : 0; }

bool WindowsDevices::setEnabled(const std::string& id, bool enabled) {
    const ComThread com;
    Com<IPolicyConfig> p;
    if (!policy(p)) return false;
    const std::wstring wid = widen(id);
    return SUCCEEDED(p->SetEndpointVisibility(wid.c_str(), enabled ? TRUE : FALSE));
}

std::optional<devices::DeviceState> WindowsDevices::state(const std::string& id) const {
    const ComThread com;
    Com<IAudioEndpointVolume> volume;
    if (!volumeOf(id, volume)) return std::nullopt;
    devices::DeviceState s;
    BOOL muted = FALSE;
    if (FAILED(volume->GetMasterVolumeLevelScalar(&s.volume)) || FAILED(volume->GetMute(&muted))) return std::nullopt;
    s.muted = muted != FALSE;

    Com<IMMDevice> device;
    Com<IMMDeviceEnumerator> e;
    if (open(id, device) && enumerator(e)) {
        const EDataFlow flow = flowOf(device.p);
        for (size_t r = 0; r < devices::kRoleCount; ++r) {
            Com<IMMDevice> def;
            s.defaultFor[r] = SUCCEEDED(e->GetDefaultAudioEndpoint(flow, kRoles[r], &def)) && idOf(def.p) == id;
        }
    }
    return s;
}

bool WindowsDevices::setVolume(const std::string& id, float v) {
    const ComThread com;
    Com<IAudioEndpointVolume> volume;
    return volumeOf(id, volume) && SUCCEEDED(volume->SetMasterVolumeLevelScalar(v, nullptr));
}

bool WindowsDevices::setMuted(const std::string& id, bool muted) {
    const ComThread com;
    Com<IAudioEndpointVolume> volume;
    return volumeOf(id, volume) && SUCCEEDED(volume->SetMute(muted ? TRUE : FALSE, nullptr));
}

bool WindowsDevices::setDefault(const std::string& id, devices::Role role) {
    const ComThread com;
    Com<IPolicyConfig> policy;
    if (FAILED(CoCreateInstance(__uuidof(CPolicyConfigClient), nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig),
                                reinterpret_cast<void**>(&policy))))
        return false;
    const std::wstring w = widen(id);
    return SUCCEEDED(policy->SetDefaultEndpoint(w.c_str(), kRoles[static_cast<size_t>(role)]));
}

}  // namespace faider::windows
