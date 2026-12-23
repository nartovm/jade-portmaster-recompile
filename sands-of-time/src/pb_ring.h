#ifndef SANDS_PB_RING_H
#define SANDS_PB_RING_H

#include <stdint.h>

/* Back-pressure on the title's command ring.
 *
 * The executor used to report its position only after a whole submission, and
 * the title let it drain completely before each wrap. In a heavy scene
 * (Sultan's chamber, about a thousand draws) the two then took turns: the
 * title slept 14 ms of a 45 ms frame, the executor 12. Now the executor moves
 * its own cursor every SANDS_PB_STEP bytes and the title waits only for room.
 * The registers and fences D3D reads still move after the submission. */
enum {
    SANDS_PB_TAIL = 0x4000,         /* what MakeSpace keeps free at the end */
    SANDS_PB_STEP = 16 * 1024,      /* the executor reports this often */
    SANDS_PB_ROOM = 64 * 1024       /* a title that slept wakes up with this much */
};

/* The rest stays free, so the distance from the cursor to the writer always
 * fits in one lap and nothing unread can be overwritten. */
static inline uint32_t sands_pb_limit(uint32_t size) { return size - size / 4; }

/* All addresses are physical. In ring order: done, published, writer. Charges
 * the bytes from done to the writer, the next reservation, and the end of the
 * ring when the reservation makes MakeSpace jump over it. */
static inline int sands_pb_wait(uint32_t base, uint32_t end, uint32_t done, uint32_t published,
                                uint32_t writer, uint32_t reserve, uint32_t room)
{
    if (end <= base || published < base || published >= end || writer < base || writer >= end)
        return 0;                       /* uninitialized or outside the live ring */
    if (done < base || done >= end) done = base;            /* first submission */
    /* Drained: admit a packet of any size. Waiting for commands that are
     * not published yet would deadlock the producer. */
    if (done == published) return 0;
    const uint32_t size = end - base;
    uint64_t need = (uint64_t)(writer >= done ? writer - done : size - (done - writer)) + reserve;
    if (reserve && (uint64_t)writer + reserve + SANDS_PB_TAIL >= end) need += end - writer;
    return need + room > sands_pb_limit(size);
}

#endif
