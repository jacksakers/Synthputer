#include "synth.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float TWO_PI_F = 6.2831853f;
constexpr float SILENCE = 0.001f;

enum Wave : uint8_t { SAW, SQUARE, SUB, FM };

struct Preset {
    const char *name;
    Wave wave;
    float attack, decay, sustain, release;  // seconds, level
    float cutoff, envAmount, damping;       // Hz, Hz, 1/Q
    float detune;                           // second oscillator ratio, 0 = off
    float level;
};

const Preset BASS_PRESETS[SOUND_COUNT] = {
    {"SAW BASS", SAW, 0.003f, 0.25f, 0.6f, 0.06f, 500, 1500, 1.0f, 0, 0.55f},
    {"SQR BASS", SQUARE, 0.003f, 0.30f, 0.5f, 0.06f, 600, 900, 1.1f, 0, 0.40f},
    {"SUB BASS", SUB, 0.008f, 0.40f, 0.8f, 0.10f, 900, 0, 1.4f, 0, 0.60f},
    {"ACID", SAW, 0.002f, 0.18f, 0.3f, 0.05f, 350, 2800, 0.22f, 0, 0.40f},
};

const Preset LEAD_PRESETS[SOUND_COUNT] = {
    {"PLUCK", SQUARE, 0.002f, 0.22f, 0.0f, 0.15f, 1200, 4000, 0.9f, 0, 0.30f},
    {"SAW PAD", SAW, 0.12f, 0.60f, 0.7f, 0.35f, 1800, 800, 1.2f, 1.007f, 0.20f},
    {"SQR LEAD", SQUARE, 0.005f, 0.20f, 0.7f, 0.10f, 3000, 1500, 0.8f, 0, 0.25f},
    {"FM BELL", FM, 0.002f, 1.20f, 0.0f, 0.60f, 0, 0, 1.0f, 0, 0.35f},
};

const char *const DRUM_NAMES[DRUM_COUNT] = {"KICK", "SNARE", "HAT", "OHAT", "CLAP", "TOM", "RIM", "BELL"};
const float DRUM_SECONDS[DRUM_COUNT] = {0.35f, 0.20f, 0.05f, 0.35f, 0.22f, 0.30f, 0.05f, 0.30f};

enum Drum { KICK, SNARE, HAT, OHAT, CLAP, TOM, RIM, COWBELL };

const Preset &preset(TrackId track, int sound) {
    return (track == BASS ? BASS_PRESETS : LEAD_PRESETS)[sound % SOUND_COUNT];
}

// Multiplier that decays to SILENCE (-60 dB) after the given time.
float decayFor(float seconds) { return std::exp(-6.9f / (seconds * SAMPLE_RATE)); }

float midiHz(int note) { return 440.0f * std::pow(2.0f, (note - 69) / 12.0f); }

float paramScale(int value) { return std::pow(2.0f, (value - 5) / 3.0f); }

// Smooths the step in a saw/square wave to reduce aliasing.
float polyBlep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

float wrap(float p) { return p >= 1.0f ? p - 1.0f : p; }

float oscillator(Wave wave, float phase, float inc) {
    if (wave == SQUARE) {
        float s = phase < 0.5f ? 1.0f : -1.0f;
        return s + polyBlep(phase, inc) - polyBlep(wrap(phase + 0.5f), inc);
    }
    return 2.0f * phase - 1.0f - polyBlep(phase, inc);
}

}  // namespace

const char *drumName(int drum) { return DRUM_NAMES[drum % DRUM_COUNT]; }

const char *soundName(TrackId track, int sound) {
    return track == DRUMS ? "SYNTH KIT" : preset(track, sound).name;
}

float Synth::noise() {
    noise_ ^= noise_ << 13;
    noise_ ^= noise_ >> 17;
    noise_ ^= noise_ << 5;
    return static_cast<int32_t>(noise_) * (1.0f / 2147483648.0f);
}

Synth::Voice &Synth::allocate() {
    Voice *best = &voices_[0];
    for (auto &v : voices_) {
        if (!v.active) return v;
        if (v.age < best->age) best = &v;
    }
    return *best;
}

void Synth::noteOn(TrackId track, int pitch, int gateSamples, const SoundParams &params) {
    // A closed hat cuts off a ringing open hat, as on a real kit.
    if (track == DRUMS && pitch == HAT) {
        for (auto &v : voices_) {
            if (v.track == DRUMS && !v.isClick && v.pitch == OHAT) v.active = false;
        }
    }

    Voice &v = allocate();
    v = Voice();
    v.active = true;
    v.track = track;
    v.pitch = static_cast<uint8_t>(pitch);
    v.params = params;
    v.gate = gateSamples;
    v.age = ++counter_;

    if (track == DRUMS) {
        v.env = 1.0f;
        v.decayCoef = decayFor(DRUM_SECONDS[pitch % DRUM_COUNT] * paramScale(params.decay));
        return;
    }

    const Preset &p = preset(track, params.sound);
    v.inc = midiHz(pitch) / SAMPLE_RATE;
    v.inc2 = v.inc * p.detune;
    v.attackStep = 1.0f / (p.attack * SAMPLE_RATE);
    v.decayCoef = decayFor(p.decay * paramScale(params.decay));
    v.sustain = p.sustain;
    v.releaseCoef = decayFor(p.release * paramScale(params.decay));
    v.fenv = 1.0f;
    v.fenvCoef = v.decayCoef;
}

void Synth::noteOff(TrackId track, int pitch) {
    if (track == DRUMS) return;
    for (auto &v : voices_) {
        if (v.active && v.track == track && v.pitch == pitch && v.gate == HELD) v.releasing = true;
    }
}

void Synth::click(bool accent) {
    Voice &v = allocate();
    v = Voice();
    v.active = true;
    v.isClick = true;
    v.age = ++counter_;
    v.env = 1.0f;
    v.decayCoef = decayFor(0.025f);
    v.inc = (accent ? 2000.0f : 1400.0f) / SAMPLE_RATE;
}

void Synth::releaseSequenced() {
    for (auto &v : voices_) {
        if (v.active && v.track != DRUMS && v.gate != HELD) v.releasing = true;
    }
}

int Synth::activeVoices() const {
    int n = 0;
    for (const auto &v : voices_) n += v.active;
    return n;
}

void Synth::render(float *out, size_t count) {
    for (auto &v : voices_) {
        if (!v.active) continue;
        if (v.track == DRUMS) {
            renderDrum(v, out, count);
        } else {
            renderTone(v, out, count);
        }
    }
}

void Synth::renderDrum(Voice &v, float *out, size_t count) {
    const float tune = paramScale(v.params.tone);
    for (size_t i = 0; i < count && v.active; ++i, ++v.t) {
        const float seconds = v.t * (1.0f / SAMPLE_RATE);
        float s = 0;

        if (v.isClick) {
            v.phase = wrap(v.phase + v.inc);
            s = std::sin(TWO_PI_F * v.phase) * 0.25f;
        } else {
            switch (v.pitch) {
                case KICK: {
                    const float sweep = std::max(0.0f, 1.0f - seconds / 0.09f);
                    v.phase = wrap(v.phase + (48.0f + 170.0f * sweep * sweep) * tune / SAMPLE_RATE);
                    s = std::sin(TWO_PI_F * v.phase) * 0.9f;
                    if (v.t < 64) s += noise() * 0.3f;
                    break;
                }
                case SNARE: {
                    v.phase = wrap(v.phase + 185.0f * tune / SAMPLE_RATE);
                    const float n = noise();
                    s = std::sin(TWO_PI_F * v.phase) * 0.35f * v.env + (n - v.ic1) * 0.35f;
                    v.ic1 = n * 0.6f;
                    break;
                }
                case HAT:
                case OHAT: {
                    // Differencing twice is a cheap steep high-pass.
                    const float n = noise();
                    s = (n - 2.0f * v.ic1 + v.ic2) * 0.14f;
                    v.ic2 = v.ic1;
                    v.ic1 = n;
                    break;
                }
                case CLAP: {
                    const float n = noise();
                    v.ic1 += 0.30f * (n - v.ic1);
                    v.ic2 += 0.06f * (n - v.ic2);
                    // Three quick bursts before the tail.
                    const float burst = v.t < 960 ? 1.0f - (v.t % 320) / 320.0f : 1.0f;
                    s = (v.ic1 - v.ic2) * burst * 1.1f;
                    break;
                }
                case TOM: {
                    const float sweep = std::max(0.0f, 1.0f - seconds / 0.15f);
                    v.phase = wrap(v.phase + (110.0f + 80.0f * sweep) * tune / SAMPLE_RATE);
                    s = std::sin(TWO_PI_F * v.phase) * 0.7f;
                    break;
                }
                case RIM:
                    v.phase = wrap(v.phase + 1700.0f * tune / SAMPLE_RATE);
                    s = (v.phase < 0.5f ? 0.25f : -0.25f) + noise() * 0.15f;
                    break;
                case COWBELL:
                    v.phase = wrap(v.phase + 540.0f * tune / SAMPLE_RATE);
                    v.phase2 = wrap(v.phase2 + 800.0f * tune / SAMPLE_RATE);
                    s = (v.phase < 0.5f ? 0.14f : -0.14f) + (v.phase2 < 0.5f ? 0.14f : -0.14f);
                    break;
            }
        }

        out[i] += s * v.env;
        v.env *= v.decayCoef;
        if (v.env < SILENCE) v.active = false;
    }
}

void Synth::renderTone(Voice &v, float *out, size_t count) {
    const Preset &p = preset(v.track, v.params.sound);

    // Filter coefficients are updated once per block, which is at most 1 ms.
    float cutoff = (p.cutoff + p.envAmount * v.fenv) * paramScale(v.params.tone);
    cutoff = std::min(std::max(cutoff, 40.0f), SAMPLE_RATE * 0.45f);
    const float g = std::tan(3.14159265f * cutoff / SAMPLE_RATE);
    const float a1 = 1.0f / (1.0f + g * (g + p.damping));
    const float a2 = g * a1;
    const float a3 = g * a2;

    for (size_t i = 0; i < count && v.active; ++i, ++v.t) {
        if (v.gate != HELD && v.t >= static_cast<uint32_t>(v.gate)) v.releasing = true;

        if (v.releasing) {
            v.env *= v.releaseCoef;
        } else if (v.attackStep > 0) {
            v.env += v.attackStep;
            if (v.env >= 1.0f) {
                v.env = 1.0f;
                v.attackStep = 0;
            }
        } else {
            v.env = v.sustain + (v.env - v.sustain) * v.decayCoef;
        }
        v.fenv *= v.fenvCoef;

        float s;
        if (p.wave == FM) {
            v.phase = wrap(v.phase + v.inc);
            v.phase2 += v.inc * 3.5f;
            v.phase2 -= static_cast<int>(v.phase2);
            const float index = 0.1f + 0.35f * v.env * paramScale(v.params.tone);
            s = std::sin(TWO_PI_F * (v.phase + index * std::sin(TWO_PI_F * v.phase2)));
        } else {
            v.phase = wrap(v.phase + v.inc);
            if (p.wave == SUB) {
                s = std::sin(TWO_PI_F * v.phase) + 0.25f * oscillator(SAW, v.phase, v.inc);
            } else {
                s = oscillator(p.wave, v.phase, v.inc);
                if (p.detune > 0) {
                    v.phase2 = wrap(v.phase2 + v.inc2);
                    s += oscillator(p.wave, v.phase2, v.inc2);
                }
            }
            const float v3 = s - v.ic2;
            const float v1 = a1 * v.ic1 + a2 * v3;
            const float v2 = v.ic2 + a2 * v.ic1 + a3 * v3;
            v.ic1 = 2.0f * v1 - v.ic1;
            v.ic2 = 2.0f * v2 - v.ic2;
            s = v2;
        }

        out[i] += s * v.env * p.level;
        const bool finished = v.releasing || (v.attackStep <= 0 && v.sustain <= 0);
        if (finished && v.env < SILENCE) v.active = false;
    }
}
