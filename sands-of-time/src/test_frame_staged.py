"""Staged renderer code against stubs: only a flip ends the guest's frame, and
resident vertices are checked once per pushbuffer segment, and not read at all
while their pages stay closed."""
import os
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
stage = here.parent / 'local' / os.getenv('SANDS_STAGE', 'linux-src')
kernel = stage / 'port/third_party/xboxrecomp/src/kernel'
native = (kernel / 'nv2a_hw_native.inc').read_text()
encoder = (kernel / 'encoder.inc').read_text()


def function(text, signature):
    start = text.index(signature + '\n{')
    return text[start:text.index('\n}', start) + 2] + '\n'


flip = function(native, 'static void ng_flip(void)')
assert '    s_enc.flipping = 1;\n    ng_compose();\n    s_enc.flipping = 0;\n' in flip
assert native.count('s_enc.flipping = 1;') == 1
assert native.count('r->segment=g_nv2a_scan_serial;') == 2   # checked, stored

source = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "writetrack.h"
#define RESOT_LINUX 1
SandsTrack g_sands_track;
typedef struct { int unused; } SDL_GPUTexture;
typedef struct { SDL_GPUTexture *color; int clear_pending; uint32_t w, h, sc; } NgSurface;
static struct {
    NgSurface *front;
    int vis_event_count, active, movie_log, movie_composes;
    void *window;
    SDL_GPUTexture *composed;
    uint32_t compose_w, compose_h, res_generation;
} s_ng;
static struct { int enabled; } s_ng_visibility;
static struct { int pending_present; uint32_t frame; } s_hw;
static struct {
    int flipping, op_frame_end, next_frame_start, op_late;
    uint32_t op_w, op_h;
    SDL_GPUTexture *op_copy_from, *op_copy_to, *pending_front;
    uint64_t segment_hits;
} s_enc;
static int flushes, frame_ends;
static void sands_flush(int async) { assert(async); flushes++; frame_ends += s_enc.op_frame_end; }
static int sands_queue_renders_to(SDL_GPUTexture *t) { (void)t; return 1; }
static int sands_async_vis(void) { return 1; }
static int sands_encoder_ready(void) { return 1; }
static void SDL_GetWindowSizeInPixels(void *w, int *x, int *y) { (void)w; *x = 640; *y = 480; }
static uint32_t ng_px(uint32_t v, uint32_t s) { (void)s; return v; }
static uint32_t ng_py(uint32_t v, uint32_t s) { (void)s; return v; }
static int xbox_FramebufferOverlayGet(const uint32_t **p, uint32_t *w, uint32_t *h, uint32_t r[4], uint32_t *s)
{ (void)p; (void)w; (void)h; (void)r; (void)s; return 0; }
static int xbox_FramebufferDebugPanelGet(const uint32_t **p, uint32_t *w, uint32_t *h)
{ (void)p; (void)w; (void)h; return 0; }

typedef struct { uint32_t id; } ResotGeometryKey;
typedef struct { ResotGeometryKey key; uint8_t *source; uint32_t bytes, generation, segment; SandsTracked track; } NvDirectResident;
typedef struct { int unused; } SandsDrawDigest;
static uint8_t *memory;
static unsigned reads;
static const void *xbox_GetMemoryOffset(void) { return memory; }
static uint64_t sands_validate_ranges(SandsDrawDigest *d, const uint8_t *mem, const void *ranges, uint32_t n)
{ (void)d; (void)ranges; (void)n; reads++; return mem[0]; }
uint32_t g_nv2a_scan_serial;
static void on_fault(int sig, siginfo_t *si, void *ctx)
{
    (void)ctx;
    if (!sands_track_fault(&g_sands_track, (uintptr_t)si->si_addr)) signal(sig, SIG_DFL);
}
''' + function(encoder, 'static int sands_compose_async(void)') + native[
    native.index('extern uint32_t g_nv2a_scan_serial; /* one per'):native.index('static int ng_resident_valid(')] + \
    function(native, 'static int ng_resident_valid(SandsDrawDigest *check,NvDirectResident *r,const ResotGeometryKey *key)') + r'''
int main(int argc, char **argv)
{
    SDL_GPUTexture front, copy;
    NgSurface surface = {.color = &front, .w = 640, .h = 480};
    s_ng.front = &surface; s_ng.composed = &copy; s_ng.compose_w = 640; s_ng.compose_h = 480; s_ng.active = 100;
    /* The idle repaint in the middle of a slow frame. */
    assert(sands_compose_async() && flushes == 1 && !frame_ends && !s_enc.next_frame_start);
    assert(s_enc.pending_front == &front && s_hw.pending_present);
    /* The flip. */
    s_enc.flipping = 1;
    assert(sands_compose_async() && flushes == 2 && frame_ends == 1 && s_enc.next_frame_start && !s_enc.op_frame_end);

    _Alignas(8) uint8_t record[20] = {0};
    uint64_t digest = 5;
    const uint32_t ranges[3] = {1, 0, 64};      /* one range: offset, bytes */
    memcpy(record + 8, ranges, sizeof ranges);
    memory = mmap(NULL, SANDS_TRACK_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(memory != MAP_FAILED);
    int memo = argc < 2;
    (void)argv;
    memcpy(record, &digest, 8);
    memory[0] = 5;
    SandsDrawDigest check;
    ResotGeometryKey key = {1}, other = {2};
    NvDirectResident r = {.key = key, .source = record, .generation = 3};
    s_ng.res_generation = 3;
    /* Before the first counted segment nothing is remembered. */
    assert(ng_resident_valid(&check, &r, &key) && ng_resident_valid(&check, &r, &key) && reads == 2);
    g_nv2a_scan_serial = 1; reads = 0;
    for (int i = 0; i < 10; i++) assert(ng_resident_valid(&check, &r, &key));
    assert(reads == (memo ? 1u : 10u) && s_enc.segment_hits == (memo ? 9u : 0u));
    /* Another key or a reset store is never a hit, whatever the segment. */
    assert(!ng_resident_valid(&check, &r, &other));
    s_ng.res_generation = 4;
    assert(!ng_resident_valid(&check, &r, &key));
    s_ng.res_generation = 3;
    /* Vertices written for the next segment are seen there, and a failed
     * check is not remembered. */
    memory[0] = 6; g_nv2a_scan_serial = 2;
    assert(!ng_resident_valid(&check, &r, &key) && !ng_resident_valid(&check, &r, &key));
    memory[0] = 5;
    assert(ng_resident_valid(&check, &r, &key));
    /* Write tracking: read until calm, then only after a store. */
    struct sigaction sa = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO};
    sigaction(SIGSEGV, &sa, NULL);
    assert(sands_track_init(&g_sands_track, memory, NULL, 0));
    reads = 0;
    for (int i = 0; i < 100; i++) { g_nv2a_scan_serial++; s_hw.frame++; assert(ng_resident_valid(&check, &r, &key)); }
    assert(reads <= SANDS_TRACK_CALM + 1u && r.track.closed && !g_sands_track.faults);
    memory[0] = 6; g_nv2a_scan_serial++;
    assert(g_sands_track.faults == 1 && !ng_resident_valid(&check, &r, &key));
    memory[0] = 5; g_nv2a_scan_serial++;
    assert(ng_resident_valid(&check, &r, &key) && !r.track.closed);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    file = Path(tmp) / 'frame.c'
    file.write_text(source)
    exe = file.with_suffix('')
    subprocess.run(['clang-21', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-I' + str(here), file, '-pthread', '-o', exe], check=True)
    subprocess.run([exe], check=True)
    subprocess.run([exe, 'off'], env=dict(os.environ, SANDS_SEGMENT_MEMO='0'), check=True)
print('staged frame: idle repaint keeps the frame open, resident vertices checked once per segment OK')
