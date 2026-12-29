#include <stdint.h>
#include <stdio.h>

// The Linux host uses the system Vulkan loader. No Android driver hooks.
void resot_android_gpu_turbo(int shown) { (void)shown; }
void resot_android_gpu_turbo_option(int enabled) { (void)enabled; }
void resot_android_driver_init(int argc, char **argv) {
    (void)argc; (void)argv;
    fprintf(stderr,"[DRIVER] Arch R Vulkan\n");
}
// Android's Java debug-panel font is unavailable. The game's own fonts
// render through the native graphics path.
void resot_host_draw_text(uint32_t *bits, int w, int h, int x, int y,
                          const char *text, uint32_t argb) {
    (void)bits; (void)w; (void)h; (void)x; (void)y; (void)text; (void)argb;
}

#include <stdlib.h>
#include "nv2a_native_device.h"
#include "gfx_settings.h"

// RE-SoT: create the Wayland swapchain on SDL's video thread, before
// the guest's first vblank starts waiting for the graphics worker.
SDL_GPUDevice *sands_device;
static SDL_AtomicInt meter_enabled;
int sands_init_gpu(SDL_Window *window) {
    fprintf(stderr, "[AUDIO] SDL backend: %s\n", SDL_GetCurrentAudioDriver());
    const char *meter = getenv("SANDS_FPS");
    if (meter && meter[0] == '0')
        SDL_SetAtomicInt(&meter_enabled, 0);
    else
        SDL_SetAtomicInt(&meter_enabled, sands_gfx_show_fps());
    // SANDS_PRESENT_QUEUE (toolchain/sdl-present.patch): present on a second
    // queue, so the next frame's submission does not wait until Mali has
    // rendered the previous one. On by default since 17 December; the
    // environment variable SANDS_PRESENT_QUEUE=0 still turns it off.
    SDL_SetHint("SANDS_PRESENT_QUEUE", "1");
    fprintf(stderr, "[VIDEO] present queue: %s\n", SDL_GetHintBoolean("SANDS_PRESENT_QUEUE", false) ? "separate" : "shared");
    // SDL asks for one swapchain image per frame in flight; two leave none
    // spare while one is on screen and one queued. A third costs 1.2 MiB.
    // SANDS_SWAPCHAIN_IMAGES=2 returns to SDL's count (wave J A/B).
    SDL_SetHint("SANDS_SWAPCHAIN_IMAGES", "3");
    sands_device = resot_native_device("vulkan", getenv("RESOT_GPU_DEBUG") != NULL);
    if (!sands_device) {
        fprintf(stderr, "[VIDEO] Vulkan startup: %s\n", SDL_GetError());
        return 0;
    }
    // Started a few seconds after the previous run had exited, the Mali
    // Wayland surface once listed no usable format ("Device does not support
    // requested swapchain composition") and the game quit at once. SDL frees
    // the surface of a failed claim, so try again for up to five seconds.
    for (int attempt = 1; !SDL_ClaimWindowForGPUDevice(sands_device, window); attempt++) {
        fprintf(stderr, "[VIDEO] Vulkan startup, attempt %d: %s\n", attempt, SDL_GetError());
        if (attempt == 20) return 0;
        SDL_Delay(250);
    }
    // SANDS_FRAMES_IN_FLIGHT (1-3, SDL's default 2): how many frames the
    // GPU may still be working on when the next one is acquired.
    const char *inflight = getenv("SANDS_FRAMES_IN_FLIGHT");
    if (inflight && *inflight >= '1' && *inflight <= '3' &&
        !SDL_SetGPUAllowedFramesInFlight(sands_device, (Uint32)(*inflight - '0')))
        fprintf(stderr, "[VIDEO] frames in flight: %s\n", SDL_GetError());
    fprintf(stderr, "[VIDEO] Wayland swapchain ready%s%s\n", inflight ? ", frames in flight " : "", inflight ? inflight : "");
    return 1;
}


int sands_counter_visible(void)
{
    return SDL_GetAtomicInt(&meter_enabled);
}

void sands_set_counter(int on)
{
    int v = on ? 1 : 0;
    SDL_SetAtomicInt(&meter_enabled, v);
    sands_gfx_init_defaults();
    atomic_store_explicit(&g_sands_gfx.show_fps, v, memory_order_relaxed);
}

void sands_toggle_counter(void)
{
    sands_set_counter(!sands_counter_visible());
}

// 120 Hz while the game runs, before SDL opens the display (main_android.c).
#include <stdarg.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "jit_zone.h"
// The GPU driver is loaded by this process and finds this ioctl before
// libc's. Everything but its one request for a zone goes straight through.
// SANDS_JIT_PAGES=0 leaves that one alone, too.
static int sands_ioctl(int fd, unsigned long request, void *arg)
{
    return (int)syscall(SYS_ioctl, fd, request, arg);
}
__attribute__((visibility("default")))
int ioctl(int fd, unsigned long request, ...)
{
    va_list v;
    va_start(v, request);
    void *arg = va_arg(v, void *);
    va_end(v);
    if (request != SANDS_JIT_INIT || !arg) return sands_ioctl(fd, request, arg);
    const char *e = getenv("SANDS_JIT_PAGES");
    uint64_t used;
    int result = sands_jit_zone(sands_ioctl, fd, arg, e && *e ? strtoull(e, NULL, 0) : SANDS_JIT_PAGES, &used);
    int error = errno;
    fprintf(stderr, "[SANDS] GPU addresses for temporary memory: %llu MiB%s\n",
            (unsigned long long)(used >> 8), result ? ", refused" : "");
    errno = error;
    return result;
}
#include "panel.h"
void sands_panel_start(void) { sands_panel(); }

#include <sched.h>

// The game and Vulkan workers use CPUs 0-2. Let the audio clock also
// run on CPU 3 so it can wake while the guest loads the next scene.
void sands_audio_affinity(void)
{
    cpu_set_t mask;
    if (sched_getaffinity(0, sizeof mask, &mask) == 0 &&
        CPU_COUNT(&mask) == 3 && !CPU_ISSET(3, &mask)) {
        CPU_SET(3, &mask);
        if (sched_setaffinity(0, sizeof mask, &mask) != 0)
            perror("audio thread affinity");
    }
}

#include "audio_thread.h"

// Profile-guided builds: the game leaves through _exit, which skips the
// profile runtime's atexit writer. Weak, so ordinary builds do nothing.
extern int __llvm_profile_write_file(void) __attribute__((weak));
extern bool SDLCALL RESOT_SaveVulkanPipelineCache(SDL_GPUDevice *device);
// Also keeps the pipelines that were new since the last loading screen.
void sands_flush_profile(void)
{
    if (sands_device) RESOT_SaveVulkanPipelineCache(sands_device);
    if (__llvm_profile_write_file) __llvm_profile_write_file();
}

// Native ARM64 libavformat/libavcodec movie decoder + NEON YUV420P -> XRGB8888
// + SDL3 audio player (replaces x86-recompiled Bink at 6-15x realtime).
#define SANDS_HWVIDEO_IMPLEMENTATION
#define SANDS_HWVIDEO_SDL3
#include "sands_hwvideo.h"

// Vertex programs the title assembled itself: those of every set of lights are
// built in, others are kept beside the pipeline cache. Game thread only.
// SANDS_VSH_CACHE=0 assembles every time, SANDS_VSH_TABLE=0 leaves out the
// built-in ones.
#include "vsh_cache.h"
#include "shaders_bin.h"
#include <fcntl.h>
#include <time.h>
#define SANDS_ASM_PATH "vertex-assembly.bin"
#if __has_include("vertex_programs.inc")
#include "vertex_programs.inc"   // sands_vsh_table, from local/pgo (prepare.py)
#else
static const _Alignas(16) unsigned char sands_vsh_table[1];
#endif
static SandsAsmCache s_asm;
static SandsAsmTable s_asm_table;
static int s_asm_on = -1;
static int64_t s_asm_asked;
static int64_t vsh_now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}
const uint8_t *sands_vsh_cached(const void *text, uint32_t size, uint32_t *code_size)
{
    static uint8_t code[SANDS_ASM_CODE];
    if (s_asm_on < 0) {
        const char *e = getenv("SANDS_VSH_CACHE"), *b = getenv("SANDS_VSH_TABLE");
        s_asm_on = !(e && *e == '0');
        if (s_asm_on) sands_asm_load(&s_asm, SANDS_ASM_PATH);
        if (s_asm_on && !(b && *b == '0')) sands_asm_table(&s_asm_table, sands_vsh_table, sizeof sands_vsh_table);
        fprintf(stderr, "[SANDS] vertex programs: %u built in, %u kept from earlier runs%s\n",
                s_asm_table.programs, s_asm.count, s_asm_on ? "" : " (off)");
    }
    if (!s_asm_on) return NULL;
    if ((*code_size = sands_asm_table_find(&s_asm_table, text, size, code)) != 0) return code;
    const uint8_t *kept = sands_asm_find(&s_asm, text, size, code_size);
    if (!kept) s_asm_asked = vsh_now_us();
    return kept;
}
void sands_vsh_keep(const void *text, uint32_t size, const void *code, uint32_t code_size)
{
    if (s_asm_on > 0 && sands_asm_add(&s_asm, text, size, code, code_size))
        fprintf(stderr, "[SANDS] vertex program assembled in %.1f ms: %u bytes of text, %u instructions; %u kept, %u hits\n",
                (vsh_now_us() - s_asm_asked) / 1000.0, size, (code_size - 4) / 16, s_asm.count, s_asm.hits);
}

/* Only the game thread owns s_asm. The executor reads its own copy at startup. */
void sands_vsh_assembled(SandsShaderBinVisitor visit, void *ctx, int generated)
{
    uint32_t code[SANDS_ASM_CODE / 4];
    SandsAsmCache *cache = &s_asm;
    if (generated) {
        /* The game can leave through _exit before the next loading screen. */
        if (cache->added) {
            int fd = open(cache->path, O_RDWR);
            if (fd < 0 || fsync(fd)) perror(cache->path);
            if (fd >= 0) close(fd);
        }
    } else {
        SandsAsmTable table;
        const char *b = getenv("SANDS_VSH_TABLE");
        if (!(b && *b == '0') && sands_asm_table(&table, sands_vsh_table, sizeof sands_vsh_table)) {
            for (uint32_t i = 0; i < table.programs; i++)
                if (sands_asm_table_code(&table, &table.program[i], (uint8_t *)code))
                    visit(i, code + 1, code[0] >> 16, ctx);
        }
        if (!(cache = calloc(1, sizeof *cache))) return;
        sands_asm_load(cache, SANDS_ASM_PATH);
    }
    for (uint32_t i = 0; i < cache->count; i++) {
        const SandsAsmEntry *e = &cache->entry[i];
        /* The text before the instructions can have any length. */
        memcpy(code, e->data + e->h.text_size, e->h.code_size);
        visit(i, code + 1, code[0] >> 16, ctx);
        if (!generated) free(e->data);
    }
    if (!generated) free(cache);
}

// SANDS_VSH_ENUM=<file of hexadecimal keys>: once, to make vertex-programs.bin
// (vsh_table.py). The title's own generator runs for every key, twice: the
// second pass shows what a program costs that is already there.
int sands_vsh_enum(uint32_t *key)
{
    static uint32_t *keys, count, at, pass;
    static int64_t begun;
    if (!keys) {
        const char *path = getenv("SANDS_VSH_ENUM");
        FILE *f = path && *path ? fopen(path, "r") : NULL;
        unsigned k;
        if (!(keys = malloc(65536 * sizeof *keys)) || !f) return 0;
        while (count < 65536 && fscanf(f, "%x", &k) == 1) keys[count++] = k;
        fclose(f);
        begun = vsh_now_us();
    }
    if (at == count && count) {
        int64_t now = vsh_now_us();
        fprintf(stderr, "[SANDS] vertex programs of %u keys, pass %u: %.1f s, %.2f ms each, %u kept\n",
                count, ++pass, (now - begun) / 1e6, (now - begun) / 1e3 / count, s_asm.count);
        begun = now;
        at = 0;
    }
    if (pass == 2 || !count) return 0;
    *key = keys[at++];
    return 1;
}

// SANDS_STATS=1: every part writes its counts every few seconds (quiet.py).
int sands_verbose(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("SANDS_STATS");
        on = e && *e && *e != '0';
    }
    return on;
}

// The console's power button turns the screen off and leaves the game running:
// on 23 December it drew 7 frames a second for nobody for an hour and a half.
// Now the title stops at its next frame and the sound chip at its next block,
// and the rest has nothing to do. bl_power is 0 while the screen is lit.
// SANDS_DARK=0 plays on in the dark.
#include <glob.h>
static _Atomic int s_dark;
int sands_dark(void) { return atomic_load_explicit(&s_dark, memory_order_relaxed); }

#include "stall.inc"
#include "freeze.h"

/* Read even a half-updated guest pointer without taking a renderer lock. */
uint32_t sands_freeze_word(const volatile void *at)
{
    uint32_t word;
    return freeze_read(&word, (const void *)at, sizeof word) ? word : UINT32_MAX;
}

static void freeze_poll(uint64_t now)
{
    static SandsFreeze watch;
    uint64_t flip = atomic_load_explicit(&sands_flip_counter, memory_order_acquire);
    if (now < flip + STALL_NS) return;
    /* The interval containing the close is precisely the one we want.
     * [STALL] skips it and waits for a flip to print its samples. */
    if (!freeze_due(&watch, now, flip, !sands_dark() && atomic_load(&s_movie) != UINT64_MAX && resot_scene_level())) return;
    if (atomic_load(&sands_flip_counter) != flip) return;
    extern void sands_freeze_queues(void);
    extern void sands_freeze_fences(void);
    int title = 0;
    if (atomic_load(&s_ready)) sscanf(s_stat_path, "/proc/self/task/%d/stat", &title);
    fprintf(stderr, "[FREEZE] no flip for %" PRIu64 " ms, title frame=%u\n",
            (now - watch.reported) / 1000000, SANDS_TRACK_LOAD(&g_sands_heap_track.frame));
    sands_freeze_queues();
    sands_freeze_fences();
    freeze_threads(stderr, stall_name, title);
}

int sands_watch_screen(void)            // the main loop, every few ms
{
    static int fd = -2;
    static Uint64 next;
    // SDL uses nanoseconds on Linux. Share this clock read with ng_flip.
    Uint64 counter = SDL_GetPerformanceCounter(), now = counter / 1000000;
    stall_poll(counter);
    char text[8] = {0};
    int dark;
    if (now < next) return sands_dark();
    next = now + 250;
    freeze_poll(counter);
    if (fd == -2) {
        const char *e = getenv("SANDS_DARK");
        glob_t found = {0};
        fd = -1;
        if (!(e && *e == '0') && glob("/sys/class/backlight/*/bl_power", 0, NULL, &found) == 0 && found.gl_pathc)
            fd = open(found.gl_pathv[0], O_RDONLY | O_CLOEXEC);
        globfree(&found);
    }
    if (fd < 0) return 0;
    dark = pread(fd, text, sizeof text - 1, 0) > 0 && atoi(text) != 0;
    if (dark != sands_dark()) {
        fprintf(stderr, "[SANDS] the screen is %s\n", dark ? "off: the game sleeps" : "on again");
        atomic_store_explicit(&s_dark, dark, memory_order_relaxed);
    }
    return dark;
}

// Any thread but the main one. Microseconds slept, 0 while the screen is lit.
uint64_t sands_dark_wait(void)
{
    Uint64 start;
    if (!sands_dark()) return 0;
    start = SDL_GetTicksNS();
    while (sands_dark()) SDL_Delay(50);
    return (SDL_GetTicksNS() - start) / 1000;
}

/* Both passes use this private copy. Loading even one instruction in the
 * live interpreter would forget the title's current program. */
#include "recipe_vsh.inc"
uint32_t sands_vsh_pack(const uint32_t *ins, uint32_t count, const uint32_t **words)
{
    const uint8_t *inputs;
    uint32_t ninputs;
    if (!count || count > NV2A_VSH_SLOTS) return 0;
    for (uint32_t i = 0; i < count; i++) nv2a_vsh_set_instruction(i, ins + i * 4);
    uint32_t packed = nv2a_vsh_pack_gpu(words, &inputs, &ninputs);
    return packed <= count ? packed : 0;  /* FINAL must belong to this program. */
}
