#include "midi_export.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr int TICKS_PER_STEP = MIDI_PPQ / 4;
const uint8_t GM_DRUMS[DRUM_COUNT] = {36, 38, 42, 46, 39, 45, 37, 56};
const uint8_t CHANNELS[TRACK_COUNT] = {9, 0, 1};
const uint8_t PROGRAMS[TRACK_COUNT] = {0, 38, 80};  // kit, synth bass, square lead
const char *const NAMES[TRACK_COUNT] = {"Drums", "Bass", "Lead"};

using Bytes = std::vector<uint8_t>;

struct Event {
    uint32_t tick;
    uint8_t status, note, velocity;
};

void big(Bytes &out, uint32_t value, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

void variableLength(Bytes &out, uint32_t value) {
    uint8_t stack[5];
    int n = 0;
    do {
        stack[n++] = value & 0x7F;
        value >>= 7;
    } while (value);
    while (n--) out.push_back(stack[n] | (n ? 0x80 : 0));
}

void chunk(Bytes &out, const char *id, const Bytes &body) {
    out.insert(out.end(), id, id + 4);
    big(out, body.size(), 4);
    out.insert(out.end(), body.begin(), body.end());
}

}  // namespace

std::vector<uint8_t> exportMidi(const Song &song) {
    const uint32_t loopEnd = song.steps() * TICKS_PER_STEP;
    const uint32_t swing = TICKS_PER_STEP * (song.swing - 50) / 50;

    Bytes out;
    Bytes header;
    big(header, 1, 2);
    big(header, TRACK_COUNT + 1, 2);
    big(header, MIDI_PPQ, 2);
    chunk(out, "MThd", header);

    Bytes tempo = {0x00, 0xFF, 0x51, 0x03};
    big(tempo, 60000000UL / song.bpm, 3);
    tempo.insert(tempo.end(), {0x00, 0xFF, 0x58, 0x04, 4, 2, 24, 8});
    variableLength(tempo, loopEnd);
    tempo.insert(tempo.end(), {0xFF, 0x2F, 0x00});
    chunk(out, "MTrk", tempo);

    for (int t = 0; t < TRACK_COUNT; ++t) {
        const Track &track = song.tracks[t];
        const uint8_t channel = CHANNELS[t];

        std::vector<Event> events;
        for (int i = 0; i < track.count; ++i) {
            const Note &n = track.notes[i];
            if (n.step >= song.steps()) continue;
            const uint8_t note = t == DRUMS ? GM_DRUMS[n.pitch % DRUM_COUNT] : n.pitch;
            const uint32_t on = n.step * TICKS_PER_STEP + (n.step % 2 ? swing : 0);
            uint32_t length = t == DRUMS ? TICKS_PER_STEP / 2 : n.len * TICKS_PER_STEP - 10;
            // Cut a note short where the same pitch starts again, so the
            // earlier note-off cannot silence the later note.
            for (int j = 0; j < track.count; ++j) {
                const Note &m = track.notes[j];
                if (m.pitch == n.pitch && m.step > n.step && m.step < n.step + n.len) {
                    length = std::min<uint32_t>(length, m.step * TICKS_PER_STEP - on);
                }
            }
            events.push_back({on, static_cast<uint8_t>(0x90 | channel), note, 100});
            events.push_back({std::min(on + length, loopEnd), static_cast<uint8_t>(0x80 | channel), note, 0});
        }
        // Note-offs sort before note-ons that share a tick.
        std::sort(events.begin(), events.end(), [](const Event &a, const Event &b) {
            return a.tick != b.tick ? a.tick < b.tick : (a.status & 0xF0) < (b.status & 0xF0);
        });

        Bytes body = {0x00, 0xFF, 0x03, static_cast<uint8_t>(std::strlen(NAMES[t]))};
        body.insert(body.end(), NAMES[t], NAMES[t] + std::strlen(NAMES[t]));
        if (t != DRUMS) body.insert(body.end(), {0x00, static_cast<uint8_t>(0xC0 | channel), PROGRAMS[t]});

        uint32_t last = 0;
        for (const Event &e : events) {
            variableLength(body, e.tick - last);
            body.insert(body.end(), {e.status, e.note, e.velocity});
            last = e.tick;
        }
        variableLength(body, loopEnd - last);
        body.insert(body.end(), {0xFF, 0x2F, 0x00});
        chunk(out, "MTrk", body);
    }
    return out;
}
