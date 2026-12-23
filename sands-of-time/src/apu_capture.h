/* Included by the instrumented VP and the host replay test. Trusted local
 * files only. Little endian, LP64. Keep POSIX locks and pointers out of
 * the format (pthread object sizes need not agree across architectures). */
#pragma once
#include <stddef.h>
#include <time.h>

typedef float SandsBins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME];
typedef struct {
    uint32_t regs[0x20000];
    /* The single-threaded VP never uses mmio or voice_work_dispatch. */
    _Alignas(MCPXAPUVoiceFilter) unsigned char vp[sizeof(MCPXAPUVPState) - offsetof(MCPXAPUVPState, filters)];
    int set_irq, point, frame_div, voice_monitor, hrtf, diag[6];
    int16_t monitor[256][2];
    struct McpxApuDebug debug;
    SandsBins bins;
} SandsInput;

enum { CAP_VERSION = 0x31555041, CAP_CHUNK = 256, CAP_PAGE = 4096,
       CAP_BUS_PAGES = 65536, CAP_GUEST_PAGES = 1 << 20 };
#define CAP_END UINT32_MAX

extern volatile int s_vp_diag[6];
int sands_capture_init(void);
void sands_capture_frame(MCPXAPUState *d, SandsBins mix);

#ifndef SANDS_REPLAY
static FILE *recording;
static unsigned remaining, delay_seconds;
static time_t start_time;
static SandsInput input;
static uint32_t mapped[CAP_BUS_PAGES];
static uint8_t seen[CAP_GUEST_PAGES + 2];

static void put_bytes(const void *p, size_t n)
{
    if (recording && fwrite(p, 1, n, recording) != n) {
        perror("APU capture");
        fclose(recording);
        recording = NULL;
    }
}

static void put_word(uint32_t v) { put_bytes(&v, sizeof(v)); }

int sands_capture_init(void)
{
    const char *path = getenv("SANDS_APU_RECORD");
    if (!path || !*path) return 0;
    const char *frames = getenv("SANDS_APU_FRAMES");
    const char *delay = getenv("SANDS_APU_DELAY");
    remaining = frames ? strtoul(frames, NULL, 10) : 64;
    delay_seconds = delay ? strtoul(delay, NULL, 10) : 0;
    if (!remaining) return 0;
    recording = fopen(path, "wb");
    if (!recording) {
        perror(path);
        return 0;
    }
    put_word(CAP_VERSION);
    put_word(sizeof(input));
    put_word(remaining);
    start_time = time(NULL);
    return recording != NULL;
}

/* Log both the bus mapping and the backing page. Different DMA tokens
 * may alias; the next byte after a DMA page belongs to the next guest VA,
 * which need not be the next token. Unmapped DMA uses a two-page scratch. */
static uintptr_t scratch;

static void capture_page(uint32_t page, uint8_t *base)
{
    if (!seen[page]) {
        seen[page] = 1;
        put_word(CAP_BUS_PAGES);
        put_word(page);
        put_bytes(base, CAP_PAGE);
    }
}

/* Called for each PCM channel too: channel 1 may start on a different
 * page, with no second bus lookup. */
static uint32_t capture_span(uint8_t *p, size_t bytes)
{
    uintptr_t offset = (uintptr_t)p - (uintptr_t)g_apu_ram_ptr;
    if (offset > UINT32_MAX)
        offset = (1ull << 32) + ((uintptr_t)p - scratch);
    unsigned off = offset & (CAP_PAGE - 1);
    uint32_t page = offset >> 12;
    capture_page(page, p - off);
    if (off + bytes > CAP_PAGE) capture_page(page + 1, p - off + CAP_PAGE);
    return page;
}

static uint8_t *capture_ptr(hwaddr addr, size_t bytes)
{
    uint8_t *p = sands_apu_ptr(addr);
    unsigned bus = (addr >> 12) & (CAP_BUS_PAGES - 1);
    if ((uintptr_t)p - (uintptr_t)g_apu_ram_ptr > UINT32_MAX)
        scratch = (uintptr_t)p - (addr & 4095);
    uint32_t page = capture_span(p, bytes);
    if (mapped[bus] != page + 1) {
        if (recording && mapped[bus]) {
            fprintf(stderr, "[APU] DMA mapping changed during capture\n");
            fclose(recording);
            recording = NULL;
        }
        mapped[bus] = page + 1;
        put_word(bus);
        put_word(page);
    }
    return p;
}

void sands_record_vp_frame(MCPXAPUState *, SandsBins);

void sands_capture_frame(MCPXAPUState *d, SandsBins mix)
{
    if (!recording || (delay_seconds && time(NULL) - start_time < delay_seconds)) {
        mcpx_apu_vp_frame(d, mix);
        return;
    }
    delay_seconds = 0;
    memcpy(input.regs, d->regs, sizeof(input.regs));
    memcpy(input.vp, (char *)&d->vp + offsetof(MCPXAPUVPState, filters), sizeof(input.vp));
    for (unsigned v = 0; v < MCPX_HW_MAX_VOICES; ++v) {
        MCPXAPUVoiceFilter *f = &((MCPXAPUVoiceFilter *)input.vp)[v];
        f->resampler = NULL;
        f->svf[0].op = f->svf[1].op = NULL;
    }
    input.set_irq = d->set_irq;
    input.point = d->monitor.point;
    input.frame_div = d->ep_frame_div;
    input.voice_monitor = g_dbg_voice_monitor;
    input.hrtf = g_config.audio.hrtf;
    for (int i = 0; i < 6; ++i) input.diag[i] = s_vp_diag[i];
    memcpy(input.monitor, d->monitor.frame_buf, sizeof(input.monitor));
    input.debug = g_dbg;
    memcpy(input.bins, mix, sizeof(input.bins));

    /* Sparse register file and unused filters are mostly zero. */
    static const char zero[CAP_CHUNK];
    for (unsigned i = 0; i < sizeof(input); i += CAP_CHUNK) {
        size_t n = MIN(sizeof(input) - i, CAP_CHUNK);
        const char *p = (const char *)&input + i;
        if (memcmp(p, zero, n)) {
            put_word(i);
            put_bytes(p, n);
        }
    }
    put_word(CAP_END);
    memset(seen, 0, sizeof(seen));
    memset(mapped, 0, sizeof(mapped));
    sands_record_vp_frame(d, mix);
    put_word(CAP_END);
    if (!--remaining && recording) {
        if (fclose(recording)) perror("APU capture");
        else fprintf(stderr, "[APU] VP capture complete\n");
        recording = NULL;
    }
}

/* Only this translation unit interposes on the VP's memory accesses. */
#define ldl_le_phys(as, a) (*(uint32_t *)capture_ptr(a, 4))
#define stl_le_phys(as, a, x) (*(uint32_t *)capture_ptr(a, 4) = (x))
#define stb_phys(as, a, x) (*capture_ptr(a, 1) = (x))
#define sands_apu_ptr(a) capture_ptr(a, 1)
#define mcpx_apu_vp_frame sands_record_vp_frame
#define mcpx_apu_vp_read sands_record_vp_read
#define mcpx_apu_vp_write sands_record_vp_write
#define mcpx_apu_vp_init sands_record_vp_init
#define mcpx_apu_vp_reset sands_record_vp_reset
#define mcpx_apu_vp_finalize sands_record_vp_finalize
#define xbox_DiagAudio sands_record_diag
#endif
