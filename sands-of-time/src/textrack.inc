/* Textures and render targets are not read again to learn that the guest left
 * them alone (writetrack.h). Every image was fingerprinted once a frame, up to 2048
 * words far apart: a fifth of the executor's trips to memory (map 1401, 23 December).
 * Now the pages under what stopped changing are closed for writing, and an image
 * whose pages are still closed is the same, exactly.
 * SANDS_TEX_TRACK=0 reads as before, 2 reads as well and counts the differences. */
static uint64_t s_textrack_clean, s_textrack_read, s_textrack_wrong;
static int sands_textrack(void)
{
    static int mode = -1;
    if (mode < 0) {
        const char *e = getenv("SANDS_TEX_TRACK");
        mode = e && *e == '0' ? 0 : e && *e == '2' ? 2 : 1;
    }
    return mode;
}
static uint32_t sands_tex_ranges(const Texture *t, uint32_t range[2][2])
{
    range[0][0] = t->offset; range[0][1] = t->cube ? 6 * tex_face_stride(t) : hw_tex_bytes(t);
    range[1][0] = t->palette; range[1][1] = 256 * 4;
    return t->palette ? 2 : 1;
}
static int sands_textrack_check(uint32_t now, uint32_t then)
{
    if (now != then) s_textrack_wrong++;
    return now == then;
}
/* 1: nobody wrote to the image since its bytes were last read. */
static int sands_tex_clean(NgTexture *c, const Texture *t)
{
    uint32_t range[2][2];
    if (!c->track.closed ||
        (SANDS_TRACK_LOAD(&g_sands_track.clock) != c->track.stamp &&
         !sands_track_clean(&g_sands_track, (const uint32_t (*)[2])range, sands_tex_ranges(t, range), &c->track.stamp))) return 0;
    s_textrack_clean++;
    return sands_textrack() != 2 || sands_textrack_check(hw_tex_hash(t), c->hash);
}
/* Around the reading: the pages close before it, or not at all. */
static uint32_t sands_tex_read(NgTexture *c, const Texture *t)
{
    uint32_t range[2][2], hash;
    if (!c || !sands_textrack()) return hw_tex_hash(t);
    g_sands_track.frame = s_hw.frame;
    sands_track_same(&g_sands_track, &c->track, (const uint32_t (*)[2])range, sands_tex_ranges(t, range));
    hash = hw_tex_hash(t);
    s_textrack_read++;
    sands_track_read(&c->track, hash == c->hash);
    return hash;
}
/* A new image. The images of a room arrive in one frame; their pages must not all
 * close in one frame too. Block-compressed ones are read every 16th frame. */
static void sands_tex_new(NgTexture *c, const Texture *t)
{
    const uint32_t i = (uint32_t)(c - s_ng.textures);
    memset(&c->track, 0, sizeof c->track);
    c->track.calm = t->color == 0x0C || t->color == 0x0E || t->color == 0x0F ? (uint8_t)(SANDS_TRACK_CALM - 2 - (i & 3)) : (uint8_t)(0 - (i & 63));
}

static uint32_t ng_surface_ram_hash(const NgSurface *s);
static int sands_surface_clean(NgSurface *s)
{
    const uint32_t range[1][2] = {{s->offset, s->bytes}};
    if (!s->track.closed || !sands_track_clean(&g_sands_track, range, 1, &s->track.stamp)) return 0;
    return sands_textrack() != 2 || sands_textrack_check(ng_surface_ram_hash(s), s->ram_hash);
}
/* The fingerprint of the memory under a target when the GPU draws to it. */
static uint32_t sands_surface_ram(NgSurface *s)
{
    const uint32_t range[1][2] = {{s->offset, s->bytes}};
    uint32_t hash;
    if (!sands_textrack() || !s->bytes || !hw_mem_ok(s->offset, s->bytes)) return ng_surface_ram_hash(s);
    if (sands_surface_clean(s)) return s->ram_hash;
    g_sands_track.frame = s_hw.frame;
    sands_track_same(&g_sands_track, &s->track, range, 1);
    hash = ng_surface_ram_hash(s);
    sands_track_read(&s->track, hash == s->ram_hash);
    return hash;
}
static void sands_textrack_stats(void)
{
    fprintf(stderr, "[SANDS] textures not written since: %llu, read %llu, wrong %llu\n", (unsigned long long)s_textrack_clean,
            (unsigned long long)s_textrack_read, (unsigned long long)s_textrack_wrong);
}
