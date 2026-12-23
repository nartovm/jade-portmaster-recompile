#ifndef SANDS_SHADERS_BIN_H
#define SANDS_SHADERS_BIN_H

/* Parser for retail Xbox D3D8 shaders.bin: sequence of records
 *   uint32_t id;
 *   uint32_t byte_size;      // == 4 + count * 16
 *   uint32_t token;          // (count << 16) | 0x2078
 *   uint32_t microcode[count * 4];
 * No game data is embedded here; callers pass the player's file path. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*SandsShaderBinVisitor)(uint32_t id, const uint32_t *ins, uint32_t count, void *ctx);

static inline int sands_shaders_bin_walk(const uint8_t *buf, size_t size,
                                         SandsShaderBinVisitor visit, void *ctx)
{
    size_t p = 0;
    int total = 0;
    while (p + 12 <= size) {
        uint32_t sid, bsz, tok, count;
        memcpy(&sid, buf + p, 4);
        memcpy(&bsz, buf + p + 4, 4);
        memcpy(&tok, buf + p + 8, 4);
        count = tok >> 16;
        if ((tok & 0xFFFFu) != 0x2078u || count == 0 || count > 136u ||
            bsz != 4u + count * 16u || p + 8u + bsz > size) {
            return -1;
        }
        if (visit) {
            /* Ensure alignment for uint32_t access even if caller buffer wasn't aligned. */
            uint32_t aligned[136 * 4];
            memcpy(aligned, buf + p + 12, count * 16u);
            visit(sid, aligned, count, ctx);
        }
        total++;
        p += 8u + bsz;
    }
    return (p == size) ? total : -1;
}

static inline int sands_shaders_bin_load(const char *path,
                                         SandsShaderBinVisitor visit, void *ctx)
{
    FILE *f;
    long sz;
    uint8_t *buf;
    int n;
    if (!path || !*path) return -1;
    f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) || (sz = ftell(f)) < 0 || sz > 16 * 1024 * 1024 ||
        fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return -1;
    }
    buf = (uint8_t *)malloc(sz ? (size_t)sz : 1);
    if (!buf) { fclose(f); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf); fclose(f); return -1;
    }
    fclose(f);
    n = sands_shaders_bin_walk(buf, (size_t)sz, visit, ctx);
    free(buf);
    return n;
}

#endif
