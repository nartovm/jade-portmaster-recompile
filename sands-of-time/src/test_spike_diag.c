#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include "spike_diag.h"
int sands_verbose(void) { return 0; }

static uint64_t fake_total[SANDS_VK_STATS];
static int fake_vk(uint64_t *out, int count)
{
    for (int i = 0; i < count; ++i) out[i] = fake_total[i];
    return count;
}

int main(void)
{
    SandsSpikeSnap snap;
    sands_memory_stats(42);
    sands_spike_add_ns(&s_spike.tex_dec_ns, 1000000);
    sands_spike_add_ns(&s_spike.tex_create_ns, 2000000);
    sands_spike_add_ns(&s_spike.tex_upload_ns, 3000000);
    sands_spike_queue(10000000);
    sands_spike_queue(30000000);
    sands_spike_queue(20000000);
    sands_spike_inc(&s_spike.post_pass);
    sands_spike_inc(&s_spike.depth_pass);
    sands_spike_inc(&s_spike.color_pass);
    sands_spike_inc(&s_spike.vb_cycles);
    sands_spike_add_ns(&s_spike.vb_cycle_ns, 7500000);
    assert(sands_spike_enabled() == 1);
    sands_spike_add_ns(&s_spike.enc_acquire_ns, 25000000ull);
    sands_spike_add_ns(&s_spike.pso_vs_ns, 950000000ull);
    sands_spike_add_ns(&s_spike.pso_drv_ns, 430000000ull);
    sands_spike_add_ns(&s_spike.cache_save_ns, 12000000ull);
    sands_spike_inc(&s_spike.pso_built);
    sands_spike_inc(&s_spike.ring_wraps);
    sands_spike_inc(&s_spike.cache_saves);
    sands_spike_take(&snap);
    assert(fabs(snap.acq_ms - 25.0) < 0.01);
    assert(fabs(snap.pso_vs_ms - 950.0) < 0.01);
    assert(fabs(snap.pso_drv_ms - 430.0) < 0.01);
    assert(fabs(snap.cache_save_ms - 12.0) < 0.01);
    assert(snap.pso_built == 1 && snap.ring_wraps == 1 && snap.cache_saves == 1);
    assert(snap.tex_dec_ms == 1 && snap.tex_create_ms == 2 && snap.tex_upload_ms == 3);
    assert(snap.pso_q_ms == 60 && snap.pso_peak_ms == 30);
    assert(snap.post_pass == 1 && snap.depth_pass == 1 && snap.color_pass == 1);
    assert(snap.vb_cycles == 1 && snap.vb_cycle_ms == 7.5);
    /* Second take must be completely zeroed. */
    sands_spike_take(&snap);
    assert(snap.acq_ms == 0.0 && snap.pso_vs_ms == 0.0 && snap.pso_built == 0 && snap.ring_wraps == 0);
    assert(!snap.tex_dec_ms && !snap.tex_create_ms && !snap.tex_upload_ms);
    assert(!snap.pso_q_ms && !snap.pso_peak_ms && !snap.vb_cycles && !snap.vb_cycle_ms);
    assert(!snap.post_pass && !snap.depth_pass && !snap.color_pass);
    sands_spike_report(42, 123.4, 600, 27, 4, 2);

    /* Encoder split, guest reads and the SDL statistics hook. */
    sands_spike_add_ns(&s_spike.enc_early_ns, 4000000);
    sands_spike_add_ns(&s_spike.enc_pass_ns, 6500000);
    sands_spike_add_ns(&s_spike.io_ns, 150000000);
    sands_spike_add_ns(&s_spike.io_bytes, 262144);
    sands_spike_inc(&s_spike.io_n);
    sands_spike_inc(&s_spike.io_n);
    s_spike.vk_stats = fake_vk;
    fake_total[SANDS_VK_FENCE] = 80000000;   /* first take: baseline */
    sands_spike_take(&snap);
    assert(snap.vk && snap.vk_ms[SANDS_VK_FENCE] == 80);
    assert(snap.early_ms == 4 && snap.pass_ms == 6.5 && snap.io_n == 2 && snap.io_ms == 150 && snap.io_kib == 256);
    fake_total[SANDS_VK_FENCE] += 5000000;
    fake_total[SANDS_VK_IMAGE] += 200000000;
    fake_total[SANDS_VK_SAMPLES] += 2;
    fake_total[SANDS_VK_BUSY] += 60000000;
    fake_total[SANDS_VK_GAP] += 1500000;
    sands_spike_take(&snap);
    assert(snap.vk && snap.vk_ms[SANDS_VK_FENCE] == 5 && snap.vk_ms[SANDS_VK_IMAGE] == 200);
    assert(snap.vk_ms[SANDS_VK_SAMPLES] == 2 && snap.vk_ms[SANDS_VK_BUSY] == 60 && snap.vk_ms[SANDS_VK_GAP] == 1.5);
    assert(!snap.early_ms && !snap.io_n);
    char line[256];
    sands_spike_format_vk(line, sizeof line, &snap);
    assert(strstr(line, "vk(fence/img/pres/qp/room/qsub/clean)=5.0/200.0/"));
    assert(strstr(line, "gpu(n/busy/span/pres/gap)=2/60.0/0.0/0.0/1.5"));
    snap.vk = 0;
    sands_spike_format_vk(line, sizeof line, &snap);
    assert(!strcmp(line, " vk=-"));
    sands_spike_report(43, 250.0, 119, 17, 0, 0);
    return 0;
}
