/* Reference, optimized and recording VPs are separate translation units. */
#include "apu_state.h"
#define SANDS_REPLAY
#include "apu_capture.h"
#include <sys/mman.h>

void ref_mcpx_apu_vp_frame(MCPXAPUState *, SandsBins);
void ref_config(bool, int *, bool);
void fast_config(bool, int *, bool);

struct McpxApuDebug g_dbg;
int g_dbg_voice_monitor = -1;
uint32_t s_sands_apu_gen = 1;
__thread SandsApuPage s_sands_apu_page[256];
uint8_t *g_apu_ram_ptr;
static unsigned frame;
static uint32_t bus[CAP_BUS_PAGES];
static unsigned split_page = CAP_BUS_PAGES;
enum { RAM = 256 * 1024 };
static uint8_t ram[2][RAM];
static MCPXAPUState states[2];
static SandsBins bins[2];

void EnterCriticalSection(LPCRITICAL_SECTION cs) { abort(); }
void LeaveCriticalSection(LPCRITICAL_SECTION cs) { abort(); }
void WakeConditionVariable(PCONDITION_VARIABLE cv) { abort(); }
BOOL SleepConditionVariableCS(PCONDITION_VARIABLE cv, PCRITICAL_SECTION cs, DWORD ms)
{
    return 0; /* A locked synthetic voice stays locked for both waits. */
}

uint8_t *mcpx_apu_phys(uint64_t addr)
{
    unsigned page = (addr >> 12) & 65535;
    if (!bus[page]) {
        fprintf(stderr, "frame %u: missing bus page %x\n", frame, page);
        exit(1);
    }
    uint8_t *p = g_apu_ram_ptr + (size_t)(bus[page] - 1) * CAP_PAGE;
    /* A page with two different translations cannot enter the bus cache. */
    if (page == split_page) return p + (addr & 4095) + (addr & 2048 ? CAP_PAGE : 0);
    s_sands_apu_page[page & 255] = (SandsApuPage){page, s_sands_apu_gen, p};
    return p + (addr & 4095);
}

static void select_ram(uint8_t *p)
{
    g_apu_ram_ptr = p;
    ++s_sands_apu_gen;
}

static void equal(const char *what, const void *a, const void *b, size_t n)
{
    if (!memcmp(a, b, n)) return;
    const unsigned char *x = a, *y = b;
    size_t i = 0;
    while (x[i] == y[i]) ++i;
    fprintf(stderr, "frame %u %s +%zu: ref=%02x fast=%02x\n", frame, what, i, x[i], y[i]);
    exit(1);
}

static void normalize(MCPXAPUState *d)
{
    for (unsigned i = 0; i < MCPX_HW_MAX_VOICES; ++i)
        for (int ch = 0; ch < 2; ++ch)
            d->vp.filters[i].svf[ch].op = NULL;
}

static void compare(uint8_t *a, uint8_t *b, int hrtf, int diag[6])
{
    int other[6];
    struct McpxApuDebug before = g_dbg;
    memcpy(&states[1], &states[0], sizeof(states[0]));
    memcpy(bins[1], bins[0], sizeof(bins[0]));
    fast_config(hrtf, diag, false);
    ref_config(hrtf, diag, false);
    select_ram(a);
    ref_mcpx_apu_vp_frame(&states[0], bins[0]);
    ref_config(hrtf, diag, true);
    struct McpxApuDebug after = g_dbg;
    g_dbg = before;
    select_ram(b);
    mcpx_apu_vp_frame(&states[1], bins[1]);
    fast_config(hrtf, other, true);
    normalize(&states[0]);
    normalize(&states[1]);
    equal("mix", bins[0], bins[1], sizeof(bins[0]));
    equal("state", &states[0], &states[1], sizeof(states[0]));
    equal("debug", &after, &g_dbg, sizeof(after));
    equal("diag", diag, other, sizeof(other));
}

static uint32_t seed;
static uint32_t random_word(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

/* Exercise the complete resampler state independently of the voice lists,
 * including the unused tail and each pull's demand at pitch changes. */
#include "apu_resample.inc"

typedef struct {
    unsigned seed, pulls, requested[128];
} Source;

static int pull(void *opaque, float output[][2], int wanted, bool *ended)
{
    Source *src = opaque;
    assert(src->pulls < ARRAY_SIZE(src->requested));
    src->requested[src->pulls++] = wanted;
    src->seed = 1664525u * src->seed + 1013904223u;
    *ended = !(src->seed % 31);
    if (!(src->seed % 19)) return -1;
    int count = MIN(wanted, 1 + (int)(src->seed % 64));
    for (int i = 0; i < count; ++i) {
        output[i][0] = (int16_t)(src->seed + i) / 32768.0f;
        output[i][1] = i%2 ? -0.0f : -output[i][0];
    }
    return count;
}

static void test_resample(void)
{
    static const double rates[] = {1, 2, 1, 2, 4, .5, 1.001, 2.1769, .975, .125, 64};
    static const double boundary[] = {2, 2 - 0x1p-52, 2 + 0x1p-51, 2 + 0x1p-40};
    for (frame = 0; frame < 20000 + ARRAY_SIZE(boundary); ++frame) {
        seed = frame + 1;
        ResotAudioResampler a = {0}, b;
        a.phase = (double[]){0, .5, 1, 1.25, 0x1.fffffffffffffp-1, 6.7}[frame%6];
        a.count = random_word()%65;
        a.ended = frame%23 == 0;
        for (int i = 0; i < 64; ++i) {
            a.input[i][0] = (int16_t)random_word()/32768.0f;
            a.input[i][1] = i%7 ? -a.input[i][0] : -0.0f;
        }
        Source x = {.seed = seed}, y = x;
        double rate = rates[random_word()%ARRAY_SIZE(rates)];
        if (frame >= 20000) {
            /* At rate 2 the last output lands on input 16 and needs a pull.
             * Check the lookahead decision on both sides of that boundary. */
            a.phase = 0.5;
            a.count = 17;
            a.ended = false;
            rate = boundary[frame - 20000];
        }
        memcpy(&b, &a, sizeof(a));
        float u[32][2] = {0}, v[32][2] = {0};
        int m = resot_audio_resample(&a, u, 32, rate, pull, &x);
        int n = sands_resample(&b, v, 32, rate, pull, &y);
        assert(m == n);
        equal("resample", u, v, sizeof(u));
        equal("resampler state", &a, &b, sizeof(a));
        equal("pulls", &x, &y, sizeof(x));
    }
    printf("Resampler: %u cases OK\n", frame);
    frame = 0;
}

enum { VOICES = 0x1000, SGE = 0xa000, SSL = 0xb000, NOTIFY = 0xc000, AUDIO = 0x10000 };
#define REG(v, name) (*(uint32_t *)(ram[0] + VOICES + (v)*NV_PAVS_SIZE + NV_PAVS_VOICE_##name))

/* Each group of 20 covers all sample sizes including ADPCM, both channel
 * counts and both buffer types. Split across 2D, 3D and multipass lists. */
static void generate(unsigned trial, int bench)
{
    MCPXAPUState *d = &states[0];
    memset(d, 0, sizeof(*d));
    memset(&g_dbg, 0, sizeof(g_dbg));
    memset(ram[0], 0, RAM);
    seed = 0x37bcae51 + trial;
    for (unsigned i = 0; i < RAM / CAP_PAGE; ++i) bus[i] = i + 1;
    for (unsigned i = AUDIO; i < RAM; ++i) ram[0][i] = random_word();
    for (unsigned i = 0; i < 16; ++i)
        *(uint32_t *)(ram[0] + SGE + 8*i) = AUDIO + (i ^ 1)*4096 + (trial % 7 == 1 ? 8 : 0);

    d->regs[NV_PAPU_VPVADDR] = VOICES;
    d->regs[NV_PAPU_VPSGEADDR] = SGE;
    d->regs[NV_PAPU_VPSSLADDR] = SSL;
    d->regs[NV_PAPU_FENADDR] = NOTIFY;
    d->regs[NV_PAPU_TVL2D] = 64;
    d->regs[NV_PAPU_TVL3D] = bench ? 65535 : 0;
    d->regs[NV_PAPU_TVLMP] = bench ? 65535 : 128;
    for (int i = 0; i < 32; ++i) d->vp.submix_headroom[i] = random_word() % 8;
    for (int i = 0; i < 4; ++i) d->vp.hrtf_submix[i] = (i + trial) % 32;
    d->vp.hrtf_headroom = trial % 8;
    d->monitor.point = trial % 5;
    if (!bench && trial % 4 == 2) d->vp.voice_locked[1] = 1ull << 2;
    if (!bench && trial % 11 == 3)
        d->regs[NV_PAPU_FETFORCE1] = NV_PAPU_FETFORCE1_SE2FE_IDLE_VOICE;

    for (int v = 0; v < 160; ++v) {
        int i = v % 64;
        if (bench ? (v < 64 || v >= 80) : i >= 32) continue;
        int kind = bench ? (bench == 3 ? 4 : 1) : i % 5;
        int stereo = bench ? v % 2 : (i / 5) & 1;
        int stream = !bench && (i / 10) % 2;
        int cs = (int[]){0,1,3,3,2}[kind];
        unsigned fmt = (unsigned)cs << 30 | (kind % 4) << 28 | stereo << 27 |
                       stereo << 16 | ((v*8+7)%32) << 5 | (v*8+6)%32;
        if (v >= 128) fmt = (1<<21) | (i<<16) | ((i%2)<<26) | (fmt & 1023);
        else if (stream) fmt |= (1<<24) | (trial%9 ? 1<<23 : 0);
        else if (bench || (trial+i)%3) fmt |= 1<<25;
        REG(v, CFG_FMT) = fmt;
        for (int j = 0; j < 6; ++j)
            REG(v, CFG_VBIN) |= ((v*8+j)%32) << (j*5+j/3);
        unsigned ea = bench ? 0 : (trial+i)%8, ef = bench ? 0 : (trial+i/2)%8;
        REG(v, PAR_STATE) = (1<<20) | (1<<21) | (ea<<28) | (ef<<24);
        if (!bench && i==31) REG(v, PAR_STATE) |= 1<<18;
        REG(v, CFG_ENV0) = bench ? 0 : (random_word() & 0xff000003u);
        REG(v, CFG_ENV1) = random_word() % 4;
        REG(v, CFG_ENVA) = random_word() & 0xff003003;
        REG(v, CFG_ENVF) = random_word() & 0xff003003;
        REG(v, CFG_MISC) = bench ? 0 : (i%4)<<16 | 2;
        REG(v, TAR_LFO_ENV) = 2;
        REG(v, TAR_FCA) = random_word();
        REG(v, TAR_FCB) = random_word();
        REG(v, CUR_ECNT) = random_word() & 0x000f000f;
        REG(v, CUR_PSL_START) = (i%4)*4096 + 4080;
        REG(v, CUR_PSH_SAMPLE) = i%3;
        REG(v, PAR_NEXT) = bench ? 2047 : 2 + random_word()%255;
        REG(v, PAR_OFFSET) = bench ? 0 : random_word()%3;
        REG(v, TAR_VOLA) = random_word();
        REG(v, TAR_VOLB) = (v%2) ? UINT32_MAX : random_word();
        REG(v, TAR_VOLC) = (v%3) ? UINT32_MAX : random_word();
        int pitch = (int[]){0,-4096,-8192,-4597,300,4096,7091,-32768}[i%8];
        if (bench) pitch = bench == 2 ? 0 : (i%2 ? -4597 : -4096);
        if (bench == 4) pitch = -500 - i*127;
        REG(v, TAR_PITCH_LINK) = ((uint32_t)pitch << 16) | (i==(bench?15:31) ? 65535 : v+1);
        for (int k = 0; k < 2; ++k) {
            unsigned base = i*4+k*2;
            d->vp.ssl[v].base[k] = base;
            d->vp.ssl[v].count[k] = k && (trial == 0 || (trial%3 == 0 && trial%9 != 0)) ? 0 : 2;
            for (int j = 0; j < 2; ++j) {
                uint32_t *seg = (uint32_t *)(ram[0] + SSL + 8*(base+j));
                seg[0] = AUDIO + 4096*(1+j+k) - 16;
                seg[1] = (stereo<<23) | (stereo<<18) | (cs<<16) | (1+random_word()%99);
            }
            d->vp.filters[v].hrtf.ch[k].hrir_coeff_tar[k+1] = 0.75f;
        }
        d->vp.filters[v].hrtf.itd_tar = i-10.5f;
    }
}

static void synthetic(void)
{
    int diag[6] = {0};
    for (unsigned trial = 0; trial < 80; ++trial) {
        generate(trial, 0);
        /* Force a descriptor across a page boundary, or move the table
         * into the revocable DMA range. Both must use the bus fallback. */
        if (trial % 8 == 3) {
            memmove(ram[0]+VOICES+64, ram[0]+VOICES, NV_PAVS_SIZE*160);
            states[0].regs[NV_PAPU_VPVADDR] += 64;
        } else if (trial % 8 == 4) {
            states[0].regs[NV_PAPU_VPVADDR] = 0x04000000;
            for (int j = 0; j < 5; ++j) bus[0x4000+j] = VOICES/CAP_PAGE + 1+j;
        }
        for (int n = 0; n < 12; ++n, ++frame) {
            states[0].ep_frame_div = n;
            if (n == 11 && trial%3 == 0) states[0].regs[NV_PAPU_FECTL] = 0x80;
            if (n == 4 && trial % 8 != 3) REG(64, TAR_PITCH_LINK) ^= 0x95000000;
            if (n == 5) { /* Refill in place, including ADPCM headers. */
                for (int offset = AUDIO; offset < RAM; offset += 4)
                    ram[0][offset] ^= 0xa5;
            }
            g_dbg_voice_monitor = n == 7 ? 64 : -1;
            memset(bins[0], 0, sizeof(bins[0]));
            memcpy(ram[1], ram[0], RAM);
            compare(ram[0], ram[1], trial%5 == 3, diag);
            equal("guest", ram[0], ram[1], RAM);
        }
    }
    printf("VP synthetic: %u frames OK\n", frame);
}

static void adpcm_edges(void)
{
    int diag[6] = {0};
    generate(0, 3);
    /* At unity pitch the first pull wants 33 samples, then 32. The SGE
     * table maps successive pages in reverse order within each pair. */
    static const struct {
        unsigned base, start, end, loop, next;
    } cases[] = {
        {4096-36, 31, 127, 31, 64},  /* mono: block and page end together */
        {4096-72, 31,  63, 17, 17},  /* stereo: wrap on that exact pull */
        {4096-16, 31,  63,  0, 63},  /* split block, inclusive EOF */
        {4096-32, 60,  79, 65, 78},  /* split stereo, then 13 from the loop */
        {8192,    31,  64,  0, 64},  /* one sample left after the pull */
        {12288,   15, 127,  0, 48},  /* same stereo block on the next pull */
        {4*4096 + 2048-16, 31, 63, 0, 63},  /* uncached half-page crossing */
    };
    split_page = AUDIO/4096 + 5;
    for (unsigned i = 0; i < ARRAY_SIZE(cases); ++i) {
        unsigned v = 64 + i;
        REG(v, TAR_PITCH_LINK) = i+1 == ARRAY_SIZE(cases) ? 65535 : v+1;
        REG(v, CUR_PSL_START) = cases[i].base;
        REG(v, PAR_OFFSET) = cases[i].start;
        REG(v, PAR_NEXT) = cases[i].end;
        REG(v, CUR_PSH_SAMPLE) = cases[i].loop;
        if (!cases[i].loop) REG(v, CFG_FMT) &= ~NV_PAVS_VOICE_CFG_FMT_LOOP;
    }
    uint8_t *block = ram[0] + AUDIO + 2*4096;
    memset(block, 0, 72);
    for (int i = 0; i < 4; ++i, ++frame) {
        /* Only the last byte changes. Its low nibble affects right sample 63. */
        if (i == 1) block[71] = 7;
        memset(bins[0], 0, sizeof(bins[0]));
        memcpy(ram[1], ram[0], RAM);
        compare(ram[0], ram[1], false, diag);
        equal("ADPCM guest", ram[0], ram[1], RAM);
        if (!i)
            for (unsigned j = 0; j < ARRAY_SIZE(cases); ++j)
                assert((REG(64+j, PAR_OFFSET) & NV_PAVS_VOICE_PAR_OFFSET_CBO) == cases[j].next);
    }
    split_page = CAP_BUS_PAGES;
    puts("ADPCM boundaries and refill OK");
}

enum { ROUNDTRIP = 6 };
static MCPXAPUState recorded[ROUNDTRIP];
static SandsBins recorded_bins[ROUNDTRIP];
static uint8_t recorded_ram[ROUNDTRIP][RAM];

static void record(const char *path)
{
    memset(bus, 0, sizeof(bus));
    char count[16];
    snprintf(count, sizeof(count), "%d", ROUNDTRIP);
    setenv("SANDS_APU_RECORD", path, 1);
    setenv("SANDS_APU_FRAMES", count, 1);
    setenv("SANDS_APU_DELAY", "0", 1);
    assert(sands_capture_init());
    generate(1, 0);
    /* Last S16 left sample in one DMA page, right sample at the start
     * of the next VA, which is deliberately not the next bus token. */
    REG(70, PAR_STATE) = 1<<21;
    REG(70, PAR_OFFSET) = 0;
    REG(70, CUR_PSL_START) = 14*4096 + 4094;
    *(uint32_t *)(ram[0] + SGE + 14*8) = 0x04000000;
    bus[0x4000] = AUDIO/4096 + 22;
    bus[0x4001] = AUDIO/4096 + 31;
    /* Also exercise a complete streaming ADPCM block across pages. */
    REG(83, PAR_STATE) = 1<<21;
    REG(83, PAR_OFFSET) = 0;
    select_ram(ram[0]);
    for (int i = 0; i < ROUNDTRIP; ++i) {
        states[0].ep_frame_div = i;
        states[0].monitor.point = i % 2;
        sands_capture_frame(&states[0], recorded_bins[i]);
        normalize(&states[0]);
        memcpy(&recorded[i], &states[0], sizeof(states[0]));
        memcpy(recorded_ram[i], ram[0], RAM);
    }
}

static void read_bytes(FILE *f, void *p, size_t n)
{
    if (fread(p, 1, n, f) != n) {
        fprintf(stderr, "truncated capture at frame %u\n", frame);
        exit(1);
    }
}

static uint32_t word(FILE *f)
{
    uint32_t v;
    read_bytes(f, &v, sizeof(v));
    return v;
}

static void replay(const char *path, bool roundtrip)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    static SandsInput input;
    static uint32_t pages[CAP_GUEST_PAGES+2];
    size_t bytes = (CAP_GUEST_PAGES+2ull)*CAP_PAGE;
    uint8_t *mem[2];
    if (word(f) != CAP_VERSION || word(f) != sizeof(input)) {
        fprintf(stderr, "%s: wrong APU capture version or layout\n", path);
        exit(1);
    }
    unsigned frames = word(f);
    assert(frames && (!roundtrip || frames == ROUNDTRIP));
    for (frame = 0; frame < frames; ++frame) {
        memset(&input, 0, sizeof(input));
        for (unsigned i; (i = word(f)) != CAP_END;) {
            assert(i < sizeof(input) && !(i % CAP_CHUNK));
            read_bytes(f, (char *)&input + i, MIN(CAP_CHUNK, sizeof(input) - i));
        }
        MCPXAPUState *d = &states[0];
        memset(d, 0, sizeof(*d));
        memcpy(d->regs, input.regs, sizeof(input.regs));
        memcpy((char *)&d->vp + offsetof(MCPXAPUVPState, filters), input.vp, sizeof(input.vp));
        d->set_irq = input.set_irq;
        d->monitor.point = input.point;
        d->ep_frame_div = input.frame_div;
        g_dbg_voice_monitor = input.voice_monitor;
        memcpy(d->monitor.frame_buf, input.monitor, sizeof(input.monitor));
        g_dbg = input.debug;
        memcpy(bins[0], input.bins, sizeof(input.bins));

        memset(bus, 0, sizeof(bus));
        for (int k = 0; k < 2; ++k) {
            mem[k] = mmap(NULL, bytes, PROT_NONE, MAP_ANONYMOUS|MAP_PRIVATE, -1, 0);
            assert(mem[k] != MAP_FAILED);
        }
        unsigned count = 0;
        for (unsigned key; (key = word(f)) != CAP_END;) {
            unsigned page = word(f);
            assert(key <= CAP_BUS_PAGES && page < ARRAY_SIZE(pages));
            if (key < CAP_BUS_PAGES) {
                bus[key] = page + 1;
                continue;
            }
            assert(count < ARRAY_SIZE(pages));
            pages[count++] = page;
            size_t off = (size_t)page * CAP_PAGE;
            for (int k = 0; k < 2; ++k)
                assert(!mprotect(mem[k]+off, CAP_PAGE, PROT_READ|PROT_WRITE));
            read_bytes(f, mem[0]+off, CAP_PAGE);
            memcpy(mem[1]+off, mem[0]+off, CAP_PAGE);
        }
        compare(mem[0], mem[1], input.hrtf, input.diag);
        if (roundtrip) {
            equal("roundtrip state", d, &recorded[frame], sizeof(*d));
            equal("roundtrip mix", bins[0], recorded_bins[frame], sizeof(bins[0]));
        }
        for (unsigned i = 0; i < count; ++i) {
            size_t off = (size_t)pages[i]*CAP_PAGE;
            equal("guest page", mem[0]+off, mem[1]+off, CAP_PAGE);
            if (roundtrip)
                equal("roundtrip page", mem[0]+off, recorded_ram[frame]+off, CAP_PAGE);
        }
        for (int k = 0; k < 2; ++k) munmap(mem[k], bytes);
    }
    assert(fgetc(f) == EOF && !ferror(f));
    fclose(f);
    printf("VP replay %s: %u frames OK\n", path, frames);
}

static void benchmark(void)
{
    g_dbg_voice_monitor = -1;
    for (int mode = 1; mode <= 4; ++mode) {
        printf("16 looping voices, %s, us/VP frame:",
               (const char *[]){NULL,"PCM16 22/24 kHz","PCM16 48 kHz","ADPCM 22/24 kHz","PCM16 fractional pitch"}[mode]);
        for (int k = 0; k < 6; ++k) {
            generate(0, mode);
            select_ram(ram[0]);
            void (*vp)(MCPXAPUState *, SandsBins) = k%2 ? mcpx_apu_vp_frame : ref_mcpx_apu_vp_frame;
            clock_t start = clock();
            for (int i = 0; i < 20000; ++i) {
                memset(bins[0], 0, sizeof(bins[0]));
                vp(&states[0], bins[0]);
            }
            printf(" %s %.3f", k%2 ? "fast" : "ref", 1e6*(clock()-start)/CLOCKS_PER_SEC/20000);
        }
        puts("");
    }
}

/* Nanoseconds times 10^6 overflowed 9223.372 s after power-on. */
static int64_t s_uptime_ns;
BOOL QueryPerformanceCounter(PLARGE_INTEGER count) { count->QuadPart = s_uptime_ns; return TRUE; }
BOOL QueryPerformanceFrequency(PLARGE_INTEGER freq) { freq->QuadPart = 1000000000LL; return TRUE; }

static void test_uptime(void)
{
    static const int64_t us[] = { 0, 1, 9223371766, 9223372036, 9223372037, 9223372038, 27670116111, 31536000000000 };
    for (size_t i = 0; i < sizeof us / sizeof *us; i++) {
        s_uptime_ns = us[i] * 1000 + 999;
        assert(qemu_clock_get_us(QEMU_CLOCK_REALTIME) == us[i]);
        assert(qemu_clock_get_ms(QEMU_CLOCK_REALTIME) == us[i] / 1000);
    }
    puts("sound clock: right up to a year after power-on");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    test_uptime();
    test_resample();
    synthetic();
    adpcm_edges();
    record(argv[1]);
    replay(argv[1], true);
    const char *path = getenv("SANDS_APU_REPLAY");
    if (path && *path) replay(path, false);
    if (getenv("SANDS_APU_BENCH")) benchmark();
    return 0;
}
