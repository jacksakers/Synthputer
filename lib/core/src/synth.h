#pragma once
#include <cstddef>
#include <cstdint>

enum TrackId : uint8_t { DRUMS = 0, BASS, LEAD, TRACK_COUNT };

constexpr int SAMPLE_RATE = 32000;
constexpr int DRUM_COUNT = 8;
constexpr int SOUND_COUNT = 4;  // presets per melodic track
constexpr int PARAM_MAX = 10;

const char *drumName(int drum);
const char *soundName(TrackId track, int sound);

// "tone" is filter cutoff for melodic tracks and tuning for drums.
struct SoundParams {
    uint8_t sound = 0;
    uint8_t tone = 5;
    uint8_t decay = 5;
};

class Synth {
public:
    static constexpr int VOICES = 12;
    static constexpr int HELD = -1;  // gate: sustain until noteOff()

    // For drums, pitch is the drum index (0..DRUM_COUNT-1).
    void noteOn(TrackId track, int pitch, int gateSamples, const SoundParams &params);
    void noteOff(TrackId track, int pitch);  // releases held (live) voices only
    void click(bool accent);                 // metronome
    void releaseSequenced();
    int activeVoices() const;

    // Adds all voices into out.
    void render(float *out, size_t count);

private:
    struct Voice {
        bool active = false;
        bool releasing = false;
        bool isClick = false;
        TrackId track = DRUMS;
        uint8_t pitch = 0;
        SoundParams params;
        int gate = HELD;
        uint32_t age = 0;
        uint32_t t = 0;
        float phase = 0, phase2 = 0, inc = 0, inc2 = 0;
        float env = 0, attackStep = 0, decayCoef = 0, sustain = 0, releaseCoef = 0;
        float fenv = 0, fenvCoef = 0;
        float ic1 = 0, ic2 = 0;
    };

    Voice voices_[VOICES];
    uint32_t counter_ = 0;
    uint32_t noise_ = 0x12345678;

    Voice &allocate();
    float noise();
    void renderDrum(Voice &v, float *out, size_t count);
    void renderTone(Voice &v, float *out, size_t count);
};
