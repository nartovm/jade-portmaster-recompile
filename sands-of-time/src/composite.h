#ifndef SANDS_COMPOSITE_H
#define SANDS_COMPOSITE_H

// The two retail bloom composites (composite.hlsl): Q12 = sum of
// clamp(2 * fac0[k] * Q[8+k]) over two or four plain 2D stages, then the
// final combiner passes Q12 through. Stage words, the stage modes, the
// final combiner and the per-stage state must match exactly; unused texture
// slots are ignored. Shadow comparison, forced alpha, cube maps and the F8
// views go to ps_main. NV2A border addressing is kept (guest_border). The
// specialized ps_main ran its combiner loop per pixel: 25 ms for the two
// full-screen draws at 640x480 on the Mali-G31 (preset 2, 16 December).
static inline unsigned sands_composite(const HwPsConst *p)
{
    if (p->ctl[0] != 0x11103 && p->ctl[0] != 0x11107) return 0;
    unsigned n = (p->ctl[0] == 0x11103) ? 2 : 4;
    if (p->ctl[1] != (n == 2 ? 0x21u : 0x8421u) ||
        p->ctl[2] != 12 || p->ctl[3] != 0x1c80 ||
        p->atest[0] || !p->misc[0] || p->misc[3] ||
        ((p->misc[1] | p->misc[2]) & ((1u << n) - 1))) return 0;
    for (unsigned i = 0; i < n; ++i) {
        const uint32_t *op = p->cw[i];
        unsigned dest = i ? i + 7 : 12;
        if (op[0] != 0xc1c80000u + (i << 16) || op[1] != 0xd1d81010u + (i << 16) ||
            op[2] != 0x10000 + (dest << 4) || op[3] != op[2] ||
            p->tscale[i][2] <= 0.5f || p->tscale[i][3] > 0.5f) return 0;
    }
    for (unsigned i = 0; i < n-1; ++i) {
        const uint32_t *op = p->cw[n+i];
        if (op[0] != 0xcc20c820u + (i << 8) || op[1] != 0xdc30d830u + (i << 8) ||
            op[2] != 0xc00 || op[3] != 0xc00) return 0;
    }
    return n;
}
#endif
