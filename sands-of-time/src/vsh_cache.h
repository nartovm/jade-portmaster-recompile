/* Results of the title's own vertex shader assembler (XGAssembleShader, XBE
 * 0x003CDD97), kept on disk.
 *
 * The game builds vertex shaders as text and assembles those shaders.bin does
 * not have when their material is first drawn: 30-90 ms each on the A35, in
 * the game thread, so the first steps after a load stalled for 140-200 ms.
 * The assembler depends on nothing but the text (the hook only takes calls
 * with no flags, constants, listing or include handler), so the whole text is
 * the key and it is compared in full. No game data is embedded here.
 *
 * File: an 8-byte magic, then records of {text bytes, code bytes, checksum},
 * text, code. Records are appended with one write each; reading stops at the
 * first damaged one, and the next addition then rewrites the file. */
#ifndef SANDS_VSH_CACHE_H
#define SANDS_VSH_CACHE_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SANDS_ASM_LIMIT = 4096, SANDS_ASM_TEXT = 65536, SANDS_ASM_CODE = 4 + 136 * 16 };
#define SANDS_ASM_MAGIC "SVASM001"

typedef struct { uint32_t text_size, code_size, checksum; } SandsAsmHeader;
typedef struct { SandsAsmHeader h; uint8_t *data; } SandsAsmEntry;   /* text, then code */
typedef struct {
    const char *path;
    SandsAsmEntry entry[SANDS_ASM_LIMIT];
    uint32_t count, hits, added;
    int loaded, damaged;
} SandsAsmCache;

static uint32_t sands_asm_sum(const uint8_t *p, size_t n, uint32_t h)
{
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

/* A program as D3D8 takes it: 0x2078 and the instruction count, then 16
 * bytes an instruction. */
static int sands_asm_valid(uint32_t text_size, uint32_t code_size, const uint8_t *code)
{
    uint32_t token;
    if (!text_size || text_size > SANDS_ASM_TEXT || code_size < 20 || code_size > SANDS_ASM_CODE) return 0;
    if (!code) return 1;
    memcpy(&token, code, 4);
    return (token & 0xFFFFu) == 0x2078u && code_size == 4u + (token >> 16) * 16u;
}

static inline const uint8_t *sands_asm_find(SandsAsmCache *c, const void *text, uint32_t size, uint32_t *code_size)
{
    for (uint32_t i = 0; i < c->count; i++) {
        const SandsAsmEntry *e = &c->entry[i];
        if (e->h.text_size == size && !memcmp(e->data, text, size)) {
            *code_size = e->h.code_size;
            c->hits++;
            return e->data + size;
        }
    }
    return NULL;
}

static int sands_asm_write(FILE *f, const SandsAsmEntry *e)
{
    return fwrite(&e->h, sizeof e->h, 1, f) == 1 &&
           fwrite(e->data, 1, (size_t)e->h.text_size + e->h.code_size, f) == (size_t)e->h.text_size + e->h.code_size;
}

static void sands_asm_load(SandsAsmCache *c, const char *path)
{
    char magic[8];
    SandsAsmHeader h;
    FILE *f;
    c->path = path;
    c->loaded = 1;
    if (!(f = fopen(path, "rb"))) { c->damaged = 1; return; }
    c->damaged = fread(magic, 1, 8, f) != 8 || memcmp(magic, SANDS_ASM_MAGIC, 8);
    while (!c->damaged && c->count < SANDS_ASM_LIMIT) {
        size_t got = fread(&h, 1, sizeof h, f), size;
        SandsAsmEntry *e = &c->entry[c->count];
        if (!got) break;
        c->damaged = 1;
        if (got != sizeof h || !sands_asm_valid(h.text_size, h.code_size, NULL)) break;
        size = (size_t)h.text_size + h.code_size;
        if (!(e->data = malloc(size))) break;
        if (fread(e->data, 1, size, f) != size || sands_asm_sum(e->data, size, 2166136261u) != h.checksum ||
                !sands_asm_valid(h.text_size, h.code_size, e->data + h.text_size)) {
            free(e->data);
            break;
        }
        e->h = h;
        c->count++;
        c->damaged = 0;
    }
    fclose(f);
}

/* 1 when the program was new and kept. */
static inline int sands_asm_add(SandsAsmCache *c, const void *text, uint32_t text_size, const void *code, uint32_t code_size)
{
    SandsAsmEntry *e = &c->entry[c->count];
    size_t size = (size_t)text_size + code_size;
    FILE *f;
    int ok;
    if (c->count >= SANDS_ASM_LIMIT || !sands_asm_valid(text_size, code_size, code) || !(e->data = malloc(size)))
        return 0;
    memcpy(e->data, text, text_size);
    memcpy(e->data + text_size, code, code_size);
    e->h = (SandsAsmHeader){ text_size, code_size, sands_asm_sum(e->data, size, 2166136261u) };
    c->count++;
    c->added++;
    if (!c->path || !(f = fopen(c->path, c->damaged ? "wb" : "ab"))) return 1;
    if (c->damaged) {
        ok = fwrite(SANDS_ASM_MAGIC, 1, 8, f) == 8;
        for (uint32_t i = 0; ok && i < c->count; i++) ok = sands_asm_write(f, &c->entry[i]);
    } else
        ok = sands_asm_write(f, e);
    c->damaged = (fclose(f) != 0) | !ok;
    return 1;
}

/* The programs of every set of lights, assembled once by the title's own
 * assembler (SANDS_VSH_ENUM) and built in: vsh_table.py writes
 *   "SVTABLE1", programs, instructions, words,
 *   programs of {hash of the text, bytes of text, first word, words}, by hash,
 *   the distinct instructions, 16 bytes each,
 *   for each program the 16-bit numbers of its instructions. */
typedef struct { uint32_t lo, hi, text_size, first, count; } SandsAsmProgram;
typedef struct {
    const SandsAsmProgram *program;
    const uint8_t *instruction;
    const uint16_t *word;
    uint32_t programs, instructions, words, hits;
} SandsAsmTable;

static inline uint64_t sands_asm_hash(const void *text, size_t n)
{
    const uint8_t *p = text;
    uint64_t h = 14695981039346656037ull;
    while (n--) h = (h ^ *p++) * 1099511628211ull;
    return h;
}

/* `data` has to be aligned to four bytes and stays in use. */
static inline int sands_asm_table(SandsAsmTable *t, const void *data, size_t size)
{
    uint32_t n[3];
    const uint8_t *p = data;
    memset(t, 0, sizeof *t);
    if (size < 20 || memcmp(p, "SVTABLE1", 8)) return 0;
    memcpy(n, p + 8, sizeof n);
    if (n[0] > 65536 || n[1] > 65536 || n[2] > 1u << 24 ||
        size != 20 + (size_t)n[0] * sizeof(SandsAsmProgram) + (size_t)n[1] * 16 + (size_t)n[2] * 2) return 0;
    t->program = (const SandsAsmProgram *)(p + 20);
    t->instruction = p + 20 + n[0] * sizeof(SandsAsmProgram);
    t->word = (const uint16_t *)(t->instruction + (size_t)n[1] * 16);
    t->programs = n[0]; t->instructions = n[1]; t->words = n[2];
    return 1;
}

static inline uint32_t sands_asm_table_code(const SandsAsmTable *t, const SandsAsmProgram *e, uint8_t *code)
{
    if (!e->count || e->count > 136 || e->first > t->words || e->count > t->words - e->first) return 0;
    for (uint32_t i = 0; i < e->count; i++) {
        if (t->word[e->first + i] >= t->instructions) return 0;
        memcpy(code + 4 + i * 16, t->instruction + (size_t)t->word[e->first + i] * 16, 16);
    }
    uint32_t token = e->count << 16 | 0x2078u;
    memcpy(code, &token, 4);
    return 4 + e->count * 16;
}

/* The program of `text` into `code` (SANDS_ASM_CODE bytes), its size or 0. */
static inline uint32_t sands_asm_table_find(SandsAsmTable *t, const void *text, uint32_t size, uint8_t *code)
{
    uint64_t want = t->programs ? sands_asm_hash(text, size) : 0;
    uint32_t a = 0, b = t->programs;
    while (a < b) {
        uint32_t m = (a + b) / 2;
        const SandsAsmProgram *e = &t->program[m];
        uint64_t h = (uint64_t)e->hi << 32 | e->lo;
        if (h < want) { a = m + 1; continue; }
        if (h > want) { b = m; continue; }
        if (e->text_size != size) return 0;
        uint32_t bytes = sands_asm_table_code(t, e, code);
        if (bytes) t->hits++;
        return bytes;
    }
    return 0;
}
#endif
