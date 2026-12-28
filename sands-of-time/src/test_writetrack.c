#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "writetrack.h"

enum { BASE = 0x40000000 };
static SandsTrack t, heap;
static uint8_t *a, *b, *h;

/* The compiler knows nothing of the handler: what the window's stores change
 * in `t` must be read after them. */
#define PUT(p, v) do { *(volatile uint8_t *)&(p) = (uint8_t)(v); __asm__ volatile("" ::: "memory"); } while (0)

static void on_fault(int sig, siginfo_t *si, void *ctx)
{
    (void)ctx;
    if (!sands_track_fault(&t, (uintptr_t)si->si_addr) && !sands_track_fault(&heap, (uintptr_t)si->si_addr))
        signal(sig, SIG_DFL);
}

static void reset(void)
{
    mprotect(a, SANDS_TRACK_BYTES, PROT_READ | PROT_WRITE);
    mprotect(b, SANDS_TRACK_BYTES, PROT_READ | PROT_WRITE);
    assert(sands_track_init(&t, a, b, BASE));
}

/* A stored draw: read until calm, then free, and right after every write. */
static void test_draw(void)
{
    const uint32_t r[1][2] = {{BASE + 0x40010, 0x3000}};
    SandsTracked d = {0};
    uint8_t copy[0x3000];
    unsigned i, reads = 0;
    reset();
    memcpy(copy, a + 0x40010, sizeof copy);
    for (i = 0; i < 40; i++) {
        t.frame = i;
        if (i == 30) PUT(b[0x40010 + 77], b[0x40010 + 77] + 1);                     /* through the alias */
        if (!sands_track_same(&t, &d, r, 1)) {
            int same = !memcmp(copy, a + 0x40010, sizeof copy);
            assert(same == (i != 30));
            memcpy(copy, a + 0x40010, sizeof copy);
            sands_track_read(&d, same);
            reads++;
        }
        assert(!memcmp(copy, a + 0x40010, sizeof copy));
    }
    assert(reads == SANDS_TRACK_CALM + 1 + 10 && t.clean == 40 - reads && t.faults == 1);
}

static void test_basic(void)
{
    const uint32_t r[2][2] = {{BASE + 0x3010, 0x2000}, {BASE + 0x100000, 16}};
    uint32_t stamp;
    reset();
    stamp = t.clock;
    assert(sands_track_arm(&t, r, 2) && t.arms == 2);
    assert(sands_track_clean(&t, r, 2, &stamp));
    assert(sands_track_arm(&t, r, 2) && t.arms == 2);      /* already closed */
    PUT(a[0x9000], 1);                                         /* open page: no fault */
    assert(!t.faults && sands_track_clean(&t, r, 2, &stamp));
    PUT(a[0x4000], 7);                                         /* through the window */
    assert(t.faults == 1 && a[0x4000] == 7 && b[0x4000] == 7);
    assert(!sands_track_clean(&t, r, 2, &stamp));
    /* The other range alone is still untouched. */
    assert(sands_track_clean(&t, r + 1, 1, &stamp));
    PUT(b[0x100004], 9);                                       /* through the alias */
    assert(t.faults == 2 && a[0x100004] == 9 && !sands_track_clean(&t, r + 1, 1, &stamp));
    /* A written page rests before it is closed again. */
    assert(!sands_track_arm(&t, r, 2));
    t.frame += 2 * SANDS_TRACK_REST;
    stamp = t.clock;
    assert(sands_track_arm(&t, r, 2) && sands_track_clean(&t, r, 2, &stamp));
    PUT(a[0x4010], 1);
    t.frame += 2 * SANDS_TRACK_REST;
    assert(!sands_track_arm(&t, r, 2));                    /* and longer each time */
    /* The last byte and the end of the window; nothing beyond it. */
    { const uint32_t e[1][2] = {{BASE + SANDS_TRACK_BYTES - 1, 1}}, o[1][2] = {{BASE + SANDS_TRACK_BYTES - 1, 2}};
      assert(sands_track_arm(&t, e, 1) && !sands_track_arm(&t, o, 1)); }
}

/* Every range on a page boundary: which bytes make it dirty. */
static void test_edges(void)
{
    static const uint32_t r[1][2] = {{BASE + 0x5000, 0x1000}};
    static const struct { uint32_t at; int clean; } c[] = {{0x4FFF, 1}, {0x5000, 0}, {0x5FFF, 0}, {0x6000, 1}};
    for (unsigned i = 0; i < 4; i++) {
        uint32_t stamp;
        reset();
        stamp = t.clock;
        assert(sands_track_arm(&t, r, 1));
        PUT(a[c[i].at], a[c[i].at] ^ 1);
        assert(sands_track_clean(&t, r, 1, &stamp) == c[i].clean);
    }
}

/* read() into closed pages: EFAULT without the bracket, whole with it. */
static void test_io(void)
{
    const uint32_t r[1][2] = {{BASE + 0x20000, 0x8000}};
    int fd = open("/dev/zero", O_RDONLY);
    uint32_t stamp;
    reset();
    memset(a + 0x20000, 5, 0x8000);
    stamp = t.clock;
    assert(sands_track_arm(&t, r, 1));
    assert(read(fd, a + 0x21000, 0x3000) == -1 && errno == EFAULT);
    sands_track_io_begin(&t, a + 0x21000, 0x3000);
    assert(!sands_track_arm(&t, r, 1));                    /* not while it runs */
    assert(read(fd, a + 0x21000, 0x3000) == 0x3000 && a[0x21000] == 0 && a[0x24000] == 5);
    sands_track_io_end(&t);
    assert(!sands_track_clean(&t, r, 1, &stamp) && t.faults == 0);
    stamp = t.clock;
    assert(sands_track_arm(&t, r, 1) && sands_track_clean(&t, r, 1, &stamp));
    sands_track_io_begin(&t, b + 0x27FFF, 1);
    assert(read(fd, b + 0x27FFF, 1) == 1);
    sands_track_io_end(&t);
    assert(!sands_track_clean(&t, r, 1, &stamp));
    { uint8_t local[64]; uint32_t c = t.clock;             /* elsewhere: nothing */
      sands_track_io_begin(&t, local, sizeof local); sands_track_io_end(&t); assert(t.clock == c); }
    close(fd);
}

/* A block of the window is handed out again (track_open.py): its protection is
 * set by a call that knows nothing of the tracker. With the calls around it the
 * new contents are noticed; without them a texture of the last map stays. */
static void test_reused(void)
{
    const uint32_t r[1][2] = {{BASE + 0xB49000, 0x3000}};
    uint32_t stamp;
    int told;
    for (told = 0; told < 2; told++) {
        reset();
        stamp = SANDS_TRACK_LOAD(&t.clock);
        assert(sands_track_arm(&t, r, 1));
        assert(sands_track_clean(&t, r, 1, &stamp));
        if (told) sands_track_io_begin(&t, a + 0xB48000, 0x5000);
        assert(!mprotect(a + 0xB48000, 0x5000, PROT_READ | PROT_WRITE));
        if (told) assert(!sands_track_arm(&t, r, 1));      /* nobody closes it meanwhile */
        memset(a + 0xB48000, told + 1, 0x5000);
        if (told) sands_track_io_end(&t);
        assert(sands_track_clean(&t, r, 1, &stamp) == !told);
    }
    reset();
}

static int readable(const void *p)
{
    int fd[2], r;
    assert(!pipe(fd));
    r = write(fd[1], p, 1) == 1;
    close(fd[0]); close(fd[1]);
    return r;
}

/* The title's heap: no alias, and pages around that were never committed. */
static void test_heap(void)
{
    enum { AT = 0x74000000 };
    const uint32_t r[2][2] = {{AT + 0x3100, 0x1000}, {AT + 0x6000, 0x800}}, far[1][2] = {{AT - 4096, 16}};
    uint32_t stamp;
    int v;
    h = mmap(NULL, SANDS_TRACK_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(h != MAP_FAILED && !mprotect(h + 0x3000, 0x5000, PROT_READ | PROT_WRITE));
    assert(sands_track_init(&heap, h, NULL, AT));
    stamp = heap.clock;
    assert(sands_track_arm(&heap, r, 2) && sands_track_clean(&heap, r, 2, &stamp));
    assert(!sands_track_arm(&heap, far, 1));
    PUT(h[0x5000], 1);                                         /* between them: open */
    assert(!heap.faults);
    PUT(h[0x4000], 2);                                         /* page 4 */
    assert(heap.faults == 1 && h[0x4000] == 2 && !sands_track_clean(&heap, r, 1, &stamp));
    PUT(h[0x6000], 3);                                         /* the same block: opened too */
    assert(heap.faults == 1 && !readable(h + 0x2000) && !readable(h + 0x8000));
    /* A commit opens pages without a fault; the bracket notes it. */
    heap.frame += 4 * SANDS_TRACK_REST;
    stamp = heap.clock;
    assert(sands_track_arm(&heap, r, 2));
    sands_track_io_begin(&heap, h + 0x4000, 0x6000);
    v = mprotect(h + 0x4000, 0x6000, PROT_READ | PROT_WRITE);
    sands_track_io_end(&heap);
    assert(!v && !sands_track_clean(&heap, r, 1, &stamp) && !sands_track_clean(&heap, r + 1, 1, &stamp));
    PUT(h[0x9000], 4);
    assert(heap.faults == 1);
}

/* Small blocks, some on pages that something else keeps writing to. */
static void test_blocks(void)
{
    enum { AT = 0x74000000, BLOCKS = 300, FRAMES = 6000 };
    static struct { uint32_t at, bytes; SandsBlock b, still; uint8_t kept[9000], last[9000]; } r[BLOCKS];
    unsigned seed = 5, changed = 0, asked = 0, rested = 0, i, n;
    uint32_t at = 64;
    assert(!mprotect(h, 4 << 20, PROT_READ | PROT_WRITE) && sands_track_init(&heap, h, NULL, AT));
    for (i = 0; i < BLOCKS; i++) {
        r[i].at = at;
        r[i].bytes = 2 + (uint32_t)rand_r(&seed) % (i % 9 ? 1500 : 8998);
        at += r[i].bytes + 2 + (uint32_t)rand_r(&seed) % 700;
        for (n = 0; n < r[i].bytes; n++) h[r[i].at + n] = r[i].kept[n] = (uint8_t)rand_r(&seed);
    }
    assert(at < 4 << 20);
    for (heap.frame = 0; heap.frame < FRAMES; heap.frame++) {
        /* Between the blocks: every frame on some pages, seldom on others. */
        for (i = 0; i < BLOCKS; i += 7) h[r[i].at - 1]++;
        if (!(rand_r(&seed) % 20)) h[r[(uint32_t)rand_r(&seed) % BLOCKS].at - 1]++;
        /* In a block: seldom, and often back to what it was. */
        i = (uint32_t)rand_r(&seed) % BLOCKS;
        n = (uint32_t)rand_r(&seed) % r[i].bytes;
        if (!(rand_r(&seed) % 30)) h[r[i].at + n] ^= (uint8_t)(rand_r(&seed) % 3);
        if (heap.frame % 500 == 499) {
            sands_track_io_begin(&heap, h + r[i].at, r[i].bytes);
            h[r[i].at] ^= 1;
            sands_track_io_end(&heap);
        }
        for (i = 0; i < BLOCKS; i++) {
            int same = !memcmp(h + r[i].at, r[i].kept, r[i].bytes);
            if (rand_r(&seed) % 8 == 0) continue;           /* not drawn */
            if (rand_r(&seed) % 3) {                        /* without a copy, among the others */
                asked++;
                if (sands_track_still(&heap, &r[i].still, AT + r[i].at, r[i].bytes)) { assert(!memcmp(h + r[i].at, r[i].last, r[i].bytes)); rested++; }
                else memcpy(r[i].last, h + r[i].at, r[i].bytes);
            }
            assert(sands_track_equal(&heap, &r[i].b, AT + r[i].at, r[i].kept, r[i].bytes) == same);
            if (!same) { memcpy(r[i].kept, h + r[i].at, r[i].bytes); changed++; }
        }
    }
    printf("blocks: %u changed, %u faults, %.1f%% of the bytes not read\n", changed, heap.faults,
           100.0 * heap.clean / ((double)heap.clean + heap.read));
    /* A page in three is written every frame. */
    assert(changed > 100 && heap.clean > heap.read / 2);
    printf("without a copy: %u of %u at rest\n", rested, asked);
    assert(rested > asked / 5 && !sands_track_still(&heap, &r[0].still, AT - 8, 16));
}

/* Writers on both views against the checker: a missed write is a failure. */
enum { SLOTS = 64, SPAN = 3 * SANDS_TRACK_PAGE / 2, ROUNDS = 600000 };
static volatile int stop;
static uint32_t turn[SLOTS];           /* released after the slot's bytes */

static void *writer(void *arg)
{
    unsigned seed = (unsigned)(uintptr_t)arg, me = seed & 1;
    while (!stop) {
        uint32_t s = ((uint32_t)rand_r(&seed) % (SLOTS / 2)) * 2 + me;
        uint8_t *v = rand_r(&seed) & 1 ? a : b;
        volatile uint32_t *w = (volatile uint32_t *)(v + s * SPAN + (rand_r(&seed) % (SPAN / 4)) * 4);
        *w = *w + 1;
        __atomic_add_fetch(&turn[s], 1, __ATOMIC_RELEASE);
        if (!(rand_r(&seed) & 7)) usleep(50);
    }
    return NULL;
}

static void *reader(void *arg)
{
    int fd = open("/dev/urandom", O_RDONLY);
    (void)arg;
    while (!stop) {
        uint32_t s = SLOTS + 1;
        sands_track_io_begin(&t, a + s * SPAN, SPAN);
        assert(read(fd, a + s * SPAN, SPAN) == SPAN);
        sands_track_io_end(&t);
        usleep(100);
    }
    close(fd);
    return NULL;
}

static uint64_t sum(uint32_t at)
{
    uint64_t h = 0;
    for (uint32_t i = 0; i < SPAN / 4; i++) h = h * 31 + ((volatile uint32_t *)(a + at))[i];
    return h;
}

static void test_race(void)
{
    static uint32_t stamp[SLOTS + 2], seen[SLOTS + 2];
    static uint64_t h[SLOTS + 2];
    static uint8_t armed[SLOTS + 2];
    pthread_t w[3];
    uint32_t hits = 0;
    reset();
    for (uintptr_t i = 0; i < 2; i++) pthread_create(&w[i], NULL, writer, (void *)(i + 10));
    pthread_create(&w[2], NULL, reader, NULL);
    for (uint32_t n = 0; n < ROUNDS; n++) {
        uint32_t s = n % (SLOTS + 2), now = s < SLOTS ? __atomic_load_n(&turn[s], __ATOMIC_ACQUIRE) : 0;
        const uint32_t r[1][2] = {{BASE + s * SPAN, SPAN}};
        t.frame += 40;
        if (armed[s] && sands_track_clean(&t, r, 1, &stamp[s])) {
            hits++;
            /* A slot has one writer: only the store it had finished before the
             * page closed (so the sum has it) can be announced since. */
            if (s < SLOTS) assert(now - seen[s] <= 1);
            if (!(n & 15)) {
                uint64_t again = sum(s * SPAN);
                uint32_t st = stamp[s];
                if (sands_track_clean(&t, r, 1, &st)) assert(again == h[s]);
            }
            continue;
        }
        stamp[s] = t.clock;
        armed[s] = (uint8_t)sands_track_arm(&t, r, 1);
        if (s < SLOTS) seen[s] = __atomic_load_n(&turn[s], __ATOMIC_ACQUIRE);
        h[s] = sum(s * SPAN);
        /* Writes between `seen` and the sum can only raise turn later. */
        if (s < SLOTS && armed[s]) {
            uint32_t st = stamp[s];
            if (!sands_track_clean(&t, r, 1, &st)) armed[s] = 0;
        }
    }
    stop = 1;
    for (int i = 0; i < 3; i++) pthread_join(w[i], NULL);
    assert(t.faults > 100 && hits > 1000);
    printf("race: %u checks, %u clean, %u faults, %u arms\n", ROUNDS, hits, t.faults, t.arms);
}

int main(void)
{
    struct sigaction sa;
    int fd = memfd_create("window", 0);
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    assert(fd >= 0 && !ftruncate(fd, SANDS_TRACK_BYTES));
    a = mmap(NULL, SANDS_TRACK_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    b = mmap(NULL, SANDS_TRACK_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    assert(a != MAP_FAILED && b != MAP_FAILED);
    assert(!sands_track_fault(&t, (uintptr_t)a));          /* off until init */
    test_basic();
    test_draw();
    test_edges();
    test_io();
    test_reused();
    test_heap();
    test_blocks();
    test_race();
    puts("PASS: write tracking of guest memory");
    return 0;
}
