"""Run the staged D3D producer against a deliberately stalled DMA consumer."""
import os
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
stage = here.parent / 'local' / os.getenv('SANDS_STAGE', 'linux-src')
kernel = stage / 'port/third_party/xboxrecomp/src/kernel'
layout = (kernel / 'xbox_memory_layout.c').read_text()


def function(signature):
    start = layout.index(signature + '\n{')
    return layout[start:layout.index('\n}', start) + 2] + '\n'


# The consumer moves a random distance towards the published PUT while the
# title waits. Asking it to pass PUT would hang a single-producer guest.
source = r'''
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "pb_ring.h"
enum { XBOX_TIB_MAIN = 0x4000, XBOX_FS_BASE = 0x1000000, XBOX_CONTIG_BASE = 0x80000000u,
       XBOX_CONTIG_SIZE = 64 << 20, NV2A_USER_DMA_PUT = 0x40, NV2A_USER_DMA_GET = 0x44,
       NV2A_PFIFO_DMA_PUT = 0x80, dev = 0x100, base = 0x4000, size = 1 << 20, LIMIT = size - size / 4 };
typedef int LONG;
typedef long long LONGLONG;
static uint32_t mem[128];
static void *g_nv2a_memory = mem, *g_memory_base = mem, *g_contig_memory;
static uintptr_t g_memory_offset;
static size_t g_memory_size = 64 << 20;
static int g_nv2a_ack_thread, g_nv2a_ack_stop, g_nv2a_kick_ev, g_nv2a_ack_ev = 1, s_kick_issued;
static unsigned waits, wakes, sync_mode, captured, seed = 41;
#define PUT mem[NV2A_USER_DMA_PUT/4]
#define InterlockedIncrement(x) (++*(x))
#define MemoryBarrier() ((void)0)
#define SetEvent(x) ((void)(wakes += &(x) == &g_nv2a_ack_ev))
static int kick_ahead(void) { return !sync_mode; }
static void kick_capture_put(uint32_t put) { captured = put; }
static LONGLONG kick_now(void) { return 0; }
static void consume(uint32_t bytes);
static void sands_ack_wait(void) {
    consume(4096 + (seed >> 9 & 0x7ffc));
    ++waits;
}
'''
source += function('static int fence_readable(uint32_t va, uint32_t bytes)')
source += layout[layout.index('static struct { uint32_t on, base'):layout.index('/* The executor has copied or run')]
source += function('void sands_pb_progress(uint32_t va)')
source += function('void sands_pb_reserve(uint32_t dev, uint32_t writer, uint32_t bytes)')
source += function('void xbox_Nv2aKickPut(uint32_t dev, uint32_t dma_va, uint32_t put)')
source += r'''
/* Walks the ring as the executor does. A JUMP lies where the writer left. */
static uint32_t jump;
static void consume(uint32_t bytes) {
    assert(s_pb_done != PUT);
    uint32_t left = s_pb_done > PUT ? jump - s_pb_done : PUT - s_pb_done;
    uint32_t to = bytes < left ? s_pb_done + bytes : s_pb_done > PUT ? base : PUT;
    unsigned before = wakes;
    sands_pb_progress(XBOX_CONTIG_BASE + to);
    assert(to != PUT || !s_pb_want.on || wakes == before + 1);     /* drained: always woken */
}
int main(void) {
    assert(!fence_readable(0x34, 4) && !fence_readable(0x3fff, 4));
    assert(fence_readable(0x37b648, 4) && fence_readable(XBOX_TIB_MAIN, 4));
    assert(!fence_readable(g_memory_size - 1, 4));
    assert(!fence_readable(XBOX_CONTIG_BASE, 4));
    g_contig_memory = mem;
    assert(fence_readable(0x80004020u, 4) && !fence_readable(0xfffffffeu, 4));
    g_memory_offset = (uintptr_t)mem;
    mem[(dev + 0x24)/4] = XBOX_CONTIG_BASE + base;
    mem[(dev + 0x28)/4] = XBOX_CONTIG_BASE + base + size;
    s_pb_done = base; PUT = base + LIMIT;
    sands_pb_reserve(dev, XBOX_CONTIG_BASE + PUT, 65536);
    assert(!waits); /* no executor yet */
    g_nv2a_ack_thread = 1;
    sands_pb_reserve(dev, XBOX_CONTIG_BASE + PUT, 65536);
    assert(waits && !s_pb_want.on && wakes == 1);
    assert(PUT - s_pb_done + 65536 + SANDS_PB_ROOM <= LIMIT);      /* a useful stretch, */
    assert(s_pb_done != PUT);                                       /* not a full drain */
    for (unsigned i = 0; i < 100000; ++i) {
        sync_mode = i & 1;
        seed = seed * 1664525u + 1013904223u;
        uint32_t bytes = 1024 + (seed >> 10 & 0xfffcu);
        sands_pb_reserve(dev, XBOX_CONTIG_BASE + PUT, bytes);
        uint32_t from = PUT;
        if (PUT + bytes + SANDS_PB_TAIL >= base + size) {
            assert(s_pb_done <= PUT);                               /* the last lap is read */
            jump = PUT;
            from = base;
        }
        /* The bytes about to be written are read already. */
        if (s_pb_done > from || (from == base && s_pb_done != PUT))
            assert(from + bytes < s_pb_done);
        xbox_Nv2aKickPut(dev, 0, from + bytes);
        assert(PUT == from + bytes && mem[NV2A_PFIFO_DMA_PUT/4] == PUT);
        if (!sync_mode) assert(captured == PUT);
        if (seed >> 30 == 0 && s_pb_done != PUT) consume(seed >> 12 & 0xfffc);
    }
    assert(s_kick_issued == 50000 && s_pb_waits > 5000 && waits > s_pb_waits);
    g_nv2a_ack_stop = 1;
    s_pb_done = base; PUT = base + LIMIT;
    sands_pb_reserve(dev, XBOX_CONTIG_BASE + PUT, 65536);
    assert(s_pb_done == base); /* shutdown */
}
'''
with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / 'test'
    subprocess.run(['clang-21', '-std=c11', '-O2', '-I' + str(kernel), '-x', 'c', '-', '-o', exe],
                   input=source, text=True, check=True)
    subprocess.run([exe], check=True, timeout=10)
print('fence_readable and 100000 staged DMA reservations passed')
