#ifndef SANDS_SPIKE_DIAG_H
#define SANDS_SPIKE_DIAG_H

/* Low-overhead per-frame spike diagnostics.
 * Tracks discrete slow events via relaxed C11 atomics (zero malloc, zero mutex,
 * zero per-draw cost) and emits one [SPIKE] line from ng_flip() whenever a
 * frame exceeds SANDS_SPIKE_MS (default 100 ms; 0 disables).
 * Thermal/clock sysfs nodes are sampled at most every 250 ms. */

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Sample once per stats interval. The debugfs counter covers the whole GPU,
 * including the compositor. statm is process-local and includes driver maps. */
static inline void sands_memory_stats(uint32_t frame)
{
    unsigned long rss, shared, pages;
    long kib = sysconf(_SC_PAGESIZE) / 1024;
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f) return;
    int ok = fscanf(f, "%*s %lu %lu", &rss, &shared);
    fclose(f);
    if (ok != 2 || kib <= 0) return;
    long mali = -1;
    f = fopen("/sys/kernel/debug/mali0/gpu_memory", "r");
    if (f) {
        if (fscanf(f, " mali0 %lu", &pages) == 1) mali = (long)pages * kib;
        fclose(f);
    }
    fprintf(stderr, "[SANDS] memory frame=%u rss_kib=%lu shared_kib=%lu mali0_total_kib=%ld\n",
            frame, rss * kib, shared * kib, mali);
}

/* RESOT_GetSandsVulkanStats layout (toolchain/gpu-trace.py). */
enum {
    SANDS_VK_FENCE, SANDS_VK_IMAGE, SANDS_VK_PRESENT, SANDS_VK_ROOM, SANDS_VK_QSUBMIT,
    SANDS_VK_CLEANUP, SANDS_VK_QPRESENT, SANDS_VK_SAMPLES, SANDS_VK_BUSY, SANDS_VK_SPAN,
    SANDS_VK_PRESENT_PASS, SANDS_VK_GAP, SANDS_VK_GAPS,
    SANDS_VK_PGPU, SANDS_VK_PIMG, /* the present thread's waits before vkQueuePresentKHR */
    SANDS_VK_STATS
};
/* A library without the last two still gives the rest. */
enum { SANDS_VK_MIN_STATS = SANDS_VK_GAPS + 1 };

typedef struct {
    int enabled;                 /* -1 unset, 0 off, 1 on */
    double threshold_ms;
    double worst_ms;             /* since the last [PLAY] line */
    uint32_t told;
    uint64_t last_clk_ns;
    int soc_mC, gpu_mC;
    uint32_t cpu_kHz, gpu_Hz;
    _Atomic uint64_t enc_encode_ns, enc_acquire_ns, enc_submit_ns, join_ns;
    _Atomic uint64_t pso_wait_ns, pso_drv_ns, pso_vs_ns, pso_ps_ns, pso_q_ns, pso_peak_ns;
    _Atomic uint64_t vb_cycle_ns, tex_dec_ns, tex_create_ns, tex_upload_ns, tex_hash_ns, stale_ns, cache_save_ns;
    _Atomic uint32_t pso_waits, pso_built, tex_n, surf_n, ring_wraps, res_resets, post_pass, depth_pass, color_pass, vb_cycles;
    _Atomic uint32_t sync_fl, async_fl, cache_saves;
    /* Encoder thread split (encoder.inc): uploads, vertex staging, render
     * pass begin/end, the early submission and the present blit. */
    _Atomic uint64_t enc_upload_ns, enc_stage_ns, enc_pass_ns, enc_early_ns, enc_blit_ns;
    /* Synchronous guest file reads (NtReadFile), any thread. */
    _Atomic uint64_t io_ns, io_bytes;
    _Atomic uint32_t io_n;
    /* SDL's Vulkan wait and GPU totals (RESOT_GetSandsVulkanStats), when the
     * library provides them; per frame as differences. */
    int (*vk_stats)(uint64_t *out, int count);
    uint64_t vk_last[SANDS_VK_STATS];
} SandsSpikeDiag;

enum { SANDS_SPIKE_LINES = 200 };        /* in one game, unless SANDS_STATS=1 */
static SandsSpikeDiag s_spike = { .enabled = -1 };

/* For durations: read twice a draw and twice a texture, so on ARM straight
 * from the counter behind CLOCK_MONOTONIC (24 MHz on the RK3326), without the
 * library's 60 ns. The two clocks do not share their zero. */
static inline uint64_t sands_mono_ns(void)
{
#if defined(__aarch64__)
    uint64_t t, hz;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t));
    __asm__("mrs %0, cntfrq_el0" : "=r"(hz));
    if (__builtin_expect(hz == 24000000, 1)) return t * 125 / 3;
    if (hz) return t / hz * 1000000000ull + t % hz * 1000000000ull / hz;
#endif
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static inline int sands_spike_enabled(void)
{
    int e = s_spike.enabled;
    if (e < 0) {
        const char *v = getenv("SANDS_SPIKE_MS");
        double ms = (v && *v) ? atof(v) : 100.0;
        s_spike.threshold_ms = ms;
        e = ms > 0.0 ? 1 : 0;
        s_spike.enabled = e;
    }
    return e;
}

static inline void sands_spike_add_ns(_Atomic uint64_t *slot, uint64_t ns)
{
    if (ns) atomic_fetch_add_explicit(slot, ns, memory_order_relaxed);
}

static inline void sands_spike_queue(uint64_t ns)
{
    sands_spike_add_ns(&s_spike.pso_q_ns, ns);
    uint64_t peak = atomic_load_explicit(&s_spike.pso_peak_ns, memory_order_relaxed);
    while (ns > peak && !atomic_compare_exchange_weak_explicit(
               &s_spike.pso_peak_ns, &peak, ns, memory_order_relaxed, memory_order_relaxed)) {}
}

static inline void sands_spike_inc(_Atomic uint32_t *slot)
{
    atomic_fetch_add_explicit(slot, 1u, memory_order_relaxed);
}

static inline int sands_read_int_file(const char *path, int fallback)
{
    FILE *f = fopen(path, "r");
    int v = fallback;
    if (f) {
        if (fscanf(f, "%d", &v) != 1) v = fallback;
        fclose(f);
    }
    return v;
}

static inline void sands_spike_sample_clocks(uint64_t now_ns)
{
#if defined(__linux__)
    if (now_ns - s_spike.last_clk_ns < 250000000ull) return;
    s_spike.last_clk_ns = now_ns;
    s_spike.soc_mC = sands_read_int_file("/sys/class/thermal/thermal_zone0/temp", -1);
    s_spike.gpu_mC = sands_read_int_file("/sys/class/thermal/thermal_zone1/temp", -1);
    s_spike.cpu_kHz = (uint32_t)sands_read_int_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", 0);
    /* RK3326 Mali devfreq node name varies slightly across kernels. */
    int g = sands_read_int_file("/sys/class/devfreq/ff400000.gpu/cur_freq", -1);
    if (g < 0) g = sands_read_int_file("/sys/class/devfreq/ff300000.gpu/cur_freq", -1);
    s_spike.gpu_Hz = g > 0 ? (uint32_t)g : 0;
#else
    (void)now_ns;
#endif
}

typedef struct {
    double enc_ms, acq_ms, sub_ms, join_ms;
    double pso_wait_ms, pso_drv_ms, pso_vs_ms, pso_ps_ms, pso_q_ms, pso_peak_ms;
    double vb_cycle_ms, tex_dec_ms, tex_create_ms, tex_upload_ms, tex_hash_ms, stale_ms, cache_save_ms;
    uint32_t pso_waits, pso_built, tex_n, surf_n, ring_wraps, res_resets, post_pass, depth_pass, color_pass, vb_cycles;
    uint32_t sync_fl, async_fl, cache_saves;
    double up_ms, stage_ms, pass_ms, early_ms, blit_ms, io_ms, io_kib;
    uint32_t io_n;
    int vk;                        /* vk_ms[] filled */
    double vk_ms[SANDS_VK_STATS];  /* per frame; samples and gaps are counts */
} SandsSpikeSnap;

static inline void sands_spike_take(SandsSpikeSnap *out)
{
    out->enc_ms = atomic_exchange_explicit(&s_spike.enc_encode_ns, 0, memory_order_relaxed) / 1e6;
    out->acq_ms = atomic_exchange_explicit(&s_spike.enc_acquire_ns, 0, memory_order_relaxed) / 1e6;
    out->sub_ms = atomic_exchange_explicit(&s_spike.enc_submit_ns, 0, memory_order_relaxed) / 1e6;
    out->join_ms = atomic_exchange_explicit(&s_spike.join_ns, 0, memory_order_relaxed) / 1e6;
    out->pso_wait_ms = atomic_exchange_explicit(&s_spike.pso_wait_ns, 0, memory_order_relaxed) / 1e6;
    out->pso_drv_ms = atomic_exchange_explicit(&s_spike.pso_drv_ns, 0, memory_order_relaxed) / 1e6;
    out->pso_vs_ms = atomic_exchange_explicit(&s_spike.pso_vs_ns, 0, memory_order_relaxed) / 1e6;
    out->pso_ps_ms = atomic_exchange_explicit(&s_spike.pso_ps_ns, 0, memory_order_relaxed) / 1e6;
    out->pso_q_ms = atomic_exchange_explicit(&s_spike.pso_q_ns, 0, memory_order_relaxed) / 1e6;
    out->pso_peak_ms = atomic_exchange_explicit(&s_spike.pso_peak_ns, 0, memory_order_relaxed) / 1e6;
    out->vb_cycles = atomic_exchange_explicit(&s_spike.vb_cycles, 0, memory_order_relaxed);
    out->vb_cycle_ms = atomic_exchange_explicit(&s_spike.vb_cycle_ns, 0, memory_order_relaxed) / 1e6;
    out->tex_dec_ms = atomic_exchange_explicit(&s_spike.tex_dec_ns, 0, memory_order_relaxed) / 1e6;
    out->tex_create_ms = atomic_exchange_explicit(&s_spike.tex_create_ns, 0, memory_order_relaxed) / 1e6;
    out->tex_upload_ms = atomic_exchange_explicit(&s_spike.tex_upload_ns, 0, memory_order_relaxed) / 1e6;
    out->tex_hash_ms = atomic_exchange_explicit(&s_spike.tex_hash_ns, 0, memory_order_relaxed) / 1e6;
    out->stale_ms = atomic_exchange_explicit(&s_spike.stale_ns, 0, memory_order_relaxed) / 1e6;
    out->cache_save_ms = atomic_exchange_explicit(&s_spike.cache_save_ns, 0, memory_order_relaxed) / 1e6;
    out->pso_waits = atomic_exchange_explicit(&s_spike.pso_waits, 0, memory_order_relaxed);
    out->pso_built = atomic_exchange_explicit(&s_spike.pso_built, 0, memory_order_relaxed);
    out->tex_n = atomic_exchange_explicit(&s_spike.tex_n, 0, memory_order_relaxed);
    out->surf_n = atomic_exchange_explicit(&s_spike.surf_n, 0, memory_order_relaxed);
    out->ring_wraps = atomic_exchange_explicit(&s_spike.ring_wraps, 0, memory_order_relaxed);
    out->res_resets = atomic_exchange_explicit(&s_spike.res_resets, 0, memory_order_relaxed);
    out->sync_fl = atomic_exchange_explicit(&s_spike.sync_fl, 0, memory_order_relaxed);
    out->async_fl = atomic_exchange_explicit(&s_spike.async_fl, 0, memory_order_relaxed);
    out->post_pass = atomic_exchange_explicit(&s_spike.post_pass, 0, memory_order_relaxed);
    out->depth_pass = atomic_exchange_explicit(&s_spike.depth_pass, 0, memory_order_relaxed);
    out->color_pass = atomic_exchange_explicit(&s_spike.color_pass, 0, memory_order_relaxed);
    out->cache_saves = atomic_exchange_explicit(&s_spike.cache_saves, 0, memory_order_relaxed);
    out->up_ms = atomic_exchange_explicit(&s_spike.enc_upload_ns, 0, memory_order_relaxed) / 1e6;
    out->stage_ms = atomic_exchange_explicit(&s_spike.enc_stage_ns, 0, memory_order_relaxed) / 1e6;
    out->pass_ms = atomic_exchange_explicit(&s_spike.enc_pass_ns, 0, memory_order_relaxed) / 1e6;
    out->early_ms = atomic_exchange_explicit(&s_spike.enc_early_ns, 0, memory_order_relaxed) / 1e6;
    out->blit_ms = atomic_exchange_explicit(&s_spike.enc_blit_ns, 0, memory_order_relaxed) / 1e6;
    out->io_ms = atomic_exchange_explicit(&s_spike.io_ns, 0, memory_order_relaxed) / 1e6;
    out->io_kib = atomic_exchange_explicit(&s_spike.io_bytes, 0, memory_order_relaxed) / 1024.0;
    out->io_n = atomic_exchange_explicit(&s_spike.io_n, 0, memory_order_relaxed);
    out->vk = 0;
    if (s_spike.vk_stats) {
        uint64_t now[SANDS_VK_STATS] = {0};
        if (s_spike.vk_stats(now, SANDS_VK_STATS) >= SANDS_VK_MIN_STATS) {
            for (int i = 0; i < SANDS_VK_STATS; ++i) {
                uint64_t d = now[i] - s_spike.vk_last[i];
                out->vk_ms[i] = (i == SANDS_VK_SAMPLES || i == SANDS_VK_GAPS) ? (double)d : d / 1e6;
                s_spike.vk_last[i] = now[i];
            }
            out->vk = 1;
        }
    }
}

/* The SDL wait split, and the GPU timeline when SANDS_GPU_PASS_TIME samples
 * it: busy is the sum of pass intervals, present the swapchain pass
 * (including the compositor's image semaphore), gap the idle time between
 * consecutive sampled submissions. Values lag the frame by its GPU latency. */
static inline int sands_spike_format_vk(char *buf, size_t n, const SandsSpikeSnap *s)
{
    int k;
    if (!s->vk) return snprintf(buf, n, " vk=-");
    k = snprintf(buf, n, " vk(fence/img/pres/qp/room/qsub/clean)=%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f",
                 s->vk_ms[SANDS_VK_FENCE], s->vk_ms[SANDS_VK_IMAGE], s->vk_ms[SANDS_VK_PRESENT],
                 s->vk_ms[SANDS_VK_QPRESENT], s->vk_ms[SANDS_VK_ROOM], s->vk_ms[SANDS_VK_QSUBMIT],
                 s->vk_ms[SANDS_VK_CLEANUP]);
    if (k < 0 || (size_t)k >= n) return k;
    k += snprintf(buf + k, n - (size_t)k, " shown(render/blit)=%.1f/%.1f",
                  s->vk_ms[SANDS_VK_PGPU], s->vk_ms[SANDS_VK_PIMG]);
    if ((size_t)k >= n) return k;
    if (s->vk_ms[SANDS_VK_SAMPLES] > 0)
        k += snprintf(buf + k, n - (size_t)k, " gpu(n/busy/span/pres/gap)=%.0f/%.1f/%.1f/%.1f/%.1f",
                      s->vk_ms[SANDS_VK_SAMPLES], s->vk_ms[SANDS_VK_BUSY], s->vk_ms[SANDS_VK_SPAN],
                      s->vk_ms[SANDS_VK_PRESENT_PASS], s->vk_ms[SANDS_VK_GAP]);
    return k;
}

static inline void sands_spike_report(uint32_t frame, double frame_ms, uint64_t draws, uint64_t passes,
                                      uint64_t vis_q, uint32_t ref_draws)
{
    SandsSpikeSnap snap;
    extern int sands_verbose(void);
    if (frame_ms > s_spike.worst_ms) s_spike.worst_ms = frame_ms;
    if (!sands_spike_enabled()) return;
    sands_spike_take(&snap);
    if (frame_ms < s_spike.threshold_ms || (s_spike.told++ >= SANDS_SPIKE_LINES && !sands_verbose())) return;
    sands_spike_sample_clocks(sands_mono_ns());
    char vk[320];
    sands_spike_format_vk(vk, sizeof vk, &snap);
    fprintf(stderr,
        "[SPIKE] f=%u ms=%.1f drw=%llu pass=%llu vis=%llu ref=%u fl=%u/%u"
        " enc=%.1f(acq=%.1f sub=%.1f) join=%.1f"
        " pso=%u/%.1f(w=%u q=%.1f vs=%.1f ps=%.1f drv=%.1f qmax=%.1f)"
        " tex=%u(dec=%.1f create=%.1f upload=%.1f h=%.1f) surf=%u stale=%.1f wrap=%u/%u save=%u/%.1f"
        " vbcycle=%u/%.1f drawpass(post/z/color)=%u/%u/%u T=%d/%d cpu=%uM gpu=%uM"
        " encx(up/stage/pass/early/blit)=%.1f/%.1f/%.1f/%.1f/%.1f io=%u/%.1f/%.0fK%s\n",
        frame, frame_ms, (unsigned long long)draws, (unsigned long long)passes,
        (unsigned long long)vis_q, ref_draws, snap.async_fl, snap.sync_fl,
        snap.enc_ms, snap.acq_ms, snap.sub_ms, snap.join_ms,
        snap.pso_built, snap.pso_wait_ms, snap.pso_waits,
        snap.pso_q_ms, snap.pso_vs_ms, snap.pso_ps_ms, snap.pso_drv_ms, snap.pso_peak_ms,
        snap.tex_n, snap.tex_dec_ms, snap.tex_create_ms, snap.tex_upload_ms, snap.tex_hash_ms, snap.surf_n, snap.stale_ms,
        snap.ring_wraps, snap.res_resets, snap.cache_saves, snap.cache_save_ms,
        snap.vb_cycles, snap.vb_cycle_ms, snap.post_pass, snap.depth_pass, snap.color_pass,
        s_spike.soc_mC / 1000, s_spike.gpu_mC / 1000,
        s_spike.cpu_kHz / 1000, s_spike.gpu_Hz / 1000000,
        snap.up_ms, snap.stage_ms, snap.pass_ms, snap.early_ms, snap.blit_ms,
        snap.io_n, snap.io_ms, snap.io_kib, vk);
}

/* The longest frame since the last call (quiet.py). */
double sands_worst_frame(void);
double sands_worst_frame(void)
{
    double ms = s_spike.worst_ms;
    s_spike.worst_ms = 0;
    return ms;
}

#endif
