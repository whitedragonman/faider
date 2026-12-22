#include "faider/windows/MediaFile.h"

#include "faider/engine/DriftFifo.h"

#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <cmath>
#include <mutex>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace faider::windows {

namespace {

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

// Media Foundation once for the program; COM once per thread that opens files (left in place).
bool mediaFoundation() {
    thread_local bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) || true;
    (void)com;
    static std::once_flag once;
    static bool ok = false;
    std::call_once(once, [] { ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE)); });
    return ok;
}

class MfReader : public engine::AudioReader {
public:
    MfReader(ComPtr<IMFSourceReader> reader, uint32_t channels, double sourceRate, double rate, double seconds)
        : reader_(std::move(reader)), channels_(channels), rate_(rate), ratio_(sourceRate / rate), seconds_(seconds) {
        lagrange_[0].reset();
        lagrange_[1].reset();
    }

    uint32_t read(float* left, float* right, uint32_t frames) override {
        // Enough decoded for this many out (the interpolator takes about ratio per output, plus a few).
        const size_t needed = static_cast<size_t>(std::ceil(frames * ratio_)) + 4;
        while (pending_[0].size() < needed && !ended_) decodeMore();
        uint32_t out = frames;
        if (pending_[0].size() < needed) {  // the end: as many as what's left allows
            const double usable = static_cast<double>(pending_[0].size()) - 4.0;
            out = usable > 0.0 ? std::min(frames, static_cast<uint32_t>(usable / ratio_)) : 0;
        }
        if (out == 0) return 0;
        const uint32_t taken = lagrange_[0].process(ratio_, pending_[0].data(), left, out);
        lagrange_[1].process(ratio_, pending_[1].data(), right, out);
        for (auto& p : pending_) p.erase(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(taken, p.size())));
        return out;
    }

    double seconds() const override { return seconds_; }

private:
    void decodeMore() {
        DWORD stream = 0, flags = 0;
        LONGLONG time = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader_->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &stream, &flags, &time, &sample)) ||
            (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
            ended_ = true;
            return;
        }
        // The decoded format changed part way (some files switch channels or rate): read anew, so
        // the frames below are counted by what they now are.
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            ComPtr<IMFMediaType> now;
            UINT32 channels = 0, rate = 0;
            if (FAILED(reader_->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &now)) ||
                FAILED(now->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels)) || FAILED(now->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) ||
                channels == 0 || rate == 0) {
                ended_ = true;  // (a format it can't read: the end, rather than noise)
                return;
            }
            channels_ = channels;
            ratio_ = static_cast<double>(rate) / rate_;
        }
        if (!sample) return;
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return;
        BYTE* data = nullptr;
        DWORD bytes = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &bytes))) return;
        const auto* f = reinterpret_cast<const float*>(data);
        const size_t frames = bytes / (sizeof(float) * channels_);
        for (size_t i = 0; i < frames; ++i) {
            // Mono on both sides; more than two: the first two.
            pending_[0].push_back(f[i * channels_]);
            pending_[1].push_back(f[i * channels_ + (channels_ > 1 ? 1 : 0)]);
        }
        buffer->Unlock();
    }

    ComPtr<IMFSourceReader> reader_;
    uint32_t channels_;
    double rate_, ratio_, seconds_;
    std::vector<float> pending_[2];
    engine::Lagrange lagrange_[2];
    bool ended_ = false;
};

}  // namespace

std::unique_ptr<engine::AudioReader> openAudioFile(const std::string& path, double sampleRate, std::string& error) {
    if (!mediaFoundation()) {
        error = "Media Foundation isn't available";
        return nullptr;
    }
    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromURL(widen(path).c_str(), nullptr, &reader))) {
        error = "can't open " + path + " (missing, or not a file Windows can play)";
        return nullptr;
    }
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
    ComPtr<IMFMediaType> want;
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    if (FAILED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, want.Get()))) {
        error = path + " has no sound Windows can decode";
        return nullptr;
    }
    ComPtr<IMFMediaType> got;
    UINT32 channels = 0, rate = 0;
    if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &got)) ||
        FAILED(got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels)) || FAILED(got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) ||
        channels == 0 || rate == 0) {
        error = path + ": couldn't read its format";
        return nullptr;
    }
    double seconds = 0.0;
    PROPVARIANT duration;
    PropVariantInit(&duration);
    if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &duration)) &&
        duration.vt == VT_UI8)
        seconds = static_cast<double>(duration.uhVal.QuadPart) / 1.0e7;
    PropVariantClear(&duration);
    return std::make_unique<MfReader>(std::move(reader), channels, static_cast<double>(rate), sampleRate, seconds);
}

}  // namespace faider::windows
