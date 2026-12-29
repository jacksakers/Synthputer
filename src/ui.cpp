#include "ui.h"

#include <algorithm>
#include <cstdio>

namespace {

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

constexpr uint16_t BG = rgb(0, 0, 0);
constexpr uint16_t CELL = rgb(36, 36, 40);
constexpr uint16_t CELL_BEAT = rgb(58, 58, 64);
constexpr uint16_t PLAYHEAD = rgb(110, 110, 120);
constexpr uint16_t SELECTED = rgb(105, 75, 150);
constexpr uint16_t TEXT = rgb(225, 225, 225);
constexpr uint16_t DIM = rgb(120, 120, 128);
constexpr uint16_t RED = rgb(255, 50, 50);
constexpr uint16_t COLORS[TRACK_COUNT] = {rgb(255, 150, 30), rgb(40, 210, 150), rgb(90, 160, 255)};
const char *const TRACK_NAMES[TRACK_COUNT] = {"DRUM", "BASS", "LEAD"};
const char *const NOTE_NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

constexpr int LABEL_W = 34;
constexpr int CELL_W = 12;
constexpr int GRID_Y = 30;
constexpr int GRID_H = 88;
constexpr int ROLL_ROWS = 11;
constexpr int ROLL_ROW_H = GRID_H / ROLL_ROWS;

int cellX(int column) { return LABEL_W + column * CELL_W + (column / 4) * 2; }

bool isSelected(const Snapshot &s, int step) {
    if (s.view.anchor < 0) return false;
    return step >= std::min(s.view.anchor, s.view.cursorStep) && step <= std::max(s.view.anchor, s.view.cursorStep);
}

void statusBar(M5Canvas &c, const Snapshot &s, int page) {
    if (s.playing) {
        c.fillTriangle(3, 2, 3, 10, 10, 6, COLORS[BASS]);
    } else {
        c.fillRect(3, 3, 7, 7, DIM);
    }
    char text[40];
    std::snprintf(text, sizeof(text), "%dBPM SW%d BAR %d/%d VOL%d", s.song.bpm, s.song.swing, page + 1,
                  s.song.bars, s.view.volume);
    c.setTextColor(TEXT);
    c.drawString(text, 16, 3);
    if (s.view.recording) {
        c.fillRoundRect(206, 0, 34, 13, 3, RED);
        c.setTextColor(BG);
        c.drawString("REC", 214, 3);
    }
}

void tabs(M5Canvas &c, const Snapshot &s) {
    for (int t = 0; t < TRACK_COUNT; ++t) {
        const Track &track = s.song.tracks[t];
        const int x = t * 80;
        const bool selected = s.view.track == t;
        const uint16_t color = track.muted ? DIM : COLORS[t];
        if (selected) {
            c.fillRoundRect(x + 1, 15, 78, 13, 3, color);
        } else {
            c.drawRoundRect(x + 1, 15, 78, 13, 3, color);
        }
        char text[20];
        std::snprintf(text, sizeof(text), "%d %s%s", t + 1, TRACK_NAMES[t], track.muted ? " OFF" : "");
        c.setTextColor(selected ? BG : color);
        c.drawString(text, x + 8, 18);

        // Activity light while the track is sounding a new note.
        if (s.playing && !track.muted && track.findStep(s.playStep) >= 0) {
            c.fillCircle(x + 70, 21, 3, selected ? BG : color);
        }
    }
}

void drumGrid(M5Canvas &c, const Snapshot &s, int first) {
    const Track &track = s.song.tracks[DRUMS];
    constexpr int ROW_H = GRID_H / DRUM_COUNT;
    for (int lane = 0; lane < DRUM_COUNT; ++lane) {
        const int y = GRID_Y + lane * ROW_H;
        c.setTextColor(lane == s.view.drumLane ? COLORS[DRUMS] : DIM);
        c.drawString(drumName(lane), 1, y + 2);
        for (int col = 0; col < STEPS_PER_BAR; ++col) {
            const int step = first + col;
            uint16_t color = col % 4 == 0 ? CELL_BEAT : CELL;
            if (isSelected(s, step)) color = SELECTED;
            if (s.playing && step == s.playStep) color = PLAYHEAD;
            if (track.find(step, lane) >= 0) color = track.muted ? DIM : COLORS[DRUMS];
            c.fillRect(cellX(col), y, CELL_W - 1, ROW_H - 1, color);
            if (step == s.view.cursorStep && lane == s.view.drumLane) {
                c.drawRect(cellX(col), y, CELL_W - 1, ROW_H - 1, TFT_WHITE);
            }
        }
    }
}

void pianoRoll(M5Canvas &c, const Snapshot &s, int first, bool editing) {
    const TrackId id = s.view.track;
    const Track &track = s.song.tracks[id];

    // Show every note on the page if they fit (plus the edit pitch while editing).
    // Otherwise centre on the edit pitch or, during playback, on the notes.
    const bool followCursor = editing || !s.playing;
    int low = 127;
    int high = 0;
    for (int i = 0; i < track.count; ++i) {
        const Note &n = track.notes[i];
        if (n.step < first || n.step >= first + STEPS_PER_BAR) continue;
        low = std::min<int>(low, n.pitch);
        high = std::max<int>(high, n.pitch);
    }
    if (followCursor || low > high) {
        low = std::min(low, s.view.pitch[id]);
        high = std::max(high, s.view.pitch[id]);
    }
    int bottom = low - (ROLL_ROWS - 1 - (high - low)) / 2;
    if (high - low >= ROLL_ROWS) {
        bottom = (followCursor ? s.view.pitch[id] : (low + high) / 2) - ROLL_ROWS / 2;
    }

    for (int row = 0; row < ROLL_ROWS; ++row) {
        const int pitch = bottom + ROLL_ROWS - 1 - row;
        const int y = GRID_Y + row * ROLL_ROW_H;
        const bool sharp = NOTE_NAMES[pitch % 12][1] == '#';
        char name[8];
        std::snprintf(name, sizeof(name), "%s%d", NOTE_NAMES[pitch % 12], pitch / 12 - 1);
        c.setTextColor(pitch == s.view.pitch[id] ? COLORS[id] : DIM);
        c.drawString(name, 6, y);
        for (int col = 0; col < STEPS_PER_BAR; ++col) {
            uint16_t color = sharp ? CELL : CELL_BEAT;
            if (isSelected(s, first + col)) color = SELECTED;
            if (s.playing && first + col == s.playStep) color = PLAYHEAD;
            c.fillRect(cellX(col), y, CELL_W - 1, ROLL_ROW_H - 1, color);
        }
    }

    const uint16_t color = track.muted ? DIM : COLORS[id];
    for (int i = 0; i < track.count; ++i) {
        const Note &n = track.notes[i];
        const int from = std::max(0, n.step - first);
        const int to = std::min(STEPS_PER_BAR, n.step + n.len - first);
        if (from >= to) continue;
        const int x = cellX(from);
        const int w = cellX(to - 1) + CELL_W - 1 - x;
        const int row = bottom + ROLL_ROWS - 1 - n.pitch;
        // Notes outside the window leave a marker on the nearest edge.
        if (row < 0) {
            c.fillRect(x, GRID_Y - 1, w, 1, color);
        } else if (row >= ROLL_ROWS) {
            c.fillRect(x, GRID_Y + GRID_H, w, 1, color);
        } else {
            c.fillRect(x, GRID_Y + row * ROLL_ROW_H, w, ROLL_ROW_H - 1, color);
        }
    }

    const int col = s.view.cursorStep - first;
    if (col >= 0 && col < STEPS_PER_BAR) {
        c.drawRect(cellX(col), GRID_Y, CELL_W - 1, GRID_H, DIM);
        const int row = bottom + ROLL_ROWS - 1 - s.view.pitch[id];
        if (row >= 0 && row < ROLL_ROWS) {
            c.drawRect(cellX(col), GRID_Y + row * ROLL_ROW_H, CELL_W - 1, ROLL_ROW_H - 1, TFT_WHITE);
        }
    }
}

void footer(M5Canvas &c, const Snapshot &s, uint32_t now) {
    const TrackId id = s.view.track;
    const SoundParams &p = s.song.tracks[id].params;
    char text[48];
    if (s.view.message[0] && now - s.view.messageMs < 1500) {
        c.setTextColor(TFT_WHITE);
        c.drawString(s.view.message, 2, 124);
        return;
    }
    if (id == DRUMS) {
        std::snprintf(text, sizeof(text), "%s TUNE%d DEC%d", soundName(id, p.sound), p.tone, p.decay);
    } else {
        std::snprintf(text, sizeof(text), "%s CUT%d DEC%d OCT%d", soundName(id, p.sound), p.tone, p.decay,
                      s.view.octave[id] / 12 - 1);
    }
    c.setTextColor(COLORS[id]);
    c.drawString(text, 2, 124);
    c.setTextColor(DIM);
    c.drawString("` help", 204, 124);
}

void helpScreen(M5Canvas &c, int page) {
    static const char *const PAGES[HELP_PAGES][11] = {
        {
            "SPACE play/stop   TAB record",
            "1 2 3 drum/bass/lead   m mute",
            "asdf.. play notes   z x octave",
            ", / step   ; . lane or pitch",
            "ENTER add/remove  ' note length",
            "fn+arrows move  DEL erase step",
            "4 sound  5 bars  6 click",
            "c v cutoff/tune   b n decay",
            "- = BPM  [ ] swing  9 0 volume",
            "",
            "` more",
        },
        {
            "shift + , /    select steps",
            "ctrl/fn + c    copy  (or whole bar)",
            "ctrl/fn + x    cut",
            "ctrl/fn + v    paste at cursor",
            "ctrl/fn + a    select all steps",
            "ctrl/fn + s    save / load loops",
            "ctrl/fn + e    export MIDI",
            "ctrl/fn + d    load demo",
            "fn + DEL       clear track",
            "ctrl/fn + z y  undo / redo",
            "` close",
        },
    };
    c.setTextColor(TEXT);
    int y = 3;
    for (const char *line : PAGES[page - 1]) {
        c.drawString(line, 4, y);
        y += 12;
    }
}

void slotScreen(M5Canvas &c, const Snapshot &s, uint32_t now) {
    c.setTextColor(TEXT);
    c.drawString("SAVED LOOPS", 4, 3);
    c.setTextColor(DIM);
    c.drawString("` back", 200, 3);

    for (int i = 0; i < SLOT_COUNT; ++i) {
        const SlotInfo &slot = s.view.slots[i];
        const int y = 15 + i * 12;
        char text[40];
        if (slot.used) {
            std::snprintf(text, sizeof(text), "%d  %3d BPM  %d BAR%s  %d notes", i + 1, slot.bpm, slot.bars,
                          slot.bars > 1 ? "S" : " ", slot.notes);
        } else {
            std::snprintf(text, sizeof(text), "%d  -", i + 1);
        }
        if (i == s.view.slot) c.fillRoundRect(0, y - 2, 240, 12, 2, CELL_BEAT);
        c.setTextColor(slot.used ? TEXT : DIM);
        c.drawString(text, 8, y);
    }

    c.setTextColor(DIM);
    c.drawString("ENTER load  s save  n new  DEL erase", 4, 113);
    if (s.view.message[0] && now - s.view.messageMs < 3000) {
        c.setTextColor(TFT_WHITE);
        c.drawString(s.view.message, 4, 125);
    }
}

}  // namespace

void drawUi(M5Canvas &c, const Snapshot &s, uint32_t now) {
    c.fillScreen(BG);
    c.setTextSize(1);
    if (s.view.help) {
        helpScreen(c, s.view.help);
        return;
    }
    if (s.view.menu) {
        slotScreen(c, s, now);
        return;
    }

    // Follow the playhead unless the player has been editing.
    const bool editing = s.view.anchor >= 0 || (s.view.edited && now - s.view.lastEditMs < 4000);
    const int focus = s.playing && !editing ? s.playStep : s.view.cursorStep;
    const int page = focus / STEPS_PER_BAR;
    const int first = page * STEPS_PER_BAR;

    statusBar(c, s, page);
    tabs(c, s);
    if (s.view.track == DRUMS) {
        drumGrid(c, s, first);
    } else {
        pianoRoll(c, s, first, editing);
    }
    footer(c, s, now);
}
