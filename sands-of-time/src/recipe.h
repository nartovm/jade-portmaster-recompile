/* recipe.py names a vertex program by its packed words. Keep them once for
 * all its draws, including the ones that have to wait for the assembler. */
#ifndef SANDS_RECIPE_H
#define SANDS_RECIPE_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t lo, hi, count, key;
} SandsRecipeName;
typedef struct {
    uint32_t state[SANDS_WARM_SCALARS], format, has_ps, program, pixel;
} SandsRecipeDraw;
typedef struct {
    SandsRecipeName name;
    uint32_t words[NV2A_VSH_SLOTS * 4];
    int known;
} SandsRecipeProgram;
typedef struct {
    const uint8_t *pixels, *rows;
    uint32_t programs, draws, found;
    uint8_t given[SANDS_WARM_LIMIT];
    SandsRecipeProgram program[];
} SandsRecipe;

/* The table stays in use. Check even the last draw before giving the first. */
static SandsRecipe *sands_recipe_open(const void *data, size_t size)
{
    const uint8_t *p = data;
    const size_t pixel = sizeof(((SandsWarmKey *)0)->ps);
    uint32_t n[3];
    if (!p || size < 20 || memcmp(p, "SVRECIP1", 8)) return NULL;
    memcpy(n, p + 8, sizeof n);
    if (n[0] > SANDS_WARM_LIMIT || n[1] > SANDS_WARM_LIMIT || n[2] > SANDS_WARM_LIMIT ||
        size != 20 + n[0] * sizeof(SandsRecipeName) + n[1] * pixel + n[2] * sizeof(SandsRecipeDraw)) return NULL;
    SandsRecipe *r = calloc(1, sizeof *r + n[0] * sizeof *r->program);
    if (!r) return NULL;
    r->programs = n[0];
    r->draws = n[2];
    p += 20;
    for (uint32_t i = 0; i < r->programs; i++) {
        SandsRecipeName *name = &r->program[i].name;
        memcpy(name, p, sizeof *name);
        if (!name->count || name->count > NV2A_VSH_SLOTS) goto bad;
        p += sizeof *name;
    }
    r->pixels = p;
    r->rows = p + n[1] * pixel;
    for (uint32_t i = 0; i < r->draws; i++) {
        SandsRecipeDraw d;
        memcpy(&d, r->rows + i * sizeof d, sizeof d);
        if ((d.program != UINT32_MAX && d.program >= r->programs) ||
            (d.has_ps == 1 ? d.pixel >= n[1] : d.pixel != UINT32_MAX) ||
            (d.has_ps > 1 && (d.has_ps & 255))) goto bad;
    }
    return r;
bad:
    free(r);
    return NULL;
}

static void sands_recipe_match(SandsRecipe *r, const uint32_t *words, uint32_t count)
{
    uint64_t h = 14695981039346656037ull;
    if (!words || !count || count > NV2A_VSH_SLOTS) return;
    for (uint32_t i = 0; i < count * 4; i++) h = (h ^ words[i]) * 1099511628211ull;
    for (uint32_t i = 0; i < r->programs; i++) {
        SandsRecipeProgram *p = &r->program[i];
        if (p->known || count != p->name.count || h != ((uint64_t)p->name.hi << 32 | p->name.lo)) continue;
        memcpy(p->words, words, count * 16);
        p->known = 1;
        r->found++;
    }
}

/* Only the disc can supply a missing program whose key is UINT32_MAX. */
static const SandsRecipeName *sands_recipe_missing(const SandsRecipe *r, uint32_t i)
{
    return i < r->programs && !r->program[i].known ? &r->program[i].name : NULL;
}

static unsigned sands_recipe_visit(SandsRecipe *r, void (*visit)(const SandsWarmKey *))
{
    unsigned given = 0;
    for (uint32_t i = 0; i < r->draws; i++) {
        SandsRecipeDraw d;
        if (r->given[i]) continue;
        memcpy(&d, r->rows + i * sizeof d, sizeof d);
        if (d.program != UINT32_MAX && !r->program[d.program].known) continue;
        SandsWarmKey key = {0};
        memcpy(key.state, d.state, sizeof key.state);
        key.format = d.format;
        key.has_ps = d.has_ps;
        if (d.program != UINT32_MAX) {
            const SandsRecipeProgram *p = &r->program[d.program];
            key.count = p->name.count;
            memcpy(key.vs, p->words, key.count * 16);
        }
        if (d.has_ps == 1) memcpy(key.ps, r->pixels + d.pixel * sizeof key.ps, sizeof key.ps);
        r->given[i] = 1;
        visit(&key);
        given++;
    }
    return given;
}
#endif
