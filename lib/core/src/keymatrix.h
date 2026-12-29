#pragma once
#include <cstdint>

// Position on the 14 x 4 keyboard, with (0, 0) at the top left.
struct KeyEvent {
    int x;
    int y;
    bool pressed;
};

// Decodes one entry of the Cardputer ADV keyboard controller's event queue,
// which is wired as a 7 x 8 matrix. False for anything that is not a key.
inline bool decodeKeyEvent(uint8_t raw, KeyEvent &event) {
    const int code = (raw & 0x7F) - 1;
    if (code < 0 || code / 10 >= 7 || code % 10 >= 8) return false;
    event.x = code / 10 * 2 + (code % 10) / 4;
    event.y = code % 10 % 4;
    event.pressed = raw & 0x80;
    return true;
}
