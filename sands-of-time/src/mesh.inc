/* The title's side of mesh.h: sub_000D1700, which wrote a mesh out corner by
 * corner into the ring. Follows d3d.inc, whose helpers it uses.
 *
 * ecx {triangles, -, list}; (positions, texture coordinates, a flag for a copy
 * in memory of its own), cdecl. The arrays may be the level's own, the title's
 * scratch memory (its engine's +0x930, where the next mesh takes the same
 * place) or a few that it writes anew before each draw: all are copied.
 *
 * The title builds a few small meshes itself, some anew in every frame: the
 * sum of such a list keeps changing, and it is written out as before.
 *
 * SANDS_MESH=0 writes every mesh out. */
#include "mesh.h"
#define VAR(va) (*(uint32_t *)sands_hook_ptr((uint32_t)(va)))
#define ARG(n) VAR(g_esp + 4u * (n))

enum { MESH_SLOTS = 4096, MESH_ARENA = 6 << 20, MESH_RESTLESS = 4 };
static struct {
    struct { uint32_t list, changes, changed; SandsMesh *mesh; } slot[MESH_SLOTS];
    uint8_t *arena[2];
    size_t used;
    uint32_t now, filled, left;                         /* the arena in use, its meshes, when the other was left */
    int on;
    SandsMeshWork work;
} s_meshes = {.on = -1};

static __attribute__((noinline)) SandsMesh *mesh_new(uint32_t list, uint32_t tris, uint64_t sum, uint32_t slot)
{
    const size_t room = (sands_mesh_room(tris) + 63) & ~(size_t)63;
    SandsMesh *m;
    if (s_meshes.used + room > MESH_ARENA || s_meshes.filled > MESH_SLOTS / 2) {
        /* Full: over to the other arena. The executor is at most three frames behind. */
        if ((uint32_t)g_sands_flips_done - s_meshes.left < 6 && s_meshes.arena[!s_meshes.now]) return NULL;
        memset(s_meshes.slot, 0, sizeof s_meshes.slot);
        s_meshes.now = !s_meshes.now;
        s_meshes.used = s_meshes.filled = 0;
        s_meshes.left = (uint32_t)g_sands_flips_done;
        slot = (list >> 4) * 2654435761u >> 20;
    }
    if (!s_meshes.arena[s_meshes.now] && !(s_meshes.arena[s_meshes.now] = (uint8_t *)malloc(MESH_ARENA))) return NULL;
    m = (SandsMesh *)(s_meshes.arena[s_meshes.now] + s_meshes.used);
    s_meshes.used += (sands_mesh_make(m, (const uint16_t *)sands_hook_ptr(list), tris, &s_meshes.work) + 63) & ~(size_t)63;
    m->sum = sum;
    if (!s_meshes.slot[slot].list) s_meshes.filled++;
    s_meshes.slot[slot].list = list;
    s_meshes.slot[slot].mesh = m;
    return m;
}
static SandsMesh *mesh_find(uint32_t list, uint32_t tris)
{
    const uint64_t sum = sands_mesh_sum((const uint16_t *)sands_hook_ptr(list), tris);
    uint32_t slot = (list >> 4) * 2654435761u >> 20;
    while (s_meshes.slot[slot].list && s_meshes.slot[slot].list != list) slot = (slot + 1) % MESH_SLOTS;
    if (s_meshes.slot[slot].list) {
        SandsMesh *m = s_meshes.slot[slot].mesh;
        if (__builtin_expect(m->tris == tris && m->sum == sum, 1)) return m;
        /* Another level at this address, or a list the title keeps rebuilding? */
        const uint32_t now = (uint32_t)g_sands_flips_done;
        if (now - s_meshes.slot[slot].changed > 300) s_meshes.slot[slot].changes = 0;
        s_meshes.slot[slot].changed = now;
        if (++s_meshes.slot[slot].changes > MESH_RESTLESS) return NULL;
    }
    return mesh_new(list, tris, sum, slot);
}

extern void sub_000D1700_gen(void);
void sub_000D1700(void)
{
    const uint32_t tris = VAR(g_ecx), list = VAR(g_ecx + 8), positions = ARG(1), uv = ARG(2), engine = VAR(0x00758E34);
    const uint32_t scratch = VAR(engine + 0x930), normals = VAR(VAR(engine + 0x94) + 0x10), colours = VAR(scratch + 0xF23C);
    const uint32_t alpha = VAR(0x00441864), mask = VAR(scratch + 0xB0464);
    uint32_t token, *to;
    const SandsMesh *m;
    SandsMeshDraw *draw;

    if (__builtin_expect(s_meshes.on < 0, 0)) {
        const char *e = getenv("SANDS_MESH");
        s_meshes.on = e ? atoi(e) : 1;
        fprintf(stderr, "[SANDS] meshes that move: %s\n", s_meshes.on ? "by reference" : "written out");
    }
    if (!s_meshes.on || d3d_off() || (ARG(3) & 0xFFu) || !tris || tris > SANDS_MESH_MOST || !d3d_mine() || !(m = mesh_find(list, tris))) { sub_000D1700_gen(); return; }
    d3d_flush(0);
    /* A list too long for the ring of records: the lift flushes again and finds nothing to send. */
    if (!(to = sands_records_take(&g_sands_records, SANDS_MESH_PRIM, sands_mesh_words(m, normals != 0, colours != 0), &g_sands_flips_done, &token))) { sub_000D1700_gen(); return; }
    draw = (SandsMeshDraw *)to;
#define ARRAY(va) ((va) ? (const uint8_t *)sands_hook_ptr(va) : NULL)
    sands_mesh_take(draw, m, ARRAY(positions), ARRAY(normals), ARRAY(colours), ARRAY(uv));
#undef ARRAY
    draw->mask = mask;
    draw->alpha = alpha;
    draw->plain = (VAR(scratch + 4) | alpha) ^ mask;
    d3d_draw(NV097_RESOT_DIRECT_UP, token);
    g_eax = 0;
    g_esp += 4;
}
#undef VAR
#undef ARG
