/* The encoder sees a pending draw, some finished pipelines and a rejection.
 * The objects stand for interned programs and driver handles. */
#include <assert.h>
#include "uniforms.h"

typedef struct { uint32_t cbytes; } NgTranslatedVertex;
typedef struct {
    uint32_t composite, shader, mask, blend, src, dst, op, depth, write, cmp, cull, ccw;
    uint32_t vertex_stride, small_vsh, clear_stencil, sands_fast;
    int *specialized_ps;
    NgTranslatedVertex *translated_vs;
    uint32_t format;
} NgPipelineKey;
typedef struct {
    NgPipelineKey key;
    unsigned index_count, sands_host, sands_full_overwrite, sands_full_zs, sands_post_chain, sands_level, sands_hid;
} NgDraw;
typedef struct { NgDraw *queued; unsigned vis_event_count, hid_frame, hid_draw; } NgBatch;
typedef int SDL_GPUGraphicsPipeline;
typedef struct NgPipeline {
    NgPipelineKey key;
    SDL_GPUGraphicsPipeline *gpu;
    struct NgPipeline *next;
    int state;
    uint64_t enqueued_ns;
} NgPipeline;
enum { NG_PSO_READY, NG_PSO_PENDING, NG_PSO_FAILED };
static struct { NgPipeline *pipelines; } s_ng;
static struct { int nowait; } sands_warm;
static struct { int enabled; } s_ng_visibility;
static uint64_t now;
static uint64_t sands_mono_ns(void) { return now; }
static int SDL_GetAtomicInt(int *state) { return *state; }
static int sands_compact_wait_mode(void) { return 2; }

#include "nowait.h"
#include "nowait.inc"

int main(void)
{
    NgTranslatedVertex vs = {64}, other = {64};
    int ps, different, gpu, general, real;
    NgPipelineKey key = {.shader=4, .mask=8, .depth=3, .cmp=0x203, .vertex_stride=0x80004924,
                         .format=12, .specialized_ps=&ps, .translated_vs=&vs};
    NgDraw draw = {.key=key, .index_count=12};
    NgBatch batch = {.queued=&draw};
    NgPipeline job = {.key=key, .state=NG_PSO_PENDING, .enqueued_ns=1};
    NgPipeline ref = {.gpu=&gpu, .next=&job};
    NgPipeline fallback = {.gpu=&general, .next=&ref};
    int *ready = NULL;
    uint8_t interpreter = 0;

    /* A different vertex program in the same alpha pass can share the
     * interpreter. A different layout or combiner cannot share this key. */
    NgPipelineKey saved = key;
    saved.translated_vs = &other;
    assert(sands_vs_reference(&saved, &ref.key));
    assert(!ref.key.translated_vs && ref.key.specialized_ps == &ps);
    assert(sands_pso_distance(&key, &saved) < 0);
    assert(sands_pso_distance(&key, &ref.key) > 0);
#define REFUSE(field, value) do { NgPipelineKey bad = ref.key; bad.field = value; \
    assert(sands_pso_distance(&key, &bad) < 0); } while (0)
    REFUSE(shader, 5); REFUSE(vertex_stride, 0x80000124); REFUSE(format, 4);
    REFUSE(specialized_ps, &different); REFUSE(sands_fast, 1); REFUSE(small_vsh, 1);
    REFUSE(mask, 15); REFUSE(depth, 2); REFUSE(depth, 0x103); REFUSE(write, 1); REFUSE(cmp, 0x207);
    REFUSE(blend, 1); REFUSE(cull, 1); REFUSE(composite, 2); REFUSE(clear_stencil, 1);
#undef REFUSE
    fallback.key = ref.key;
    fallback.key.specialized_ps = NULL;
    s_ng.pipelines = &fallback;
    assert(!sands_try_draw(&batch, 0, &ready, &interpreter));
    sands_warm.nowait = 1;
    assert(sands_try_draw(&batch, 0, &ready, &interpreter) && ready == &gpu && interpreter);
    assert(!job.gpu && job.state == NG_PSO_PENDING && draw.key.translated_vs == &vs);
    ref.state = NG_PSO_FAILED;
    assert(sands_try_draw(&batch, 0, &ready, &interpreter) && ready == &general && interpreter);
    fallback.state = NG_PSO_PENDING;
    assert(!sands_try_draw(&batch, 0, &ready, &interpreter));
    job.state = NG_PSO_READY;
    job.gpu = &real;
    assert(sands_try_draw(&batch, 0, &ready, &interpreter) && ready == &real && !interpreter);

    key.cull = 1;
    saved = key;
    saved.cull = 2;
    assert(sands_pso_distance(&key, &saved) < 0);
    saved.ccw = 1;
    assert(sands_pso_distance(&key, &saved) == 1);
    NgPipelineKey fast = key;
    fast.shader = 7; fast.specialized_ps = NULL; fast.sands_fast = 0x265;
    assert(!sands_vs_reference(&fast, &saved));
    saved = fast; saved.sands_fast = 0x27d;
    assert(sands_pso_distance(&fast, &saved) < 0);
    saved.sands_fast = 0;
    assert(sands_pso_distance(&fast, &saved) > 0);
    saved.shader = 5;
    assert(sands_pso_distance(&fast, &saved) < 0);

    /* Only while the original is pending, and never during a query. */
    key.mask = 7; key.blend = 1; key.src = 0x302; key.dst = 0x303; key.op = 0x8006;
    saved = key; saved.dst = 1;
    assert(sands_pso_distance(&key, &saved) < 0);
    draw.key = job.key = key;
    job.state = NG_PSO_PENDING;
    job.gpu = ready = NULL;
    s_ng.pipelines = &job;
    now = 100;
    assert(sands_try_draw(&batch, 0, &ready, &interpreter) && !ready);
    batch.vis_event_count = 1;
    assert(!sands_try_draw(&batch, 0, &ready, &interpreter));
    batch.vis_event_count = 0;
    now += 1000000000;
    assert(!sands_try_draw(&batch, 0, &ready, &interpreter));
    now = 100;
    job.state = NG_PSO_FAILED;
    assert(!sands_try_draw(&batch, 0, &ready, &interpreter));
    draw.index_count = 6;
    assert(!sands_pso_overlay(&draw));
    draw.index_count = 12;
    draw.sands_post_chain = 1;
    assert(!sands_pso_overlay(&draw));
    draw.sands_post_chain = 0; draw.key.write = 1;
    assert(!sands_pso_overlay(&draw));
    draw.key.write = 0; vs.cbytes = SANDS_VS_FULL;
    assert(!sands_pso_overlay(&draw));
}
