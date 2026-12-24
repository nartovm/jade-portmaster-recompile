/* The constants of a fragment program, once for the draws in a row that share them.
 *
 * A queued draw carried its own 672 bytes of them, zeroed, filled in, written to
 * memory that no cache still held, and read back by the encoder only to find
 * them the same as the last: on map 2201 some 730 draws a frame have 126
 * different sets. Now they are worked out in one place that stays in the L1 and
 * stored when they differ from the draw's before; the draw has a pointer. */
static _Alignas(64) HwPsConst s_pc_now;                 /* of the draw being made */

static HwPsConst *sands_pc_begin(uint32_t bytes)
{
    memset(&s_pc_now, 0, bytes);
    return &s_pc_now;
}
/* The next place in the batch's pool, all zero. */
static HwPsConst *sands_pc_new(void)
{
    HwPsConst *p = &s_ng.pcpool[s_ng.pccount++];
    s_ng.pcbytes = sizeof *p;
    return (HwPsConst *)memset(p, 0, sizeof *p);
}
/* Where the first `bytes` of s_pc_now are kept: a draw's program reads no more. */
static HwPsConst *sands_pc_keep(uint32_t bytes)
{
    HwPsConst *p = s_ng.pccount ? &s_ng.pcpool[s_ng.pccount - 1] : NULL;
    if (p && bytes <= s_ng.pcbytes && !memcmp(p, &s_pc_now, bytes)) return p;
    p = &s_ng.pcpool[s_ng.pccount++];
    s_ng.pcbytes = bytes;
    return (HwPsConst *)memcpy(p, &s_pc_now, bytes);
}
/* Before a queued draw's constants are changed: a copy that is its alone, zero
 * past those of the simple programs. */
static HwPsConst *sands_pc_own(const HwPsConst *of)
{
    HwPsConst *p = sands_pc_new();
    memcpy(p, of, SANDS_PS_SIMPLE);
    return p;
}
