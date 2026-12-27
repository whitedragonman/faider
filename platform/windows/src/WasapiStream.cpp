#include "faider/windows/WasapiStream.h"

#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <avrt.h>
#include <ksmedia.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <vector>

namespace faider::windows {
namespace {

template <typename T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

// ActivateAudioInterfaceAsync reports back through this; the stream thread waits for it.
class ActivationHandler
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase,
                                          IActivateAudioInterfaceCompletionHandler> {
public:
    ActivationHandler() { done = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~ActivationHandler() override { CloseHandle(done); }
    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* operation) override {
        Microsoft::WRL::ComPtr<IUnknown> unknown;
        HRESULT result = E_FAIL;
        if (SUCCEEDED(operation->GetActivateResult(&result, &unknown)) && SUCCEEDED(result)) unknown.As(&client);
        SetEvent(done);
        return S_OK;
    }
    HANDLE done = nullptr;
    Microsoft::WRL::ComPtr<IAudioClient> client;
};

std::string hr(const char* what, HRESULT h) {
    char buffer[96];
    snprintf(buffer, sizeof buffer, "%s failed (0x%08lX)", what, static_cast<unsigned long>(h));
    return buffer;
}

}  // namespace

bool WasapiStream::open(const std::string& deviceId, Mode mode, Callback callback, std::string& error) {
    return openStream(deviceId, 0, mode, std::move(callback), error);
}

bool WasapiStream::openApp(uint32_t processId, Callback callback, std::string& error) {
    return openStream({}, processId, Mode::App, std::move(callback), error);
}

bool WasapiStream::openStream(const std::string& deviceId, uint32_t processId, Mode mode, Callback callback, std::string& error) {
    close();
    callback_ = std::move(callback);
    stop_ = false;
    go_ = false;
    lost_ = false;
    state_ = 0;
    thread_ = std::thread([this, deviceId, processId, mode] { run(deviceId, processId, mode); });
    while (state_.load() == 0) std::this_thread::yield();
    if (state_.load() == 2) {
        lost_ = true;  // (not open: whoever reopens it tries again later)
        error = error_;
        thread_.join();
        return false;
    }
    return true;
}

void WasapiStream::start() { go_ = true; }

void WasapiStream::close() {
    stop_ = true;
    go_ = true;
    if (thread_.joinable()) thread_.join();
}

void WasapiStream::run(std::string deviceId, uint32_t processId, Mode mode) {
    const bool comMine = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    auto fail = [&](std::string message) {
        error_ = std::move(message);
        state_ = 2;
    };
    // The COM objects live in this lambda, so they're released before CoUninitialize.
    [&] {
        Com<IAudioClient> client;
        WAVEFORMATEXTENSIBLE want{};
        HRESULT h = S_OK;
        if (mode == Mode::App) {
            // Process loopback has no device and no mix format of its own: 48 kHz float stereo,
            // which Windows converts to.
            AUDIOCLIENT_ACTIVATION_PARAMS params{};
            params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
            params.ProcessLoopbackParams.TargetProcessId = processId;
            params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
            PROPVARIANT activation{};
            activation.vt = VT_BLOB;
            activation.blob.cbSize = sizeof(params);
            activation.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
            auto handler = Microsoft::WRL::Make<ActivationHandler>();
            Microsoft::WRL::ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
            h = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &activation,
                                            handler.Get(), &operation);
            if (FAILED(h) || WaitForSingleObject(handler->done, 3000) != WAIT_OBJECT_0 || !handler->client)
                return fail("Windows refused app capture (it needs Windows 10 2004 or later)");
            client.p = handler->client.Detach();
            want.Format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            want.Format.nChannels = 2;
            want.Format.nSamplesPerSec = 48000;
            want.Format.wBitsPerSample = 32;
            want.Format.nBlockAlign = 8;
            want.Format.nAvgBytesPerSec = 48000 * 8;
        } else {
            Com<IMMDeviceEnumerator> enumerator;
            Com<IMMDevice> device;
            h = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                 reinterpret_cast<void**>(&enumerator));
            if (FAILED(h)) return fail(hr("Creating the device enumerator", h));
            const EDataFlow flow = mode == Mode::Capture ? eCapture : eRender;
            if (deviceId.empty()) h = enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device);
            else h = enumerator->GetDevice(widen(deviceId).c_str(), &device);
            if (FAILED(h)) return fail(hr("Finding the device", h));
            h = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
            if (FAILED(h)) return fail(hr("Opening the device", h));

            WAVEFORMATEX* mix = nullptr;
            h = client->GetMixFormat(&mix);
            if (FAILED(h)) return fail(hr("Reading the device's format", h));
            // Float32 at the device's own rate and channel count; Windows converts if its mix differs.
            want.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
            want.Format.nChannels = mix->nChannels;
            want.Format.nSamplesPerSec = mix->nSamplesPerSec;
            want.Format.wBitsPerSample = 32;
            want.Format.nBlockAlign = static_cast<WORD>(4 * mix->nChannels);
            want.Format.nAvgBytesPerSec = want.Format.nSamplesPerSec * want.Format.nBlockAlign;
            want.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
            want.Samples.wValidBitsPerSample = 32;
            want.dwChannelMask =
                mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE ? reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask : 0;
            want.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
            CoTaskMemFree(mix);
        }

        const bool render = mode == Mode::Render;
        // The device's period (10 ms on most); process loopback has none of its own.
        REFERENCE_TIME period = 0, minimum = 0;
        if (FAILED(client->GetDevicePeriod(&period, &minimum)) || period <= 0) period = 100000;
        DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (mode == Mode::Loopback || mode == Mode::App) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        // Render: room for three periods (two kept queued). Capture: 50 ms of room, drained every
        // period, so a late wake loses nothing (an app capture: 20 ms, as Windows takes for it).
        REFERENCE_TIME duration = render ? 3 * period : mode == Mode::App ? 200000 : 500000;
        h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, duration, 0, &want.Format, nullptr);
        if (FAILED(h)) return fail(hr("Starting the device", h));

        UINT32 bufferFrames = 0;
        const double rate = static_cast<double>(want.Format.nSamplesPerSec);
        if (mode == Mode::App) {
            // Process loopback has no buffer size of its own: Windows says S_OK and gives a number that means
            // nothing (billions of frames). What was asked for; a bigger packet is split below.
            bufferFrames = static_cast<UINT32>(duration * rate / 1.0e7 + 0.5);
        } else {
            h = client->GetBufferSize(&bufferFrames);
            if (FAILED(h)) return fail(hr("Reading the device's buffer size", h));
        }
        const UINT32 periodFrames = std::clamp<UINT32>(static_cast<UINT32>(period * rate / 1.0e7 + 0.5), 16u, std::max(16u, bufferFrames));
        HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        client->SetEventHandle(event);
        Com<IAudioRenderClient> renderClient;
        Com<IAudioCaptureClient> captureClient;
        h = render ? client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&renderClient))
                   : client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&captureClient));
        if (FAILED(h)) {
            CloseHandle(event);
            return fail(hr("Reaching the device's buffer", h));
        }

        // Render: one period per callback. Capture: a packet at most the buffer.
        format_ = {rate, want.Format.nChannels, render ? periodFrames : bufferFrames, periodFrames};
        state_ = 1;
        while (!go_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));

        DWORD taskIndex = 0;
        HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
        std::vector<float> silence(static_cast<size_t>(bufferFrames) * format_.channels, 0.0f);

        // Render: tops the device up to two periods queued, a period at a time.
        const UINT32 queued = std::min(bufferFrames, 2 * periodFrames);
        auto topUp = [&]() -> bool {
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding))) return false;  // the device went away
            while (padding + periodFrames <= queued && !stop_.load()) {
                BYTE* data = nullptr;
                if (FAILED(renderClient->GetBuffer(periodFrames, &data))) return false;
                callback_(reinterpret_cast<float*>(data), periodFrames, format_.channels);
                renderClient->ReleaseBuffer(periodFrames, 0);
                ++callbacks_;
                frames_ += periodFrames;
                padding += periodFrames;
            }
            return true;
        };
        // Capture: everything waiting, packet by packet.
        auto drain = [&]() -> bool {
            UINT32 packet = 0;
            while (!stop_.load()) {
                if (FAILED(captureClient->GetNextPacketSize(&packet))) return false;  // the device (or the app's session) went away
                if (packet == 0) return true;
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD status = 0;
                if (FAILED(captureClient->GetBuffer(&data, &frames, &status, nullptr, nullptr))) return false;
                const bool quiet = (status & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                for (UINT32 done = 0; done < frames;) {  // (never more than the buffer per callback)
                    const UINT32 n = std::min(frames - done, bufferFrames);
                    callback_(quiet ? silence.data() : reinterpret_cast<float*>(data) + static_cast<size_t>(done) * format_.channels, n,
                              format_.channels);
                    done += n;
                }
                captureClient->ReleaseBuffer(frames);
                ++callbacks_;
                frames_ += frames;
            }
            return true;
        };

        if (!stop_.load()) {
            state_ = 3;
            bool ok = render ? topUp() : true;  // (render: queued before it starts, so it opens without a gap)
            client->Start();
            const DWORD wait = std::max<DWORD>(2, static_cast<DWORD>(period / 10000) + 1);
            while (ok && !stop_.load()) {
                const DWORD woke = WaitForSingleObject(event, render ? 200 : wait);
                if (render) {
                    // (on a timeout too: a device gone may stop signalling, and only asking finds it gone)
                    if (woke == WAIT_OBJECT_0 || woke == WAIT_TIMEOUT) ok = topUp();
                } else {
                    ok = drain();  // (loopback: Windows signals only while something plays)
                }
            }
            if (!stop_.load()) lost_ = true;  // left the loop on its own: the device is gone
            client->Stop();
        }
        if (task) AvRevertMmThreadCharacteristics(task);
        CloseHandle(event);
    }();
    if (comMine) CoUninitialize();
}

}  // namespace faider::windows
