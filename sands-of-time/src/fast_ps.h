/* Programs without per-pixel decisions for the one-stage combiners.
 *
 * ps_simple reads the combiner words, border, shadow and fog switches from
 * uniforms and tests them for every pixel, and divides each texture coordinate
 * by q. All of it is known per draw. sands_fast_mode names the exact case and
 * fast_ps.hlsl's specialization constant 60 takes that value, so what reaches
 * the driver is a sample, a product and, where the draw has them, the alpha
 * test and the fog. The arithmetic is ps_simple's. A case the mode cannot
 * name (border colours, rare alpha functions) returns 0 and keeps the general
 * program, as does every draw until its program is built.
 *
 * A surface that a shadow falls on is drawn once more with the caster's
 * picture, 36 times a frame on map 2201. The general program took 29 cycles
 * of a Mali-G31 for four pixels of it. */
#ifndef SANDS_FAST_PS_H
#define SANDS_FAST_PS_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    SANDS_FAST_ON = 1, SANDS_FAST_NOTEX = 2, SANDS_FAST_DIRECT = 4, SANDS_FAST_COLOR_FACTOR = 8,
    SANDS_FAST_ALPHA_FACTOR = 16, SANDS_FAST_TWICE = 32, SANDS_FAST_FOG = 64, SANDS_FAST_OPAQUE_TEX = 128,
    SANDS_FAST_GEQUAL = 256, SANDS_FAST_GREATER = 512, SANDS_FAST_NO_ALPHA = 1024, SANDS_FAST_NO_COLOR = 2048,
    SANDS_FAST_SHADOW = 4096, SANDS_FAST_MODES = 8192, SANDS_FAST_SPEC_ID = 60,
    /* NgPipelineKey.sands_fast of a bloom composite drawn by ps_pair_plain or
     * ps_quad_plain, and of the host program ps_sum (composite.hlsl). */
    SANDS_COMPOSITE_PLAIN = 1, SANDS_HOST_SUM = 1
};

typedef struct {
    uint32_t alpha_test;        /* ps_simple_alpha: the function in alpha_func */
    uint32_t alpha_func;
    uint32_t mask, blend, src, dst;
    uint32_t color_in, alpha_in, color_out, final0;
    int textured, q_is_one, unit_scale, border, shadow, opaque_texture;
} SandsFastState;

/* Whether a blend factor reads the source alpha for the colour channels. */
static inline int sands_factor_alpha(uint32_t f) { return f == 0x302 || f == 0x303 || f == 0x308; }

static inline uint32_t sands_fast_mode(const SandsFastState *s)
{
    uint32_t mode = SANDS_FAST_ON;
    int color = (s->mask & 7) != 0, alpha;
    if (s->border) return 0;
    if (s->shadow) {        /* outside the picture alpha is 0: "greater" never passes */
        if (!s->textured || !s->alpha_test || s->alpha_func != 0x204) return 0;
        mode |= SANDS_FAST_SHADOW;
    }
    if (s->alpha_test) {
        if (s->alpha_func == 0x206) mode |= SANDS_FAST_GEQUAL;
        else if (s->alpha_func == 0x204) mode |= SANDS_FAST_GREATER;
        else return 0;
    }
    alpha = s->alpha_test || (s->mask & 8) ||
            (s->blend && color && (sands_factor_alpha(s->src) || sands_factor_alpha(s->dst)));
    if (!alpha) mode |= SANDS_FAST_NO_ALPHA;
    else {
        if (s->alpha_in == 0x18110000u) mode |= SANDS_FAST_ALPHA_FACTOR;
        if (s->textured && s->opaque_texture) mode |= SANDS_FAST_OPAQUE_TEX;
    }
    if (!color) mode |= SANDS_FAST_NO_COLOR;
    else {
        if (s->color_in == 0x08010000u) mode |= SANDS_FAST_COLOR_FACTOR;
        if (s->color_out == 0x00010C00u) mode |= SANDS_FAST_TWICE;
        if (s->final0 == 0x130C0300u) mode |= SANDS_FAST_FOG;
    }
    if (!s->textured || (!s->shadow && !color && (!alpha || s->opaque_texture)))
        mode = (mode | SANDS_FAST_NOTEX) & ~(uint32_t)SANDS_FAST_OPAQUE_TEX;
    else if (s->q_is_one && s->unit_scale) mode |= SANDS_FAST_DIRECT;
    return mode;
}

/* A mode read back from the journal: only what sands_fast_mode can return. */
static inline int sands_fast_valid(uint32_t mode)
{
    if (!(mode & SANDS_FAST_ON) || mode >= SANDS_FAST_MODES) return 0;
    if ((mode & SANDS_FAST_GEQUAL) && (mode & SANDS_FAST_GREATER)) return 0;
    if ((mode & SANDS_FAST_SHADOW) && (!(mode & SANDS_FAST_GREATER) || (mode & SANDS_FAST_NOTEX))) return 0;
    if ((mode & SANDS_FAST_NOTEX) && (mode & (SANDS_FAST_DIRECT | SANDS_FAST_OPAQUE_TEX))) return 0;
    if ((mode & SANDS_FAST_NO_ALPHA) &&
        (mode & (SANDS_FAST_GEQUAL | SANDS_FAST_GREATER | SANDS_FAST_ALPHA_FACTOR | SANDS_FAST_OPAQUE_TEX))) return 0;
    return !((mode & SANDS_FAST_NO_COLOR) && (mode & (SANDS_FAST_COLOR_FACTOR | SANDS_FAST_TWICE | SANDS_FAST_FOG)));
}

/* The least alpha that passes the test: the program compares with it instead of
 * rounding every pixel's alpha to 8 bits. The word is a float's (atest[3], of
 * no use to ps_simple_alpha). */
static inline uint32_t sands_alpha_floor(uint32_t func, uint32_t ref)
{
    const float least = ((float)(ref & 255) + (func == 0x204 ? 0.5f : -0.5f)) / 255.0f;
    uint32_t word;
    memcpy(&word, &least, 4);
    return word;
}

/* The constants a mode's program reads (fast_ps.hlsl), by their offsets in
 * HwPsConst: most draws need none. `prev` is the block last sent, of `pushed`
 * bytes; the rest of it may differ from `next`. */
enum { SANDS_PC_FACTOR = 128, SANDS_PC_ALPHA_FLOOR = 412, SANDS_PC_SCALE = 464, SANDS_PC_READ = 480 };
static inline int sands_fast_ps_changed(const void *prev, uint32_t pushed, const void *next, uint32_t mode)
{
    const char *a = (const char *)prev, *b = (const char *)next;
    if (!a || pushed < SANDS_PC_READ) return 1;
    if ((mode & SANDS_FAST_COLOR_FACTOR) && memcmp(a + SANDS_PC_FACTOR, b + SANDS_PC_FACTOR, 12)) return 1;
    if ((mode & SANDS_FAST_ALPHA_FACTOR) && memcmp(a + SANDS_PC_FACTOR + 12, b + SANDS_PC_FACTOR + 12, 4)) return 1;
    if ((mode & (SANDS_FAST_GEQUAL | SANDS_FAST_GREATER)) && memcmp(a + SANDS_PC_ALPHA_FLOOR, b + SANDS_PC_ALPHA_FLOOR, 4)) return 1;
    return !(mode & (SANDS_FAST_NOTEX | SANDS_FAST_DIRECT)) && memcmp(a + SANDS_PC_SCALE, b + SANDS_PC_SCALE, 16);
}

/* Where a packed vertex program takes output `reg`.w from (9: oT0, 10: oT1,
 * and so on): nowhere (it stays 1), one of its inputs unchanged
 * (SANDS_Q_INPUT + slot), or a computation. Follows resot_native_translate.h's
 * reading of the words. */
enum { SANDS_Q_COMPUTED = 0, SANDS_Q_ONE = 1, SANDS_Q_INPUT = 2 };
static inline uint32_t sands_vs_w(const uint32_t *words, uint32_t count, uint32_t reg)
{
    uint32_t q = SANDS_Q_ONE;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t *w = words + i * 4;
        uint32_t op = w[0], mask = (op >> 19) & 15;
        if ((mask & 1) && (op & 0x1000000) && (w[1] & 255) == reg) {
            uint32_t ilu = (op >> 4) & 7, mac = op & 15;
            uint32_t source = op & 0x800000 ? (ilu == 1 ? w[3] & 65535 : 0) : (mac == 1 ? w[2] & 65535 : 0);
            /* A plain move of an input register, its w component. */
            q = (source & 3) == 2 && !(source & 0x4000) && ((source >> 6) & 3) == 3 ?
                SANDS_Q_INPUT + ((w[1] >> 16) & 7) : SANDS_Q_COMPUTED;
        }
        if (op & 0x4000000) break;
    }
    return q;
}
static inline uint32_t sands_vs_q(const uint32_t *words, uint32_t count) { return sands_vs_w(words, count, 9); }

/* Copy of a SPIR-V module with specialization constant 60 set to mode. */
static inline uint32_t *sands_fast_specialize(const void *code, size_t bytes, uint32_t mode)
{
    size_t n = bytes / 4, i;
    uint32_t *out = (uint32_t *)malloc(bytes), id = 0;
    int set = 0;
    if (!out) return NULL;
    memcpy(out, code, bytes);
    for (int pass = 0; pass < 2; pass++)
        for (i = 5; i < n; i += out[i] >> 16) {
            uint32_t op = out[i] & 65535, size = out[i] >> 16;
            if (!size || i + size > n) { free(out); return NULL; }
            if (!pass && op == 71 && size == 4 && out[i + 2] == 1 && out[i + 3] == SANDS_FAST_SPEC_ID) id = out[i + 1];
            if (pass && op == 50 && size == 4 && id && out[i + 2] == id) { out[i + 3] = mode; set = 1; }
        }
    if (!set) { free(out); return NULL; }
    return out;
}

/* The fast programs read d0, fog and t0. A copy of a translated vertex
 * program that no longer writes the other outputs, nor the fog when the mode
 * has none: the driver then drops their computation and the memory each
 * vertex takes. NULL when the module writes them in an unexpected way. */
static inline uint32_t *sands_lean_vertex(const uint32_t *code, size_t bytes, int fog, size_t *result)
{
    enum { IDS = 32 };
    uint32_t located[IDS], dead[IDS], nl = 0, nd = 0;
    size_t n = bytes / 4, i, o = 5;
    uint32_t *out;
#define SANDS_IS_DEAD(x) ({ uint32_t x_ = (x), k_ = 0; while (k_ < nd && dead[k_] != x_) k_++; k_ < nd; })
    *result = 0;
    if (n < 5 || code[0] != 0x07230203u) return NULL;
    for (i = 5; i < n; i += code[i] >> 16) {
        uint32_t op = code[i] & 65535, size = code[i] >> 16;
        if (!size || i + size > n) return NULL;
        if (op == 71 && size == 4 && code[i + 2] == 30) { /* OpDecorate Location */
            uint32_t at = code[i + 3];
            if (at == 0 || at == 3 || (at == 2 && fog)) continue;
            if (nl == IDS) return NULL;
            located[nl++] = code[i + 1];
        } else if (op == 59 && code[i + 3] == 3) { /* OpVariable Output */
            for (uint32_t k = 0; k < nl; k++)
                if (located[k] == code[i + 2]) dead[nd++] = code[i + 2];
        }
    }
    if (!nd || !(out = (uint32_t *)malloc(bytes))) return NULL;
    memcpy(out, code, 20);
    for (i = 5; i < n; i += code[i] >> 16) {
        uint32_t op = code[i] & 65535, size = code[i] >> 16;
        if ((op == 5 || op == 71 || op == 62) && SANDS_IS_DEAD(code[i + 1])) continue; /* name, decoration, store */
        if (op == 59 && SANDS_IS_DEAD(code[i + 2])) continue;
        if (((op == 61 || op == 65 || op == 66) && SANDS_IS_DEAD(code[i + 3])) ||
            (op == 63 && (SANDS_IS_DEAD(code[i + 1]) || SANDS_IS_DEAD(code[i + 2])))) { free(out); return NULL; }
        if (op == 15) { /* OpEntryPoint model id "name" interface... */
            size_t head = o, k = 3;
            while (k < size && (code[i + k] >> 24)) k++;
            k++;
            if (k > size) { free(out); return NULL; }
            memcpy(out + o, code + i, k * 4); o += k;
            for (; k < size; k++) if (!SANDS_IS_DEAD(code[i + k])) out[o++] = code[i + k];
            out[head] = (uint32_t)(o - head) << 16 | 15;
            continue;
        }
        memcpy(out + o, code + i, size * 4); o += size;
    }
#undef SANDS_IS_DEAD
    *result = o * 4;
    return out;
}
#endif
