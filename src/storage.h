#pragma once
#include <cstdint>
#include <vector>

// Small files on the internal flash. Survives power cycles and firmware uploads.
namespace storage {

bool begin();
// Empty if there is no such file.
std::vector<uint8_t> read(const char *path);
// Replaces the file in one step; empty data removes it.
bool write(const char *path, const std::vector<uint8_t> &data);

}  // namespace storage
