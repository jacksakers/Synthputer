#pragma once
#include "synth.h"

constexpr int STEPS_PER_BAR = 16;
constexpr int MAX_BARS = 4;
constexpr int MAX_STEPS = STEPS_PER_BAR * MAX_BARS;
constexpr int MAX_NOTES = 128;  // per track

struct Note {
    uint8_t step;
    uint8_t pitch;  // MIDI note, or drum index on the drum track
    uint8_t len;    // in steps
    bool skipOnce;  // recorded just ahead of the playhead: already heard live
};

struct Track {
    Note notes[MAX_NOTES];
    int count = 0;
    bool muted = false;
    SoundParams params;

    int find(int step, int pitch) const;  // -1 if absent
    int findStep(int step) const;         // first note on a step, or -1
};

// Everything that makes up a loop. Plain data so the UI can snapshot it.
struct Song {
    int bpm = 110;
    int swing = 50;  // percent; 50 is straight
    int bars = 1;    // 1, 2 or 4
    Track tracks[TRACK_COUNT];

    int steps() const { return bars * STEPS_PER_BAR; }
};

// A run of steps lifted from one track, with note positions relative to its start.
struct Clip {
    Note notes[MAX_NOTES];
    int count = 0;
    int length = 0;  // in steps; 0 means nothing was copied
    bool drums = false;
};

// Step sequencer and live recorder driving the synth, clocked by rendered samples.
class Looper {
public:
    Song song;
    Synth synth;
    bool metronome = false;

    // How far what the player hears lags behind the render position.
    void setLatency(int samples) { latency_ = samples; }

    void setBpm(int bpm);
    void setSwing(int swing);
    void setBars(int bars);

    void play();
    void stop();
    bool playing() const { return playing_; }
    int playStep() const { return step_; }
    uint32_t pass() const { return pass_; }  // changes each time the loop comes round

    // Adds or replaces a note. Bass is monophonic: one note per step.
    bool addNote(TrackId track, int step, int pitch, int len);
    bool removeNote(TrackId track, int step, int pitch);
    int removeStep(TrackId track, int step);
    void clearTrack(TrackId track) { song.tracks[track].count = 0; }
    // Moves every note on a step to an empty one, wrapping around the loop.
    // Returns the step the notes are on afterwards.
    int moveStep(TrackId track, int from, int delta);

    Clip copy(TrackId track, int first, int length) const;
    // Replaces the destination steps. Anything past the end of the loop is dropped.
    void paste(TrackId track, int at, const Clip &clip);
    void clearRange(TrackId track, int first, int length);
    // Swaps in a different song, keeping the transport running.
    void load(const Song &next);

    // Live playing. With record set and the transport running, also writes into the loop.
    void press(TrackId track, int pitch, bool record);
    void release(TrackId track, int pitch);

    void render(int16_t *out, size_t count);

private:
    struct Held {
        bool active;
        TrackId track;
        uint8_t pitch;
        uint8_t step;
        uint32_t start;
    };
    static constexpr int MAX_HELD = 8;

    bool playing_ = false;
    int step_ = 0;
    int nextStep_ = 0;
    uint32_t pass_ = 0;
    float untilNext_ = 0;
    float interval_ = 0;
    uint32_t clock_ = 0;
    int latency_ = 0;
    Held held_[MAX_HELD] = {};

    float stepSamples() const { return SAMPLE_RATE * 15.0f / song.bpm; }
    float stepStart(int step) const;
    int quantize() const;
    void trigger(int step);
};
