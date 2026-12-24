/* The corners of a list whose vertices move, named once.
 *
 * A character's vertices are new in every frame, so its draws cannot stay on
 * the graphics chip as the level's do: each is packed again. Its list of
 * corners, though, is part of a record (nv2a_direct.inc) and never changes
 * under it, yet every draw found the distinct corners anew, by way of two
 * tables of 256 and 128 KB: more than the whole L2, for each index of each
 * character, in each pass that draws them.
 *
 * The first such draw keeps what it found with the record: its distinct
 * corners and the places of each triangle's three among them. Where they are a
 * whole range of the array, as a character's usually are, they are put in the
 * array's own order and need no table at all: the array is packed as it lies.
 *
 * SANDS_LISTS=0 looks for the corners in every draw. */
#ifndef SANDS_LISTS_H
#define SANDS_LISTS_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct SandsList {
    uint32_t unique, places;            /* distinct corners; three a triangle */
    uint16_t lo, hi;                    /* the first and the last of them */
    uint32_t whole;                     /* every one from lo to hi, in order */
    uint16_t at[];                      /* `unique` corners, then the places */
} SandsList;

static inline const uint16_t *sands_list_places(const SandsList *l) { return l->at + l->unique; }

/* Room for a draw's `unique` corners and up to three times its `n` indices. */
static inline SandsList *sands_list_begin(const uint16_t *corner, uint32_t unique, uint32_t n)
{
    SandsList *l;
    if (!unique || !(l = (SandsList *)malloc(sizeof *l + ((size_t)unique + (size_t)n * 3) * 2))) return NULL;
    memcpy(l->at, corner, (size_t)unique * 2);
    l->unique = unique;
    return l;
}

/* The triangles as they were made out of those corners. */
static inline SandsList *sands_list_end(SandsList *l, const uint16_t *place, uint32_t places)
{
    uint16_t *to = l->at + l->unique, lo = 65535, hi = 0;
    SandsList *less;
    for (uint32_t i = 0; i < l->unique; i++) {
        if (l->at[i] < lo) lo = l->at[i];
        if (l->at[i] > hi) hi = l->at[i];
    }
    l->lo = lo; l->hi = hi; l->places = places;
    l->whole = (uint32_t)(hi - lo) + 1 == l->unique;    /* they are distinct */
    if (l->whole) {
        for (uint32_t i = 0; i < places; i++) to[i] = (uint16_t)(l->at[place[i]] - lo);
        for (uint32_t i = 0; i < l->unique; i++) l->at[i] = (uint16_t)(lo + i);
    } else memcpy(to, place, (size_t)places * 2);
    less = (SandsList *)realloc(l, sizeof *l + ((size_t)l->unique + places) * 2);
    return less ? less : l;
}

#endif

/* Once more after compact.h, for the thread that draws. */
#if defined(SANDS_COMPACT_H) && !defined(SANDS_LISTS_FILL)
#define SANDS_LISTS_FILL
/* The corners as the graphics chip reads them. */
static inline void sands_list_fill(uint8_t *restrict out, const SandsList *l, uint32_t ninputs, const FetchPlan *plan, uint32_t layout)
{
    FetchPlan from[SANDS_VL_INPUTS];
    if (!l->whole) { sands_vl_bulk(out, l->at, l->unique, l->hi, ninputs, plan, layout); return; }
    for (uint32_t a = 0; a < ninputs; a++) {
        from[a] = plan[a];
        if (from[a].kind != FETCH_VALUE) from[a].offset += (size_t)l->lo * from[a].stride;
    }
    sands_vl_bulk(out, NULL, l->unique, l->unique - 1, ninputs, from, layout);
}
#endif
