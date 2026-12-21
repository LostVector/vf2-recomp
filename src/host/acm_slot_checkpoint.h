#pragma once

#include "acm_checkpoint.h"
#include <chrono>
#include <array>
#include <cerrno>
#include <memory>
#include <zstd.h>

namespace acm_slot_checkpoint {
constexpr size_t max_sound_bytes = 1024 * 1024;

// The outer header stays seekable. Only the payload travels through zstd;
// the FILE adapter lets the existing state writer emit bounded chunks.
class zstd_payload {
    static constexpr size_t buffer_size = 64 * 1024;
    FILE *file;
    ZSTD_CCtx *encoder = nullptr;
    ZSTD_DCtx *decoder = nullptr;
    std::array<char, buffer_size> buffer;
    ZSTD_inBuffer input{buffer.data(), 0, 0};
    bool finished = false;

    bool encode(const char *data, size_t size, ZSTD_EndDirective mode)
    {
        ZSTD_inBuffer in{data, size, 0};
        size_t remaining;
        do {
            ZSTD_outBuffer out{buffer.data(), buffer.size(), 0};
            remaining = ZSTD_compressStream2(encoder, &out, &in, mode);
            if (ZSTD_isError(remaining) ||
                    std::fwrite(buffer.data(), 1, out.pos, file) != out.pos) return false;
        } while (in.pos != in.size || (mode == ZSTD_e_end && remaining));
        return true;
    }

    ssize_t decode(char *data, size_t size)
    {
        if (finished) return 0;
        ZSTD_outBuffer out{data, size, 0};
        while (out.pos < out.size) {
            if (input.pos == input.size) {
                input.size = std::fread(buffer.data(), 1, buffer.size(), file);
                input.pos = 0;
                if (!input.size && std::ferror(file)) return fail();
            }
            const auto previous = out.pos;
            const size_t remaining = ZSTD_decompressStream(decoder, &out, &input);
            if (ZSTD_isError(remaining)) return fail();
            if (!remaining) {
                if (input.pos != input.size || std::fgetc(file) != EOF || std::ferror(file)) return fail();
                finished = true;
                break;
            }
            if (!input.size && previous == out.pos) return fail();
        }
        return out.pos;
    }

    static int fail() { errno = EIO; return -1; }
    static ssize_t read(void *object, char *data, size_t size)
    {
        return static_cast<zstd_payload *>(object)->decode(data, size);
    }
    static ssize_t write(void *object, const char *data, size_t size)
    {
        if (static_cast<zstd_payload *>(object)->encode(data, size, ZSTD_e_continue))
            return size;
        fail();
        return 0;
    }
    static int close(void *object)
    {
        std::unique_ptr<zstd_payload> stream(static_cast<zstd_payload *>(object));
        return !stream->encoder || stream->encode(nullptr, 0, ZSTD_e_end) ? 0 : fail();
    }

    explicit zstd_payload(FILE *backing) : file(backing) {}
public:
    ~zstd_payload() { ZSTD_freeCCtx(encoder); ZSTD_freeDCtx(decoder); }
    static FILE *open(FILE *file, bool writing)
    {
        std::unique_ptr<zstd_payload> stream(new zstd_payload(file));
        if (writing) {
            stream->encoder = ZSTD_createCCtx();
            if (!stream->encoder ||
                ZSTD_isError(ZSTD_CCtx_setParameter(stream->encoder, ZSTD_c_compressionLevel, 1)) ||
                ZSTD_isError(ZSTD_CCtx_setParameter(stream->encoder, ZSTD_c_windowLog, 17)))
                return nullptr;
        } else {
            stream->decoder = ZSTD_createDCtx();
            if (!stream->decoder ||
                ZSTD_isError(ZSTD_DCtx_setParameter(stream->decoder, ZSTD_d_windowLogMax, 17)))
                return nullptr;
        }
        cookie_io_functions_t ops{};
        ops.read = writing ? nullptr : read;
        ops.write = writing ? write : nullptr;
        ops.close = close;
        FILE *wrapped = fopencookie(stream.get(), writing ? "wb" : "rb", ops);
        if (wrapped) stream.release();
        return wrapped;
    }
};

inline void report(const char *action, size_t raw,
                   std::chrono::steady_clock::time_point start)
{
    const auto time = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "Slot checkpoint %s: sound and pens %zu raw bytes, %.2f ms\n",
        action, raw, time);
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
    if (!acm_checkpoint::save(game, path, error, raw, zstd_payload::open)) return false;
    report("save", raw.size(), start);
    return true;
}

inline bool load(model2a &game, model2a &sound, const std::string &path, std::string &error)
{
    const auto start = std::chrono::steady_clock::now();
    std::vector<uint8_t> payload, decoded;
    uint32_t version=0;
    if (!acm_checkpoint::load(game, path, error, &payload, zstd_payload::open, &version)) return false;
    constexpr size_t pens = model2a::SLOT_PENS_BYTES;
    const auto valid_size = [](size_t size) { return size > pens && size <= max_sound_bytes + pens; };
    if (version == 2) {
        const auto size = ZSTD_getFrameContentSize(payload.data(), payload.size());
        if (!valid_size(size)) { error = "Invalid checkpoint sound frame size"; return false; }
        decoded.resize(size);
        if (ZSTD_decompress(decoded.data(), decoded.size(), payload.data(), payload.size()) != size) {
            error = "Checkpoint sound state decompression failed";
            return false;
        }
    }
    const auto &raw = version == 2 ? decoded : payload;
    if (!valid_size(raw.size()) ||
            !sound.load_sound_checkpoint(raw.data(), raw.size() - pens) ||
            !game.load_slot_pens(raw.data() + raw.size() - pens)) {
        error = "Checkpoint sound state validation failed";
        return false;
    }
    report("restore", raw.size(), start);
    return true;
}
}
