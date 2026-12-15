#pragma once

#include "acm_checkpoint.h"
#include <chrono>
#include <zstd.h>

namespace acm_slot_checkpoint {
constexpr size_t max_sound_bytes = 1024 * 1024;

inline void report(const char *action, size_t raw, size_t compressed,
                   std::chrono::steady_clock::time_point start)
{
    const auto time = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "Slot checkpoint %s: sound and pens %zu -> %zu bytes, %.2f ms\n",
        action, raw, compressed, time);
}

inline bool save(model2a &game, model2a &sound, const std::string &path, std::string &error)
{
    const auto start = std::chrono::steady_clock::now();
    std::vector<uint8_t> raw;
    if (!sound.save_sound_checkpoint(raw) || raw.empty() || raw.size() > max_sound_bytes) {
        error = "Sound board could not be saved at a task boundary";
        return false;
    }
    game.append_slot_pens(raw);
    std::vector<uint8_t> compressed(ZSTD_compressBound(raw.size()));
    const size_t size = ZSTD_compress(compressed.data(), compressed.size(), raw.data(), raw.size(), 1);
    if (ZSTD_isError(size)) {
        error = "Could not compress checkpoint sound state";
        return false;
    }
    if (!acm_checkpoint::save(game, path, error, std::span(compressed).first(size))) return false;
    report("save", raw.size(), size, start);
    return true;
}

inline bool load(model2a &game, model2a &sound, const std::string &path, std::string &error)
{
    const auto start = std::chrono::steady_clock::now();
    std::vector<uint8_t> compressed;
    if (!acm_checkpoint::load(game, path, error, &compressed)) return false;
    const auto size = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (size <= model2a::SLOT_PENS_BYTES || size > max_sound_bytes + model2a::SLOT_PENS_BYTES) {
        error = "Invalid checkpoint sound frame size";
        return false;
    }
    std::vector<uint8_t> raw(size);
    if (ZSTD_decompress(raw.data(), raw.size(), compressed.data(), compressed.size()) != raw.size() ||
            !sound.load_sound_checkpoint(raw.data(), raw.size() - model2a::SLOT_PENS_BYTES) ||
            !game.load_slot_pens(raw.data() + raw.size() - model2a::SLOT_PENS_BYTES)) {
        error = "Checkpoint sound state validation failed";
        return false;
    }
    report("restore", raw.size(), compressed.size(), start);
    return true;
}
}
