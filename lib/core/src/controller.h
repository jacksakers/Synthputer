#pragma once
#include <vector>

#include "looper.h"

// Keys are identified by their unshifted legend; these name the non-printing ones.
constexpr char KEY_CH_TAB = '\t';
constexpr char KEY_CH_DEL = '\b';
constexpr char KEY_CH_ENTER = '\n';

constexpr int SLOT_COUNT = 8;
constexpr int HELP_PAGES = 2;
constexpr size_t UNDO_LEVELS = 32;

struct SlotInfo {
    bool used = false;
    int bpm = 0;
    int bars = 0;
    int notes = 0;
};

// What the screen needs to know besides the song.
struct ViewState {
    TrackId track = DRUMS;
    int cursorStep = 0;
    int anchor = -1;  // other end of the selection, -1 when nothing is selected
    int drumLane = 0;
    int pitch[TRACK_COUNT] = {0, 36, 60};   // note that Enter places
    int octave[TRACK_COUNT] = {0, 36, 60};  // MIDI note on the 'a' key
    int volume = 7;                         // 0..10
    bool recording = false;
    int help = 0;                           // page being shown, 0 when closed
    bool menu = false;                      // the save/load screen
    int slot = 0;                           // selected slot
    SlotInfo slots[SLOT_COUNT];
    uint32_t lastEditMs = 0;
    bool edited = false;
    char message[32] = "";
    uint32_t messageMs = 0;
};

// Turns key presses into looper actions.
class Controller {
public:
    ViewState view;

    explicit Controller(Looper &looper) : looper_(looper) {}

    void keyDown(char key, bool fn, uint32_t now, bool shift = false);
    void keyUp(char key);
    void tick(uint32_t now);  // auto-repeat for held arrows and settings

    void loadDemo();
    // Replaces the current loop.
    void showSong(const Song &song);
    void showMessage(const char *text, uint32_t now);
    // True once after the user asks for a MIDI export.
    bool takeExportRequest();

    // Saved loops live here in memory; the caller keeps them on flash.
    void setSlot(int slot, const std::vector<uint8_t> &data);
    const std::vector<uint8_t> &slotData(int slot) const { return files_[slot]; }
    // A slot that needs writing (empty data means delete it), or -1.
    int takeChangedSlot();

private:
    enum class Confirm { NONE, OVERWRITE, LOAD, NEW, DELETE };

    struct HeldNote {
        char key;
        TrackId track;
        int pitch;
    };
    static constexpr int MAX_HELD = 8;

    // The loop as it was before a change, and where the player was.
    struct Snapshot {
        std::vector<uint8_t> song;
        TrackId track;
        int cursor;
    };
    std::vector<Snapshot> undo_, redo_;
    char lastKey_ = 0;
    uint32_t lastGroup_ = 0;  // changes in the same nonzero group may share an undo step
    uint32_t lastChangeMs_ = 0;
    bool recorded_ = false;

    Looper &looper_;
    HeldNote held_[MAX_HELD] = {};
    char repeatKey_ = 0;
    bool repeatFn_ = false;
    bool repeatShift_ = false;
    uint32_t repeatAt_ = 0;
    bool exportRequested_ = false;

    Clip clip_;
    bool clipIsBar_ = false;

    std::vector<uint8_t> files_[SLOT_COUNT];
    uint32_t changedSlots_ = 0;
    Confirm confirm_ = Confirm::NONE;

    void handleKey(char key, bool fn, bool shift, uint32_t now);
    Snapshot snapshot() const;
    void remember(Snapshot &&before, char key, bool fn, uint32_t now);
    void travel(std::vector<Snapshot> &from, std::vector<Snapshot> &to, const char *done, uint32_t now);
    void command(char key, bool fn, bool shift, uint32_t now);
    void menuKey(char key, uint32_t now);
    bool unsaved() const;
    void selection(int &first, int &length) const;
    void copy(bool cut, uint32_t now);
    void paste(uint32_t now);
    void playNote(char key, int pitch);
    void moveCursor(int delta, bool carry);
    void vertical(int direction, bool carry);
    void toggle();
    void preview(int pitch, int samples);
};
