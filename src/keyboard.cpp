#include "keyboard.h"

bool Keyboard::begin() {
    if (!chip_.begin()) return false;
    chip_.matrix(7, 8);
    chip_.flush();
    return true;
}

bool Keyboard::read(KeyEvent &event) {
    // The limit keeps a faulty bus from trapping the caller.
    for (int i = 0; i < 16; ++i) {
        const uint8_t raw = chip_.getEvent();
        if (!raw) return false;
        if (decodeKeyEvent(raw, event)) return true;
    }
    return false;
}
