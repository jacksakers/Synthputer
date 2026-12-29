#include "looper.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr size_t BLOCK = 32;

int clamp(int v, int lo, int hi) { return std::min(std::max(v, lo), hi); }

float softClip(float x) {
    if (x >= 1.5f) return 1.0f;
    if (x <= -1.5f) return -1.0f;
    return x - (4.0f / 27.0f) * x * x * x;
}
}  // namespace

int Track::find(int step, int pitch) const {
    for (int i = 0; i < count; ++i) {
        if (notes[i].step == step && notes[i].pitch == pitch) return i;
    }
    return -1;
}

int Track::findStep(int step) const {
    for (int i = 0; i < count; ++i) {
        if (notes[i].step == step) return i;
    }
    return -1;
}

void Looper::setBpm(int bpm) { song.bpm = clamp(bpm, 40, 240); }

void Looper::setSwing(int swing) { song.swing = clamp(swing, 50, 75); }

void Looper::setBars(int bars) {
    const int old = song.steps();
    song.bars = bars >= 4 ? 4 : bars >= 2 ? 2 : 1;

    // Growing the loop repeats the existing bars into the new space, unless notes
    // hidden by an earlier shrink are still there.
    for (int t = 0; t < TRACK_COUNT; ++t) {
        Track &track = song.tracks[t];
        bool occupied = false;
        for (int i = 0; i < track.count; ++i) occupied |= track.notes[i].step >= old;
        if (occupied) continue;
        const int count = track.count;
        for (int at = old; at < song.steps(); at += old) {
            for (int i = 0; i < count; ++i) {
                const Note n = track.notes[i];
                addNote(static_cast<TrackId>(t), at + n.step, n.pitch, n.len);
            }
        }
    }
    nextStep_ %= song.steps();
    step_ %= song.steps();
}

void Looper::play() {
    playing_ = true;
    ++pass_;
    step_ = 0;
    nextStep_ = 0;
    untilNext_ = 0;
    interval_ = 0;
    for (auto &track : song.tracks) {
        for (int i = 0; i < track.count; ++i) track.notes[i].skipOnce = false;
    }
}

void Looper::stop() {
    playing_ = false;
    synth.releaseSequenced();
}

bool Looper::addNote(TrackId id, int step, int pitch, int len) {
    Track &track = song.tracks[id];
    const Note note{static_cast<uint8_t>(step), static_cast<uint8_t>(pitch),
                    static_cast<uint8_t>(clamp(len, 1, STEPS_PER_BAR)), false};
    const int existing = id == BASS ? track.findStep(step) : track.find(step, pitch);
    if (existing >= 0) {
        track.notes[existing] = note;
        return true;
    }
    if (track.count >= MAX_NOTES) return false;
    track.notes[track.count++] = note;
    return true;
}

bool Looper::removeNote(TrackId id, int step, int pitch) {
    Track &track = song.tracks[id];
    const int i = track.find(step, pitch);
    if (i < 0) return false;
    track.notes[i] = track.notes[--track.count];
    return true;
}

int Looper::removeStep(TrackId id, int step) {
    Track &track = song.tracks[id];
    int removed = 0;
    for (int i; (i = track.findStep(step)) >= 0; ++removed) track.notes[i] = track.notes[--track.count];
    return removed;
}

int Looper::moveStep(TrackId id, int from, int delta) {
    Track &track = song.tracks[id];
    const int to = ((from + delta) % song.steps() + song.steps()) % song.steps();
    // Never merge into an occupied step: the notes could not be separated again.
    if (track.findStep(from) < 0 || track.findStep(to) >= 0) return from;
    for (int i = 0; i < track.count; ++i) {
        if (track.notes[i].step == from) track.notes[i].step = static_cast<uint8_t>(to);
    }
    return to;
}

Clip Looper::copy(TrackId id, int first, int length) const {
    const Track &track = song.tracks[id];
    Clip clip;
    clip.length = length;
    clip.drums = id == DRUMS;
    for (int i = 0; i < track.count; ++i) {
        Note n = track.notes[i];
        if (n.step < first || n.step >= first + length) continue;
        n.step = static_cast<uint8_t>(n.step - first);
        clip.notes[clip.count++] = n;
    }
    return clip;
}

void Looper::clearRange(TrackId id, int first, int length) {
    for (int step = first; step < first + length; ++step) removeStep(id, step);
}

void Looper::paste(TrackId id, int at, const Clip &clip) {
    clearRange(id, at, std::min(clip.length, song.steps() - at));
    for (int i = 0; i < clip.count; ++i) {
        const Note &n = clip.notes[i];
        if (at + n.step < song.steps()) addNote(id, at + n.step, n.pitch, n.len);
    }
}

void Looper::load(const Song &next) {
    synth.releaseSequenced();
    song = next;
    nextStep_ %= song.steps();
    step_ %= song.steps();
    // Keys still held down must not resize notes in the new song.
    for (auto &h : held_) h.active = false;
}

float Looper::stepStart(int step) const {
    const float base = stepSamples();
    return step * base + (step % 2 ? base * (song.swing / 50.0f - 1.0f) : 0.0f);
}

// The step nearest to what the player is hearing right now.
int Looper::quantize() const {
    const float length = song.steps() * stepSamples();
    float position = stepStart(step_) + (interval_ - untilNext_) - latency_;
    position = std::fmod(position, length);
    if (position < 0) position += length;

    int best = 0;
    float bestDistance = position;
    for (int s = 1; s <= song.steps(); ++s) {
        const float distance = std::fabs(position - (s == song.steps() ? length : stepStart(s)));
        if (distance < bestDistance) {
            best = s;
            bestDistance = distance;
        }
    }
    return best % song.steps();
}

void Looper::press(TrackId id, int pitch, bool record) {
    synth.noteOn(id, pitch, id == DRUMS ? 0 : Synth::HELD, song.tracks[id].params);
    if (!record || !playing_) return;

    // Before the first block is rendered the playhead is still at the very start.
    const int step = interval_ > 0 ? quantize() : 0;
    if (!addNote(id, step, pitch, 1)) return;
    if (step == nextStep_) song.tracks[id].notes[song.tracks[id].find(step, pitch)].skipOnce = true;

    if (id == DRUMS) return;
    for (auto &h : held_) {
        if (h.active) continue;
        h = {true, id, static_cast<uint8_t>(pitch), static_cast<uint8_t>(step), clock_};
        break;
    }
}

void Looper::release(TrackId id, int pitch) {
    synth.noteOff(id, pitch);
    for (auto &h : held_) {
        if (!h.active || h.track != id || h.pitch != pitch) continue;
        h.active = false;
        const int i = song.tracks[id].find(h.step, pitch);
        if (i >= 0) {
            const int len = static_cast<int>((clock_ - h.start) / stepSamples() + 0.5f);
            song.tracks[id].notes[i].len = static_cast<uint8_t>(clamp(len, 1, STEPS_PER_BAR));
        }
    }
}

void Looper::trigger(int step) {
    if (metronome && step % 4 == 0) synth.click(step % STEPS_PER_BAR == 0);

    for (int t = 0; t < TRACK_COUNT; ++t) {
        Track &track = song.tracks[t];
        for (int i = 0; i < track.count; ++i) {
            Note &n = track.notes[i];
            if (n.step != step) continue;
            if (n.skipOnce) {
                n.skipOnce = false;
                continue;
            }
            if (track.muted) continue;
            // Stop slightly short so repeated notes re-articulate.
            const int gate = static_cast<int>((n.len - 0.15f) * stepSamples());
            synth.noteOn(static_cast<TrackId>(t), n.pitch, gate, track.params);
        }
    }
}

void Looper::render(int16_t *out, size_t count) {
    float mix[BLOCK];
    while (count > 0) {
        size_t n = std::min(count, BLOCK);
        if (playing_) {
            if (untilNext_ <= 0) {
                // interval_ is still zero on the very first step, which play() counted.
                if (nextStep_ == 0 && interval_ > 0) ++pass_;
                step_ = nextStep_;
                nextStep_ = (step_ + 1) % song.steps();
                const float end = step_ + 1 == song.steps() ? song.steps() * stepSamples() : stepStart(step_ + 1);
                interval_ = end - stepStart(step_);
                untilNext_ += interval_;
                trigger(step_);
            }
            n = std::min(n, static_cast<size_t>(std::max(1.0f, std::ceil(untilNext_))));
        }

        std::fill(mix, mix + n, 0.0f);
        synth.render(mix, n);
        for (size_t i = 0; i < n; ++i) out[i] = static_cast<int16_t>(softClip(mix[i] * 0.8f) * 32000.0f);

        if (playing_) untilNext_ -= n;
        clock_ += n;
        out += n;
        count -= n;
    }
}
