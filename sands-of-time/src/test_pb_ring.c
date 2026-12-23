#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "pb_ring.h"

enum { BASE = 0x4000, SIZE = 1 << 20, END = BASE + SIZE };

/* Plays producer and consumer at random and marks every byte of the ring:
 * nothing unread is written, nothing unwritten is read, and they never both
 * wait. A reservation is made as MakeSpace makes it, jump included. */
static void play(uint32_t size, uint32_t seed, uint32_t largest)
{
    static uint8_t unread[SIZE];
    const uint32_t end = BASE + size;
    uint32_t done = BASE, published = BASE, writer = BASE, waits = 0, laps = 0, deepest = 0;
    uint32_t jump[64], jumps = 0;       /* unread JUMPs: where, all to BASE */
    memset(unread, 0, sizeof unread);
    for (unsigned step = 0; step < 400000; step++) {
        seed = seed * 1664525u + 1013904223u;
        uint32_t bytes = (256 + (seed >> 8) % largest) & ~3u;
        if (seed >> 30) {
            if (!sands_pb_wait(BASE, end, done, published, writer, bytes, 0)) {
                if (writer + bytes + SANDS_PB_TAIL >= end) {
                    assert(!unread[writer - BASE] && jumps < 64);
                    memset(unread + writer - BASE, 1, 4);
                    jump[jumps++] = writer;
                    writer = BASE;
                    laps++;
                }
                for (uint32_t i = 0; i < bytes; i++) assert(!unread[writer - BASE + i]);
                memset(unread + writer - BASE, 1, bytes);
                writer += bytes;
                if (seed & 0x10) published = writer;
            } else {
                waits++;
                assert(done != published);      /* the consumer can go on */
            }
        } else {
            uint32_t left = 1 + (seed >> 4) % (2 * largest);
            while (left-- && done != published) {
                assert(unread[done - BASE]);
                if (jumps && jump[0] == done) {
                    memset(unread + done - BASE, 0, 4);
                    memmove(jump, jump + 1, --jumps * sizeof *jump);
                    done = BASE;
                } else unread[done++ - BASE] = 0;
            }
        }
        uint32_t behind = writer >= done ? writer - done : size - (done - writer);
        if (behind > deepest) deepest = behind;
    }
    printf("ring of %u KiB, up to %u bytes: %u laps, %u waits, at most %u KiB behind\n",
           size >> 10, largest, laps, waits, deepest >> 10);
    fflush(stdout);
    assert(laps > 50 && waits > 1000 && deepest > size / 2);
}

int main(void)
{
    const uint32_t b = BASE, e = END, n = sands_pb_limit(SIZE);
    assert(n + 0x10000 + SANDS_PB_TAIL < SIZE);
    /* Not running yet, or drained: never wait, whatever the size. */
    assert(!sands_pb_wait(b, e, 0, 0, b, 0, 0));
    assert(!sands_pb_wait(b, e, b, b, b, n + 1, 0));
    assert(!sands_pb_wait(b, e, b + 32, b + 32, e - 64, 65536, SANDS_PB_ROOM));
    assert(!sands_pb_wait(b, e, b, b + 32, e, 0, 0) && !sands_pb_wait(e, b, b, b + 32, b, 0, 0));
    /* Up to the limit; a title that slept wants more room. */
    assert(!sands_pb_wait(b, e, b, b + 4, b + n, 0, 0));
    assert(sands_pb_wait(b, e, b, b + 4, b + n + 4, 0, 0));
    assert(sands_pb_wait(b, e, b, b + 4, b + n, 4, 0));
    assert(sands_pb_wait(b, e, b, b + 4, b + n, 0, 4));
    /* A wrap waits only when the start of the ring is unread. */
    assert(!sands_pb_wait(b, e, e - 0x20000, e - 0x10000, e - 0x8000, 0x10000, 0));
    assert(sands_pb_wait(b, e, b + 0x8000, e - 0x10000, e - 0x8000, 0x10000, 0));
    assert(!sands_pb_wait(b, e, e - 0x20000, e - 0x10000, b + 512, 0x10000, 0));
    /* After the wrap the distance is modulo the ring. */
    assert(!sands_pb_wait(b, e, e - 1024, b + 256, b + n - 1024, 0, 0));
    assert(sands_pb_wait(b, e, e - 1024, b + 256, b + n - 1020, 0, 0));
    /* Start-up, before the cursor is valid. */
    assert(sands_pb_wait(b, b + 96000, 0, b + 40000, b + 80000, 0, 0));
    play(SIZE, 41, 0x10000);
    play(SIZE, 1789, 0x1000);
    play(512 << 10, 7, 0x8000);
    return 0;
}
