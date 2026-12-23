/* Project onto successive segments. Preserve the SSE summation order,
 * including unordered comparisons and the last iteration's scratch XMMs. */
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
void sub_00047820(void)
{
    int32_t n = (int32_t)MEM32(0x451dac);
    g_xmm7 = (RecompXmm){0};
    g_esp += 4;
    if (!n) return;
    uint8_t *base = (uint8_t *)g_xbox_mem_offset;
    uint32_t points = MEM32(0x451da8);
    const float *p = (const float *)(base + points);
    float *q = (float *)(base + g_edx);
    float x = q[0], y = q[1], z = q[2], sum = 0;
    int hits = 0;
    if (n > 1) {
        uint32_t dirs = MEM32(0x451da4);
        const float *d = (const float *)(base + dirs);
        int i = 0;
#if defined(__aarch64__)
        /* Four independent projections. Accumulate accepted heights in
         * guest order and leave at least the last segment to the scalar tail. */
        for (; i < n-5; i+=4) {
            float32x4x3_t a = vld3q_f32(p + 3*i), b = vld3q_f32(p + 3*i + 3);
            float32x4x3_t v = vld3q_f32(d + 3*i);
            float32x4_t t = v.val[0]*(vdupq_n_f32(x)-a.val[0]) +
                            v.val[2]*(vdupq_n_f32(z)-a.val[2]);
            t += (vdupq_n_f32(y)-a.val[1])*v.val[1];
            float32x4_t u = v.val[0]*t+a.val[0], w = a.val[1]+t*v.val[1], h = a.val[2]+v.val[2]*t;
            float32x4_t test = (b.val[2]-h)*(h-a.val[2]) + (b.val[1]-w)*(w-a.val[1]) +
                               (b.val[0]-u)*(u-a.val[0]);
            for (int k=0; k<4; ++k)
                if (!(test[k] < 0)) { sum = h[k] + sum; ++hits; }
        }
#endif
        float px=0, py=0, pz=0, zlast=0, last=0;
        for (; i<n-1; ++i) {
            const float *a=p+3*i, *v=d+3*i;
            float t = (v[0]*(x-a[0]) + v[2]*(z-a[2])) + (y-a[1])*v[1];
            float u=v[0]*t+a[0], w=a[1]+t*v[1], h=a[2]+v[2]*t;
            px=u-a[0]; py=w-a[1]; pz=h-a[2];
            last=(a[3]-u)*px;
            float test=((a[5]-h)*pz + (a[4]-w)*py) + last;
            zlast=h;
            if (!(test < 0)) { sum = h + sum; ++hits; zlast=sum; }
        }
        g_ecx = dirs + 8 + 12u*(n-1);
        g_xmm6 = (RecompXmm){.f={pz}};
        if (hits) {
            q[2] = sum/(float)hits;
            g_eax = hits;
            g_xmm0 = (RecompXmm){.f={q[2]}};
            g_xmm1 = (RecompXmm){.f={(float)hits}};
            g_xmm2 = (RecompXmm){.f={last}};
            g_xmm3 = (RecompXmm){.f={zlast}};
            g_xmm4 = (RecompXmm){.f={px}};
            g_xmm5 = (RecompXmm){.f={py}};
            return;
        }
    }

    /* No projection inside a segment. Ties keep the first point. */
    float dx=x-p[0], dy=y-p[1], dz=z-p[2], height=p[2];
    float best=(dz*dz+dy*dy)+dx*dx, dist=dx;
    g_eax=(uint32_t)n-1;
    for (int i=1; i<n; ++i) {
        const float *a=p+3*i;
        dx=x-a[0]; dy=y-a[1]; dz=z-a[2];
        dist=(dz*dz+dy*dy)+dx*dx;
        if (best > dist) { best=dist; height=a[2]; }
    }
    if (n>1) {
        uint32_t first_tail=1+(((uint32_t)n-1)&~3u);
        int tail=first_tail!=(uint32_t)n;
        g_ecx=tail ? 3*first_tail : 0;
        g_eax=points+12u*n+(tail ? 8 : 20);
        g_xmm5=(RecompXmm){.f={dy*dy}};
    }
    q[2]=height;
    g_xmm0=(RecompXmm){.f={best}};
    g_xmm1=(RecompXmm){.f={dist}};
    g_xmm2=(RecompXmm){.f={n>1 ? dx : dx*dx}};
    g_xmm3=(RecompXmm){.f={n>1 ? dx*dx : dy*dy}};
    g_xmm4=(RecompXmm){.f={height}};
}
