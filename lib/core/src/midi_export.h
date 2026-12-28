#pragma once
#include <vector>

#include "looper.h"

constexpr int MIDI_PPQ = 480;

// One pass of the loop as a format 1 Standard MIDI File: a tempo track, then
// drums (channel 10, General MIDI notes), bass and lead.
std::vector<uint8_t> exportMidi(const Song &song);
