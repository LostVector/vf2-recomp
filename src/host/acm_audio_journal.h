#pragma once

#include "acm_checkpoint.h"
#include <chrono>
#include <span>

namespace acm_audio_journal {
constexpr int rejected_slot = 72;

class journal {
    // Bound both memory use and the amount of emulation before the first frame.
    static constexpr size_t max_bytes = 512 * 1024;
    static constexpr uint32_t max_batches = 4096;
    static constexpr uint32_t max_events = 1024;
    struct header {
        uint64_t magic = 0x314c4e524a324dULL;
        uint64_t rom = 0;
        uint32_t core_crc = 0, crc = 0, bytes = 0, batches = 0;
    };
    std::vector<uint8_t> data;
    uint32_t batches = 0;
    bool valid = true;

    static bool read_header(const std::string &path, acm_checkpoint::header &core)
    {
        FILE *file = std::fopen(path.c_str(), "rb");
        if (!file) return false;
        const bool ok = std::fread(&core, sizeof core, 1, file) == 1;
        std::fclose(file);
        return ok;
    }

public:
    void record(std::span<const model2a::timed_midi_byte> events)
    {
        if (!valid) return;
        if (batches == max_batches || events.size() > max_events ||
            data.size() + 4 + events.size() * 9 > max_bytes) {
            valid = false;
            return;
        }
        const auto append = [this](uint64_t value, unsigned bytes) {
            for (unsigned i = 0; i < bytes; ++i)
                data.push_back(uint8_t(value >> (8 * i)));
        };
        append(events.size(), 4);
        for (const auto &event : events) {
            append(event.offset_attoseconds, 8);
            append(event.value, 1);
        }
        ++batches;
    }

    bool write(const std::string &path)
    {
        acm_checkpoint::header core;
        if (!valid || !batches || !read_header(path, core)) return false;
        header h;
        h.rom = core.rom;
        h.core_crc = core.crc;
        h.bytes = data.size();
        h.batches = batches;
        h.crc = crc32(0, data.data(), data.size());
        const auto final = path + ".audio";
        const auto temporary = final + ".tmp";
        FILE *file = std::fopen(temporary.c_str(), "wb");
        if (!file) return false;
        bool ok = std::fwrite(&h, sizeof h, 1, file) == 1 &&
            std::fwrite(data.data(), 1, data.size(), file) == data.size();
        if (std::fclose(file)) ok = false;
        if (ok) ok = std::rename(temporary.c_str(), final.c_str()) == 0;
        if (!ok) std::remove(temporary.c_str());
        if (!ok) return false;
        // The marker in the core header binds the exact journal, even when
        // two sessions reach the same core checkpoint with different audio.
        file = std::fopen(path.c_str(), "r+b");
        if (!file) return false;
        core.reserved = h.crc;
        ok = std::fwrite(&core, sizeof core, 1, file) == 1;
        if (std::fclose(file)) ok = false;
        return ok;
    }

    bool replay(const std::string &path, const acm_checkpoint::header &core, model2a &machine)
    {
        FILE *file = std::fopen((path + ".audio").c_str(), "rb");
        if (!file) return false;
        header h;
        const header expected;
        bool ok = std::fread(&h, sizeof h, 1, file) == 1 &&
            h.magic == expected.magic && h.rom == core.rom && h.core_crc == core.crc &&
            h.crc == core.reserved &&
            h.bytes <= max_bytes && h.batches && h.batches <= max_batches &&
            h.bytes >= 4 * h.batches;
        if (ok) {
            data.resize(h.bytes);
            ok = std::fread(data.data(), 1, data.size(), file) == data.size() &&
                std::fgetc(file) == EOF && !std::ferror(file) &&
                h.crc == crc32(0, data.data(), data.size());
        }
        std::fclose(file);
        if (!ok) return false;

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(35);
        size_t cursor = 0;
        const auto read = [this, &cursor](unsigned bytes) {
            uint64_t value = 0;
            for (unsigned i = 0; i < bytes; ++i)
                value |= uint64_t(data[cursor++]) << (8 * i);
            return value;
        };
        std::vector<model2a::timed_midi_byte> events;
        for (uint32_t i = 0; i < h.batches; ++i) {
            if (data.size() - cursor < 4 || std::chrono::steady_clock::now() >= deadline)
                return false;
            const size_t count = read(4);
            if (count > max_events || count * 9 > data.size() - cursor) return false;
            events.clear();
            for (size_t j = 0; j < count; ++j)
                events.push_back({read(8), uint8_t(read(1))});
            if (!machine.run_sound_frame(events)) return false;
            machine.m_audio_out.clear();
        }
        batches = h.batches;
        return cursor == data.size() && std::chrono::steady_clock::now() < deadline;
    }
};
}
