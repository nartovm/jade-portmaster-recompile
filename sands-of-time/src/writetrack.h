/* Which pages of a window of guest memory were written since a moment.
 *
 * Every draw used to read all of its vertices again to learn that they had
 * not changed: 6-9 MB a frame through a 256 KB L2 that four cores share.
 * Instead the pages under vertices that stopped changing are made read-only.
 * The first store to one faults, the handler opens the page again and notes
 * the time. A draw whose pages are all closed, with no store later than its
 * own check, has the same vertices, exactly.
 *
 * A fault costs about 30 us on the A35, so a page that keeps being written is
 * left alone for longer and longer. The kernel does not raise the signal for
 * its own stores (read() fails with EFAULT): sands_track_io_begin/end opens
 * the pages around a system call and nothing is closed meanwhile.
 *
 * One thread arms and checks a window (the executor the contiguous one, the
 * title its heap). Any thread may write. */
#ifndef SANDS_WRITETRACK_H
#define SANDS_WRITETRACK_H
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>

enum {
    SANDS_TRACK_SHIFT = 12, SANDS_TRACK_PAGE = 1 << SANDS_TRACK_SHIFT,
    SANDS_TRACK_BYTES = 64 << 20, SANDS_TRACK_PAGES = SANDS_TRACK_BYTES >> SANDS_TRACK_SHIFT,
    SANDS_TRACK_BLOCK = 16,         /* pages opened by one fault */
    SANDS_TRACK_CALM = 16,          /* equal checks before a draw's pages are closed */
    SANDS_TRACK_REST = 64           /* frames before a written page is closed again */
};

typedef struct {
    uint8_t *view[2];               /* the window and its alias; NULL: off */
    uint32_t base;                  /* guest address of the window */
    uint32_t clock;                 /* one step for each noticed write */
    uint32_t frame;                 /* set by the arming thread */
    uint32_t io;                    /* system calls writing into the window */
    pthread_mutex_t lock;           /* whoever changes a page: arming, io, the handler */
    uint8_t closed[SANDS_TRACK_PAGES], heat[SANDS_TRACK_PAGES];
    uint32_t wrote[SANDS_TRACK_PAGES], ready[SANDS_TRACK_PAGES];
    uint32_t tick, since[SANDS_TRACK_PAGES]; /* sands_track_equal: its calls; when a page closed */
    uint32_t faults, arms, opened, clean, read; /* counters */
} SandsTrack;

extern SandsTrack g_sands_track;      /* the contiguous window; xbox_memory_layout.c */
/* The first 64 MB of the title's own heap (guest_vmem.c), without an alias.
 * Index lists and recorded pushbuffers; the title's thread arms and checks. */
extern SandsTrack g_sands_heap_track;

#define SANDS_TRACK_LOAD(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define SANDS_TRACK_STORE(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)

/* Both views are mapped read-write and start on a page. b: NULL without an alias. */
static inline int sands_track_init(SandsTrack *t, void *a, void *b, uint32_t base)
{
    if (((uintptr_t)a | (uintptr_t)b) & (SANDS_TRACK_PAGE - 1)) return 0;
    memset(t, 0, sizeof *t);
    pthread_mutex_init(&t->lock, NULL);
    t->view[1] = (uint8_t *)b;
    t->base = base;
    SANDS_TRACK_STORE(&t->view[0], (uint8_t *)a);
    return a != NULL;
}

/* Under the lock. Note first, then open: once the page is open any other
 * thread may store to it without a fault and hand the draw over, and the check
 * of that draw must find the note. */
static inline void sands_track_open(SandsTrack *t, uint32_t first, uint32_t count)
{
    uint32_t i, now = __atomic_add_fetch(&t->clock, 1, __ATOMIC_ACQ_REL);
    for (i = first; i < first + count; i++) {
        SANDS_TRACK_STORE(&t->closed[i], 0);
        SANDS_TRACK_STORE(&t->wrote[i], now);
    }
    /* A check that read the first step before the notes must look again. */
    __atomic_add_fetch(&t->clock, 1, __ATOMIC_ACQ_REL);
    for (i = 0; i < 2; i++)
        if (t->view[i])
            mprotect(t->view[i] + ((size_t)first << SANDS_TRACK_SHIFT),
                     (size_t)count << SANDS_TRACK_SHIFT, PROT_READ | PROT_WRITE);
}

/* From the SIGSEGV handler. 1: the store can be repeated. The mutex is safe
 * here: the signal comes from a store into the window, and nothing stores
 * there while it holds the lock. */
static inline int sands_track_fault(SandsTrack *t, uintptr_t at)
{
    uint8_t *a = SANDS_TRACK_LOAD(&t->view[0]);
    uint32_t page, block, first, last, now, i;
    size_t off;
    if (!a) return 0;
    off = at - (uintptr_t)a;
    if (off >= SANDS_TRACK_BYTES) {
        off = at - (uintptr_t)t->view[1];
        if (!t->view[1] || off >= SANDS_TRACK_BYTES) return 0;
    }
    page = (uint32_t)(off >> SANDS_TRACK_SHIFT);
    block = page & ~(uint32_t)(SANDS_TRACK_BLOCK - 1);
    pthread_mutex_lock(&t->lock);
    if (!SANDS_TRACK_LOAD(&t->closed[page])) { /* another thread has just opened it */
        pthread_mutex_unlock(&t->lock);
        return 1;
    }
    now = SANDS_TRACK_LOAD(&t->frame);
    if ((int32_t)(now - t->ready[page]) > 8192) t->heat[page] = 0;
    if (t->heat[page] < 7) t->heat[page]++;
    t->ready[page] = now + ((uint32_t)SANDS_TRACK_REST << t->heat[page]);
    for (i = block; i < block + SANDS_TRACK_BLOCK; i++)
        if (i != page && (int32_t)(t->ready[i] - (now + 2)) < 0) t->ready[i] = now + 2;
    __atomic_add_fetch(&t->faults, 1, __ATOMIC_RELAXED);
    /* From the first closed page of the block to the last: around them the
     * heap may have pages that the title has not committed. */
    for (first = block; !t->closed[first]; first++) ;
    for (last = block + SANDS_TRACK_BLOCK - 1; !t->closed[last]; last--) ;
    sands_track_open(t, first, last - first + 1);
    pthread_mutex_unlock(&t->lock);
    return 1;
}

/* Around a system call that stores into [p, p+n). */
static inline void sands_track_io_begin(SandsTrack *t, const void *p, size_t n)
{
    int v;
    if (!SANDS_TRACK_LOAD(&t->view[0])) return;
    pthread_mutex_lock(&t->lock);
    t->io++;
    for (v = 0; v < 2; v++) {
        uintptr_t lo = (uintptr_t)p, hi = lo + n, a = (uintptr_t)t->view[v];
        uint32_t first, last, i;
        if (!a || !n || hi <= a || lo >= a + SANDS_TRACK_BYTES) continue;
        if (lo < a) lo = a;
        if (hi > a + SANDS_TRACK_BYTES) hi = a + SANDS_TRACK_BYTES;
        first = (uint32_t)((lo - a) >> SANDS_TRACK_SHIFT);
        last = (uint32_t)((hi - 1 - a) >> SANDS_TRACK_SHIFT);
        for (i = first; i <= last && !SANDS_TRACK_LOAD(&t->closed[i]); i++) ;
        if (i <= last) { t->opened += last - i + 1; sands_track_open(t, i, last - i + 1); }
    }
    pthread_mutex_unlock(&t->lock);
}

static inline void sands_track_io_end(SandsTrack *t)
{
    if (!SANDS_TRACK_LOAD(&t->view[0])) return;
    pthread_mutex_lock(&t->lock);
    if (t->io) t->io--;
    pthread_mutex_unlock(&t->lock);
}

/* Ranges are {guest address, bytes}. 1: every page under them is
 * closed. Take the clock before this call and read the bytes after it. */
static inline int sands_track_arm(SandsTrack *t, const uint32_t (*range)[2], uint32_t count)
{
    uint32_t i, p, ok = 1;
    if (!t->view[0]) return 0;
    for (i = 0; i < count; i++) {
        uint32_t at = range[i][0] - t->base;
        if (!range[i][1] || at >= SANDS_TRACK_BYTES || range[i][1] > SANDS_TRACK_BYTES - at) return 0;
        for (p = at >> SANDS_TRACK_SHIFT; p <= (at + range[i][1] - 1) >> SANDS_TRACK_SHIFT; p++)
            if (!SANDS_TRACK_LOAD(&t->closed[p]) && (int32_t)(t->frame - t->ready[p]) < 0) return 0;
    }
    pthread_mutex_lock(&t->lock);
    if (t->io) ok = 0;
    for (i = 0; ok && i < count; i++) {
        uint32_t at = range[i][0] - t->base, last = (at + range[i][1] - 1) >> SANDS_TRACK_SHIFT;
        for (p = at >> SANDS_TRACK_SHIFT; p <= last;) {
            uint32_t end, v;
            if (SANDS_TRACK_LOAD(&t->closed[p])) { p++; continue; }
            for (end = p; end <= last && !SANDS_TRACK_LOAD(&t->closed[end]); end++) SANDS_TRACK_STORE(&t->closed[end], 1);
            for (v = 0; v < 2; v++)
                if (t->view[v] && mprotect(t->view[v] + ((size_t)p << SANDS_TRACK_SHIFT),
                                           (size_t)(end - p) << SANDS_TRACK_SHIFT, PROT_READ)) {
                    sands_track_open(t, p, end - p); /* out of mappings: as before */
                    ok = 0;
                    break;
                }
            t->arms++;
            if (!ok) break;
            p = end;
        }
    }
    pthread_mutex_unlock(&t->lock);
    return (int)ok;
}

/* 1: nothing under the ranges was written since *stamp, which moves up. */
static inline int sands_track_clean(SandsTrack *t, const uint32_t (*range)[2], uint32_t count, uint32_t *stamp)
{
    uint32_t now = SANDS_TRACK_LOAD(&t->clock), i, p;
    if (now == *stamp) return 1;
    for (i = 0; i < count; i++) {
        uint32_t at = range[i][0] - t->base, last = (at + range[i][1] - 1) >> SANDS_TRACK_SHIFT;
        for (p = at >> SANDS_TRACK_SHIFT; p <= last; p++)
            if (!SANDS_TRACK_LOAD(&t->closed[p]) || (int32_t)(SANDS_TRACK_LOAD(&t->wrote[p]) - *stamp) > 0) return 0;
    }
    /* A page in the middle of being opened has taken an odd step. */
    if (!(now & 1)) *stamp = now;
    return 1;
}

/* What a stored draw remembers between its checks. */
typedef struct { uint32_t stamp; uint8_t closed, calm; } SandsTracked;

/* 1: the bytes under the ranges are those of the last check. Otherwise read
 * them now and tell sands_track_read whether they still are. */
static inline int sands_track_same(SandsTrack *t, SandsTracked *d, const uint32_t (*range)[2], uint32_t count)
{
    if (d->closed) {
        if (sands_track_clean(t, range, count, &d->stamp)) { t->clean++; return 1; }
        d->closed = d->calm = 0;
    }
    d->stamp = SANDS_TRACK_LOAD(&t->clock);
    if (d->calm == SANDS_TRACK_CALM) {
        d->closed = (uint8_t)sands_track_arm(t, range, count);
        d->calm = 0;
    }
    t->read++;
    return 0;
}

static inline void sands_track_read(SandsTracked *d, int equal)
{
    if (!equal) d->closed = d->calm = 0;
    else if (!d->closed) d->calm++;
}

/* The other way to check, page by page, for small blocks among other data:
 * half of the title's index lists share a page with something that changes
 * every frame, and only that page's part of them has to be read. `last` is the
 * tick of the block's last equal check, 0 for none. The thread that calls this
 * is the only one to close pages of the window, so a page that is closed, and
 * was when the block was last compared, has been closed all the time. */
typedef struct { uint32_t last, calm; } SandsBlock;

static inline void sands_track_shut(SandsTrack *t, uint32_t first, uint32_t count)
{
    uint32_t p;
    pthread_mutex_lock(&t->lock);
    if (!t->io) {
        for (p = first; p < first + count; p++) {
            t->since[p] = t->tick;
            SANDS_TRACK_STORE(&t->closed[p], 1);
        }
        t->arms++;
        for (p = 0; p < 2; p++)
            if (t->view[p] && mprotect(t->view[p] + ((size_t)first << SANDS_TRACK_SHIFT),
                                       (size_t)count << SANDS_TRACK_SHIFT, PROT_READ)) {
                sands_track_open(t, first, count);
                break;
            }
    }
    pthread_mutex_unlock(&t->lock);
}

/* 1: the block at the guest address is `kept`. */
static inline int sands_track_equal(SandsTrack *t, SandsBlock *b, uint32_t va, const void *kept, uint32_t bytes)
{
    uint32_t at = va - t->base, page, end, last = b->last, p;
    const uint8_t *now = t->view[0];
    if (++t->tick == 0) t->tick = 1;
    if (at >= SANDS_TRACK_BYTES || bytes > SANDS_TRACK_BYTES - at || !bytes) return 0;
    page = at >> SANDS_TRACK_SHIFT;
    end = (at + bytes - 1) >> SANDS_TRACK_SHIFT;
    if (b->calm >= SANDS_TRACK_CALM)
        for (p = page; p <= end; p++) {
            uint32_t first = p;
            while (p <= end && !SANDS_TRACK_LOAD(&t->closed[p]) && (int32_t)(t->frame - t->ready[p]) >= 0) p++;
            if (p > first) sands_track_shut(t, first, p - first);
        }
    else b->calm++;
    for (p = page; p <= end; p++) {
        uint32_t lo = p << SANDS_TRACK_SHIFT, hi = lo + SANDS_TRACK_PAGE;
        if (lo < at) lo = at;
        if (hi > at + bytes) hi = at + bytes;
        if (last && SANDS_TRACK_LOAD(&t->closed[p]) && (int32_t)(t->since[p] - last) <= 0) {
            t->clean += hi - lo;
            continue;
        }
        t->read += hi - lo;
        if (memcmp(now + lo, (const uint8_t *)kept + (lo - at), hi - lo)) {
            b->last = b->calm = 0;
            return 0;
        }
    }
    b->last = t->tick;
    return 1;
}

/* The same without a copy: 1, nothing was stored there since the last call
 * for this block. Otherwise the caller works out anew what it takes from the
 * bytes, after this call: what is stored from now on is noticed. */
static inline int sands_track_still(SandsTrack *t, SandsBlock *b, uint32_t va, uint32_t bytes)
{
    const uint32_t at = va - t->base, last = b->last;
    uint32_t page, end, p;
    if (++t->tick == 0) t->tick = 1;
    b->last = 0;
    if (!t->view[0] || at >= SANDS_TRACK_BYTES || bytes > SANDS_TRACK_BYTES - at || !bytes) return 0;
    page = at >> SANDS_TRACK_SHIFT;
    end = (at + bytes - 1) >> SANDS_TRACK_SHIFT;
    for (p = page; last && p <= end && SANDS_TRACK_LOAD(&t->closed[p]) && (int32_t)(t->since[p] - last) <= 0; p++) ;
    if (last && p > end) { b->last = last; return 1; }
    if (b->calm >= SANDS_TRACK_CALM)
        for (p = page; p <= end; p++) {
            const uint32_t first = p;
            while (p <= end && !SANDS_TRACK_LOAD(&t->closed[p]) && (int32_t)(t->frame - t->ready[p]) >= 0) p++;
            if (p > first) sands_track_shut(t, first, p - first);
        }
    else b->calm++;
    b->last = t->tick;
    return 0;
}
#endif
