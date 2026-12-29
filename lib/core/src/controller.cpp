#include "controller.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "song_file.h"

namespace {

// Piano layout: home row is white keys, the row above is black keys.
const char PIANO_KEYS[] = "awsedftgyhujkolp";
const char DRUM_KEYS[] = "asdfghjk";
const char REPEATABLE[] = ",/;.-=[]90cvbn";
// Keys that nudge a value: pressing one repeatedly is a single undo step.
const char ADJUSTERS[] = "-=[]cvbn;.4'5";

constexpr uint32_t REPEAT_DELAY_MS = 400;
constexpr uint32_t REPEAT_RATE_MS = 90;
constexpr uint32_t MERGE_MS = 1000;
constexpr uint32_t RECORDING_GROUP = 0x80000000;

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

void Controller::setSlot(int slot, const std::vector<uint8_t> &data) {
    Song song;
    SlotInfo info;
    if (parseSong(data, song)) {
        info.used = true;
        info.bpm = song.bpm;
        info.bars = song.bars;
        for (const Track &track : song.tracks) info.notes += track.count;
        files_[slot] = data;
    } else {
        files_[slot].clear();
    }
    view.slots[slot] = info;
}

int Controller::takeChangedSlot() {
    for (int i = 0; i < SLOT_COUNT; ++i) {
        if (changedSlots_ & (1u << i)) {
            changedSlots_ &= ~(1u << i);
            return i;
        }
    }
    return -1;
}

// True if replacing the current loop would lose it.
bool Controller::unsaved() const {
    int notes = 0;
    for (const Track &track : looper_.song.tracks) notes += track.count;
    if (notes == 0) return false;
    const auto current = serializeSong(looper_.song);
    return std::find(files_, files_ + SLOT_COUNT, current) == files_ + SLOT_COUNT;
}

void Controller::showSong(const Song &song) {
    looper_.load(song);
    view.cursorStep = 0;
    view.anchor = -1;
    // Point each piano roll at the notes it now holds.
    for (int t = BASS; t < TRACK_COUNT; ++t) {
        const Track &track = looper_.song.tracks[t];
        if (!track.count) continue;
        view.pitch[t] = track.notes[0].pitch;
        view.octave[t] = clamp(view.pitch[t] / 12 * 12, 24, 72);
    }
}

void Controller::menuKey(char key, uint32_t now) {
    const Confirm confirmed = confirm_;
    confirm_ = Confirm::NONE;
    const int slot = view.slot;
    char text[sizeof(view.message)] = "";

    // Destructive actions take a second press of the same key.
    auto ask = [&](Confirm what, const char *question) {
        if (confirmed == what) return false;
        confirm_ = what;
        std::snprintf(text, sizeof(text), "%s", question);
        return true;
    };

    if (key >= '1' && key < '1' + SLOT_COUNT) {
        view.slot = key - '1';
    } else {
        switch (key) {
            case ';':
            case '.':
                view.slot = (slot + (key == '.' ? 1 : SLOT_COUNT - 1)) % SLOT_COUNT;
                break;
            case ' ':
                if (looper_.playing()) {
                    looper_.stop();
                } else {
                    looper_.play();
                }
                break;
            case '`':
                view.menu = false;
                view.message[0] = 0;
                break;
            case 's': {
                const auto current = serializeSong(looper_.song);
                if (view.slots[slot].used && files_[slot] != current &&
                    ask(Confirm::OVERWRITE, "PRESS s AGAIN TO OVERWRITE")) {
                    break;
                }
                setSlot(slot, current);
                changedSlots_ |= 1u << slot;
                std::snprintf(text, sizeof(text), "SAVED TO SLOT %d", slot + 1);
                break;
            }
            case KEY_CH_ENTER: {
                Song song;
                if (!parseSong(files_[slot], song)) {
                    std::snprintf(text, sizeof(text), "SLOT %d IS EMPTY", slot + 1);
                } else if (!unsaved() || !ask(Confirm::LOAD, "UNSAVED! ENTER AGAIN TO LOAD")) {
                    showSong(song);
                    view.menu = false;
                    std::snprintf(text, sizeof(text), "LOADED SLOT %d", slot + 1);
                }
                break;
            }
            case 'n':
                if (!unsaved() || !ask(Confirm::NEW, "UNSAVED! PRESS n AGAIN")) {
                    showSong(Song());
                    view.menu = false;
                    std::snprintf(text, sizeof(text), "NEW LOOP");
                }
                break;
            case KEY_CH_DEL:
                if (view.slots[slot].used && !ask(Confirm::DELETE, "DEL AGAIN TO ERASE SLOT")) {
                    setSlot(slot, {});
                    changedSlots_ |= 1u << slot;
                    std::snprintf(text, sizeof(text), "ERASED SLOT %d", slot + 1);
                }
                break;
        }
    }
    if (text[0]) {
        showMessage(text, now);
    } else {
        view.message[0] = 0;
    }
}

void Controller::selection(int &first, int &length) const {
    const int other = view.anchor < 0 ? view.cursorStep : view.anchor;
    first = std::min(view.cursorStep, other);
    length = std::max(view.cursorStep, other) - first + 1;
}

// Copies the selection, or the bar under the cursor when there is none.
void Controller::copy(bool cut, uint32_t now) {
    int first, length;
    selection(first, length);
    clipIsBar_ = view.anchor < 0;
    if (clipIsBar_) {
        first = view.cursorStep / STEPS_PER_BAR * STEPS_PER_BAR;
        length = STEPS_PER_BAR;
    }
    clip_ = looper_.copy(view.track, first, length);
    view.anchor = -1;

    char text[sizeof(view.message)];
    const char *verb = cut ? "CUT" : "COPIED";
    if (clipIsBar_) {
        std::snprintf(text, sizeof(text), "%s BAR %d", verb, first / STEPS_PER_BAR + 1);
    } else {
        std::snprintf(text, sizeof(text), "%s %d STEP%s", verb, length, length > 1 ? "S" : "");
    }
    showMessage(text, now);

    if (cut) {
        looper_.clearRange(view.track, first, length);
        view.cursorStep = first;
    } else {
        // Move past the copy, so that pasting straight away repeats it.
        view.cursorStep = (first + length) % looper_.song.steps();
    }
}

void Controller::paste(uint32_t now) {
    if (!clip_.length) {
        showMessage("NOTHING COPIED", now);
        return;
    }
    if (clip_.drums != (view.track == DRUMS)) {
        showMessage(clip_.drums ? "THAT IS A DRUM PATTERN" : "THOSE ARE SYNTH NOTES", now);
        return;
    }
    int at, length;
    selection(at, length);
    if (clipIsBar_) at = view.cursorStep / STEPS_PER_BAR * STEPS_PER_BAR;
    looper_.paste(view.track, at, clip_);
    view.anchor = -1;
    view.cursorStep = (at + clip_.length) % looper_.song.steps();
    showMessage("PASTED", now);
}

Controller::Snapshot Controller::snapshot() const {
    return {serializeSong(looper_.song), view.track, view.cursorStep};
}

// Adds an undo step if the loop differs from how it was before this key.
void Controller::remember(Snapshot &&before, char key, bool fn, uint32_t now) {
    const bool repeated = key == lastKey_;
    lastKey_ = key;
    if (before.song == serializeSong(looper_.song)) return;

    uint32_t group = 0;
    bool merge = false;
    const bool moves = fn && (key == ',' || key == '/');
    const bool pastes = fn && key == 'v';
    if (recorded_) {
        group = RECORDING_GROUP | looper_.pass();
        merge = group == lastGroup_;
    } else if (moves || (!pastes && indexIn(ADJUSTERS, key) >= 0)) {
        group = static_cast<uint8_t>(key) | (fn ? 0x100 : 0);
        merge = group == lastGroup_ && repeated && now - lastChangeMs_ < MERGE_MS;
    }
    if (!merge) {
        undo_.push_back(std::move(before));
        if (undo_.size() > UNDO_LEVELS) undo_.erase(undo_.begin());
    }
    redo_.clear();
    lastGroup_ = group;
    lastChangeMs_ = now;
}

// Undo and redo: take a state from one stack and leave the current one on the other.
void Controller::travel(std::vector<Snapshot> &from, std::vector<Snapshot> &to, const char *done, uint32_t now) {
    Song song;
    if (from.empty() || !parseSong(from.back().song, song)) {
        showMessage(&from == &undo_ ? "NOTHING TO UNDO" : "NOTHING TO REDO", now);
        return;
    }
    to.push_back(snapshot());
    looper_.load(song);
    view.track = from.back().track;
    view.cursorStep = std::min(from.back().cursor, song.steps() - 1);
    view.anchor = -1;
    from.pop_back();

    lastGroup_ = 0;
    view.edited = true;  // keep the screen on the restored step
    view.lastEditMs = now;
    showMessage(done, now);
}

void Controller::keyDown(char key, bool fn, uint32_t now, bool shift) {
    if (fn && (key == 'z' || key == 'y') && !view.menu && !view.help) {
        lastKey_ = key;
        if (key == 'z') {
            travel(undo_, redo_, "UNDONE", now);
        } else {
            travel(redo_, undo_, "REDONE", now);
        }
        return;
    }
    Snapshot before = snapshot();
    recorded_ = false;
    handleKey(key, fn, shift, now);
    remember(std::move(before), key, fn, now);
}

void Controller::handleKey(char key, bool fn, bool shift, uint32_t now) {
    if (view.menu) {
        menuKey(key, now);
        return;
    }
    if (view.help) {
        view.help = key == '`' && view.help < HELP_PAGES ? view.help + 1 : 0;
        return;
    }
    // Paste must fire once, however long the key is held.
    if (indexIn(REPEATABLE, key) >= 0 && !(fn && (key == 'c' || key == 'v'))) {
        repeatKey_ = key;
        repeatFn_ = fn;
        repeatShift_ = shift;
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
    command(key, fn, shift, now);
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
        Snapshot before = snapshot();
        recorded_ = false;
        command(repeatKey_, repeatFn_, repeatShift_, now);
        remember(std::move(before), repeatKey_, repeatFn_, now);
    }
}

void Controller::playNote(char key, int pitch) {
    looper_.press(view.track, pitch, view.recording);
    recorded_ = view.recording && looper_.playing();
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
    int first, length;
    selection(first, length);
    for (int i = 0; i < track.count; ++i) {
        if (track.notes[i].step < first || track.notes[i].step >= first + length) continue;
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

void Controller::command(char key, bool fn, bool shift, uint32_t now) {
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
            view.anchor = -1;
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
            view.anchor = -1;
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
            if (fn && key == 'x') {
                copy(true, now);
                edit();
            } else if (id != DRUMS) {
                view.octave[id] = clamp(view.octave[id] + (key == 'x' ? 12 : -12), 24, 72);
                view.pitch[id] = view.octave[id] + view.pitch[id] % 12;
                std::snprintf(text, sizeof(text), "OCTAVE %d", view.octave[id] / 12 - 1);
            }
            break;
        case 'c':
        case 'v':
            if (fn) {
                if (key == 'c') {
                    copy(false, now);
                } else {
                    paste(now);
                }
                edit();
                break;
            }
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
            if (shift) {
                if (view.anchor < 0) view.anchor = view.cursorStep;
                view.cursorStep = clamp(view.cursorStep + (key == '/' ? 1 : -1), 0, song.steps() - 1);
            } else {
                view.anchor = -1;
                moveCursor(key == '/' ? 1 : -1, fn);
            }
            edit();
            break;
        case ';':
        case '.':
            vertical(key == ';' ? 1 : -1, fn);
            edit();
            break;
        case KEY_CH_ENTER:
            view.anchor = -1;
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
                int first, length;
                selection(first, length);
                looper_.clearRange(id, first, length);
                edit();
            }
            view.anchor = -1;
            break;
        case 'a':
            if (fn) {
                view.anchor = 0;
                view.cursorStep = song.steps() - 1;
                edit();
                std::snprintf(text, sizeof(text), "SELECTED ALL");
            }
            break;
        case 's':
            if (fn) {
                view.menu = true;
                view.anchor = -1;
                view.message[0] = 0;
                confirm_ = Confirm::NONE;
                repeatKey_ = 0;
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
            if (view.anchor >= 0) {
                view.anchor = -1;
            } else {
                view.help = 1;
                repeatKey_ = 0;
            }
            break;
    }
    if (text[0]) showMessage(text, now);
}

void Controller::loadDemo() {
    showSong(Song());
    Song &song = looper_.song;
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
