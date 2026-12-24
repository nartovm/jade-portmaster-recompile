/* The small records in which the title hands state, constants and short vertex
 * lists to the executor, one after another in a ring.
 *
 * There are 2,000 to 4,000 a frame. Each used to take a slot of a pool
 * (slots.h): a read from memory to learn the next free slot, a compare-and-
 * swap, and two to four cold lines on either side. In a ring both threads go
 * through memory in order, which the core's prefetcher follows. Measured on
 * the R36S with the two other cores busy, 3,800 records a frame: 0.91 ms to
 * write and 1.04 ms to read in slots, 0.60 and 0.57 ms in the ring.
 *
 * No record is freed by itself. The title marks how far it got when it issues
 * a flip; once the executor has gone past that flip's token it has read all
 * that was written before the mark. One thread writes, the one that flips; a
 * record that finds no room takes a slot, as do another thread's. */
#ifndef SANDS_RECORDS_H
#define SANDS_RECORDS_H
#include <stddef.h>
#include <stdint.h>

enum {
    SANDS_RECORDS_BYTES = 4 << 20,
    SANDS_RECORDS_LONGEST = 16384,  /* words; what is longer has its own memory */
    SANDS_RECORDS_MARKS = 16
};
#define SANDS_RECORDS_TOKEN 0x80000000u /* set in a token that names a record of the ring */

typedef struct { uint32_t prim, words, data[]; } SandsRecord;

typedef struct {
    uint8_t *base;                  /* SANDS_RECORDS_BYTES, on a line; NULL: off */
    uint32_t head, tail;            /* bytes written and read since the start */
    struct { uint32_t flip, head; } mark[SANDS_RECORDS_MARKS];
    uint32_t first, last;           /* marks not yet passed: first..last-1 */
    uint32_t full;                  /* records that found no room */
} SandsRecords;

/* The writer: everything before the marks of flips up to `done` may go. */
static inline void sands_records_pass(SandsRecords *r, uint32_t done)
{
    while (r->first != r->last && (int32_t)(done - r->mark[r->first % SANDS_RECORDS_MARKS].flip) >= 0)
        r->tail = r->mark[r->first++ % SANDS_RECORDS_MARKS].head;
}

/* The writer, before the token of flip number `flip` is written. When the
 * table is full the mark is left out: a later one covers its records. */
static inline void sands_records_mark(SandsRecords *r, uint32_t flip, uint32_t done)
{
    sands_records_pass(r, done);
    if (r->last - r->first == SANDS_RECORDS_MARKS) return;
    r->mark[r->last % SANDS_RECORDS_MARKS].flip = flip;
    r->mark[r->last++ % SANDS_RECORDS_MARKS].head = r->head;
}

/* The writer: room for `words` words, NULL if there is none. `done` is the
 * executor's count of flips, looked at only when the ring seems full. */
static inline uint32_t *sands_records_take(SandsRecords *r, uint32_t prim, uint32_t words,
                                           const volatile void *done, uint32_t *token)
{
    uint32_t bytes = (uint32_t)(sizeof(SandsRecord) + words * 4 + 7) & ~7u, at = r->head & (SANDS_RECORDS_BYTES - 1);
    uint32_t skip = at + bytes > SANDS_RECORDS_BYTES ? SANDS_RECORDS_BYTES - at : 0;
    SandsRecord *to;
    if (words > SANDS_RECORDS_LONGEST) return NULL;
    if (r->head + skip + bytes - r->tail > SANDS_RECORDS_BYTES) {
        sands_records_pass(r, __atomic_load_n((const volatile uint32_t *)done, __ATOMIC_ACQUIRE));
        if (r->head + skip + bytes - r->tail > SANDS_RECORDS_BYTES) { r->full++; return NULL; }
    }
    if (skip) at = 0;
    r->head += skip + bytes;
    to = (SandsRecord *)(r->base + at);
    __builtin_prefetch(r->base + ((at + 256) & (SANDS_RECORDS_BYTES - 1)), 1);
    to->prim = prim;
    to->words = words;
    *token = SANDS_RECORDS_TOKEN | at >> 3;
    return to->data;
}

/* Either thread, while the record has not been passed. */
static inline SandsRecord *sands_records_at(const SandsRecords *r, uint32_t token)
{
    return (SandsRecord *)(r->base + ((size_t)(token & ~SANDS_RECORDS_TOKEN) << 3 & (SANDS_RECORDS_BYTES - 1)));
}
#endif
