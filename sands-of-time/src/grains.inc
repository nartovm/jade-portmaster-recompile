/* Grains over the triangles of a mesh, sand and spray: sub_00045980, called for
 * some 600 triangles of a frame, 2,500 instructions each on the bridge. The same
 * arithmetic here, a point at a time. Follows wave.inc, whose sine it takes.
 *
 * edx, ecx, eax: the three corners; (object, three colours, {square of the
 * longest side left whole, spread, most halvings, edges 1 2 4}), cdecl. It fills
 * a portion of 256 points (0x00451E78, in it 0x00451E70, colours at 0x00451E74)
 * that sub_00045600 draws. An object with +0x5FC sways: its corners take the
 * height of the nearest place of a path and a wave along y. */
#define W32(va) (*(uint32_t *)WAVE_MEM(va))
#define WF(va) (*(float *)WAVE_MEM(va))
#define W4(va) (*(const WaveF *)WAVE_MEM(va))
extern void sub_00045600(void), sub_00045980_gen(void);

typedef struct { WaveF x, y, z, move; int turns; } GrainTurn;
typedef struct { uint32_t in, colour; WaveF along, across; } Grains;

static inline GrainTurn grain_turn(uint32_t matrix)
{
    const uint32_t kind = W32(matrix + 0x40);
    GrainTurn t = {W4(matrix), W4(matrix + 0x10), W4(matrix + 0x20), W4(matrix + 0x30), (kind & 0x3C) != 0};
    if (kind & 8) { t.x = t.x * t.x[3]; t.y = t.y * t.y[3]; t.z = t.z * t.z[3]; }
    return t;
}
static inline WaveF grain_to(const GrainTurn *t, WaveF v)
{
    if (t->turns) {                                     /* x is summed in another order than y and z */
        const WaveF x = t->x * v[0], y = t->y * v[1], z = t->z * v[2];
        v = (__builtin_shufflevector(x, y, 4, 1, 2, 3) + z) + __builtin_shufflevector(x, y, 0, 5, 6, 7);
    }
    return v + t->move;
}

/* sub_00047820: the mean height of the feet of the perpendiculars on the path,
 * or the height of its nearest point when no segment has one. */
static float grain_level(WaveF at)
{
    const int32_t n = (int32_t)W32(0x00451DAC);
    const float x = at[0], y = at[1], z = at[2], *p, *d;
    float sum = 0, best, height;
    int32_t hits = 0, i = 0;
    if (!n) return z;
    p = (const float *)WAVE_MEM(W32(0x00451DA8));
    d = (const float *)WAVE_MEM(W32(0x00451DA4));
#if defined(__aarch64__)
    for (; i + 4 < n; i += 4) {
        const float32x4x3_t a = vld3q_f32(p + 3 * i), b = vld3q_f32(p + 3 * i + 3), v = vld3q_f32(d + 3 * i);
        const float32x4_t t = (v.val[0] * (x - a.val[0]) + v.val[2] * (z - a.val[2])) + (y - a.val[1]) * v.val[1];
        const float32x4_t u = v.val[0] * t + a.val[0], w = a.val[1] + t * v.val[1], h = a.val[2] + v.val[2] * t;
        const float32x4_t test = ((b.val[2] - h) * (h - a.val[2]) + (b.val[1] - w) * (w - a.val[1])) + (b.val[0] - u) * (u - a.val[0]);
        const uint64_t out = vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(vcltzq_f32(test))), 0);
        if (out == ~0ull) continue;
        for (int k = 0; k < 4; k++) if (!(out >> k * 16 & 1)) { sum = h[k] + sum; hits++; }
    }
#endif
    for (; i + 1 < n; i++) {
        const float *a = p + 3 * i, *v = d + 3 * i;
        const float t = (v[0] * (x - a[0]) + v[2] * (z - a[2])) + (y - a[1]) * v[1];
        const float u = v[0] * t + a[0], w = a[1] + t * v[1], h = a[2] + v[2] * t;
        const float test = ((a[5] - h) * (h - a[2]) + (a[4] - w) * (w - a[1])) + (a[3] - u) * (u - a[0]);
        if (!(test < 0)) { sum = h + sum; hits++; }
    }
    if (hits) return sum / (float)hits;
    best = ((z - p[2]) * (z - p[2]) + (y - p[1]) * (y - p[1])) + (x - p[0]) * (x - p[0]);
    height = p[2];
    for (i = 1; i < n; i++) {
        const float *a = p + 3 * i;
        const float far = ((z - a[2]) * (z - a[2]) + (y - a[1]) * (y - a[1])) + (x - a[0]) * (x - a[0]);
        if (best > far) { best = far; height = a[2]; }
    }
    return height;
}

/* sub_000456A0: count points, each a step on, moved aside by two random shares. */
static inline __attribute__((always_inline)) void grain_row(Grains *g, uint32_t count, WaveF at, WaveF step, uint32_t shade)
{
    while (count) {
        uint32_t n = 256 - g->in, *c;
        float *out;
        const float *chance;
        if (!n) {
            W32(0x00451E74) = g->colour;
            g_eax = 0x100;
            g_esp -= 4;
            W32(g_esp) = 0x00045825;
            sub_00045600();
            g->in = W32(0x00451E70);
            g->colour = W32(0x00451E74);
            continue;
        }
        if (n > count) n = count;
        out = (float *)WAVE_MEM(0x00451E78 + g->in * 12);
        chance = (const float *)WAVE_MEM(0x00452ED8 + g->in * 4);
        c = (uint32_t *)WAVE_MEM(g->colour);
        g->in += n;
        g->colour += n * 4;
        count -= n;
        for (;;) {
            WaveF p;
            at = at + step;
            p = (at + g->along * chance[0]) + g->across * chance[1];
            *c++ = shade;
            if (!--n) { memcpy(out, &p, 12); break; }
            *(WaveF *)out = p;                          /* the fourth word is the next point's */
            out += 3;
            chance++;
        }
    }
}

void sub_00045980(void)
{
    const uint32_t object = W32(g_esp + 4), shades = W32(g_esp + 8), how = W32(g_esp + 0xC);
    WaveF a = W4(g_edx), b = W4(g_ecx), c = W4(g_eax), one, two;
    const float whole = WF(how), spread = WF(how + 4);
    const uint32_t most = W32(how + 8), edges = W32(how + 0xC), shade = W32(shades);
    uint32_t halvings = 0, rows;
    union { uint32_t u; float f; } scale;
    Grains g;

    if (W32(object + 0x5FC)) {
        const GrainTurn out = grain_turn(0x00451E00), back = grain_turn(0x00451DB0);
        WaveSine s = {{WF(0x00645160), WF(0x00645160)}, {0, 0}, (const float *)WAVE_MEM(0x00645168)};
        double magic;
        float level;
        WaveF y;
        if (!(g_fp_control_word & 0x300u)) { sub_00045980_gen(); return; }
        memcpy(&magic, WAVE_MEM(0x00645158), 8);
        s.magic = (WaveD){magic, magic};
        a = grain_to(&out, a);
        b = grain_to(&out, b);
        c = grain_to(&out, c);
        level = grain_level(((c + b) + a) * WF(0x00429500)) + WF(object + 0x570);
        y = __builtin_shufflevector(__builtin_shufflevector(a, b, 1, 5, -1, -1), c, 0, 1, 5, 5) * WF(object + 0x60C) + WF(object + 0x604);
        y = wave_take(&s, wave_low(y), wave_high(y), 0x100) * WF(object + 0x600) + level;
        a = grain_to(&back, __builtin_shufflevector(a, y, 0, 1, 4, 3));
        b = grain_to(&back, __builtin_shufflevector(b, y, 0, 1, 5, 3));
        c = grain_to(&back, __builtin_shufflevector(c, y, 0, 1, 6, 3));
    }
    one = b - a;
    two = c - a;
    if (whole == 0) halvings = most;
    else {
        const WaveF p = one * one, q = two * two;
        const float first = (p[2] + p[1]) + p[0], second = (q[0] + q[2]) + q[1];
        float side = second >= first ? first : second;
        if (side > whole)
            while (halvings < most) {
                side *= WF(0x004293DC);
                halvings++;
                if (!(side > whole)) break;
            }
    }
    if (halvings) {
        scale.u = W32(0x00429344) - (halvings << 23);
        rows = (1u << (halvings & 31)) - 1;
        one = one * scale.f;
        two = two * scale.f;
        g.along = one * spread;
        g.across = two * spread;
        memcpy(WAVE_MEM(0x00451E50), &g.along, 12);
        memcpy(WAVE_MEM(0x00451E60), &g.across, 12);
        g.in = W32(0x00451E70);
        g.colour = W32(0x00451E74);
        {
            WaveF at = a;
            for (uint32_t left = rows; left;) {
                at = at + one;
                grain_row(&g, --left, at, two, shade);
            }
        }
        if (edges & 1) grain_row(&g, rows, a, one, shade);
        if (edges & 2) grain_row(&g, rows, b, (c - b) * scale.f, W32(shades + 4));
        if (edges & 4) grain_row(&g, rows, a, two, shade);
        W32(0x00451E70) = g.in;
        W32(0x00451E74) = g.colour;
    }
    g_esp += 4;
}
#undef W32
#undef WF
#undef W4
