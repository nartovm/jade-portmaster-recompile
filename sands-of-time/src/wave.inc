/* Leaves, grass and water that move: sub_00042D00, a modifier of the title that
 * runs over every vertex of such a mesh in every frame, 1.7 ms of it on the
 * bridge. The same arithmetic, four vertices at a time.
 *
 * (modifier, mesh), cdecl. The modifier's data: +0 flags, +4 phase, +8 height,
 * +0xC waves per unit, +0x10 speed, +0x14 the part of the mesh or -1. Flags: 1, 2
 * or 4 the axis; 8: that axis moves by the two others, else the two others move
 * by it; 0x10: the vertices' alpha says how much, 0x20: how little. The title's
 * sine is a table of 1,024 (0x00645168); the place in it comes from adding a
 * constant to a double (0x00645158), so its low word is the nearest integer. */
#ifdef WAVE_TEST
#define WAVE_MEM(va) ((void *)(g_xbox_mem_offset + (uint32_t)(va)))
#else
#define WAVE_MEM(va) sands_hook_ptr((uint32_t)(va))
#endif
#define W32(va) (*(uint32_t *)WAVE_MEM(va))
#define WF(va) (*(float *)WAVE_MEM(va))
typedef float WaveF __attribute__((vector_size(16), aligned(4), may_alias));
typedef uint32_t WaveU __attribute__((vector_size(16), aligned(4), may_alias));
typedef double WaveD __attribute__((vector_size(16)));
typedef float WaveH __attribute__((vector_size(8)));
typedef struct { WaveD scale, magic; const float *table; } WaveSine;

/* The places in the table: doubles in, two at a time. */
static inline __attribute__((always_inline)) WaveF wave_take(const WaveSine *s, WaveD lo, WaveD hi, uint32_t turn)
{
    const WaveU a = (WaveU)(lo * s->scale + s->magic), b = (WaveU)(hi * s->scale + s->magic);
    const WaveU at = (__builtin_shufflevector(a, b, 0, 2, 4, 6) + turn) & 0x3FFu;
    return (WaveF){s->table[at[0]], s->table[at[1]], s->table[at[2]], s->table[at[3]]};
}
static inline __attribute__((always_inline)) WaveD wave_low(WaveF v) { return __builtin_convertvector((WaveH)__builtin_shufflevector(v, v, 0, 1), WaveD); }
static inline __attribute__((always_inline)) WaveD wave_high(WaveF v) { return __builtin_convertvector((WaveH)__builtin_shufflevector(v, v, 2, 3), WaveD); }

static __attribute__((noinline)) void wave_run(float *v, uint32_t count, const uint32_t *colour, uint32_t flags,
                                               float phase, float height, float waves)
{
    WaveSine s = {{WF(0x00645160), WF(0x00645160)}, {0, 0}, (const float *)WAVE_MEM(0x00645168)};
    const float unit = WF(0x00429504), one = WF(0x00429344);
    const unsigned axis = flags & 1 ? 0 : flags & 2 ? 1 : 2, first = axis == 0, second = axis == 2 ? 1 : 2;
    const int both = (flags & 8) != 0, standing = !colour && both && axis == 2;
    double magic;
    float last[12];
    uint32_t shade[4] = {0, 0, 0, 0};
    memcpy(&magic, WAVE_MEM(0x00645158), 8);
    s.magic = (WaveD){magic, magic};
    if (standing) {                                     /* up and down on the spot, the phase in its height */
        const WaveF now = {phase, phase, phase, phase};
        height = wave_take(&s, wave_low(now), wave_high(now), 0)[0] * height * WF(0x004293F8);
        phase = 0;
    }
    while (count) {
        const uint32_t n = count < 4 ? count : 4;
        float *at = v;
        const uint32_t *c = colour;
        WaveF p[3], how, x, y, one_way, other;
        if (n < 4) {
            memset(last, 0, sizeof last);
            memcpy(last, v, n * 12);
            at = last;
            if (c) { memcpy(shade, c, n * 4); c = shade; }
        }
        {
            const WaveF a = *(const WaveF *)at, b = *(const WaveF *)(at + 4), d = *(const WaveF *)(at + 8);
            p[0] = __builtin_shufflevector(__builtin_shufflevector(a, b, 0, 3, 6, -1), d, 0, 1, 2, 5);
            p[1] = __builtin_shufflevector(__builtin_shufflevector(a, b, 1, 4, 7, -1), d, 0, 1, 2, 6);
            p[2] = __builtin_shufflevector(__builtin_shufflevector(a, b, 2, 5, -1, -1), d, 0, 1, 4, 7);
        }
        x = p[both ? first : axis];                     /* the coordinate that the wave runs along */
        y = p[both ? second : axis];
        how = (WaveF){height, height, height, height};
        if (c) {
            const WaveF alpha = __builtin_convertvector((WaveU)(*(const WaveU *)c >> 24), WaveF);
            how = flags & 0x20 ? (one - alpha * unit) * height : alpha * height * unit;
        }
        if (c || axis == 2) {
            x = x * waves;
            y = y * waves;
            if (!standing) { x = x + phase; y = y + phase; }
            one_way = wave_take(&s, wave_low(x), wave_high(x), 0);
            other = wave_take(&s, wave_low(y), wave_high(y), both ? 0 : 0x100);
        } else {                                        /* here the title's compiler kept doubles */
            const double k = waves, f = phase;
            one_way = wave_take(&s, wave_low(x) * k + f, wave_high(x) * k + f, 0);
            other = wave_take(&s, wave_low(y) * k + f, wave_high(y) * k + f, both ? 0 : 0x100);
        }
        if (standing) p[2] = (other + one_way) * how + p[2];
        else if (both) {
            p[axis] = one_way * how + p[axis];
            p[axis] = other * how + p[axis];
        } else {
            p[first] = one_way * how + p[first];
            p[second] = other * how + p[second];
        }
        {
            const WaveF ab = __builtin_shufflevector(p[0], p[1], 0, 4, 1, 5), cd = __builtin_shufflevector(p[0], p[1], 2, 6, 3, 7);
            *(WaveF *)at = __builtin_shufflevector(ab, p[2], 0, 1, 4, 2);
            *(WaveF *)(at + 4) = __builtin_shufflevector(__builtin_shufflevector(ab, p[2], 3, 5, -1, -1), cd, 0, 1, 4, 5);
            *(WaveF *)(at + 8) = __builtin_shufflevector(cd, p[2], 6, 2, 3, 7);
        }
        if (n < 4) memcpy(v, last, n * 12);
        v += n * 3;
        if (colour) colour += n;
        count -= n;
    }
}

/* The vertices of one part of the mesh begin where its first index points. */
static uint32_t wave_first(uint32_t part, uint32_t index)
{
    const uint32_t other = W32(part + 0xC);
    const uint32_t at = other && (W32(other) & 1) ? W32(W32(other + 8) + 4) + index * 4 : W32(part + 8);
    return *(const uint16_t *)WAVE_MEM(at);
}
extern void sub_00042D00_gen(void);
void sub_00042D00(void)
{
    const uint32_t wave = W32(W32(g_esp + 4) + 8), mesh = W32(g_esp + 8), engine = W32(0x00758E34), flags = W32(wave);
    const uint32_t kind = W32(W32(W32(W32(engine + 0x8C) + 0x14)));
    uint32_t colour = W32(W32(kind)) == 1 ? W32(kind + 0x14) : 0, from, to, vertices;
    const float turn = WF(0x00429424);
    float phase;

    if (!(flags & 7) || !(g_fp_control_word & 0x300u)) { sub_00042D00_gen(); return; }
    phase = WF(wave + 0x10) * WF(0x00429594) * WF(0x00470D74) + WF(wave + 4);
    if (phase > turn) phase -= turn;
    else if (0 > phase) phase += turn;
    WF(wave + 4) = phase;
    vertices = W32(engine + 0x930) + 0xF240;
    if (!(W32(engine + 0x6C) & 0x400)) {                /* the frame's own copy of the mesh */
        W32(engine + 0x6C) |= 0x400;
        W32(engine + 0x70) = vertices;
        memcpy(WAVE_MEM(vertices), WAVE_MEM(W32(mesh + 0xC)), W32(mesh + 8) * 12);
    }
    from = 0; to = W32(mesh + 8);
    if (W32(wave + 0x14) != 0xFFFFFFFFu) {
        const int32_t parts = (int32_t)W32(mesh + 0x20);
        for (int32_t i = 0; i < parts; i++) {
            const uint32_t part = W32(mesh + 0x24) + i * 0x14;
            if (W32(part + 4) != W32(wave + 0x14)) continue;
            from = wave_first(part, i);
            if (i < parts - 1) to = wave_first(part + 0x14, i);
            break;
        }
    }
    if (from < to)
        wave_run((float *)WAVE_MEM(vertices + from * 12), to - from,
                 (flags & 0x10) && colour ? (const uint32_t *)WAVE_MEM(colour + 4 + from * 4) : NULL, flags, phase, WF(wave + 8), WF(wave + 0xC));
    g_ebp = g_seh_ebp = g_esp - 4;                      /* as the lift leaves it */
    g_esp += 4;
}
#undef W32
#undef WF
