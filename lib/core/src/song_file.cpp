#include "song_file.h"

#include <cstring>

namespace {
const uint8_t MAGIC[5] = {'S', 'Y', 'N', 'P', 1};  // last byte is the version
}

std::vector<uint8_t> serializeSong(const Song &song) {
    std::vector<uint8_t> out(MAGIC, MAGIC + sizeof(MAGIC));
    out.push_back(static_cast<uint8_t>(song.bpm));
    out.push_back(static_cast<uint8_t>(song.swing));
    out.push_back(static_cast<uint8_t>(song.bars));
    for (const Track &track : song.tracks) {
        out.insert(out.end(), {static_cast<uint8_t>(track.muted), track.params.sound, track.params.tone,
                               track.params.decay, static_cast<uint8_t>(track.count)});
        for (int i = 0; i < track.count; ++i) {
            out.insert(out.end(), {track.notes[i].step, track.notes[i].pitch, track.notes[i].len});
        }
    }
    return out;
}

bool parseSong(const std::vector<uint8_t> &data, Song &song) {
    size_t at = sizeof(MAGIC);
    if (data.size() < at + 3 || std::memcmp(data.data(), MAGIC, at) != 0) return false;

    Song parsed;
    parsed.bpm = data[at];
    parsed.swing = data[at + 1];
    parsed.bars = data[at + 2];
    at += 3;
    if (parsed.bpm < 40 || parsed.bpm > 240 || parsed.swing < 50 || parsed.swing > 75) return false;
    if (parsed.bars != 1 && parsed.bars != 2 && parsed.bars != 4) return false;

    for (int t = 0; t < TRACK_COUNT; ++t) {
        Track &track = parsed.tracks[t];
        if (data.size() < at + 5) return false;
        track.muted = data[at];
        track.params.sound = data[at + 1];
        track.params.tone = data[at + 2];
        track.params.decay = data[at + 3];
        track.count = data[at + 4];
        at += 5;
        if (track.params.sound >= SOUND_COUNT || track.params.tone > PARAM_MAX || track.params.decay > PARAM_MAX) {
            return false;
        }
        if (track.count > MAX_NOTES || data.size() < at + 3 * track.count) return false;
        for (int i = 0; i < track.count; ++i, at += 3) {
            const Note note{data[at], data[at + 1], data[at + 2], false};
            const int pitches = t == DRUMS ? DRUM_COUNT : 128;
            if (note.step >= MAX_STEPS || note.pitch >= pitches || note.len < 1 || note.len > STEPS_PER_BAR) {
                return false;
            }
            track.notes[i] = note;
        }
    }
    if (at != data.size()) return false;
    song = parsed;
    return true;
}
