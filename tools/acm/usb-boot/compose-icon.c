/*
 * compose-icon - put the console's own stock genre icon on our ID 50 art.
 *
 * The stock list row (lang/N/title_01.png) is a red circular genre badge at
 * x=3,y=2 (40x40) followed by the game name in black. We ship only our text
 * layer, with the text already placed at the stock offset (x=46); at boot the
 * supervisor copies the badge pixels out of the unit's stock title_01.png
 * into the transparent gap of our title_50.png. No Sega artwork is shipped on
 * the stick.
 *
 * The PNG writer below uses stored (uncompressed) deflate blocks, so the tool
 * needs neither zlib nor libpng and links fully static. The output is written
 * once per boot into the overlay's tmpfs upper, so its size does not matter.
 *
 * Usage:
 *   compose-icon BASE.png STOCK.png OUT.png X Y W H
 *
 * Static build for the console:
 *   arm-linux-gnueabihf-gcc -O2 -static -mcpu=cortex-a7 compose-icon.c -I<stb> -o compose-icon
 */
#define STBI_ONLY_PNG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t be32(uint32_t v)
{
    return ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) |
           ((v >> 8) & 0xff00u) | ((v >> 24) & 0xffu);
}

static int put32(FILE *f, uint32_t v)
{
    uint8_t b[4];
    v = be32(v);
    memcpy(b, &v, 4);
    return fwrite(b, 1, 4, f) == 4;
}

static int chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xffffffffu;
    uint32_t i;

    if (!put32(f, len))
        return 0;
    if (fwrite(type, 1, 4, f) != 4)
        return 0;
    for (i = 0; i < 4; i++) {
        crc ^= (uint8_t)type[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    if (len) {
        if (fwrite(data, 1, len, f) != len)
            return 0;
        for (i = 0; i < len; i++) {
            crc ^= data[i];
            for (int k = 0; k < 8; k++)
                crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return put32(f, ~crc);
}

static uint32_t adler32_of(const uint8_t *d, size_t n)
{
    uint32_t a = 1, b = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* zlib stream of stored deflate blocks. */
static uint8_t *deflate_stored(const uint8_t *raw, size_t n, size_t *outlen)
{
    size_t blocks = n ? (n + 65534u) / 65535u : 1u;
    size_t cap = 2u + blocks * 5u + n + 4u;
    uint8_t *out = malloc(cap);
    size_t pos = 2u, off = 0;

    if (!out)
        return NULL;
    out[0] = 0x78;  /* CM=8, CINFO=7 */
    out[1] = 0x01;  /* FCHECK so (0x78<<8|0x01) % 31 == 0, no dict */
    do {
        size_t take = n - off > 65535u ? 65535u : n - off;
        int final = (off + take == n);
        out[pos++] = (uint8_t)(final ? 1 : 0);
        out[pos++] = (uint8_t)(take & 0xffu);
        out[pos++] = (uint8_t)(take >> 8);
        out[pos++] = (uint8_t)(~take & 0xffu);
        out[pos++] = (uint8_t)((~take >> 8) & 0xffu);
        if (take) {
            memcpy(out + pos, raw + off, take);
            pos += take;
            off += take;
        }
    } while (off < n);
    {
        uint32_t ad = adler32_of(raw, n);
        out[pos++] = (uint8_t)(ad >> 24);
        out[pos++] = (uint8_t)(ad >> 16);
        out[pos++] = (uint8_t)(ad >> 8);
        out[pos++] = (uint8_t)ad;
    }
    *outlen = pos;
    return out;
}

/* RGBA8 PNG with filter 0 on every row, the same shape as src/host/png.h. */
static int write_rgba(const char *path, const uint8_t *px, int w, int h)
{
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    uint8_t ihdr[13];
    size_t stride = (size_t)w * 4u, rawlen = (size_t)h * (stride + 1u);
    uint8_t *raw = malloc(rawlen), *z;
    size_t zlen = 0;
    FILE *f;
    int y, ok = 0;

    if (!raw)
        return 0;
    for (y = 0; y < h; y++) {
        raw[(size_t)y * (stride + 1u)] = 0;
        memcpy(raw + (size_t)y * (stride + 1u) + 1u, px + (size_t)y * stride, stride);
    }
    z = deflate_stored(raw, rawlen, &zlen);
    if (!z) {
        free(raw);
        return 0;
    }
    f = fopen(path, "wb");
    if (!f) {
        free(z);
        free(raw);
        return 0;
    }
    ihdr[0] = (uint8_t)(w >> 24); ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8);  ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24); ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8);  ihdr[7] = (uint8_t)h;
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;

    ok = fwrite(sig, 1, 8, f) == 8 &&
         chunk(f, "IHDR", ihdr, 13) &&
         chunk(f, "IDAT", z, (uint32_t)zlen) &&
         chunk(f, "IEND", NULL, 0);
    if (fclose(f) != 0)
        ok = 0;
    free(z);
    free(raw);
    return ok;
}

static int parse_int(const char *s, int *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (!end || *end != '\0' || v < -100000 || v > 100000)
        return 0;
    *out = (int)v;
    return 1;
}

int main(int argc, char **argv)
{
    int bw, bh, bn, sw, sh, sn, x, y, w, h, yy, xx;
    uint8_t *base, *stock;

    if (argc != 8) {
        fprintf(stderr,
                "usage: %s BASE.png STOCK.png OUT.png X Y W H\n", argv[0]);
        return 2;
    }
    if (!parse_int(argv[4], &x) || !parse_int(argv[5], &y) ||
        !parse_int(argv[6], &w) || !parse_int(argv[7], &h)) {
        fprintf(stderr, "compose-icon: bad rectangle\n");
        return 2;
    }

    base = stbi_load(argv[1], &bw, &bh, &bn, 4);
    if (!base) {
        fprintf(stderr, "compose-icon: cannot read %s: %s\n",
                argv[1], stbi_failure_reason());
        return 1;
    }
    stock = stbi_load(argv[2], &sw, &sh, &sn, 4);
    if (!stock) {
        fprintf(stderr, "compose-icon: cannot read %s: %s\n",
                argv[2], stbi_failure_reason());
        stbi_image_free(base);
        return 1;
    }

    for (yy = 0; yy < h; yy++) {
        int dy = y + yy;
        if (dy < 0 || dy >= bh || dy >= sh)
            continue;
        for (xx = 0; xx < w; xx++) {
            int dx = x + xx;
            const uint8_t *s;
            uint8_t *d;
            if (dx < 0 || dx >= bw || dx >= sw)
                continue;
            s = stock + ((size_t)dy * sw + dx) * 4u;
            d = base + ((size_t)dy * bw + dx) * 4u;
            /* Replace, do not composite: our shipped layer leaves this rect
             * fully transparent, and a byte-for-byte copy keeps a repeated
             * compose identical instead of darkening the badge's AA edge. */
            memcpy(d, s, 4);
        }
    }

    if (!write_rgba(argv[3], base, bw, bh)) {
        fprintf(stderr, "compose-icon: cannot write %s\n", argv[3]);
        stbi_image_free(stock);
        stbi_image_free(base);
        return 1;
    }
    printf("compose-icon: %s <- %s rect %d,%d %dx%d\n",
           argv[3], argv[2], x, y, w, h);
    stbi_image_free(stock);
    stbi_image_free(base);
    return 0;
}
