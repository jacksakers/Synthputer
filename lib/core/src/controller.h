#pragma once
#include "looper.h"

// Keys are identified by their unshifted legend; these name the non-printing ones.
constexpr char KEY_CH_TAB = '\t';
constexpr char KEY_CH_DEL = '\b';
constexpr char KEY_CH_ENTER = '\n';

// What the screen needs to know besides the song.
struct ViewState {
    TrackId track = DRUMS;
    int cursorStep = 0;
    int drumLane = 0;
    int pitch[TRACK_COUNT] = {0, 36, 60};   // note that Enter places
    int octave[TRACK_COUNT] = {0, 36, 60};  // MIDI note on the 'a' key
    int volume = 7;                         // 0..10
    bool recording = false;
    bool help = false;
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

    void keyDown(char key, bool fn, uint32_t now);
    void keyUp(char key);
    void tick(uint32_t now);  // auto-repeat for held arrows and settings

    void loadDemo();
    void showMessage(const char *text, uint32_t now);
    // True once after the user asks for a MIDI export.
    bool takeExportRequest();

private:
    struct HeldNote {
        char key;
        TrackId track;
        int pitch;
    };
    static constexpr int MAX_HELD = 8;

    Looper &looper_;
    HeldNote held_[MAX_HELD] = {};
    char repeatKey_ = 0;
    bool repeatFn_ = false;
    uint32_t repeatAt_ = 0;
    bool exportRequested_ = false;

    void command(char key, bool fn, uint32_t now);
    void playNote(char key, int pitch);
    void moveCursor(int delta, bool carry);
    void vertical(int direction, bool carry);
    void toggle();
    void preview(int pitch, int samples);
};
