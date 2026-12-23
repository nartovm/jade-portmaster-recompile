"""The direct path's records on the title thread (nv2a_direct.inc)."""


def optimize(text):
    def change(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError(f'Unexpected direct path {old[:70]!r}')
        text = text.replace(old, new)

    # Records whose words never changed on any map were compared on every
    # draw: 540 KB of the title's and 540 KB of ours a frame on the wall.
    change('#define NV_DIRECT_SLOTS 16384\n',
           '#include "slots.h"\n#include "writetrack.h"\n#define NV_DIRECT_SLOTS 16384\n')
    change('    volatile long pending;\n} NvDirectRecord;', '    volatile long pending;\n    SandsBlock track;\n} NvDirectRecord;')
    change('    volatile long pending;\n} NvDirectPb;', '    volatile long pending;\n    SandsBlock track;\n} NvDirectPb;')
    change('/* Every live record goes to the dead list;', '''/* Sands: whether the title's words are still those of the record. Pages that
 * stay the same are closed for writing and then not read (writetrack.h). */
static int direct_same(SandsBlock *k, uint32_t va, const void *kept, const void *guest, uint32_t bytes)
{
    const SandsTrack *t = &g_sands_heap_track;
    if (t->view[0] && va >= t->base && va - t->base < SANDS_TRACK_BYTES && bytes <= SANDS_TRACK_BYTES - (va - t->base))
        return sands_track_equal(&g_sands_heap_track, k, va, kept, bytes);
    return !memcmp(kept, guest, bytes);
}

/* Every live record goes to the dead list;''')
    change('    if (r && memcmp(r->indices, guest, (size_t)count * 2)) {',
           '    if (r && !direct_same(&r->track, indices_va, r->indices, guest, count * 2)) {')
    change('    if (r && memcmp(r->data, guest, (size_t)words * 4)) {',
           '    if (r && !direct_same(&r->track, va, r->data, guest, words * 4)) {')
    change('void nv2a_direct_flip_wait(void)\n{\n', '''void nv2a_direct_flip_wait(void)
{
    __atomic_store_n(&g_sands_heap_track.frame, g_sands_heap_track.frame + 1, __ATOMIC_RELEASE);
''')

    # Slots: the last one returned goes out first (slots.h); records of up to
    # 1 KB take a buffer from a second stack instead of malloc and free.
    change('static struct { uint32_t prim, words; uint32_t *data; uint32_t inline_words[NV_DIRECT_UP_INLINE]; } s_direct_up[NV_DIRECT_UP_SLOTS];\n'
           'static uint32_t s_direct_up_free[NV_DIRECT_UP_SLOTS];\n'
           'static volatile LONG s_direct_up_head, s_direct_up_tail;   /* title takes at head, executor returns at tail */\n',
           '''static struct { _Alignas(64) uint32_t prim, words; uint32_t *data; uint32_t inline_words[NV_DIRECT_UP_INLINE]; } s_direct_up[NV_DIRECT_UP_SLOTS];
static SandsSlots s_direct_up_slots;
#define NV_DIRECT_BIG_SLOTS 4096
#define NV_DIRECT_BIG_WORDS 256
static _Alignas(64) uint32_t s_direct_big[NV_DIRECT_BIG_SLOTS][NV_DIRECT_BIG_WORDS];
static SandsSlots s_direct_big_slots;
''')
    change('            for (uint32_t i = 0; i < NV_DIRECT_UP_SLOTS; i++) s_direct_up_free[i] = i;\n', '')
    change('            s_direct_up_tail = NV_DIRECT_UP_SLOTS;\n', '')
    change('''    uint32_t *data, t;
    LONG head;
    if (!words''', '''    uint32_t *data = NULL, t;
    if (!words''')
    start = text.index('    /* One title thread in practice; the exchange keeps a second D3D caller safe. */\n')
    last = '    data = words <= NV_DIRECT_UP_INLINE ? s_direct_up[t].inline_words : (uint32_t *)malloc((size_t)words * 4);\n'
    change(text[start:text.index(last) + len(last)], '''    t = sands_slot_take(&s_direct_up_slots, s_direct_up, sizeof s_direct_up[0], NV_DIRECT_UP_SLOTS);
    if (t == SANDS_SLOTS_NONE) { s_direct_up_refused++; return NULL; }
    if (words <= NV_DIRECT_UP_INLINE) data = s_direct_up[t].inline_words;
    else {
        if (words <= NV_DIRECT_BIG_WORDS) {
            uint32_t big = sands_slot_take(&s_direct_big_slots, s_direct_big, sizeof s_direct_big[0], NV_DIRECT_BIG_SLOTS);
            if (big != SANDS_SLOTS_NONE) data = s_direct_big[big];
        }
        if (!data) data = (uint32_t *)malloc((size_t)words * 4);
    }
''')
    change('''    if (data != s_direct_up[token].inline_words) free(data);
    s_direct_up_free[(uint32_t)s_direct_up_tail % NV_DIRECT_UP_SLOTS] = token;
    MemoryBarrier();
    InterlockedExchange(&s_direct_up_tail, s_direct_up_tail + 1);
''', '''    if (data != s_direct_up[token].inline_words) {
        uintptr_t big = ((uintptr_t)data - (uintptr_t)s_direct_big) / sizeof s_direct_big[0];
        if (big < NV_DIRECT_BIG_SLOTS)
            sands_slot_give(&s_direct_big_slots, s_direct_big, sizeof s_direct_big[0], (uint32_t)big);
        else free(data);
    }
    sands_slot_give(&s_direct_up_slots, s_direct_up, sizeof s_direct_up[0], token);
''')

    # The executor reads an unbroken chain of cold records: token, slot,
    # record, words. It asks for those of the next commands ahead of time.
    methods = ('FOG FIXED_COMBINER VIEWPORT PROGRAM CONSTANTS COMBINER BUMP IMMEDIATE CLIP CLEAR '
               'PACKETS VERTEX_STATE TEXTURE SURFACE UP').split()
    change('/* Executor thread: what the copied words would have done.', '''/* Sands: the methods whose parameter is a slot of s_direct_up, a bit each from 0x1F7C on. */
#define SANDS_AHEAD(m) (1ull << ((m) - NV097_RESOT_DIRECT_PUSHBUFFER) / 4)
#define SANDS_AHEAD_SLOTS (''' + ' | '.join(f'SANDS_AHEAD(NV097_RESOT_DIRECT_{m})' for m in methods) + ''')
static inline void direct_ahead_lines(const volatile void *p, size_t bytes)
{
    for (size_t at = 0; at < bytes; at += 64) __builtin_prefetch((const char *)p + at);
}

/* Executor thread: `w` is the second command from here, and six words from it
 * are readable. They may be past PUT, words of an older lap: nothing is done
 * with them but prefetching, and a slot that holds a pointer holds a record
 * that is alive, for only this thread frees them. */
void sands_direct_ahead(const uint32_t *w)
{
    uint32_t m = w[2] & 0x1FFCu, token = w[3];
    if ((w[2] & ~0x1FFCu) == 0x00040000u && m >= NV097_RESOT_DIRECT_PUSHBUFFER) {
        if (SANDS_AHEAD(m) & SANDS_AHEAD_SLOTS) {
            if (token < NV_DIRECT_UP_SLOTS) direct_ahead_lines(&s_direct_up[token], 192);
        } else if (m == NV097_RESOT_DIRECT_RUN) {
            if (token < NV_DIRECT_SLOTS) __builtin_prefetch((const void *)&s_direct_slot[token]);
        } else if (m == NV097_RESOT_DIRECT_PUSHBUFFER) {
            if (token < NV_DIRECT_PB_SLOTS) __builtin_prefetch((const void *)&s_direct_pb_slot[token]);
        }
    }
    m = w[0] & 0x1FFCu; token = w[1];
    if ((w[0] & ~0x1FFCu) == 0x00040000u && m >= NV097_RESOT_DIRECT_PUSHBUFFER) {
        if (SANDS_AHEAD(m) & SANDS_AHEAD_SLOTS) {
            if (token < NV_DIRECT_UP_SLOTS) {
                const uint32_t *data = s_direct_up[token].data;
                if (data && data != s_direct_up[token].inline_words) direct_ahead_lines(data, 256);
                else if (s_direct_up[token].words > 44) direct_ahead_lines(&s_direct_up[token].inline_words[44], 128);
            }
        } else if (m == NV097_RESOT_DIRECT_RUN) {
            const NvDirectRecord *r = token < NV_DIRECT_SLOTS ? s_direct_slot[token] : NULL;
            if (r) direct_ahead_lines(r, sizeof *r);
        } else if (m == NV097_RESOT_DIRECT_PUSHBUFFER) {
            const NvDirectPb *r = token < NV_DIRECT_PB_SLOTS ? s_direct_pb_slot[token] : NULL;
            if (r) direct_ahead_lines(r, sizeof *r);
        }
    }
}

/* Executor thread: what the copied words would have done.''')
    change('    for (uint32_t k = 0; k < r->nruns; k++) {\n        const NvDirectPbRun *run = &r->runs[k];\n        if (run->draw < 0) {\n',
           '''    for (uint32_t k = 0; k < r->nruns; k++) {
        const NvDirectPbRun *run = &r->runs[k];
        if (k + 1 < r->nruns) {
            if (run[1].draw >= 0) direct_ahead_lines(&r->draws[run[1].draw], sizeof r->draws[0]);
            else direct_ahead_lines(r->data + run[1].at, 128);
        }
        if (run->draw < 0) {
''')

    # draw_primitive only reads the indices, and only until it returns; those
    # of a mesh already in video memory it does not read at all.
    change('            memcpy(s_gpu.idx, d->indices, (size_t)d->draw.count * sizeof s_gpu.idx[0]);\n',
           '            s_gpu.idx = d->indices;\n')
    change('    memcpy(s_gpu.idx, r->indices, (size_t)d->count * sizeof s_gpu.idx[0]);\n', '    s_gpu.idx = r->indices;\n')
    change('            g_nv2a_direct_draw = NULL;\n            s_gpu.prim = 0;\n',
           '            g_nv2a_direct_draw = NULL;\n            s_gpu.idx = s_gpu_idx;\n            s_gpu.prim = 0;\n')
    change('    g_nv2a_direct_draw = NULL;\n    s_direct_draws++;',
           '    g_nv2a_direct_draw = NULL;\n    s_gpu.idx = s_gpu_idx;\n    s_direct_draws++;')
    return text


def indices(text):
    """nv2a_pb_exec.c: the batch's indices are its own or a record's."""
    head = 'static struct {\n    VertexAttr attr[NV_VERTEX_ATTRS];\n'
    start = text.index(head)
    end = text.index('} s_gpu;\n', start)
    body = text[start:end]
    field = '    uint16_t   idx[NV_MAX_INDICES];\n'
    if text.count(head) != 1 or body.count(field) != 1 or 'sizeof s_gpu.idx)' in text or 'sizeof s_gpu)' in text:
        raise ValueError('Unexpected s_gpu')
    body = body.replace(field, '    uint16_t  *idx;                     /* Sands: s_gpu_idx, or a direct record\'s own */\n')
    return (text[:start] + 'static uint16_t s_gpu_idx[NV_MAX_INDICES];\n' + body + '} s_gpu = {.idx = s_gpu_idx};\n' +
            text[end + len('} s_gpu;\n'):])


def scan(text):
    """pb_scan_to in nv2a_pb_scan.c: records of the next commands (sands_direct_ahead)."""
    old = '''            /* RE-SoT: PUT can be behind va across a ring jump. Only a PUT
'''
    if text.count(old) != 1:
        raise ValueError('Unexpected pb_scan_to payload')
    text = text.replace(old, '''            if ((w & ~0x1FFCu) == 0x00040000u && method >= 0x1F7Cu && s_exec_enabled &&
                va < XBOX_CONTIG_BASE + 0x04000000u - 64)
                sands_direct_ahead((const uint32_t *)(mem + va) + 1);
''' + old)
    return text.replace('static void pb_scan_to(', 'void sands_direct_ahead(const uint32_t *w);\nstatic void pb_scan_to(', 1)


# guest_vmem.c: pages change hands without a store.
def heap(text):
    for old, new in [
        ('#include "guest_vmem.h"\n', '#include "guest_vmem.h"\n#include "writetrack.h"\n'),
        ('    if (!VirtualAlloc(host, (SIZE_T)(end - start), MEM_COMMIT, PAGE_READWRITE)) {\n',
         '    /* Sands: a commit opens closed pages without a fault. */\n'
         '    void *done;\n'
         '    sands_track_io_begin(&g_sands_heap_track, host, end - start);\n'
         '    done = VirtualAlloc(host, (SIZE_T)(end - start), MEM_COMMIT, PAGE_READWRITE);\n'
         '    sands_track_io_end(&g_sands_heap_track);\n'
         '    if (!done) {\n'),
        ('    for (p = page_index(start); p < page_index(end); ++p) {\n'
         '        if (s_pages[p].state == MEM_COMMIT_FLAG)\n',
         '    /* Sands: once instead of a fault for each run of closed pages. */\n'
         '    sands_track_io_begin(&g_sands_heap_track, (void *)((uintptr_t)start + (uintptr_t)s_offset), end - start);\n'
         '    sands_track_io_end(&g_sands_heap_track);\n'
         '    for (p = page_index(start); p < page_index(end); ++p) {\n'
         '        if (s_pages[p].state == MEM_COMMIT_FLAG)\n'),
        ('    fprintf(stderr, "  Extended VMA: reserved %u MB at %p',
         '    {\n'
         '        const char *e = getenv("SANDS_WRITE_TRACK");\n'
         "        if (!(e && *e == '0') && bytes >= SANDS_TRACK_BYTES && sands_track_init(&g_sands_heap_track, host, NULL, s_lo))\n"
         '            fprintf(stderr, "[SANDS] index lists and pushbuffers that stay the same are watched, not read again\\n");\n'
         '    }\n'
         '    fprintf(stderr, "  Extended VMA: reserved %u MB at %p'),
    ]:
        if text.count(old) != 1:
            raise ValueError(f'Unexpected guest_vmem.c {old[:60]!r}')
        text = text.replace(old, new)
    return text


def protect(text):
    """NtProtectVirtualMemory in kernel_bridge.c."""
    old = '    if (VirtualProtect(XBOX_TO_NATIVE(base_va), size, (DWORD)new_prot, &old)) {\n'
    include = '#include "kernel.h"\n'
    if text.count(old) != 1 or text.count(include) != 1:
        raise ValueError('Unexpected NtProtectVirtualMemory')
    text = text.replace(include, include + '#include "writetrack.h"\n')
    return text.replace(old, '''    /* Sands: open watched pages first, so that none stays noted as closed. */
    sands_track_io_begin(&g_sands_track, XBOX_TO_NATIVE(base_va), size);
    sands_track_io_end(&g_sands_track);
    sands_track_io_begin(&g_sands_heap_track, XBOX_TO_NATIVE(base_va), size);
    sands_track_io_end(&g_sands_heap_track);
''' + old)
