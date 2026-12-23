/* Transform a direction. The unscaled in-place path sums z in a
 * different order. Keep the final scalar SSE temporaries visible. */
void sub_000E0B30(void)
{
    uint8_t *base=(uint8_t *)g_xbox_mem_offset;
    uint32_t dst=MEM32(g_esp+4), src=g_ecx;
    unsigned flags=base[g_eax+64u];
    g_edx=dst;
    g_esp+=4;
    if (!(flags & 0x3c)) {
        if (dst != src) {
            g_eax=MEM32(src); MEM32(dst)=g_eax;
            g_eax=MEM32(src+4); MEM32(dst+4)=g_eax;
            g_ecx=MEM32(src+8); MEM32(dst+8)=g_ecx;
        }
        return;
    }
    const float *m=(const float *)(base+g_eax), *v=(const float *)(base+src);
    float *out=(float *)(base+dst);
    int scaled=flags&8, same=src==dst;
    float x=v[0], y=v[1];
    if (same) g_edx=MEM32(src+4);
    /* Each coefficient is scaled before multiplication by the vector. */
    float r0=scaled ? m[8]*m[11]*v[2] : m[8]*v[2];
    float r1=scaled ? m[4]*m[7]*y : m[4]*y;
    float r2=scaled ? m[3]*m[0]*x : m[0]*x;
    out[0]=(r0+r1)+r2;
    float a1=scaled ? m[1]*m[3] : m[1], b1=scaled ? m[9]*m[11] : m[9];
    float c1=scaled ? m[5]*m[7] : m[5];
    float by=c1*(same ? y : v[1]);
    out[1]=(a1*(same ? x : v[0])+b1*v[2])+by;
    float ax=(scaled ? m[2]*m[3] : m[2])*(same ? x : v[0]);
    float cz=(scaled ? m[10]*m[11] : m[10])*v[2];
    float ay=(scaled ? m[6]*m[7] : m[6])*(same ? y : v[1]);
    out[2]=same && !scaled ? (ay+ax)+cz : (ax+cz)+ay;
    g_xmm0=(RecompXmm){.f={same ? (scaled ? ay : cz) : out[2]}};
    g_xmm1=(RecompXmm){.f={same ? out[2] : ay}};
    if (same) g_xmm2=(RecompXmm){.f={scaled ? by : ax}};
}
