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

    # The strips of a recorded mesh as one draw (pb_join.h).
    change('/* Title thread. The words as packets: only plain method headers', '''/* Sands: draws of a record with no command between them become one. The
 * records of the others stay empty until the list itself goes. */
static uint64_t s_direct_pb_joined;
static void direct_pb_join(NvDirectPb *r)
{
    static int on = -1;
    uint32_t to = 0;
    if (on < 0) { const char *e = getenv("SANDS_PB_JOIN"); on = !(e && *e == '0'); }
    if (!on) return;
    for (uint32_t k = 0, end; k < r->nruns; k = end) {
        NvDirectPbRun run = r->runs[k];
        end = k + 1;
        if (run.draw >= 0) {
            NvDirectDraw *first = &r->draws[run.draw].draw;
            uint32_t most = sands_join_count(first->prim, first->count);
            for (uint32_t more; most && end < r->nruns && r->runs[end].draw >= 0; most += more, end++) {
                const NvDirectDraw *next = &r->draws[r->runs[end].draw].draw;
                more = sands_join_count(next->prim, next->count);
                if (!more || most + more > SANDS_JOIN_INDICES) break;
            }
            uint16_t *list = end > k + 1 ? (uint16_t *)malloc((size_t)most * 2) : NULL;
            uint32_t n = 0;
            if (list) for (uint32_t j = k; j < end; j++) {
                const NvDirectPbDraw *d = &r->draws[r->runs[j].draw];
                n += sands_join_fill(list + n, d->draw.prim, d->indices, d->draw.count);
            }
            if (n) {
                for (uint32_t j = k; j < end; j++) {
                    NvDirectPbDraw *d = &r->draws[r->runs[j].draw];
                    if (d->draw.lo < first->lo) first->lo = d->draw.lo;
                    if (d->draw.hi > first->hi) first->hi = d->draw.hi;
                    free(d->indices); d->indices = NULL;
                }
                first->prim = NV_PRIM_TRIANGLES; first->count = n;
                r->draws[run.draw].indices = list;
                run.end = r->runs[end - 1].end;
                s_direct_pb_joined += end - k - 1;
            } else { free(list); end = k + 1; }
        }
        r->runs[to++] = run;
    }
    r->nruns = to;
}

/* Title thread. The words as packets: only plain method headers''')
    change('    r->ndraws = draws;\n    return r;\n', '    r->ndraws = draws;\n    direct_pb_join(r);\n    return r;\n')
    change('#include "slots.h"\n', '#include "slots.h"\n#include "pb_join.h"\n')
    change('"%llu not plain packets, %llu table full\\n",\n', '"%llu not plain packets, %llu table full; %llu strips joined\\n",\n')
    change('(unsigned long long)s_direct_pb_refused, (unsigned long long)s_direct_pb_full);',
           '(unsigned long long)s_direct_pb_refused, (unsigned long long)s_direct_pb_full, (unsigned long long)s_direct_pb_joined);')

    # draw_primitive only reads the indices, and only until it returns; those
    # of a mesh already in video memory it does not read at all.
    change('            memcpy(s_gpu.idx, d->indices, (size_t)d->draw.count * sizeof s_gpu.idx[0]);\n',
           '            s_gpu.idx = d->indices;\n')
    change('    memcpy(s_gpu.idx, r->indices, (size_t)d->count * sizeof s_gpu.idx[0]);\n', '    s_gpu.idx = r->indices;\n')
    change('            g_nv2a_direct_draw = NULL;\n            s_gpu.prim = 0;\n',
           '            g_nv2a_direct_draw = NULL;\n            s_gpu.idx = s_gpu_idx;\n            s_gpu.prim = 0;\n')
    change('    g_nv2a_direct_draw = NULL;\n    s_direct_draws++;',
           '    g_nv2a_direct_draw = NULL;\n    s_gpu.idx = s_gpu_idx;\n    s_direct_draws++;')
    return records(text)


def records(text):
    """The records themselves, one after another (records.h)."""
    def change(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError(f'Unexpected record {old[:70]!r}: {text.count(old)}')
        text = text.replace(old, new)

    # What the executor asks about a token: a record of the ring or a slot.
    change('static SandsSlots s_direct_big_slots;\n', """static SandsSlots s_direct_big_slots;
/* Sands: the slots serve a full ring and a thread that is not the one that flips. */
static _Alignas(4096) uint8_t s_records_memory[SANDS_RECORDS_BYTES];
static SandsRecords s_records;
static _Thread_local char s_records_mine;
static const void *s_records_writer;
static uint64_t s_records_count, s_records_words;
static inline uint32_t *direct_data(uint32_t token)
{
    if (token & SANDS_RECORDS_TOKEN) return sands_records_at(&s_records, token)->data;
    return token < NV_DIRECT_UP_SLOTS ? s_direct_up[token].data : NULL;
}
static inline uint32_t direct_words(uint32_t token)
{
    return token & SANDS_RECORDS_TOKEN ? sands_records_at(&s_records, token)->words : s_direct_up[token].words;
}
static inline uint32_t direct_prim(uint32_t token)
{
    return token & SANDS_RECORDS_TOKEN ? sands_records_at(&s_records, token)->prim : s_direct_up[token].prim;
}
""")
    change('#include "slots.h"\n', '#include "slots.h"\n#include "records.h"\n')
    change('token >= NV_DIRECT_UP_SLOTS || !s_direct_up[token].data)', '!direct_data(token))', 7)
    change('    data = s_direct_up[token].data;\n', '    data = direct_data(token);\n', 6)
    change('    data = s_direct_up[token].data\n', '    data = direct_data(token)\n')
    change('    s_gpu.prim = s_direct_up[token].prim;\n', '    s_gpu.prim = direct_prim(token);\n')
    change('    s_gpu.inline_count = s_direct_up[token].words;\n', '    s_gpu.inline_count = direct_words(token);\n')
    change('    words = s_direct_up[token].words;\n', '    words = direct_words(token);\n')
    change('i < s_direct_up[token].words;', 'i < words;')
    change('    uint32_t *data;\n    DIRECT_SLOT("immediate");\n', '    uint32_t *data, words;\n    DIRECT_SLOT("immediate");\n    words = direct_words(token);\n')
    change('data + 1, s_direct_up[token].words - 1)', 'data + 1, direct_words(token) - 1)', 2)
    # The title's side.
    change('    if (!words || words > NV_MAX_INLINE) { s_direct_up_refused++; return NULL; }\n',
           """    if (!words || words > NV_MAX_INLINE) { s_direct_up_refused++; return NULL; }
    if (s_records_writer == &s_records_mine &&
        (data = sands_records_take(&s_records, prim, words, &s_direct_flips_done, token))) {
        s_records_count++; s_records_words += words;
        return data;
    }
""")
    change('    s_direct_up[token].words = words;   /* before its token is written */\n',
           """    if (token & SANDS_RECORDS_TOKEN) sands_records_at(&s_records, token)->words = words;
    else s_direct_up[token].words = words;   /* before its token is written */
""")
    change('static void direct_slot_free(uint32_t token, uint32_t *data)\n{\n',
           'static void direct_slot_free(uint32_t token, uint32_t *data)\n{\n    if (token & SANDS_RECORDS_TOKEN) return; /* its frame goes as a whole */\n')
    change('    InterlockedIncrement(&s_direct_flips_issued);\n', """    if (!s_records_writer) {
        const char *e = getenv("SANDS_RECORDS"); /* 0: slots, as before */
        s_records.base = s_records_memory;
        s_records_writer = e && *e == '0' ? (const void *)&s_records : &s_records_mine;
    }
    {
        uint32_t flip = (uint32_t)InterlockedIncrement(&s_direct_flips_issued);
        if (s_records_writer == &s_records_mine) sands_records_mark(&s_records, flip, (uint32_t)s_direct_flips_done);
    }
""")
    change('    /* What the draws last saw: a wrong token shows here', """    if (s_direct_flips_done > 0)
        fprintf(stderr, "[DIRECT] records in a ring: %llu a flip, %llu KB a flip, %u found no room\\n",
            (unsigned long long)(s_records_count / (uint32_t)s_direct_flips_done),
            (unsigned long long)(s_records_words * 4 / 1024 / (uint32_t)s_direct_flips_done), s_records.full);
    /* What the draws last saw: a wrong token shows here""")
    return text


STATE = r"""/* Sands: the state commands of a record, worked out once (pb_state.h). The words of
 * the state have numbers: those of s_gpu from color_offset on, then three of s_hw. */
#define SANDS_STATE(field) ((uint32_t)((offsetof(__typeof__(s_gpu), field) - offsetof(__typeof__(s_gpu), color_offset)) / 4))
enum { SANDS_STATE_HW = SANDS_PB_WORDS - 3, SANDS_STATE_STAGES = 0xFFFF, SANDS_STATE_UNUSED = 0x10000, SANDS_STATE_NONE };
_Static_assert((sizeof s_gpu - offsetof(__typeof__(s_gpu), color_offset)) / 4 <= SANDS_STATE_HW, "the state has more words");
_Static_assert(offsetof(__typeof__(s_hw), front_face) - offsetof(__typeof__(s_hw), cull_enable) == 8, "culling is not three words");

static inline SandsWord *sands_state_word(uint32_t at)
{
    return (SandsWord *)(at < SANDS_STATE_HW ? (void *)&s_gpu.color_offset : (void *)&s_hw.cull_enable) +
           (at < SANDS_STATE_HW ? at : at - SANDS_STATE_HW);
}

/* The word a method sets, if that is all it does (nv2a_pb_exec_method). SET_COMBINER_CONTROL
 * also marks the combiners as seen. The renderer has no use for the depth offsets of
 * polygons and for the depth clamp: those are counted as unhandled there. */
static uint32_t sands_state_of(uint32_t m)
{
    switch (m) {
    case NV097_SET_SURFACE_FORMAT: case NV097_RESOT_DIRECT_FORMAT: return SANDS_STATE(format);
    case NV097_SET_SURFACE_COLOR_OFFSET: case NV097_RESOT_DIRECT_COLOR: return SANDS_STATE(color_offset);
    case NV097_SET_COLOR_CLEAR_VALUE: return SANDS_STATE(clear_color);
    case NV097_SET_BLEND_ENABLE: return SANDS_STATE(blend_enable);
    case NV097_SET_BLEND_EQUATION: return SANDS_STATE(blend_equation);
    case NV097_SET_BLEND_COLOR: return SANDS_STATE(blend_color);
    case NV097_SET_BLEND_FUNC_SFACTOR: return SANDS_STATE(blend_sfactor);
    case NV097_SET_BLEND_FUNC_DFACTOR: return SANDS_STATE(blend_dfactor);
    case 0x0358: return SANDS_STATE(color_mask);
    case 0x0288: return SANDS_STATE(rc.final0);
    case 0x028C: return SANDS_STATE(rc.final1);
    case 0x1E20: return SANDS_STATE(rc.final_c0);
    case 0x1E24: return SANDS_STATE(rc.final_c1);
    case 0x1E60: return SANDS_STATE(rc.control);
    case 0x1E70: case NV097_RESOT_DIRECT_STAGES: return SANDS_STATE(rc.stage_program);
    case 0x17F8: return SANDS_STATE(clip_plane_mode);
    case 0x0300: return SANDS_STATE(alpha_test);
    case 0x033C: return SANDS_STATE(alpha_func);
    case 0x0340: return SANDS_STATE(alpha_ref);
    case 0x02A4: return SANDS_STATE(fog_enable);
    case 0x02A8: case NV097_RESOT_DIRECT_FOG_COLOR: return SANDS_STATE(fog_color);
    case 0x029C: return SANDS_STATE(fog_mode);
    case 0x09C0: return SANDS_STATE(fog_param[0]);
    case 0x09C4: return SANDS_STATE(fog_param[1]);
    case 0x030C: case NV097_RESOT_DIRECT_DEPTH_TEST: return SANDS_STATE(depth_test);
    case 0x0354: return SANDS_STATE(depth_func);
    case 0x035C: return SANDS_STATE(depth_mask);
    case 0x0214: return SANDS_STATE(zeta_offset);
    case 0x1D8C: return SANDS_STATE(zstencil_clear);
    case 0x0308: return SANDS_STATE_HW;                                       /* cull_enable, */
    case 0x039C: return SANDS_STATE_HW + 1;                                   /* cull_face, */
    case 0x03A0: case NV097_RESOT_DIRECT_FRONT: return SANDS_STATE_HW + 2;    /* front_face */
    case 0x0338: case 0x0384: case 0x0388: case 0x1D78: return SANDS_STATE_UNUSED;
    default: break;
    }
    if (m >= 0x0260 && m < 0x0280) return SANDS_STATE(rc.alpha_icw) + (m - 0x0260) / 4;
    if (m >= 0x0AC0 && m < 0x0AE0) return SANDS_STATE(rc.color_icw) + (m - 0x0AC0) / 4;
    if (m >= 0x1E40 && m < 0x1E60) return SANDS_STATE(rc.color_ocw) + (m - 0x1E40) / 4;
    if (m >= 0x0AA0 && m < 0x0AC0) return SANDS_STATE(rc.alpha_ocw) + (m - 0x0AA0) / 4;
    if (m >= 0x0A60 && m < 0x0A80) return SANDS_STATE(rc.factor0) + (m - 0x0A60) / 4;
    if (m >= 0x0A80 && m < 0x0AA0) return SANDS_STATE(rc.factor1) + (m - 0x0A80) / 4;
    return SANDS_STATE_NONE;
}

/* What the packets [at, end) leave in the state. 0: a command among them does more than that.
 * A register of a texture stage sets some of its words: tex_stage_set runs on two stages
 * that differ in every bit, and where they end up the same is what it has set. */
static int direct_state_of(const uint32_t *w, uint32_t at, uint32_t end, SandsPbState *s)
{
    extern uint32_t xbox_ContiguousAllocatedBytes(void);
    enum { WORDS = sizeof(Texture) / 4, VALID = offsetof(Texture, valid) / 4 };
    union { Texture t[4]; uint32_t w[4][WORDS]; } low, high;
    uint32_t stages = 0;
    memset(s, 0, sizeof *s); memset(&low, 0, sizeof low); memset(&high, 0xFF, sizeof high);
    while (at < end) {
        const uint32_t h = w[at++], count = (h >> 18) & 0x7FFu;
        const int noninc = (h & 0xE0000000u) == 0x40000000u;
        if ((h >> 13) & 7u) return 0;
        for (uint32_t i = 0; i < count; i++, at++) {
            const uint32_t m = (h & 0x1FFCu) + (noninc ? 0 : i * 4), v = w[at];
            if (m >= NV_TEX_FIRST && m <= NV_TEX_LAST) {
                const uint32_t k = (m - NV_TEX_FIRST) / 0x40, reg = NV_TEX_FIRST + ((m - NV_TEX_FIRST) & 0x3F);
                /* An address the title has not allocated yet may mean another place later. */
                if ((reg == NV097_SET_TEXTURE_OFFSET || reg == NV097_SET_TEXTURE_PALETTE) &&
                    v >= xbox_ContiguousAllocatedBytes()) return 0;
                tex_stage_set(&low.t[k], reg, v);
                tex_stage_set(&high.t[k], reg, v);
                stages |= 1u << k;
            } else if (m != 0x0100 || v) {                          /* not an empty command */
                const uint32_t to = sands_state_of(m);
                if (to == SANDS_STATE_NONE) return 0;
                if (to != SANDS_STATE_UNUSED) sands_pb_set(s, to, v);
                if (m == 0x1E60) sands_pb_set(s, SANDS_STATE(rc_seen), 1);
            }
        }
    }
    for (uint32_t k = 0; k < 4; k++)
        for (uint32_t i = 0; stages >> k & 1 && i < WORDS; i++)
            if (i != VALID && low.w[k][i] == high.w[k][i])
                sands_pb_set(s, SANDS_STATE(texs) + k * WORDS + i, low.w[k][i]);
    return 1;
}

/* The stages whose `valid` depends on a word that is set. */
static uint32_t direct_state_stages(const SandsPbState *s)
{
    static const uint8_t of[] = {offsetof(Texture, offset) / 4, offsetof(Texture, width) / 4, offsetof(Texture, height) / 4,
                                 offsetof(Texture, pitch) / 4, offsetof(Texture, color) / 4};
    uint32_t stages = 0;
    for (uint32_t k = 0; k < 4; k++)
        for (uint32_t i = 0; i < sizeof of; i++)
            if (sands_pb_has(s, SANDS_STATE(texs) + k * (sizeof(Texture) / 4) + of[i])) stages |= 1u << k;
    return stages;
}

static inline void direct_state_apply(const uint32_t *p, const uint32_t *end)
{
    while (p < end) {
        const uint32_t at = *p & 0xFFFFu, n = *p >> 16;
        p++;
        if (at == SANDS_STATE_STAGES) {
            for (uint32_t left = n; left; left &= left - 1) tex_update_valid(&s_gpu.texs[__builtin_ctz(left)]);
            continue;
        }
        SandsWord *to = sands_state_word(at);
        for (const uint32_t *stop = p + n; p < stop; ) *to++ = *p++;
    }
}

/* SANDS_PB_STATE=0: the commands themselves; 2: both, and every difference is told. */
static int direct_state_mode(void)
{
    static int mode = -1;
    if (mode < 0) { const char *e = getenv("SANDS_PB_STATE"); mode = e && *e ? atoi(e) : 1; }
    return mode;
}

/* Title thread. Parts that set nothing new are left out: the draws on both sides meet. */
static uint64_t s_direct_pb_commands, s_direct_pb_values;
static void direct_pb_state(NvDirectPb *r)
{
    static SandsPbState now, known;         /* under s_direct_lock */
    uint32_t to = 0, room = 0;
    if (!direct_state_mode()) return;
    memset(&known, 0, sizeof known);
    for (uint32_t k = 0; k < r->nruns; k++) {
        NvDirectPbRun run = r->runs[k];
        if (run.draw < 0) {
            if (direct_state_of(r->data, run.at, run.end, &now)) {
                sands_pb_news(&now, &known);
                const uint32_t stages = direct_state_stages(&now);
                const uint32_t n = sands_pb_pieces(&now, SANDS_STATE_HW, NULL) + !!stages;
                if (r->nstate + n > room) {
                    uint32_t *more = (uint32_t *)realloc(r->state, (size_t)(room = (r->nstate + n) * 2) * 4);
                    if (!more) { memset(&known, 0, sizeof known); r->runs[to++] = run; room = r->nstate; continue; }
                    r->state = more;
                }
                s_direct_pb_commands += run.end - run.at; s_direct_pb_values += n;
                if (!n && direct_state_mode() != 2) continue;
                run.draw = -2;
                run.state = r->nstate; run.states = n;
                sands_pb_pieces(&now, SANDS_STATE_HW, r->state + r->nstate);
                r->nstate += n;
                if (stages) r->state[r->nstate - 1] = SANDS_STATE_STAGES | stages << 16;
            } else memset(&known, 0, sizeof known);
        }
        r->runs[to++] = run;
    }
    r->nruns = to;
}

static void direct_pb_packets(const NvDirectPb *r, const NvDirectPbRun *run);
/* Executor thread, SANDS_PB_STATE=2: the values against the commands they came from. */
static void direct_state_check(const NvDirectPb *r, const NvDirectPbRun *run)
{
    static uint32_t before[SANDS_PB_WORDS], mine[SANDS_PB_WORDS];
    static uint64_t parts, wrong;
    const uint32_t words = (uint32_t)((sizeof s_gpu - offsetof(__typeof__(s_gpu), color_offset)) / 4);
#define SANDS_STATE_EACH(at) for (uint32_t at = 0; at < SANDS_PB_WORDS; at++) if (at < words || at >= SANDS_STATE_HW)
    SANDS_STATE_EACH(at) before[at] = *sands_state_word(at);
    direct_state_apply(r->state + run->state, r->state + run->state + run->states);
    SANDS_STATE_EACH(at) { mine[at] = *sands_state_word(at); *sands_state_word(at) = before[at]; }
    direct_pb_packets(r, run);
    SANDS_STATE_EACH(at) if (mine[at] != *sands_state_word(at) && at != SANDS_STATE(unhandled_total) && wrong++ < 40)
        fprintf(stderr, "[DIRECT] state word %u: %08X, its commands say %08X (list %08X, words %u to %u)\n",
                at, mine[at], *sands_state_word(at), r->va, run->at, run->end);
#undef SANDS_STATE_EACH
    if (!(++parts & 0x3FFF)) fprintf(stderr, "[DIRECT] state: %llu parts checked, %llu words differ\n",
                                     (unsigned long long)parts, (unsigned long long)wrong);
}

"""


def state(text):
    """Recorded pushbuffers: their state commands become values (pb_state.h)."""
    def change(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError(f'Unexpected direct path {old[:70]!r}')
        text = text.replace(old, new)

    change('#include "pb_join.h"\n', '#include "pb_join.h"\n#include "pb_state.h"\n#include <stddef.h>\n')
    change('typedef struct { uint32_t at, end; int32_t draw; } NvDirectPbRun;   /* draw < 0: packets [at, end) */\n',
           'typedef struct { uint32_t at, end; int32_t draw; uint32_t state, states; } NvDirectPbRun;   /* draw < 0: packets [at, end); '
           'Sands: -2: also as `states` words of NvDirectPb.state */\n')
    change('    NvDirectPbDraw *draws;\n    volatile long pending;', '    NvDirectPbDraw *draws;\n    uint32_t *state, nstate;\n    volatile long pending;')
    change('    free(r->draws); free(r->runs); free(r->data); free(r);', '    free(r->draws); free(r->runs); free(r->data); free(r->state); free(r);')
    change('/* Sands: draws of a record with no command between them become one.',
           STATE + '/* Sands: draws of a record with no command between them become one.')
    change('    direct_pb_join(r);\n', '    direct_pb_state(r);\n    direct_pb_join(r);\n')
    change('(NvDirectPbRun){start, at, -1}', '(NvDirectPbRun){start, at, -1, 0, 0}')
    change('(NvDirectPbRun){at, q + 2, (int32_t)draws}', '(NvDirectPbRun){at, q + 2, (int32_t)draws, 0, 0}')
    change('(NvDirectPbRun){start, n, -1}', '(NvDirectPbRun){start, n, -1, 0, 0}')
    change('            else direct_ahead_lines(r->data + run[1].at, 128);\n',
           '            else if (run[1].draw == -2) direct_ahead_lines(r->state + run[1].state, 64);\n'
           '            else direct_ahead_lines(r->data + run[1].at, 128);\n')

    # The packets of a part, taken out of direct_execute_pushbuffer.
    first, last = '        if (run->draw < 0) {\n            for (uint32_t at = run->at; at < run->end; ) {\n', '            }\n        } else {\n            NvDirectPbDraw *d = '
    if text.count(first) != 1 or text.count(last) != 1:
        raise ValueError('Unexpected packets of a pushbuffer')
    start, end = text.index(first), text.index(last)
    body = text[start + len('        if (run->draw < 0) {\n'):end + len('            }\n')]
    text = (text[:start] + '        if (run->draw == -2) {\n'
            '            if (direct_state_mode() == 2) direct_state_check(r, run);\n'
            '            else direct_state_apply(r->state + run->state, r->state + run->state + run->states);\n'
            '        } else if (run->draw < 0) {\n            direct_pb_packets(r, run);\n' + text[end + len('            }\n'):])
    head = '/* Executor thread: what the copied words would have done.'
    change(head, '/* Executor thread: a part of a recorded pushbuffer, command by command. */\n'
           'static void direct_pb_packets(const NvDirectPb *r, const NvDirectPbRun *run)\n{\n' +
           ''.join(line[8:] if line.startswith('        ') else line for line in body.splitlines(True)) + '}\n\n' + head)
    change('%llu strips joined\\n",\n', '%llu strips joined, %llu state words are %llu\\n",\n')
    change('(unsigned long long)s_direct_pb_joined);', '(unsigned long long)s_direct_pb_joined,\n'
           '        (unsigned long long)s_direct_pb_commands, (unsigned long long)s_direct_pb_values);')

    # Commands one at a time: past the big switch where that is possible.
    change('nv2a_pb_exec_method(subch, m, ', 'nv2a_pb_method(subch, m, ', 2)
    change('void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);\n',
           'void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);\n'
           'void nv2a_pb_method(uint32_t subch, uint32_t method, uint32_t param);\n')
    return text


METHOD = r"""
/* Sands: nv2a_pb_exec_method for the commands that come by the thousand every frame. That one
 * saves and restores all registers and asks for tracing before its switch, 170 ns a command
 * on the console, and most commands only set one word or hand a record to its function. */
static SandsWord *s_state_words[2048], s_state_unused;
static int s_state_ready;
static __attribute__((noinline)) int sands_state_table(void)
{
    const char *e = getenv("SANDS_PB_METHOD");
    if ((e && *e == '0') || getenv("RECOMP_PB_EXEC_VERBOSE")) return -1;
    for (uint32_t m = 0; m < 0x2000; m += 4) {
        const uint32_t at = sands_state_of(m);
        if (at == SANDS_STATE_UNUSED) s_state_words[m / 4] = &s_state_unused;
        else if (at != SANDS_STATE_NONE && m != 0x1E60) s_state_words[m / 4] = sands_state_word(at);
    }                                                            /* 0x1E60 marks the combiners too */
    return 1;
}

/* The registers of the texture stages and the title's records. */
static __attribute__((noinline)) void pb_method_record(uint32_t method, uint32_t param)
{
    if (method >= NV_TEX_FIRST && method <= NV_TEX_LAST) { tex_stage_method(method, param); return; }
    switch (method) {
    case 0x1EA4: nv2a_vsh_set_constant_load(param); return;
    case NV097_RESOT_DIRECT_CONSTANTS: direct_execute_constants(param); return;
    case NV097_RESOT_DIRECT_VERTEX_STATE: direct_execute_vertex_state(param); return;
    case NV097_RESOT_DIRECT_FOG: direct_execute_fog(param); return;
    case NV097_RESOT_DIRECT_FINAL: s_gpu.rc.final0 = param; s_gpu.rc.final1 = 0x1C80u; return;
    case NV097_RESOT_DIRECT_RUN: direct_execute(param); return;
    case NV097_RESOT_DIRECT_PUSHBUFFER: direct_execute_pushbuffer(param); return;
    case NV097_RESOT_DIRECT_IMMEDIATE: direct_execute_immediate(param); return;
    case NV097_RESOT_DIRECT_FIXED_COMBINER: direct_execute_fixed_combiner(param); return;
    case NV097_RESOT_DIRECT_TEXTURE: direct_execute_texture(param); return;
    case NV097_RESOT_DIRECT_PACKETS: direct_execute_packets(param); return;
    case NV097_RESOT_DIRECT_START: nv2a_vsh_set_start_slot(param); return;
    case NV097_RESOT_DIRECT_FACTOR:
        for (int i = 0; i < 8; i++) s_gpu.rc.factor0[i] = s_gpu.rc.factor1[i] = param;
        return;
    case NV097_RESOT_DIRECT_CULL:
        s_hw.cull_enable = param & 1u;
        if (param >> 16) s_hw.cull_face = param >> 16;
        return;
    default: nv2a_pb_exec_method(0, method, param);
    }
}

/* The first command sets the state up there. */
static __attribute__((noinline)) void pb_method_long(uint32_t subch, uint32_t method, uint32_t param)
{
    if (!s_state_ready) s_state_ready = sands_state_table();
    nv2a_pb_exec_method(subch, method, param);
}

void nv2a_pb_method(uint32_t subch, uint32_t method, uint32_t param)
{
    if (s_state_ready > 0 && !subch && s_ftrace != 2) {
        SandsWord *to = s_state_words[(method >> 2) & 2047u];
        if (to) *to = param;
        else pb_method_record(method, param);
    } else pb_method_long(subch, method, param);
}
"""


def methods(text):
    """nv2a_pb_exec.c: a texture register apart from the stage, and the short way for commands."""
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected command switch {old[:70]!r}')
        text = text.replace(old, new)

    change('static void tex_stage_method(uint32_t method, uint32_t param)\n{\n'
           '    uint32_t stage = (method - NV_TEX_FIRST) / 0x40;\n'
           '    uint32_t reg = NV_TEX_FIRST + ((method - NV_TEX_FIRST) & 0x3F);\n'
           '    Texture *t = &s_gpu.texs[stage];\n\n    switch (reg) {\n',
           'static inline void tex_stage_set(Texture *t, uint32_t reg, uint32_t param)\n{\n    switch (reg) {\n')
    change('    if (reg == NV097_SET_TEXTURE_OFFSET || reg == NV097_SET_TEXTURE_FORMAT ||\n',
           '}\n\nstatic void tex_stage_method(uint32_t method, uint32_t param)\n{\n'
           '    uint32_t stage = (method - NV_TEX_FIRST) / 0x40;\n'
           '    uint32_t reg = NV_TEX_FIRST + ((method - NV_TEX_FIRST) & 0x3F);\n'
           '    Texture *t = &s_gpu.texs[stage];\n\n    tex_stage_set(t, reg, param);\n'
           '    if (reg == NV097_SET_TEXTURE_OFFSET || reg == NV097_SET_TEXTURE_FORMAT ||\n')
    end = '/* Find where the title actually wrote its quad.\n'
    change(end, METHOD.lstrip() + '\n' + end)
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
    for old, new, count in [
        # Most of the ring is commands of one word: straight to nv2a_pb_method.
        ("""        if ((w & 3u) == 1u || (w & 0xE0000003u) == 0x20000000u) {    /* JUMP */
""", """        if ((w & ~0x1FFCu) == 0x00040000u && short_way && va != put_va && va < XBOX_CONTIG_BASE + 0x04000000u - 4) {
            if ((w & 0x1FFCu) >= 0x1F7Cu && va < XBOX_CONTIG_BASE + 0x04000000u - 64)
                sands_direct_ahead((const uint32_t *)(mem + va) + 1);
            nv2a_pb_method(0, w & 0x1FFCu, *(const uint32_t *)(mem + va));
            va += 4;
            words++;
            continue;
        }
        if ((w & 3u) == 1u || (w & 0xE0000003u) == 0x20000000u) {    /* JUMP */
""", 1),
        ("""    s_recent_segments[s_recent_segment & 15u].start = start_va;
""", """    if (s_survey < 0)
        s_survey = getenv("RECOMP_PB_SCAN") != NULL;
    const int short_way = s_exec_enabled && !s_survey;
    s_recent_segments[s_recent_segment & 15u].start = start_va;
""", 1),
        ("""                    nv2a_pb_exec_method(subch, m, *(const uint32_t *)(mem + va));
""", """                    nv2a_pb_method(subch, m, *(const uint32_t *)(mem + va));
""", 1),
        ("""                note(subch, m);
""", """                if (s_survey) note(subch, m);
""", 2),
    ]:
        if text.count(old) != count:
            raise ValueError(f'Unexpected pb_scan_to {old[:60]!r}')
        text = text.replace(old, new)
    return text.replace('static void pb_scan_to(', 'void sands_direct_ahead(const uint32_t *w);\n'
                        'void nv2a_pb_method(uint32_t subch, uint32_t method, uint32_t param);\nstatic void pb_scan_to(', 1)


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
