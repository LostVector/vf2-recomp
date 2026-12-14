#pragma once

#include <array>
#include <cstdint>
#include <fstream>
#include <vector>

inline bool daytona_read_atlas_bank(const char *path, std::array<std::vector<uint64_t>, 3> &bank) {
    if (!path || !*path) return false;
    std::ifstream input(path);
    std::array<std::vector<uint64_t>, 3> parsed;
    for (auto &course : parsed) {
        unsigned length = 0;
        if (!(input >> std::dec >> length) || !length || length > 8192) return false;
        course.resize(length);
        for (auto &key : course) {
            if (!(input >> std::hex >> key) || !key || (key >> 50)) return false;
        }
    }
    input >> std::ws;
    if (!input.eof()) return false;
    bank.swap(parsed);
    return true;
}
