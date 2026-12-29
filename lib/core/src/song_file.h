#pragma once
#include <vector>

#include "looper.h"

// The on-flash format for a saved loop.
std::vector<uint8_t> serializeSong(const Song &song);
// False, leaving song untouched, if the data is damaged or from another format.
bool parseSong(const std::vector<uint8_t> &data, Song &song);
