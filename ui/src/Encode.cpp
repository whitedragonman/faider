#include "Encode.h"

#include "Settings.h"

namespace faider::ui::encode {

using namespace juce;

const std::vector<Format>& formats() {
    static const std::vector<Format> list = {
        {"wav", "WAV (32-bit float)", "wav", false}, {"flac", "FLAC (24-bit)", "flac", false}, {"aiff", "AIFF (24-bit)", "aiff", false},
        {"ogg", "OGG Vorbis (192k)", "ogg", false},  {"mp3", "MP3 (320k)", "mp3", true},       {"aac", "AAC (256k, M4A)", "m4a", true},
        {"opus", "Opus (192k)", "opus", true},       {"alac", "ALAC (M4A)", "m4a", true},
    };
    return list;
}

const Format* find(const String& id) {
    for (const auto& f : formats())
        if (id == f.id) return &f;
    return nullptr;
}

File ffmpeg() {
    const File picked(settings::get("ffmpeg"));
    if (picked.existsAsFile()) return picked;
    for (const auto& dir : StringArray::fromTokens(SystemStats::getEnvironmentVariable("PATH", {}), ";", "\"")) {
        if (dir.trim().isEmpty() || !File::isAbsolutePath(dir.trim())) continue;
        const File f = File(dir.trim()).getChildFile("ffmpeg.exe");
        if (f.existsAsFile()) return f;
    }
    return {};
}

String convert(const File& wav, const String& format, File& out) {
    const Format* f = find(format);
    if (!f) return "no format \"" + format + "\"";
    if (!wav.existsAsFile()) return wav.getFullPathName() + " isn't there";
    if (String(f->id) == "wav") {
        out = wav;
        return {};
    }
    out = wav.withFileExtension(f->ext);
    if (f->ffmpeg) {
        const File exe = ffmpeg();
        if (exe == File()) return "ffmpeg wasn't found";
        StringArray args{exe.getFullPathName(), "-y", "-hide_banner", "-loglevel", "error", "-i", wav.getFullPathName()};
        const String id = f->id;
        if (id == "mp3") args.addArray({"-c:a", "libmp3lame", "-b:a", "320k"});
        else if (id == "aac") args.addArray({"-c:a", "aac", "-b:a", "256k"});
        else if (id == "opus") args.addArray({"-c:a", "libopus", "-b:a", "192k"});
        else if (id == "alac") args.addArray({"-c:a", "alac"});
        args.add(out.getFullPathName());
        ChildProcess p;  // (no window: it's started without a console)
        if (!p.start(args, ChildProcess::wantStdOut | ChildProcess::wantStdErr)) return "ffmpeg didn't start";
        const String said = p.readAllProcessOutput();
        if (p.getExitCode() != 0 || !out.existsAsFile()) {
            out.deleteFile();
            return "ffmpeg: " + (said.trim().isEmpty() ? String("failed") : said.trim().upToFirstOccurrenceOf("\n", false, false));
        }
    } else {
        AudioFormatManager manager;
        manager.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader(manager.createReaderFor(wav));
        if (!reader) return "the WAV can't be read";
        std::unique_ptr<AudioFormat> target;
        int bits = 24, quality = 0;
        if (String(f->id) == "flac") target = std::make_unique<FlacAudioFormat>();
        else if (String(f->id) == "aiff") target = std::make_unique<AiffAudioFormat>();
        else {
            target = std::make_unique<OggVorbisAudioFormat>();
            bits = 32;
            quality = std::max(0, target->getQualityOptions().indexOf("192 kbps"));
        }
        out.deleteFile();
        auto stream = std::make_unique<FileOutputStream>(out);
        if (stream->failedToOpen()) return "can't write " + out.getFullPathName();
        std::unique_ptr<AudioFormatWriter> writer(
            target->createWriterFor(stream.get(), reader->sampleRate, reader->numChannels, bits, {}, quality));
        if (!writer) {
            stream.reset();
            out.deleteFile();
            return String(f->label) + " can't take " + String(static_cast<int>(reader->numChannels)) + " channels at " +
                   String(static_cast<int>(reader->sampleRate)) + " Hz";
        }
        stream.release();  // (the writer owns it now)
        const bool ok = writer->writeFromAudioReader(*reader, 0, -1);
        writer.reset();
        if (!ok) {
            out.deleteFile();
            return "writing " + out.getFileName() + " failed";
        }
    }
    wav.deleteFile();
    return {};
}

Queue::~Queue() {
    // The one running is waited for; if it's still going (a long file), it's left to finish as the
    // program ends (ffmpeg runs on by itself) rather than its thread killed part way.
    if (!pool_->removeAllJobs(false, 60000)) (void)pool_.release();
}

void Queue::convert(const File& wav, const String& format, std::function<void(File, String)> done) {
    pool_->addJob([wav, format, done = std::move(done)] {
        File out;
        const String error = encode::convert(wav, format, out);
        MessageManager::callAsync([done, out, error] { done(out, error); });
    });
}

}  // namespace faider::ui::encode