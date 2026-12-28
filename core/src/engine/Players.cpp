#include "faider/engine/Players.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace faider::engine {

// ---------------------------------------------------------------- pads

bool PadPlayer::push(const Command& c) {
    const uint32_t w = write_.load(std::memory_order_relaxed);
    if (w - read_.load(std::memory_order_acquire) >= queue_.size()) return false;
    queue_[w % queue_.size()] = c;
    write_.store(w + 1, std::memory_order_release);
    return true;
}

bool PadPlayer::load(uint32_t pad, const std::string& path, std::string& error) {
    if (pad >= kPads) {
        error = "no such pad";
        return false;
    }
    auto reader = opener_ ? opener_(path, rate_, error) : nullptr;
    if (!reader) {
        if (error.empty()) error = "no decoder";
        return false;
    }
    auto sample = std::make_unique<Sample>();
    std::vector<float> l(8192), r(8192);
    for (;;) {
        const uint32_t n = reader->read(l.data(), r.data(), 8192);
        if (n == 0) break;
        sample->left.insert(sample->left.end(), l.begin(), l.begin() + n);
        sample->right.insert(sample->right.end(), r.begin(), r.begin() + n);
        if (sample->left.size() > static_cast<size_t>(rate_ * 600.0)) {
            error = "longer than 10 minutes: that's a job for the tape";
            return false;
        }
    }
    if (sample->left.empty()) {
        error = path + " has no sound in it";
        return false;
    }
    // Replaced samples the audio side has let go of: freed.
    const uint32_t done = read_.load(std::memory_order_acquire);
    std::erase_if(retired_, [&](const Retired& r) { return static_cast<int32_t>(done - r.after) >= 0; });
    if (!push({Command::Load, pad, sample.get(), 1.0f, {}})) {
        error = "busy: try again";
        return false;
    }
    if (library_[pad]) retired_.push_back({std::move(library_[pad]), write_.load(std::memory_order_relaxed)});
    loaded_[pad] = sample.get();
    paths_[pad] = path;
    library_[pad] = std::move(sample);
    return true;
}

bool PadPlayer::trigger(uint32_t pad, float gain) {
    return pad < kPads && loaded_[pad] && push({Command::Trigger, pad, nullptr, std::clamp(gain, 0.0f, 4.0f), {}});
}

void PadPlayer::release(uint32_t pad) {
    if (pad < kPads) push({Command::Release, pad, nullptr, 0.0f, {}});
}

void PadPlayer::stop(uint32_t pad) { push({Command::Stop, pad, nullptr, 0.0f, {}}); }

bool PadPlayer::setOptions(uint32_t pad, PadOptions o) {
    if (pad >= kPads) return false;
    o.choke = std::min<uint8_t>(o.choke, 8);
    o.db = std::clamp(o.db, -60.0f, 12.0f);
    o.start = std::max(0.0, o.start);
    o.end = std::max(0.0, o.end);
    o.fadeIn = std::clamp(o.fadeIn, 0.0, 5.0);
    o.fadeOut = std::clamp(o.fadeOut, 0.0, 5.0);
    if (!push({Command::Options, pad, nullptr, 0.0f, o})) return false;
    options_[pad] = o;
    return true;
}

double PadPlayer::seconds(uint32_t pad) const {
    return pad < kPads && loaded_[pad] ? static_cast<double>(loaded_[pad]->left.size()) / rate_ : 0.0;
}

void PadPlayer::fade(Voice& v) const {
    if (!v.sample || v.releaseTotal) return;
    v.releaseTotal = v.release = std::max<size_t>(static_cast<size_t>(playing_[v.pad].fadeOut * rate_), static_cast<size_t>(rate_ * 0.005));
}

void PadPlayer::read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept {
    // Commands first.
    uint32_t r = read_.load(std::memory_order_relaxed);
    const uint32_t w = write_.load(std::memory_order_acquire);
    for (; r != w; ++r) {
        const Command& c = queue_[r % queue_.size()];
        if (c.kind == Command::Load) {
            for (auto& v : voices_)
                if (v.sample && v.pad == c.pad) v.sample = nullptr;  // a reloaded pad stops what it was playing
            pads_[c.pad] = c.sample;
        } else if (c.kind == Command::Options) {
            playing_[c.pad] = c.options;
        } else if (c.kind == Command::Trigger && pads_[c.pad]) {
            const PadOptions& o = playing_[c.pad];
            Voice* slot = nullptr;
            for (auto& v : voices_)
                if (v.sample && v.pad == c.pad) slot = &v;  // the same pad again
            if (slot && o.mode == PadOptions::Loop && !slot->releaseTotal) {  // (a loop: the second press stops it)
                fade(*slot);
                continue;
            }
            if (o.choke)
                for (auto& v : voices_)
                    if (v.sample && v.pad != c.pad && playing_[v.pad].choke == o.choke) fade(v);
            for (auto& v : voices_)
                if (!slot && !v.sample) slot = &v;
            if (!slot) {  // every voice busy: the one furthest along gives way
                slot = &voices_[0];
                for (auto& v : voices_)
                    if (v.played > slot->played) slot = &v;
            }
            const Sample* s = pads_[c.pad];
            const size_t size = s->left.size();
            size_t start = std::min(size - 1, static_cast<size_t>(o.start * rate_));
            size_t end = o.end > 0.0 ? std::min(size, static_cast<size_t>(o.end * rate_)) : size;
            if (end <= start + 1) start = 0, end = size;  // (a trim that leaves nothing: the whole file)
            const float level = o.db <= -60.0f ? 0.0f : std::pow(10.0f, o.db / 20.0f);
            *slot = Voice{s, c.pad, start, start, end, 0, static_cast<size_t>(o.fadeIn * rate_), static_cast<size_t>(o.fadeOut * rate_),
                          0, 0, c.gain * level, o.mode == PadOptions::Loop};
        } else if (c.kind == Command::Release) {
            if (playing_[c.pad].mode == PadOptions::Hold)
                for (auto& v : voices_)
                    if (v.sample && v.pad == c.pad) fade(v);
        } else if (c.kind == Command::Stop) {
            for (auto& v : voices_)
                if (c.pad >= kPads || v.pad == c.pad) fade(v);
        }
    }
    read_.store(r, std::memory_order_release);

    uint32_t active = 0;
    for (auto& v : voices_) {
        if (!v.sample) continue;
        const float* sl = v.sample->left.data();
        const float* sr = v.sample->right.data();
        for (uint32_t i = 0; i < frames; ++i) {
            if (v.pos >= v.end) {
                if (!v.loop) {
                    v.sample = nullptr;
                    break;
                }
                v.pos = v.start;
            }
            float env = v.gain;
            if (v.played < v.fadeIn) env *= static_cast<float>(v.played) / static_cast<float>(v.fadeIn);
            if (!v.loop && v.end - v.pos < v.fadeOut) env *= static_cast<float>(v.end - v.pos) / static_cast<float>(v.fadeOut);
            if (v.releaseTotal) {
                if (v.release == 0) {
                    v.sample = nullptr;
                    break;
                }
                env *= static_cast<float>(v.release--) / static_cast<float>(v.releaseTotal);
            }
            if (numChannels == 1) ch[0][i] += 0.5f * (sl[v.pos] + sr[v.pos]) * env;
            else {
                ch[0][i] += sl[v.pos] * env;
                ch[1][i] += sr[v.pos] * env;
            }
            ++v.pos;
            ++v.played;
        }
        if (v.sample) ++active;
    }
    active_.store(active, std::memory_order_relaxed);
}
// ---------------------------------------------------------------- tape

TapePlayer::TapePlayer(AudioOpener opener, double sampleRate) : opener_(std::move(opener)), rate_(sampleRate) {
    capacity_ = static_cast<size_t>(sampleRate * 2.0);
    ring_.assign(capacity_ * 2, 0.0f);
    thread_ = std::thread([this] { decoder(); });
}

TapePlayer::~TapePlayer() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

void TapePlayer::add(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    playlist_.push_back({nextId_++, path});
}

void TapePlayer::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    playlist_.clear();
    item_ = 0;
    restart_ = true;
    playing_ = false;
    flush_ = true;
}

void TapePlayer::play(bool playing) {
    std::lock_guard<std::mutex> lock(mutex_);
    // All of it decoded and heard: from the top.
    if (playing && !playlist_.empty() && item_ >= playlist_.size() && !restart_ && !flush_.load() && tail_.load() >= head_.load()) {
        item_ = 0;
        restart_ = true;
    }
    playing_ = playing;
}

void TapePlayer::next() {
    std::lock_guard<std::mutex> lock(mutex_);
    // After the one heard, not the one being decoded (that can be further on); pressed again before
    // it has moved, one further.
    const int heard = restart_ || flush_.load() ? -1 : placeOf(current_.load());
    item_ = std::min(playlist_.size(), (heard >= 0 ? static_cast<size_t>(heard) : item_) + 1);
    restart_ = true;
}

bool TapePlayer::go(size_t item) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (item >= playlist_.size()) return false;
    item_ = item;
    restart_ = true;
    return true;
}

bool TapePlayer::remove(size_t item) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (item >= playlist_.size()) return false;
    const bool inUse = item == item_ || playlist_[item].id == current_.load();
    playlist_.erase(playlist_.begin() + static_cast<std::ptrdiff_t>(item));
    if (inUse) {
        item_ = item;
        restart_ = true;
    } else if (item < item_) {
        --item_;
    }
    return true;
}

bool TapePlayer::move(size_t item, size_t to) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (item >= playlist_.size() || to >= playlist_.size()) return false;
    const int decoding = item_ < playlist_.size() ? playlist_[item_].id : -1;
    const Item moved = playlist_[item];
    playlist_.erase(playlist_.begin() + static_cast<std::ptrdiff_t>(item));
    playlist_.insert(playlist_.begin() + static_cast<std::ptrdiff_t>(to), moved);
    if (decoding >= 0) item_ = static_cast<size_t>(placeOf(decoding));
    return true;
}

int TapePlayer::placeOf(int id) const {
    for (size_t i = 0; i < playlist_.size(); ++i)
        if (playlist_[i].id == id) return static_cast<int>(i);
    return -1;
}

int TapePlayer::current() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return placeOf(current_.load());
}

std::vector<std::string> TapePlayer::playlist() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    for (const Item& i : playlist_) out.push_back(i.path);
    return out;
}

std::string TapePlayer::lastError() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

double TapePlayer::position() const {
    const uint64_t heard = tail_.load(), start = itemStart_.load();
    return heard > start ? static_cast<double>(heard - start) / rate_ : 0.0;
}

void TapePlayer::decoder() {
    std::vector<float> l(4096), r(4096);
    std::unique_ptr<AudioReader> reader;
    bool any = false;  // (this file has had something in it)
    while (!stop_.load()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (restart_) {
                restart_ = false;
                reader.reset();
                flush_ = true;  // what's buffered isn't what comes next
            }
        }
        if (flush_.load()) {  // (the audio thread empties the ring; wait for it)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        if (!reader) {
            Item item;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (item_ >= playlist_.size() && loop_.load()) item_ = 0;
                if (item_ < playlist_.size()) item = playlist_[item_];
                // All of it decoded and heard: stopped, as the deck and the play/pause keys then have it.
                else if (!playlist_.empty() && !restart_ && !flush_.load() && tail_.load() >= head_.load()) playing_ = false;
            }
            if (item.path.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            std::string error;
            reader = opener_ ? opener_(item.path, rate_, error) : nullptr;
            any = false;
            if (!reader) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    error_ = item.path + ": " + error;
                    if (!restart_) ++item_;  // a file that won't open is skipped
                }
                if (loop_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(50));  // (none may open)
                continue;
            }
            const uint32_t m = marksWritten_.load();
            marks_[m % marks_.size()].at = head_.load();
            marks_[m % marks_.size()].item = item.id;
            marksWritten_.store(m + 1, std::memory_order_release);
        }
        const uint64_t head = head_.load(std::memory_order_relaxed), tail = tail_.load(std::memory_order_acquire);
        const size_t room = capacity_ - static_cast<size_t>(head - tail);
        if (room < 4096 + 1) {  // (the frame before the one heard is kept: read() draws its curve through it)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        const uint32_t n = reader->read(l.data(), r.data(), 4096);
        if (n == 0) {  // the end of this file: straight on to the next
            reader.reset();
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!restart_) ++item_;
            }
            if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(20));  // (an empty one, perhaps looped)
            continue;
        }
        any = true;
        for (uint32_t i = 0; i < n; ++i) {
            float* frame = ring_.data() + ((head + i) % capacity_) * 2;
            frame[0] = l[i];
            frame[1] = r[i];
        }
        head_.store(head + n, std::memory_order_release);
    }
}

void TapePlayer::read(float* const* ch, uint32_t numChannels, uint32_t frames) noexcept {
    const bool leaving = flush_.load(std::memory_order_acquire);  // the decoder starts over: drop what's buffered
    auto drop = [this] {
        tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release);
        first_ = tail_.load(std::memory_order_relaxed);
        between_ = 0.0;
        if (!playing_.load(std::memory_order_relaxed)) speed_.store(0.0f, std::memory_order_relaxed);
        marksWritten_.store(0);
        current_ = -1;
        fade_ = 1.0f;
        flush_.store(false, std::memory_order_release);
    };
    // (what's being heard goes down to silence first, over 5 ms: cut off, it would click)
    if (leaving && (fade_ <= 0.0f || speed_.load(std::memory_order_relaxed) <= 0.0f || tail_.load(std::memory_order_relaxed) >= head_.load(std::memory_order_acquire))) return drop();
    const bool on = playing_.load(std::memory_order_relaxed);
    float speed = speed_.load(std::memory_order_relaxed);
    if (!on && speed <= 0.0f) return;
    uint64_t tail = tail_.load(std::memory_order_relaxed);
    const uint64_t head = head_.load(std::memory_order_acquire);
    auto perFrame = [this](double seconds) { return seconds > 0.0 ? static_cast<float>(1.0 / (seconds * rate_)) : 1.0f; };
    const float up = perFrame(spinUp_.load(std::memory_order_relaxed)), down = perFrame(spinDown_.load(std::memory_order_relaxed));
    auto put = [&](uint32_t i, float l, float r) {
        if (numChannels == 1) ch[0][i] = 0.5f * (l + r);
        else ch[0][i] = l, ch[1][i] = r;
    };
    for (uint32_t i = 0; i < frames && tail < head;) {
        if (on && speed >= 1.0f && between_ == 0.0) {  // at speed: the frames as they are
            const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(frames - i, head - tail));
            for (uint32_t k = 0; k < n; ++k) {
                const float* frame = ring_.data() + ((tail + k) % capacity_) * 2;
                put(i + k, frame[0], frame[1]);
            }
            i += n;
            tail += n;
            continue;
        }
        speed = on ? std::min(1.0f, speed + up) : speed - down;
        if (speed <= 0.0f) break;
        // Between two frames: a curve through the four around it. Quieter as it nears a stop, as a
        // tape's own level falls, so it ends in silence and not a click.
        auto at = [&](int64_t offset, int side) {
            const int64_t want = static_cast<int64_t>(tail) + offset;
            const uint64_t k = static_cast<uint64_t>(std::clamp(want, static_cast<int64_t>(first_), static_cast<int64_t>(head) - 1));
            return ring_[(k % capacity_) * 2 + static_cast<size_t>(side)];
        };
        const float t = static_cast<float>(between_), gain = std::min(1.0f, speed * 4.0f);
        float out[2];
        for (int side = 0; side < 2; ++side) {
            const float a = at(-1, side), b = at(0, side), c = at(1, side), d = at(2, side);
            out[side] = gain * (b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a))));
        }
        put(i++, out[0], out[1]);
        // At full speed but between frames: a hair faster until it's on one, then the frames as they are.
        double step = speed;
        if (on && speed >= 1.0f && between_ > 0.0) step += std::min(1.0 - between_, 1.0 / 512.0);
        between_ += step;
        while (between_ >= 1.0 - 1e-9) {
            between_ -= 1.0;
            ++tail;
        }
        if (between_ < 1e-9) between_ = 0.0;
        tail = std::min(tail, head);
    }
    if (speed < 0.0f || (!on && tail >= head)) speed = 0.0f;
    speed_.store(speed, std::memory_order_relaxed);
    tail_.store(tail, std::memory_order_release);
    if (leaving) {
        const float by = static_cast<float>(1.0 / (0.005 * rate_));
        for (uint32_t i = 0; i < frames; ++i) {
            fade_ = std::max(0.0f, fade_ - by);
            for (uint32_t c = 0; c < std::min(numChannels, 2u); ++c) ch[c][i] *= fade_;
        }
        if (fade_ <= 0.0f) return drop();
    }
    // Which item is being heard: the last mark at or before what's been played.
    const uint32_t marks = marksWritten_.load(std::memory_order_acquire);
    for (uint32_t k = marks > marks_.size() ? marks - static_cast<uint32_t>(marks_.size()) : 0; k < marks; ++k) {
        const Mark& m = marks_[k % marks_.size()];
        if (m.at.load() <= tail && (m.item.load() != current_.load() || m.at.load() != itemStart_.load())) {
            if (k + 1 == marks || marks_[(k + 1) % marks_.size()].at.load() > tail) {
                current_ = m.item.load();
                itemStart_ = m.at.load();
            }
        }
    }
}

}  // namespace faider::engine
