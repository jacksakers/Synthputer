#include "storage.h"

#include <LittleFS.h>

namespace storage {

bool begin() { return LittleFS.begin(true); }  // formats on first use

std::vector<uint8_t> read(const char *path) {
    std::vector<uint8_t> data;
    if (!LittleFS.exists(path)) return data;
    File file = LittleFS.open(path, "r");
    if (!file) return data;
    data.resize(file.size());
    if (file.read(data.data(), data.size()) != data.size()) data.clear();
    return data;
}

bool write(const char *path, const std::vector<uint8_t> &data) {
    if (data.empty()) return !LittleFS.exists(path) || LittleFS.remove(path);

    // Write beside the old file so that losing power cannot destroy both.
    const char *temp = "/new.tmp";
    File file = LittleFS.open(temp, "w");
    if (!file) return false;
    const bool complete = file.write(data.data(), data.size()) == data.size();
    file.close();
    return complete && LittleFS.rename(temp, path);
}

}  // namespace storage
