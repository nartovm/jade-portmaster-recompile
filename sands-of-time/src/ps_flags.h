/* Which textures a multi-stage combiner program reads, and how, as part of the
 * program instead of a question for every pixel (psflags.py). One word more for
 * resot_ps_specialize. Zero, which every journal so far holds: the program goes
 * on asking the uniforms. The Sands of Time draws next to nothing with these
 * programs, and its list of ready pipelines was made without the word: off. */
#ifndef SANDS_PS_FLAGS
#define SANDS_PS_FLAGS 0
#endif
enum { SANDS_PS_FROZEN = 1u << 30 };
static int sands_ps_flags_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("SANDS_PS_FLAGS"); on = e ? *e != '0' : SANDS_PS_FLAGS; }
    return on;
}
/* A journal from before, or from a run without the word: no draw asks for it. */
static int sands_ps_stale(const uint32_t *saved) { return !saved[RESOT_PS_FLAGS] == sands_ps_flags_on(); }
/* ones: the stages whose coordinates every vertex gives a w of 1 (sands_ps_ones). */
static uint32_t sands_ps_flags(const uint32_t *key, const float scale[4][4], uint32_t ones)
{
    uint32_t all = key[RESOT_PS_FLAGS], out = SANDS_PS_FROZEN;
    if (!sands_ps_flags_on()) return 0;
    /* What a stage without a texture has beside it changes no pixel. */
    for (uint32_t s = 0; s < 4; s++) {
        uint32_t mode = key[33] >> (5 * s) & 31;
        if (!((key[39] ? mode >= 1 && mode <= 3 : !s) && all >> s & 1)) continue;
        out |= all & 0x11111u << s;
        if (ones >> s & 1) out |= 1u << (20 + s);
        if (scale[s][0] == 1.0f && scale[s][1] == 1.0f) out |= 1u << (24 + s);
    }
    return out;
}
