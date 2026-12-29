#ifndef SANDS_STALL_H
#define SANDS_STALL_H

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum { STALL_SAMPLES = 40, STALL_FRAMES = 60, STALL_TOP = 8, STALL_NAME = 80 };
#define STALL_NS 100000000ull

typedef struct { uintptr_t pc, lr, saved; } StallPlace;
typedef struct { char state; uint64_t user, system; } StallStat;

static inline int stall_due(uint64_t start, uint64_t now, unsigned sent, unsigned frames)
{
    /* One request per wake at most. Keep the 10 ms rhythm even when
     * the 8 ms event loop wakes just before a tick. */
    return start && sent < STALL_SAMPLES && frames < STALL_FRAMES &&
           now > start + STALL_NS + sent * 10000000ull;
}

/* The name in field 2 can contain spaces and closing parentheses. CPU
 * times (fields 14 and 15) are ticks. A short wait can cost zero ticks. */
static inline StallStat stall_stat(const char *text)
{
    StallStat s;
    const char *p = strrchr(text, ')');
    if (p && sscanf(p + 1, " %c %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %" SCNu64 " %" SCNu64,
                    &s.state, &s.user, &s.system) == 3) return s;
    return (StallStat){0};
}

typedef struct { StallPlace place; unsigned hits; } StallHit;

/* Count before cutting to eight. A hot caller may first appear late. */
static inline unsigned stall_top(StallHit *hits, const StallPlace *samples, unsigned n)
{
    unsigned used = 0;
    for (unsigned i = 0; i < n && i < STALL_SAMPLES; i++) {
        StallPlace p = samples[i];
        unsigned j = 0;
        for (; j < used; j++) {
            StallPlace q = hits[j].place;
            if (p.pc == q.pc && p.lr == q.lr && p.saved == q.saved) break;
        }
        if (j == used) hits[used++] = (StallHit){p, 0};
        hits[j].hits++;
    }
    for (unsigned i = 1; i < used; i++) {
        StallHit h = hits[i];
        unsigned j = i;
        while (j && hits[j - 1].hits < h.hits) {
            hits[j] = hits[j - 1];
            j--;
        }
        hits[j] = h;
    }
    return used < STALL_TOP ? used : STALL_TOP;
}

typedef void (*StallName)(char *out, uintptr_t address);

static inline const char *stall_state(char state)
{
    switch (state) {
    case 'R': return "running/runnable";
    case 'S': case 'D': return "waiting";
    default: return "other";
    }
}

static inline void stall_line(char *out, size_t size, uint32_t frame, double ms,
                              const StallPlace *samples, unsigned n, StallStat first, StallStat last,
                              StallName name)
{
    StallHit hits[STALL_SAMPLES];
    unsigned count = stall_top(hits, samples, n);
    int at = snprintf(out, size, "[STALL] f=%u ms=%.1f samples=%u:", frame, ms, n);
    for (unsigned i = 0; i < count && (size_t)at < size; i++) {
        StallPlace p = hits[i].place;
        char pc[STALL_NAME], lr[STALL_NAME], saved[STALL_NAME] = "";
        name(pc, p.pc);
        name(lr, p.lr);
        if (p.saved && p.saved != p.lr) name(saved, p.saved);
        at += snprintf(out + at, size - at, " %s x%u (lr=%s%s%s)", pc, hits[i].hits,
                       lr, *saved ? " fp=" : "", saved);
    }
    if ((size_t)at >= size) return;
    if (!first.state || !last.state)
        snprintf(out + at, size - at, " state=? utime=? stime=?");
    else
        snprintf(out + at, size - at, " state=%c->%c (%s->%s) utime=%" PRIu64 "->%" PRIu64
                 " stime=%" PRIu64 "->%" PRIu64, first.state, last.state, stall_state(first.state),
                 stall_state(last.state), first.user, last.user, first.system, last.system);
}
#endif
