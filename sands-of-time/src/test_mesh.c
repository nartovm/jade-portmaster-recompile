/* A mesh by reference (mesh.h) beside the same mesh written out corner by
 * corner (expand_triangles.inc) and packed as an inline list (compact.h): what
 * the graphics chip reads for each corner of each triangle is the same to the
 * last bit, for every set of inputs. Then the tables themselves. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "compact.h"
#include "mesh.h"
#include "expand_triangles.inc"

static uint32_t rnd(void)
{
    static uint64_t s = 0x9E3779B97F4A7C15ull;
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return (uint32_t)(s >> 16);
}
enum { GUEST = 0x500000, LIST = 0x100000, POSITION = 0x200000, NORMAL = 0x240000, COLOUR = 0x280000, UV = 0x2C0000, CTX = 0x300000, OUT = 0x310000, MOST = 1500 };
static uint8_t *mem;
static SandsMeshWork work;

/* A list with shared corners, as an indexed mesh has. */
static void list_of(uint32_t tris, uint32_t vertices, uint32_t coordinates)
{
    uint16_t *t = (uint16_t *)(mem + LIST);
    const uint32_t lo = rnd() % 400;
    for (uint32_t i = 0; i < tris; i++, t += 8) {
        for (uint32_t v = 0; v < 3; v++) {
            if (i && rnd() % 4) { const uint32_t k = rnd() % 3, b = 8 * (1 + rnd() % (i < 6 ? i : 6)); t[v] = *(t - b + k); t[v + 3] = rnd() % 8 ? *(t - b + k + 3) : rnd() % coordinates; }
            else { t[v] = (uint16_t)(lo + rnd() % vertices); t[v + 3] = (uint16_t)(rnd() % coordinates); }
        }
        t[6] = (uint16_t)rnd(); t[7] = (uint16_t)rnd();
    }
}

static void one(void)
{
    static const struct { uint32_t offset, kind, size, type; } FIELD[4] = {{0, FETCH_FLOAT, 3, 2}, {12, FETCH_FLOAT, 3, 2}, {24, FETCH_COLOR, 4, 0}, {28, FETCH_FLOAT, 2, 2}};
    static uint8_t want[MOST * 3 * 128 + 64], got[MOST * 3 * 128 + 64], room[sizeof(SandsMesh) + MOST * 18 + 256], first[3 * SANDS_MESH_VERTEX];
    static uint32_t record[(sizeof(SandsMeshDraw) + 65536 * 36) / 4 + 16];
    const uint32_t tris = 1 + (rnd() % 5 ? rnd() % 60 : rnd() % MOST), vertices = 1 + rnd() % 1000, coordinates = 1 + rnd() % 1200;
    const uint32_t alpha = rnd() % 2 ? 0xFF000000u : 0, mask = rnd() % 3 ? 0 : rnd(), normals = rnd() % 2, colours = rnd() % 4 != 0, n = tris * 3;
    uint32_t ctx[7] = {POSITION, normals ? NORMAL : 0, UV, colours ? COLOUR : 0, mask, 0, 0}, cx, dx, plain = rnd(), layout = SANDS_VL_MARK, inputs = 1 + rnd() % 8, pitch;
    SandsMesh *m = (SandsMesh *)room;
    SandsMeshDraw *const draw = (SandsMeshDraw *)record;
    uint32_t words;
    FetchPlan plan[8] = {0};
    size_t kept;

    list_of(tris, vertices, coordinates);
    for (uint32_t at = POSITION; at < CTX; at += 4) { const uint32_t r = rnd(); memcpy(mem + at, &r, 4); }
    memcpy(mem + 0x441864, &alpha, 4);
    memset(room + sizeof room - 64, 0xA5, 64);
    kept = sands_mesh_make(m, (const uint16_t *)(mem + LIST), tris, &work);
    assert(kept <= sands_mesh_room(tris) && m->unique <= n && m->tris == tris);

    words = sands_mesh_words(m, normals != 0, colours != 0);
    assert(words + 8 < sizeof record / 4);
    memset(record + words, 0xA5, 32);
    sands_mesh_take(draw, m, mem + POSITION, normals ? mem + NORMAL : NULL, colours ? mem + COLOUR : NULL, mem + UV);
    for (uint32_t i = 0; i < 8; i++) assert(record[words + i] == 0xA5A5A5A5u);
    draw->mask = mask; draw->alpha = alpha; draw->plain = (plain | alpha) ^ mask;

    /* As the title does it. Its loop leaves the colour of a mesh without colours to its caller. */
    memset(mem + OUT, 0, n * 36);
    memcpy(mem + CTX, ctx, sizeof ctx);
    {
        const uint32_t c = draw->plain;
        ctx[5] = (c & 0xFF00FF00u) | (c & 0xFF) << 16 | (c >> 16 & 0xFF);
        memcpy(mem + CTX, ctx, sizeof ctx);
        sands_expand(mem, CTX, LIST, LIST + tris * 16, OUT, 0, 1, &cx, &dx, SANDS_UV_INDEXED);
    }
    /* The title writes the same arrays again, for its next mesh. */
    for (uint32_t at = POSITION; at < CTX; at += 4) { const uint32_t r = rnd(); memcpy(mem + at, &r, 4); }
    {
        static uint8_t flat[MOST * 3 * 36];
        sands_mesh_flat(draw, n, flat);
        assert(!memcmp(flat, mem + OUT, n * 36));
        sands_mesh_flat(draw, 3, first);
        assert(!memcmp(first, flat, sizeof first));
    }

    for (uint32_t a = 0; a < inputs; a++) {
        FetchPlan *p = plan + a;
        const uint32_t f = rnd() % 5;
        p->value[0] = 1.5f; p->value[1] = -2; p->value[2] = 0.25f; p->value[3] = 0.5f;
        if (f == 4) { p->kind = FETCH_VALUE; layout |= SANDS_VL_F4 << (3 * a); continue; }
        p->kind = FIELD[f].kind; p->size = FIELD[f].size; p->base = mem + OUT; p->offset = FIELD[f].offset; p->stride = 36; p->limit = n * 36;
        layout |= sands_vl_input(FIELD[f].type, FIELD[f].size, 1) << (3 * a);
    }
    assert(sands_mesh_fits(layout, inputs, plan));
    pitch = sands_vl_stride(layout);
    sands_vl_bulk(want, NULL, n, n - 1, inputs, plan, layout);
    memset(got + m->unique * pitch, 0x5A, 64);
    sands_mesh_fill(got, draw, layout, inputs, plan);
    for (uint32_t i = 0; i < 64; i++) assert(got[m->unique * pitch + i] == 0x5A);
    for (uint32_t i = 0; i < n; i++) assert(!memcmp(want + (size_t)i * pitch, got + (size_t)sands_mesh_places(m)[i] * pitch, pitch));

    /* A changed list is noticed, whatever its two spare words do. */
    {
        uint16_t *t = (uint16_t *)(mem + LIST) + (rnd() % tris) * 8 + rnd() % 8;
        const uint64_t sum = sands_mesh_sum((const uint16_t *)(mem + LIST), tris);
        const uint16_t was = *t;
        *t ^= (uint16_t)(1 + rnd() % 65535);
        assert((sands_mesh_sum((const uint16_t *)(mem + LIST), tris) == sum) == ((t - (uint16_t *)(mem + LIST)) % 8 >= 6));
        *t = was;
    }
}

/* A patch of water: its strips drawn one by one as the title sends them, 36
 * bytes a corner of which it writes 24, beside the one list made of them. */
static void water(void)
{
    static uint16_t list[SANDS_STRIPS_MOST * 256 * 8];
    static uint8_t room[sizeof(SandsMesh) + SANDS_STRIPS_MOST * 256 * 18 + 256];
    static uint32_t record[(sizeof(SandsMeshDraw) + 65536 * 32) / 4];
    static uint8_t flat[SANDS_STRIPS_MOST * 32 * 3 * 36];
    SandsStrip s[24];
    const uint32_t n = 1 + rnd() % 24, wide = 2 + rnd() % 15;
    SandsMesh *m = (SandsMesh *)room;
    SandsMeshDraw *draw = (SandsMeshDraw *)record;
    uint32_t tris, k = 0;
    for (uint32_t i = 0; i < n; i++) {
        s[i].count = 2 * wide - rnd() % 2;
        s[i].a = (uint16_t)(rnd() % 300); s[i].b = (uint16_t)(rnd() % 4 ? s[i].a + wide : rnd() % 300);
    }
    if (s[0].count < 3) s[0].count = 3;
    for (uint32_t at = POSITION; at < CTX; at += 4) { const uint32_t r = rnd(); memcpy(mem + at, &r, 4); }
    tris = sands_strips_tris(s, n);
    sands_strips_list(s, n, list);
    assert(sands_mesh_make(m, list, tris, &work) <= sands_mesh_room(tris) && m->tris == tris);
    sands_mesh_take(draw, m, mem + POSITION, mem + NORMAL, NULL, NULL);
    draw->mask = draw->alpha = draw->plain = 0;
    sands_mesh_flat(draw, tris * 3, flat);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t strip[256][24];
        uint16_t a = s[i].a, b = s[i].b;
        for (uint32_t v = 0; v < s[i].count; v++) {     /* 0x000CFFD0 */
            const uint32_t from = v & 1 ? b++ : a++;
            memcpy(strip[v], mem + POSITION + from * 12, 12);
            memcpy(strip[v] + 12, mem + NORMAL + from * 12, 12);
        }
        for (uint32_t v = 0; v + 2 < s[i].count; v++) { /* NG_IDX of a strip */
            const uint32_t at[3] = {v & 1 ? v + 1 : v, v & 1 ? v : v + 1, v + 2};
            for (uint32_t c = 0; c < 3; c++, k++) {
                static const uint8_t none[12];
                assert(!memcmp(flat + k * 36, strip[at[c]], 24) && !memcmp(flat + k * 36 + 24, none, 12));
            }
        }
    }
    assert(k == tris * 3);
    {   /* another row is another list */
        const uint64_t sum = sands_strips_sum(s, n);
        SandsStrip *one = s + rnd() % n;
        assert(sands_strips_sum(s, n) == sum);
        if (rnd() % 2) one->a ^= (uint16_t)(1 + rnd() % 65535); else one->count ^= 1 + rnd() % 255;
        assert(sands_strips_sum(s, n) != sum);
    }
}

int main(void)
{
    mem = calloc(1, GUEST);
    for (int i = 0; i < 6000; i++) one();
    for (int i = 0; i < 4000; i++) water();
    puts("mesh: 6000 meshes and 4000 patches of water by reference are the same as written out");
    return 0;
}
