"""What the port changes in the model of the Xbox's sound chip, for the game
and for the test of the voice processor (test_apu.py). The model comes from
xemu, and these edits quote it: LGPL-2.1-or-later, like the files they change."""
from pathlib import Path


def add_bus_cache(data):
    # The bus accessors check the page cache inline (apu_page.inc).
    decl = b'uint8_t *mcpx_apu_phys(uint64_t addr);\n'
    if data.count(decl) != 1 or data.count(b'mcpx_apu_phys(addr)') != 6:
        raise ValueError('Unexpected APU bus accessors')
    data = data.replace(b'mcpx_apu_phys(addr)', b'sands_apu_ptr(addr)')
    data = data.replace(decl, decl + b'''typedef struct { uint32_t page, gen; uint8_t *host; } SandsApuPage;
extern __thread SandsApuPage s_sands_apu_page[256];
extern uint32_t s_sands_apu_gen;
static inline uint8_t *sands_apu_ptr(hwaddr addr)
{
    uint32_t a = (uint32_t)addr & 0x0FFFFFFFu, page = a >> 12;
    const SandsApuPage *e = &s_sands_apu_page[page & 255u];
    if (e->page == page && e->gen == __atomic_load_n(&s_sands_apu_gen, __ATOMIC_RELAXED))
        return e->host + (a & 4095u);
    return mcpx_apu_phys(addr);
}
''')
    return data


def page_cache(text):
    # The voice processor translates a bus address for every sample and
    # voice field: range checks, a call, and a shared lock for DMA tokens,
    # about a third of the audio thread. Keep each thread's last 256 page
    # translations (apu_page.inc); DMA table changes invalidate them all.
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected APU layout at {old!r}')
        text = text.replace(old, new)
    change('uint8_t *mcpx_apu_phys(uint64_t addr)\n{',
           'static uint8_t *sands_apu_phys_slow(uint64_t addr)\n{')
    change('    return g_apu_ram_ptr + (a & 0x03FFFFFFu);\n}\n',
           '    return g_apu_ram_ptr + (a & 0x03FFFFFFu);\n}\n#include "apu_page.inc"\n')
    change('''    AcquireSRWLockExclusive(&s_apu_dma_lock);
    token = xbox_apu_dma_map(&s_apu_dma, va);
    ReleaseSRWLockExclusive(&s_apu_dma_lock);''', '''    AcquireSRWLockExclusive(&s_apu_dma_lock);
    {
        uint32_t used = s_apu_dma.used, free_count = s_apu_dma.free_count;
        token = xbox_apu_dma_map(&s_apu_dma, va);
        if (used != s_apu_dma.used || free_count != s_apu_dma.free_count) sands_apu_pages_changed();
    }
    ReleaseSRWLockExclusive(&s_apu_dma_lock);''')
    change('''    AcquireSRWLockExclusive(&s_apu_dma_lock);
    xbox_apu_dma_unmap(&s_apu_dma, va, bytes);
    ReleaseSRWLockExclusive(&s_apu_dma_lock);''', '''    AcquireSRWLockExclusive(&s_apu_dma_lock);
    {
        uint32_t free_count = s_apu_dma.free_count;
        xbox_apu_dma_unmap(&s_apu_dma, va, bytes);
        if (free_count != s_apu_dma.free_count) sands_apu_pages_changed();
    }
    ReleaseSRWLockExclusive(&s_apu_dma_lock);''')
    # The map functions come before the translation: declare the hook early.
    change('static xbox_apu_dma_table s_apu_dma;\n',
           'static xbox_apu_dma_table s_apu_dma;\nstatic void sands_apu_pages_changed(void);\n')
    return text


def add_apu_vp_fast(text):
    # The voice processor translated a guest address for every sample of
    # every channel, and once more through the SGE table: about 28 % of the
    # APU thread on the first street. A voice's samples now take one
    # translation per 4 KiB page and a host pointer within it (the page cache
    # keeps whole pages; an SGE entry that is not page aligned keeps the old
    # path). Mixing a voice into its eight bins read the interleaved stereo
    # block, which the compiler would not vectorize; the channels are split
    # once. Results are bit for bit the same.
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected voice processor layout at {old[:60]!r}')
        text = text.replace(old, new)
    change("""    int adpcm_block_index = -1;
    uint32_t adpcm_block[36 * 2 / 4];""", """    int adpcm_block_index = -1;
    uint32_t sands_page = 0xFFFFFFFFu;   /* Sands: the page sands_host maps */
    uint8_t *sands_host = NULL;
    uint32_t adpcm_block[36 * 2 / 4];""")
    change("""            hwaddr addr;
            if (stream) {
                addr = segment_offset + cbo * block_size;
            } else {
                uint32_t linear_addr = ba + cbo * (uint32_t)block_size;
                addr = get_data_ptr(d->regs[NV_PAPU_VPSGEADDR], 0xFFFFFFFF,
                                    linear_addr);
            }
""", """            uint8_t *host;
            if (stream) {
                hwaddr addr = segment_offset + cbo * block_size;
                if ((uint32_t)(addr >> 12) != sands_page) {
                    sands_page = (uint32_t)(addr >> 12);
                    sands_host = sands_apu_ptr(addr & ~(hwaddr)4095);
                }
                host = sands_host + (addr & 4095);
            } else {
                uint32_t linear_addr = ba + cbo * (uint32_t)block_size;
                if ((linear_addr >> 12) != sands_page) {
                    hwaddr page = get_data_ptr(d->regs[NV_PAPU_VPSGEADDR], 0xFFFFFFFF,
                                               linear_addr & ~4095u);
                    if (page & 4095) {
                        sands_page = 0xFFFFFFFFu;
                        sands_host = sands_apu_ptr(get_data_ptr(d->regs[NV_PAPU_VPSGEADDR], 0xFFFFFFFF,
                                                                linear_addr)) - (linear_addr & 4095);
                    } else {
                        sands_page = linear_addr >> 12;
                        sands_host = sands_apu_ptr(page);
                    }
                }
                host = sands_host + (linear_addr & 4095);
            }
""")
    change("""                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_U8:
                    ival = ldub_phys(address_space_memory, addr);""", """                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_U8:
                    ival = *(uint8_t *)host;""")
    change("""                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S16:
                    ival = lduw_le_phys(address_space_memory, addr);""", """                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S16:
                    ival = *(uint16_t *)host;""")
    change("""                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S24:
                    ival = ldl_le_phys(address_space_memory, addr);""", """                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S24:
                    ival = *(uint32_t *)host;""")
    change("""                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S32:
                    ival = ldl_le_phys(address_space_memory, addr);""", """                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S32:
                    ival = *(uint32_t *)host;""")
    change("""                samples[sample_count][channel] = fval;
                addr += container_size;""", """                samples[sample_count][channel] = fval;
                host += container_size;""")
    change("""    /* Mix into bins */
    for (int b = 0; b < 8; b++) {""", """    /* Mix into bins */
    float sands_planar[2][NUM_SAMPLES_PER_FRAME];
    for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
        sands_planar[0][i] = samples[i][0];
        sands_planar[1][i] = samples[i][1];
    }
    for (int b = 0; b < 8; b++) {""")
    change("""        g *= attenuate(vol[b]) / hr;
        for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
            mixbins[bin[b]][i] += g * samples[i][b % channels];
        }""", """        g *= attenuate(vol[b]) / hr;
        {
            float *dst = mixbins[bin[b]];
            const float *src = sands_planar[b % channels];
            for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++)
                dst[i] += g * src[i];
        }""")
    return voice_wakes(text)


def change(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Unexpected APU layout at {old[:60]!r}')
    return text.replace(old, new)


def long_uptime(text, scale):
    # Both clocks multiplied the nanoseconds since power-on before dividing.
    # That overflows 64 bits 9223 s (2 h 33 min 43 s) after power-on: the time
    # jumped back by 18447 s, the frame thread slept for as long, and the game
    # waited forever for the sound chip to take a command (22 December).
    return change(text, f'count.QuadPart * {scale}LL / freq.QuadPart',
                  f'count.QuadPart / freq.QuadPart * {scale}LL'
                  f' + count.QuadPart % freq.QuadPart * {scale}LL / freq.QuadPart')


def voice_wakes(text):
    # The game locks and unlocks a voice around each of its changes, over 1000
    # times a second, and each time woke the frame thread from its wait for the
    # next block. Only an unlock matters, and only while that thread waits for
    # a voice; the flag changes under the chip's lock.
    text = change(text, '    qemu_cond_signal(&d->cond);\n    qemu_mutex_unlock(&d->lock);\n}\n\nstatic bool is_voice_locked(',
                  '    if (!lock && sands_voice_wanted) qemu_cond_signal(&d->cond);\n'
                  '    qemu_mutex_unlock(&d->lock);\n}\n\nstatic bool is_voice_locked(')
    text = change(text, 'static void voice_lock(MCPXAPUState *d, uint16_t v, bool lock)\n',
                  'int sands_voice_wanted;   /* the frame thread waits for a locked voice */\n'
                  'static void voice_lock(MCPXAPUState *d, uint16_t v, bool lock)\n')
    text = change(text, '''                while (is_voice_locked(d, v) && waits++ < 2)
                    qemu_cond_timedwait(&d->cond, &d->lock, 1);
''', '''                while (is_voice_locked(d, v) && waits++ < 2) {
                    sands_voice_wanted = 1;
                    qemu_cond_timedwait(&d->cond, &d->lock, 1);
                    sands_voice_wanted = 0;
                }
''')
    return text


def optimize(text):
    text = cache_values(voice_access(text))
    text = change(text, 'static volatile int s_vp_diag', 'volatile int s_vp_diag')
    text = change(text, 'static int voice_resample(MCPX',
                  '#include "apu_resample.inc"\n\nstatic int voice_resample(MCPX')
    return change(text, 'return resot_audio_resample(', 'return sands_resample(')


def extras(base, enabled=True):
    # A separate, instrumented reference VP. No hooks on the normal bus path.
    for name in ('apu_capture.h', 'apu_resample.inc', 'apu_voice.inc'):
        yield name, Path(__file__).with_name(name).read_bytes() if enabled else None
    if not enabled:
        yield 'apu_capture.c', None
        return
    text = change(base, 'static volatile int s_vp_diag', 'extern volatile int s_vp_diag')
    text = change(text, 'int sands_voice_wanted;', 'extern int sands_voice_wanted;')
    text = change(text, '#include "fpconv.h"', '#include "fpconv.h"\n#include "apu_capture.h"')
    text = change(text, 'memcpy(adpcm_block, mcpx_apu_phys(addr),',
                  'memcpy(adpcm_block, capture_ptr(addr, block_size),')
    text = change(text, '                switch (sample_size) {',
                  '''                capture_span(host, sample_size == 0 ? 1 : sample_size == 1 ? 2 : 4);
                switch (sample_size) {''')
    yield 'apu_capture.c', text.encode()


def frame_thread(text):
    # Priority of the frame thread, and what held it up (audio_thread.h).
    text = change(text, 'static void *mcpx_apu_frame_thread(void *arg)\n{', """extern void sands_audio_affinity(void);
extern void sands_audio_thread_start(void);
static void *mcpx_apu_frame_thread(void *arg)
{
    sands_audio_affinity();
    sands_audio_thread_start();""")
    text = change(text, 'static void throttle(MCPXAPUState *d)\n{', """extern void sands_audio_block_begin(void);
extern void sands_audio_block_end(int64_t us);
static void throttle(MCPXAPUState *d)
{""")
    text = change(text, '    if (s_apu_block_start_us && now_us - s_apu_block_start_us > s_apu_block_max_us)\n',
                  """    if (s_apu_block_start_us) sands_audio_block_end(now_us - s_apu_block_start_us);
    if (s_apu_block_start_us && now_us - s_apu_block_start_us > s_apu_block_max_us)
""")
    text = change(text, '    d->sleep_acc_us += (int)(s_apu_block_start_us - now_us);\n',
                  """    d->sleep_acc_us += (int)(s_apu_block_start_us - now_us);
    sands_audio_block_begin();
""")
    # The demo's loop waits while the front end is stopped; retail sent out silence.
    text = change(text, '#if RESOT_RUNTIME_DEMO\n        /* RE-SoT: DirectSound halts or traps the front end while it edits\n',
                  """#if RESOT_RUNTIME_DEMO || (defined(RESOT_LINUX) && RESOT_RUNTIME_RETAIL)
        /* RE-SoT: DirectSound halts or traps the front end while it edits
""")
    text = change(text, """            if (xcnt != NV_PAPU_SECTL_XCNTMODE_OFF && !g_test_tone.active
                && (fe & (NV_PAPU_FECTL_FEMETHMODE_TRAPPED
                          | NV_PAPU_FECTL_FEMETHMODE_HALTED))) {
""", """            extern int sands_audio_hold(int stopped, int64_t now_us);
            int stopped = xcnt != NV_PAPU_SECTL_XCNTMODE_OFF && !g_test_tone.active
                && (fe & (NV_PAPU_FECTL_FEMETHMODE_TRAPPED
                          | NV_PAPU_FECTL_FEMETHMODE_HALTED));
            if (sands_audio_hold(stopped, stopped ? qemu_clock_get_us(QEMU_CLOCK_REALTIME) : 0)) {
""")
    text = change(text, '                s_apu_late = 0;\n', """                extern void sands_audio_report(void);
                sands_audio_report();
                s_apu_late = 0;
""")
    # The chip goes to the title's threads when one of them waits for it
    # (sands_audio_hand_over in audio_thread.h).
    text = change(text, '        qemu_mutex_unlock(&d->lock);\n        SwitchToThread();\n        {\n',
                  """        extern int sands_audio_hand_over(int waiting, unsigned part);
        if (sands_audio_hand_over(__atomic_load_n(&s_apu_waiting, __ATOMIC_ACQUIRE), (unsigned)d->ep_frame_div)) {
            qemu_mutex_unlock(&d->lock);
            SwitchToThread();
""")
    text = change(text, 'extern void sands_audio_block_begin(void);\n',
                  'static int s_apu_waiting;   /* Sands: threads that want the chip now */\nextern void sands_audio_block_begin(void);\n')
    return change(text, '    qemu_mutex_lock(&d->lock);\n    mcpx_apu_dispatch_mmio(d, (hwaddr)addr, val, size, true);\n',
                  """    __atomic_fetch_add(&s_apu_waiting, 1, __ATOMIC_ACQ_REL);
    qemu_mutex_lock(&d->lock);
    __atomic_fetch_sub(&s_apu_waiting, 1, __ATOMIC_ACQ_REL);
    mcpx_apu_dispatch_mmio(d, (hwaddr)addr, val, size, true);
""")


def mixer_priority(text):
    # win32_compat.c kept the priority a thread asked for and did nothing
    # with it. The game asks once: for the thread that mixes its sound.
    text = change(text, '    int             priority;\n', '    int             priority;\n    int             ktid;   /* Sands: the kernel\'s id */\n')
    text = change(text, '    t_tid      = o->tid;\n#if defined(RESOT_LINUX)\n', """    t_tid      = o->tid;
#if defined(RESOT_LINUX)
    {
        /* SetThreadPriority may come before or after this: one of the two
         * sees both the id and the priority. */
        extern void sands_thread_priority(int tid, int priority);
        int ktid = (int)gettid(), asked;
        __atomic_store_n(&o->ktid, ktid, __ATOMIC_SEQ_CST);
        asked = __atomic_load_n(&o->priority, __ATOMIC_SEQ_CST);
        if (asked > 0) sands_thread_priority(ktid, asked);
    }
""")
    return change(text, """    if (o && o->kind == K_THREAD) o->priority = priority;
    return TRUE;   /* real RT priorities need privileges; tracked only */""",
                  """    if (o && o->kind == K_THREAD) {
        extern void sands_thread_priority(int tid, int priority);
        int ktid;
        __atomic_store_n(&o->priority, priority, __ATOMIC_SEQ_CST);
        ktid = __atomic_load_n(&o->ktid, __ATOMIC_SEQ_CST);
        if (ktid && priority > 0) sands_thread_priority(ktid, priority);
    }
    return TRUE;""")


def poll(text):
    # The game's sound thread asks whether it should stop by waiting for no
    # time at all, several times a millisecond. That took the kernel each time.
    text = change(text, '    if (timed) deadline_from_ms(ms, &ts);\n\n    pthread_mutex_lock(&o->lock);\n',
                  '    if (timed && ms) deadline_from_ms(ms, &ts);\n\n    pthread_mutex_lock(&o->lock);\n')
    return change(text, """        if (ready) break;

        /* An armed timer has its own deadline.""", """        if (ready) break;
        if (ms == 0) { result = WAIT_TIMEOUT; break; }

        /* An armed timer has its own deadline.""")


def thread_object_priority(text):
    # XAPI's SetThreadPriority passes the object it got for the handle. The
    # bridge took that guest address for a host thread, found none and did
    # nothing. Look the handle up where ObReferenceObjectByHandle left it.
    table = '        static struct { uint32_t token, va; } s_thread_objs[THREAD_OBJ_MAX];\n'
    text = change(text, table, '')
    text = change(text, 'static void bridge_ObReferenceObjectByHandle(void)\n{',
                  """static struct { uint32_t token, va; } s_thread_objs[64];
static void bridge_ObReferenceObjectByHandle(void)
{""")
    text = change(text, '        #define THREAD_OBJ_MAX 64\n', """        #define THREAD_OBJ_MAX 64
        _Static_assert(sizeof s_thread_objs / sizeof *s_thread_objs == THREAD_OBJ_MAX, "thread objects");
""")
    return change(text, 'static void bridge_KeSetBasePriorityThread(void)\n{\n', """static void bridge_KeSetBasePriorityThread(void)
{
    uint32_t object = STACK_ARG(0);
    for (int i = 0; object && i < (int)(sizeof s_thread_objs / sizeof *s_thread_objs); i++) {
        HANDLE h;
        if (s_thread_objs[i].va != object) continue;
        h = bridge_resolve_handle(s_thread_objs[i].token);
        if (!h || !GetThreadId(h)) break;
        g_eax = (uint32_t)xbox_KeSetBasePriorityThread(h, (LONG)STACK_ARG(1));
        return;
    }
""")


def capture_thread(text):
    # Specialize the loop at compile time. The only getenv is at thread entry.
    text = change(text, 'static void se_frame(MCPXAPUState *d)', '''
extern int sands_capture_init(void);
extern void sands_capture_frame(MCPXAPUState *, float [][NUM_SAMPLES_PER_FRAME]);

static inline __attribute__((always_inline)) void se_frame(MCPXAPUState *d, bool capture)''')
    text = change(text, '    mcpx_apu_vp_frame(d, mixbins);',
                  '''    if (capture) sands_capture_frame(d, mixbins);
    else mcpx_apu_vp_frame(d, mixbins);''')
    text = change(text, '            se_frame(d);', '            se_frame(d, capture);')
    text = change(text, 'static void *mcpx_apu_frame_thread(void *arg)',
                  'static inline __attribute__((always_inline)) void *sands_frame_loop(void *arg, bool capture)')
    return change(text, ' * Wait for idle / resume helpers', ''' * Select tracing once on entry to the APU thread. */
static void *mcpx_apu_frame_thread(void *arg)
{
    if (sands_capture_init()) return sands_frame_loop(arg, true);
    return sands_frame_loop(arg, false);
}

/* ============================================================
 * Wait for idle / resume helpers''')


def voice_access(text):
    # Avoid spilling the output index to the stack on every sample (A35).
    text = change(text, 'static int voice_get_samples(',
                  'static __attribute__((noinline)) int voice_get_samples(')
    # The generic accessors are still used by FE methods, list walks and
    # descriptors that cannot safely be addressed through a single page.
    for name in ('voice_get_mask', 'voice_set_mask'):
        typ = 'uint32_t' if name == 'voice_get_mask' else 'void'
        text = change(text, f'static {typ} {name}(',
                      f'static __attribute__((noinline)) {typ} {name}(')
    for name in ('voice_step_envelope', 'voice_get_samples', 'voice_process'):
        start = text.index('\n{\n', text.index(' ' + name + '(')) + 3
        end = text.index('\n}', start)
        body = text[start:end].replace('voice_get_mask(', 'sands_get(desc, ')
        body = body.replace('voice_set_mask(', 'sands_set(desc, ')
        text = (text[:start] + '    uint8_t *desc = sands_descriptor(d, v);\n'
                + body + text[end:])
    text = change(text, 'static float voice_step_envelope(',
                  '#include "apu_voice.inc"\n\nstatic float voice_step_envelope(')
    return change(text, '            for (unsigned int channel = 0; channel < channels; channel++) {',
                  '''            if (sands_page != UINT32_MAX && samples_per_block == channels &&
                sample_size <= 1 && container_size == sample_size + 1) {
                unsigned available = (4096 - (host - sands_host)) >> (sample_size + stereo);
                unsigned n = MIN(available, ebo - cbo + 1);
                n = MIN(n, (unsigned)(num_samples_requested - sample_count));
                if (n) {
                    sands_pcm(samples + sample_count, host, n, stereo, sample_size == 1);
                    sample_count += n - 1;
                    cbo += n - 1;
                    continue;
                }
            }

            for (unsigned int channel = 0; channel < channels; channel++) {''')


def cache_values(text):
    # The VP has one writer. Same FP environment and the same powf call
    # for each of the 4095 non-muted attenuation codes (all results > 0).
    text = change(text,
                  '    return (vol == 0xFFF) ? 0.0f : powf(10.0f, vol / (64.0f * -20.0f));',
                  '''    static float gain[4096];
    if (vol == 0xFFF) return 0.0f;
    if (!gain[vol]) gain[vol] = powf(10.0f, vol / (64.0f * -20.0f));
    return gain[vol];''')
    # Each iteration now finishes the block or the pull, so there is no
    # previous block to look up inside the loop.
    text = change(text, '    int adpcm_block_index = -1;\n', '')
    text = change(text, '    int16_t adpcm_decoded[65 * 2];', '    int16_t fallback[65 * 2];')
    text = change(text, '''            if (adpcm_block_index != (int)block_index) {
                uint32_t linear_addr = block_index * (uint32_t)block_size;''',
                  '''            uint32_t linear_addr = block_index * (uint32_t)block_size;
            const uint8_t *src = NULL;
            /* An aligned SGE makes the guest and bus page boundaries agree.
             * Keep the original reads for split blocks and streams. */
            if (!stream && samples_per_block == channels) {
                uint32_t addr = ba + linear_addr;
                unsigned offset = addr & 4095;
                if (offset + block_size <= 4096) {
                    if (sands_page != addr >> 12) {
                        hwaddr page = get_data_ptr(d->regs[NV_PAPU_VPSGEADDR], UINT32_MAX,
                                                   addr & ~4095u);
                        sands_host = sands_stable(page, 4096, true);
                        sands_page = sands_host ? addr >> 12 : UINT32_MAX;
                    }
                    if (sands_host) src = sands_host + offset;
                }
            }
            if (!src) {
                src = (const uint8_t *)adpcm_block;''')
    return change(text, '''                adpcm_decode_block(adpcm_decoded, (uint8_t *)adpcm_block,
                                   block_size, channels);
                adpcm_block_index = block_index;
            }

            samples[sample_count][0] =
                int16_to_float(adpcm_decoded[block_position * channels]);
            if (stereo) {
                samples[sample_count][1] = int16_to_float(
                    adpcm_decoded[block_position * channels + 1]);
            }''',
                  '''            }
            const int16_t *pcm = sands_decode(v, src, block_size, channels, fallback);
            unsigned n = MIN(ADPCM_SAMPLES_PER_BLOCK - block_position, ebo - cbo + 1);
            n = MIN(n, (unsigned)(num_samples_requested - sample_count));
            sands_pcm(samples + sample_count, (const uint8_t *)(pcm + block_position * channels),
                      n, stereo, true);
            sample_count += n - 1;
            cbo += n - 1;
            continue;''')
