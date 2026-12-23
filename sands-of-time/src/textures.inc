// Live texture cache: images and their decoded size. The size is
// estimated from the guest description (HD font sheets are larger).
static void sands_texture_stats(void)
{
    uint64_t bytes = 0;
    unsigned count = 0;
    for (unsigned i = 0; i < HW_MAX_TEXTURES; i++) {
        const NgTexture *e = &s_ng.textures[i];
        uint64_t b;
        uint32_t tw = e->up_w ? e->up_w : e->guest.width;
        uint32_t th = e->up_h ? e->up_h : e->guest.height;
        uint32_t tl = e->up_levels ? e->up_levels : e->guest.levels;
        if (!e->image) continue;
        b = (uint64_t)tw * th * (e->packed ? 2u : 4u) * (e->guest.cube ? 6u : 1u);
        if (tl > 1) b = b * 4 / 3;
        bytes += b;
        count++;
    }
    fprintf(stderr, "[SANDS] texture cache: %u of %u images, about %.1f MiB\n",
            count, (unsigned)HW_MAX_TEXTURES, bytes / 1048576.0);
}
