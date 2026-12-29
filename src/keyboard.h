#pragma once
#include <keymatrix.h>
#include <utility/Adafruit_TCA8418/Adafruit_TCA8418.h>

// Polls the keyboard controller's event queue. The M5Cardputer library only reads
// it after an edge on the interrupt line, and stops for good if one is missed.
class Keyboard {
public:
    bool begin();
    // Takes the oldest queued key press or release; false when there is none.
    bool read(KeyEvent &event);

private:
    Adafruit_TCA8418 chip_;
};
