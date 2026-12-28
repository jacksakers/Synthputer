#include "controller.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

// Piano layout: home row is white keys, the row above is black keys.
const char PIANO_KEYS[] = "awsedftgyhujkolp";
const char DRUM_KEYS[] = "asdfghjk";
const char REPEATABLE[] = ",/;.-=[]90cvbn";

constexpr uint32_t REPEAT_DELAY_MS = 400;
constexpr uint32_t REPEAT_RATE_MS = 90;

int clamp(int v, int lo, int hi) { return std::min(std::max(v, lo), hi); }

int indexIn(const char *keys, char key) {
    const char *at = key ? std::strchr(keys, key) : nullptr;
    return at ? static_cast<int>(at - keys) : -1;
}

}  // namespace

void Controller::showMessage(const char *text, uint32_t now) {
    std::snprintf(view.message, sizeof(view.message), "%s", text);
    view.messageMs = now;
}

bool Controller::takeExportRequest() {
    const bool requested = exportRequested_;
    exportRequested_ = false;
    return requested;
}

void Controller::keyDown(char key, bool fn, uint32_t now) {
    if (view.help) {
        view.help = false;
        return;
    }
    if (indexIn(REPEATABLE, key) >= 0) {
        repeatKey_ = key;
        repeatFn_ = fn;
        repeatAt_ = now + REPEAT_DELAY_MS;
    }

    if (!fn) {
        if (view.track == DRUMS) {
            const int drum = indexIn(DRUM_KEYS, key);
            if (drum >= 0) {
                view.drumLane = drum;
                playNote(key, drum);
                return;
            }
        } else {
            const int semitone = indexIn(PIANO_KEYS, key);
            if (semitone >= 0) {
                view.pitch[view.track] = view.octave[view.track] + semitone;
                playNote(key, view.pitch[view.track]);
                return;
            }
        }
    }
    command(key, fn, now);
}

void Controller::keyUp(char key) {
    if (key == repeatKey_) repeatKey_ = 0;
    for (auto &h : held_) {
        if (h.key == key) {
            looper_.release(h.track, h.pitch);
            h.key = 0;
        }
    }
}

void Controller::tick(uint32_t now) {
    if (repeatKey_ && static_cast<int32_t>(now - repeatAt_) >= 0) {
        repeatAt_ = now + REPEAT_RATE_MS;
        command(repeatKey_, repeatFn_, now);
    }
}

void Controller::playNote(char key, int pitch) {
    looper_.press(view.track, pitch, view.recording);
    for (auto &h : held_) {
        if (h.key) continue;
        h = {key, view.track, pitch};
        break;
    }
}

// Short audition of an edit; silent while the loop is running.
void Controller::preview(int pitch, int samples) {
    if (!looper_.playing()) {
        looper_.synth.noteOn(view.track, pitch, samples, looper_.song.tracks[view.track].params);
    }
}

void Controller::moveCursor(int delta, bool carry) {
    const int steps = looper_.song.steps();
    if (carry) {
        view.cursorStep = looper_.moveStep(view.track, view.cursorStep, delta);
    } else {
        view.cursorStep = (view.cursorStep + delta + steps) % steps;
    }
}

// Drums: pick a lane, or with fn move the hit to it. Melodic: change pitch.
void Controller::vertical(int direction, bool carry) {
    const TrackId id = view.track;
    Track &track = looper_.song.tracks[id];
    const int step = view.cursorStep;

    if (id == DRUMS) {
        const int lane = clamp(view.drumLane - direction, 0, DRUM_COUNT - 1);
        if (carry && track.find(step, view.drumLane) >= 0 && track.find(step, lane) < 0) {
            looper_.removeNote(id, step, view.drumLane);
            looper_.addNote(id, step, lane, 1);
        }
        view.drumLane = lane;
        return;
    }

    const int delta = direction * (carry ? 12 : 1);
    bool transposed = false;
    for (int i = 0; i < track.count; ++i) {
        if (track.notes[i].step != step) continue;
        track.notes[i].pitch = static_cast<uint8_t>(clamp(track.notes[i].pitch + delta, 24, 96));
        view.pitch[id] = track.notes[i].pitch;
        transposed = true;
    }
    if (!transposed) view.pitch[id] = clamp(view.pitch[id] + delta, 24, 96);
    preview(view.pitch[id], SAMPLE_RATE / 8);
}

void Controller::toggle() {
    const TrackId id = view.track;
    const int step = view.cursorStep;
    const int pitch = id == DRUMS ? view.drumLane : view.pitch[id];

    if (id == DRUMS ? looper_.removeNote(id, step, pitch) : looper_.removeStep(id, step) > 0) return;
    if (looper_.addNote(id, step, pitch, 1)) preview(pitch, SAMPLE_RATE / 8);
}

void Controller::command(char key, bool fn, uint32_t now) {
    const TrackId id = view.track;
    Song &song = looper_.song;
    Track &track = song.tracks[id];
    char text[sizeof(view.message)] = "";

    auto edit = [&] {
        view.edited = true;
        view.lastEditMs = now;
    };

    switch (key) {
        case ' ':
            if (looper_.playing()) {
                looper_.stop();
            } else {
                looper_.play();
                view.edited = false;
            }
            break;
        case KEY_CH_TAB:
            view.recording = !view.recording;
            std::snprintf(text, sizeof(text), view.recording ? "RECORD ARMED" : "RECORD OFF");
            break;
        case '1':
        case '2':
        case '3':
            view.track = static_cast<TrackId>(key - '1');
            break;
        case '4':
            if (id != DRUMS) {
                track.params.sound = (track.params.sound + 1) % SOUND_COUNT;
                preview(view.pitch[id], SAMPLE_RATE / 4);
            }
            std::snprintf(text, sizeof(text), "%s", soundName(id, track.params.sound));
            break;
        case '5':
            looper_.setBars(song.bars == MAX_BARS ? 1 : song.bars * 2);
            view.cursorStep %= song.steps();
            std::snprintf(text, sizeof(text), "LOOP %d BAR%s", song.bars, song.bars > 1 ? "S" : "");
            break;
        case '6':
            looper_.metronome = !looper_.metronome;
            std::snprintf(text, sizeof(text), "CLICK %s", looper_.metronome ? "ON" : "OFF");
            break;
        case '9':
        case '0':
            view.volume = clamp(view.volume + (key == '0' ? 1 : -1), 0, 10);
            std::snprintf(text, sizeof(text), "VOLUME %d", view.volume);
            break;
        case '-':
        case '=':
            looper_.setBpm(song.bpm + (key == '=' ? 1 : -1) * (fn ? 10 : 1));
            std::snprintf(text, sizeof(text), "BPM %d", song.bpm);
            break;
        case '[':
        case ']':
            looper_.setSwing(song.swing + (key == ']' ? 1 : -1));
            std::snprintf(text, sizeof(text), "SWING %d%%", song.swing);
            break;
        case 'z':
        case 'x':
            if (id != DRUMS) {
                view.octave[id] = clamp(view.octave[id] + (key == 'x' ? 12 : -12), 24, 72);
                view.pitch[id] = view.octave[id] + view.pitch[id] % 12;
                std::snprintf(text, sizeof(text), "OCTAVE %d", view.octave[id] / 12 - 1);
            }
            break;
        case 'c':
        case 'v':
            track.params.tone = clamp(track.params.tone + (key == 'v' ? 1 : -1), 0, PARAM_MAX);
            std::snprintf(text, sizeof(text), "%s %d", id == DRUMS ? "TUNE" : "CUTOFF", track.params.tone);
            break;
        case 'b':
        case 'n':
            track.params.decay = clamp(track.params.decay + (key == 'n' ? 1 : -1), 0, PARAM_MAX);
            std::snprintf(text, sizeof(text), "DECAY %d", track.params.decay);
            break;
        case 'm':
            track.muted = !track.muted;
            break;
        case ',':
        case '/':
            moveCursor(key == '/' ? 1 : -1, fn);
            edit();
            break;
        case ';':
        case '.':
            vertical(key == ';' ? 1 : -1, fn);
            edit();
            break;
        case KEY_CH_ENTER:
            toggle();
            edit();
            break;
        case '\'': {
            static const int LENGTHS[] = {1, 2, 3, 4, 8, 16};
            const int first = track.findStep(view.cursorStep);
            if (id != DRUMS && first >= 0) {
                int next = 1;
                for (int length : LENGTHS) {
                    if (length > track.notes[first].len) {
                        next = length;
                        break;
                    }
                }
                for (int i = 0; i < track.count; ++i) {
                    if (track.notes[i].step == view.cursorStep) track.notes[i].len = next;
                }
                std::snprintf(text, sizeof(text), "LENGTH %d", next);
            }
            edit();
            break;
        }
        case KEY_CH_DEL:
            if (fn) {
                looper_.clearTrack(id);
                std::snprintf(text, sizeof(text), "TRACK CLEARED");
            } else {
                looper_.removeStep(id, view.cursorStep);
                edit();
            }
            break;
        case 'd':
            if (fn) {
                loadDemo();
                std::snprintf(text, sizeof(text), "DEMO LOADED");
            }
            break;
        case 'e':
            if (fn) exportRequested_ = true;
            break;
        case '`':
            view.help = true;
            repeatKey_ = 0;
            break;
    }
    if (text[0]) showMessage(text, now);
}

void Controller::loadDemo() {
    Song &song = looper_.song;
    for (int t = 0; t < TRACK_COUNT; ++t) looper_.clearTrack(static_cast<TrackId>(t));
    song.bars = 2;

    for (int bar = 0; bar < song.bars; ++bar) {
        const int at = bar * STEPS_PER_BAR;
        for (int s = 0; s < STEPS_PER_BAR; s += 2) looper_.addNote(DRUMS, at + s, 2, 1);
        for (int s : {0, 7, 8}) looper_.addNote(DRUMS, at + s, 0, 1);
        for (int s : {4, 12}) looper_.addNote(DRUMS, at + s, 1, 1);
    }
    looper_.addNote(DRUMS, 30, 3, 1);

    const int bass[][3] = {{0, 45, 2},  {3, 45, 1},  {6, 55, 1},  {8, 45, 2},  {11, 48, 2}, {14, 52, 2},
                           {16, 41, 2}, {19, 41, 1}, {22, 48, 1}, {24, 43, 2}, {27, 43, 2}, {30, 47, 2}};
    for (const auto &n : bass) looper_.addNote(BASS, n[0], n[1], n[2]);

    const int lead[][2] = {{0, 69},  {2, 72},  {4, 76},  {7, 72},  {10, 71}, {12, 72},
                           {16, 69}, {18, 72}, {20, 77}, {23, 72}, {24, 71}, {28, 74}};
    for (const auto &n : lead) looper_.addNote(LEAD, n[0], n[1], 2);

    view.pitch[BASS] = 45;
    view.pitch[LEAD] = 72;
}
