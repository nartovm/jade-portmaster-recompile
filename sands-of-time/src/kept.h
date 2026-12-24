/* What the title makes once and then uses again and again: vertex programs and
 * settings of the fixed colour stages.
 *
 * Both used to travel whole. A room of the bridge changes its vertex program
 * a hundred times a frame: a kilobyte was read out of the title's object,
 * written into a record, read by the executor, compared with the last one,
 * copied, taken apart instruction by instruction and looked up. Kept here once,
 * by content, a program is a number, and what the executor worked out about it
 * stays with it.
 *
 * The title's thread adds; the executor learns a number from the ring, after
 * it was added. Nothing is ever removed or changed, so neither needs a lock.
 * The fields under "the executor's" are its alone. */
#ifndef SANDS_KEPT_H
#define SANDS_KEPT_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    SANDS_KEPT_PROGRAMS = 2048, SANDS_KEPT_COLOURS = 1024,
    SANDS_PROGRAM_WORDS = 136 * 4,          /* the chip's program memory */
    SANDS_COLOUR_WORDS = 33                 /* colour in, alpha in, colour out, alpha out: eight each; control */
};
#define SANDS_KEPT_NONE 0xFFFFFFFFu
#define SANDS_KEPT_START 0x80000000u        /* in the parameter of DIRECT_START: a program, from its beginning */
#define SANDS_KEPT_TOKEN 0x40000000u        /* in a token: not a record but a number, or a record of another form */

typedef struct SandsProgram {
    uint32_t id, words;                     /* whole instructions; the last one ends the program */
    uint64_t hash;
    /* the executor's, for programs that may not and may write constants */
    struct {
        uint32_t (*packed)[4], count, ninputs;
        uint8_t inputs[16], known;
    } gpu[2];
    void *translated;
    uint32_t program[];
} SandsProgram;

typedef struct {
    SandsProgram *program[SANDS_KEPT_PROGRAMS];
    uint32_t programs;
    uint32_t colour[SANDS_KEPT_COLOURS][SANDS_COLOUR_WORDS];
    uint32_t colours;
} SandsKept;
extern SandsKept g_sands_kept;

static inline uint64_t sands_kept_hash(const uint32_t *w, uint32_t n)
{
    uint64_t h = 14695981039346656037ull ^ n;
    for (uint32_t i = 0; i < n; i++) h = (h ^ w[i]) * 1099511628211ull;
    return h ^ h >> 29;
}

/* The title's thread. The number of a program, or NONE when it is not one the
 * executor can take by number: it has to end with its last instruction. */
static inline uint32_t sands_keep_program(SandsKept *k, const uint32_t *w, uint32_t n)
{
    uint64_t h;
    uint32_t i;
    SandsProgram *p;
    if (!n || n > SANDS_PROGRAM_WORDS || n & 3 || !(w[n - 1] & 1)) return SANDS_KEPT_NONE;
    for (i = 3; i + 1 < n; i += 4) if (w[i] & 1) return SANDS_KEPT_NONE;
    h = sands_kept_hash(w, n);
    for (i = 0; i < k->programs; i++)
        if (k->program[i]->hash == h && k->program[i]->words == n && !memcmp(k->program[i]->program, w, n * 4)) return i;
    if (i == SANDS_KEPT_PROGRAMS || !(p = (SandsProgram *)calloc(1, sizeof *p + n * 4))) return SANDS_KEPT_NONE;
    p->id = i; p->words = n; p->hash = h;
    memcpy(p->program, w, n * 4);
    k->program[i] = p;
    __atomic_store_n(&k->programs, i + 1, __ATOMIC_RELEASE);
    return i;
}
static inline uint32_t sands_keep_colour(SandsKept *k, const uint32_t w[SANDS_COLOUR_WORDS])
{
    uint32_t i;
    for (i = 0; i < k->colours; i++) if (!memcmp(k->colour[i], w, sizeof k->colour[i])) return i;
    if (i == SANDS_KEPT_COLOURS) return SANDS_KEPT_NONE;
    memcpy(k->colour[i], w, sizeof k->colour[i]);
    __atomic_store_n(&k->colours, i + 1, __ATOMIC_RELEASE);
    return i;
}

/* The title's thread: which program an object of the title holds. An object
 * is forgotten when the title deletes it, so another may take its place. */
enum { SANDS_KEPT_OBJECTS = 4096 };
typedef struct { struct { uint32_t object, id; } at[SANDS_KEPT_OBJECTS]; uint32_t used; } SandsObjects;

static inline uint32_t sands_object_slot(uint32_t object) { return object * 2654435761u >> 20; }
/* NULL: not known. Holes left by forgotten objects are marked with 1. */
static inline uint32_t *sands_object_find(SandsObjects *o, uint32_t object)
{
    for (uint32_t i = sands_object_slot(object), n = 0; n < SANDS_KEPT_OBJECTS; n++, i = (i + 1) % SANDS_KEPT_OBJECTS) {
        if (o->at[i].object == object) return &o->at[i].id;
        if (!o->at[i].object) return NULL;
    }
    return NULL;
}
static inline void sands_object_add(SandsObjects *o, uint32_t object, uint32_t id)
{
    if (o->used > SANDS_KEPT_OBJECTS / 2) memset(o, 0, sizeof *o);
    for (uint32_t i = sands_object_slot(object);; i = (i + 1) % SANDS_KEPT_OBJECTS)
        if (o->at[i].object <= 1) {
            o->used += !o->at[i].object;
            o->at[i].object = object; o->at[i].id = id;
            return;
        }
}
static inline void sands_object_forget(SandsObjects *o, uint32_t object)
{
    uint32_t *id = sands_object_find(o, object);
    if (id) id[-1] = 1;
}
#endif
