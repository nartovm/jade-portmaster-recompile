/* Included before ng_init. Only the renderer owner interns programs and
 * calls ng_pipeline, with the encoder idle. Workers see immutable
 * keys and do the actual driver compilation, just like live requests. */
#include "prewarm.h"
#include "shaders_bin.h"
#include "pso_policy.h"
#include "prepare.h"
#ifndef SANDS_STAND_IN
#include "nowait.h"
#endif

static SDL_GPUGraphicsPipeline *ng_pipeline(const NgPipelineKey *, int);
static SDL_GPUGraphicsPipeline *ng_pipeline_build(const NgPipelineKey *, int, uint64_t);
static int sands_compact_wait_mode(void);
extern uint32_t sands_vsh_pack(const uint32_t *, uint32_t, const uint32_t **);

static struct {
    int replaying;
    unsigned queued;
    SandsReferenceKeys refs;
#ifdef SANDS_STAND_IN
    NgPipelineKey bones[6]; unsigned bone_count;
#else
    int nowait;
    unsigned vs_refs_left;
    NgPipeline *waiting;     /* the encoder's one blocking request, under s_ngc.lock */
#endif
    NgPipeline *head, *tail; /* low priority jobs, under s_ngc.lock */
    NgPipeline *map_head, *map_tail; /* the built-in list, behind everything */
    int maps;                /* restoring the built-in list */
    int preparing;           /* before the first frame: the usual workers wait */
    int no_maps;             /* the built-in list is not for the background */
    int stop;                /* the player skips the rest */
    SDL_AtomicInt prepared;
    Uint64 map_next;         /* ns, when its next job may start */
    SDL_Mutex *writer;
    SandsWarmLog log;
    int failed;
} sands_warm;

#ifndef SANDS_STAND_IN
#include "nowait.inc"

/* The encoder can take the job itself, or a worker may already have it.
 * Either way no other compiler should pick up work until it finishes. */
static void sands_blocking_job(NgPipeline *p)
{
    if (!sands_warm.nowait) return;
    SDL_LockMutex(s_ngc.lock);
    sands_warm.waiting = p;
    SDL_BroadcastCondition(s_ngc.cond);
    SDL_UnlockMutex(s_ngc.lock);
    if (p) {
        const NgPipelineKey *k = &p->key;
        const char *why = k->shader && k->shader < 4 ? "host pass" : k->composite ? "composite pass" :
            k->write ? "depth writer" : k->mask == 8 ? "alpha mask" : !k->blend ? "opaque draw" : "required blend";
        fprintf(stderr, "[SANDS] waiting for pipeline: no ready match for %s, shader=%u vs=%08x ps=%08x fast=%x layout=%x format=%u "
                "mask=%x blend=%u:%x/%x/%x depth=%x/%u/%x cull=%u/%u composite=%u small=%u stencil=%u\n",
                why, k->shader, k->translated_vs ? sands_warm_hash(k->translated_vs->words, k->translated_vs->count * 16) : 0,
                k->specialized_ps ? sands_warm_hash(k->specialized_ps->key, sizeof k->specialized_ps->key) : 0,
                k->sands_fast, k->vertex_stride, (unsigned)k->format, k->mask, k->blend, k->src, k->dst, k->op,
                k->depth, k->write, k->cmp, k->cull, k->ccw, k->composite, k->small_vsh, k->clear_stencil);
    }
}
#endif

/* Called under s_ngc.lock. Keep replay FIFO (newest first) even for
 * reference shaders, which normally go to the front of the live queue. */
static void sands_warm_queue(NgPipeline *p)
{
    NgPipeline **head = sands_warm.maps ? &sands_warm.map_head : &sands_warm.head;
    NgPipeline **tail = sands_warm.maps ? &sands_warm.map_tail : &sands_warm.tail;
    p->prewarmed = 1;
    if (*tail) (*tail)->job_next = p;
    else *head = p;
    *tail = p;
    sands_warm.queued++;
}

static NgPipeline *sands_warm_pop(void)
{
    NgPipeline *p = sands_warm.head;
    sands_warm.head = p->job_next;
    if (!sands_warm.head) sands_warm.tail = NULL;
    return p;
}

/* With SANDS_PREPARE=0 the built-in list is compiled behind the game. Two
 * compilers at full speed halved the frame rate of a busy map for a minute,
 * so one worker takes it and rests after each job for SANDS_WARM_REST (5)
 * times as long as it worked. Under s_ngc.lock: a job, or NULL with the time
 * left to rest. */
static NgPipeline *sands_warm_map_pop(Uint64 now, Uint64 *rest)
{
    NgPipeline *p = sands_warm.map_head;
    *rest = 0;
    if (!p) return NULL;
    if (now < sands_warm.map_next) {
        *rest = sands_warm.map_next - now;
        return NULL;
    }
    sands_warm.map_head = p->job_next;
    if (!sands_warm.map_head) sands_warm.map_tail = NULL;
    return p;
}

static void sands_warm_map_done(Uint64 start, Uint64 end)
{
    static int rest = -1;
    if (rest < 0) {
        const char *e = getenv("SANDS_WARM_REST");
        rest = e && *e ? atoi(e) : 5;
        if (rest < 0) rest = 0;
    }
    sands_warm.map_next = end + (end - start) * (Uint64)rest;
}

/* Under s_ngc.lock. A job already taken by a worker is absent from both
 * queues and must never be resubmitted. Give a blocking request priority
 * over speculative replay and live translations with usable fallbacks. */
static int sands_job_remove(NgPipeline **head, NgPipeline **tail, NgPipeline *p)
{
    NgPipeline *prev = NULL;
    for (NgPipeline *q = *head; q; prev = q, q = q->job_next) {
        if (q != p) continue;
        if (prev) prev->job_next = p->job_next;
        else *head = p->job_next;
        if (*tail == p) *tail = prev;
        return 1;
    }
    return 0;
}

static int sands_warm_remove(NgPipeline *p)
{
    return sands_job_remove(&sands_warm.head, &sands_warm.tail, p) ||
           sands_job_remove(&sands_warm.map_head, &sands_warm.map_tail, p);
}

/* Under s_ngc.lock. A draw that can go on without it met a pipeline still
 * waiting for its background turn: from now on it is an ordinary live job. */
static void sands_warm_wanted(NgPipeline *p)
{
    p->prewarmed = 2;
    if (!sands_warm_remove(p)) return;
    if (!p->key.translated_vs && !p->key.specialized_ps) {
        p->job_next = s_ngc.head;
        s_ngc.head = p;
        if (!s_ngc.tail) s_ngc.tail = p;
    } else {
        p->job_next = NULL;
        if (s_ngc.tail) s_ngc.tail->job_next = p;
        else s_ngc.head = p;
        s_ngc.tail = p;
    }
    SDL_BroadcastCondition(s_ngc.cond);
}

static void sands_warm_promote(NgPipeline *p)
{
    if (p == s_ngc.head) return;
    if (!sands_job_remove(&s_ngc.head, &s_ngc.tail, p) && !sands_warm_remove(p)) return;
    NgPipeline **next = &s_ngc.head;
    int keep_refs = p->key.translated_vs || p->key.specialized_ps;
#ifdef SANDS_NOWAIT_H
    if (sands_warm.waiting == p) keep_refs = 0; /* The reserved worker can take this job too. */
#endif
    if (keep_refs) {
        /* Keep the reserved reference worker able to take the head. */
        while (*next && (
#ifdef SANDS_STAND_IN
               (*next)->twin ||
#endif
               (!(*next)->key.translated_vs && !(*next)->key.specialized_ps)))
            next = &(*next)->job_next;
    }
    p->job_next = *next;
    *next = p;
    if (!p->job_next) s_ngc.tail = p;
    SDL_BroadcastCondition(s_ngc.cond);
}

#ifdef SANDS_STAND_IN
/* The program that draws any model with bones by interpreting the title's
 * vertex program, for one whose own is not there yet (absent.py). */
static NgPipelineKey sands_bones_key(const NgPipelineKey *k)
{
    NgPipelineKey bones = *k;
    bones.translated_vs = NULL; bones.specialized_ps = NULL;
    bones.sands_fast = bones.small_vsh = 0;
    bones.cull = bones.ccw = 0;
    bones.depth &= 3;
    return bones;
}
static void sands_collect_bones(const NgPipelineKey *k)
{
    if (k->shader < 5 || k->shader > 7 || k->shader == 6 || k->blend || k->composite || k->clear_stencil || !(k->depth & 1) || !k->write ||
        !k->translated_vs || k->translated_vs->cbytes != SANDS_VS_FULL || (k->mask & 7) != 7) return;
    NgPipelineKey bones = sands_bones_key(k);
    for (unsigned i = 0; i < sands_warm.bone_count; i++)
        if (!memcmp(&sands_warm.bones[i], &bones, sizeof bones)) return;
    if (sands_warm.bone_count < sizeof sands_warm.bones / sizeof *sands_warm.bones) sands_warm.bones[sands_warm.bone_count++] = bones;
}
#endif

static void sands_warm_restore(const SandsWarmKey *saved)
{
    NgPipelineKey key;
    if (!sands_warm_unpack(&key, saved)) return;
    /* The other form of vertices (compact.h): no draw will ask for it. */
    if (key.vertex_stride && !(key.vertex_stride & SANDS_VL_MARK) == sands_vl_on()) return;
    if ((key.vertex_stride && !s_ng.gpu_vsh) || (key.small_vsh && !s_ng.small_vs) ||
        (key.sands_fast && !s_fast.on) ||
        (key.composite && (!s_ng.pair_ps || !s_ng.quad_ps)) ||
        (key.shader >= 5 && (!s_ng.simple_ps || !s_ng.simple_alpha_ps))) return;
    if (saved->count) {
        key.translated_vs = ng_intern_vs(saved->vs, saved->count, 0);
        if (!key.translated_vs) return;
    }
    if (saved->has_ps == 1) {
        key.specialized_ps = ng_intern_ps(NULL, saved->ps, 0);
        if (!key.specialized_ps) return;
    }
    ng_pipeline(&key, 1);
    sands_collect_reference(&sands_warm.refs, &key);
#ifdef SANDS_STAND_IN
    sands_collect_bones(&key);
#else
    /* One interpreter per state and combiner, however many vertex programs
     * use it. Count only new jobs. Replay keeps them out of the journal. */
    NgPipelineKey ref;
    if (sands_warm.vs_refs_left && (key.depth & 1) && sands_vs_reference(&key, &ref)) {
        unsigned before = sands_warm.queued;
        ng_pipeline(&ref, 1);
        if (sands_warm.queued != before) sands_warm.vs_refs_left--;
    }
#endif
}

/* Optional one-time pretranslation of all vertex programs in retail shaders.bin
 * (SANDS_PRETRANSLATE=/path/to/shaders.bin). Fills shadercache/ before the
 * first frame so live play never stalls inside glslang/SPIRV-Tools. */
static struct { uint32_t seen, compiled, failed; } sands_pre_ctx;
static void sands_pretranslate_one(uint32_t id, const uint32_t *ins, uint32_t count, void *unused)
{
    const uint32_t *words = NULL;
    uint32_t pcount;
    NgTranslatedVertex *entry;
    (void)id; (void)unused;
    pcount = sands_vsh_pack(ins, count, &words);
    if (!pcount) return;
    entry = ng_intern_vs(words, pcount, 0);
    if (!entry) return;
    sands_pre_ctx.seen++;
    if (entry->attempted) return;
    if (ng_vertex_compile(entry)) sands_pre_ctx.compiled++;
    else sands_pre_ctx.failed++;
}
static void sands_pretranslate_shaders(void)
{
    const char *path = getenv("SANDS_PRETRANSLATE");
    Uint64 t0;
    int total;
    if (!path || !*path || !s_ng.gpu_vsh) return;
    memset(&sands_pre_ctx, 0, sizeof sands_pre_ctx);
    t0 = SDL_GetTicks();
    total = sands_shaders_bin_load(path, sands_pretranslate_one, NULL);
    if (total < 0)
        fprintf(stderr, "[SANDS] pretranslate failed to read %s\n", path);
    else
        fprintf(stderr, "[SANDS] pretranslate shaders.bin: %d records, %u packed, %u compiled, %u failed in %llu ms\n",
                total, sands_pre_ctx.seen, sands_pre_ctx.compiled, sands_pre_ctx.failed,
                (unsigned long long)(SDL_GetTicks() - t0));
}

/* Pipelines that a tour of the game's maps needed (warm_seed.py). A room met
 * for the first time used to compile its own for up to 14 seconds. They are
 * prepared once, slowly and behind everything else, and then come from the
 * driver's cache. */
#if __has_include("warm_seed.bin")
static const unsigned char sands_warm_seed[] = {
#embed "warm_seed.bin"
};
static void sands_warm_known(void)
{
    const char *e = getenv("SANDS_WARM_SEED");
    SandsWarmLog seed = {0};
    unsigned before = sands_warm.queued;
    if (e && *e == '0') return;
    size_t bytes = sizeof sands_warm_seed;
#ifdef SANDS_WARM_BASE_BYTES
    const char *extra = getenv("SANDS_WARM_EXTRA");
    if (extra && *extra == '0') bytes = SANDS_WARM_BASE_BYTES;
#endif
    seed.file = fmemopen((void *)sands_warm_seed, bytes, "rb");
    if (!seed.file) return;
    sands_warm.maps = 1;
    sands_warm_read(&seed, sands_warm_restore);
    sands_warm.maps = 0;
    fclose(seed.file);
    fprintf(stderr, seed.next ? "[SANDS] %u more pipelines known from the maps\n"
                              : "[SANDS] the list of map pipelines is from another build\n",
            sands_warm.queued - before);
}
#elif __has_include("recipe.bin")
#include "recipe.h"
static const unsigned char sands_recipe_data[] = {
#embed "recipe.bin"
};
extern void sands_vsh_assembled(SandsShaderBinVisitor, void *, int);
static void sands_recipe_one(uint32_t id, const uint32_t *ins, uint32_t count, void *ctx)
{
    const uint32_t *words = NULL;
    (void)id;
    count = sands_vsh_pack(ins, count, &words);
    sands_recipe_match(ctx, words, count);
}

/* The list with every program that can be had without the title. */
static SandsRecipe *sands_recipe_known(int assembled)
{
    extern const char *xbox_path_get_game_dir(void);
    extern int resot_path_kind(const char *, const char *, char *, size_t);
    char path[2048];
    /* A damaged generator key can still look like a valid table entry. */
    if (sizeof sands_recipe_data % 4 ||
        sands_warm_hash(sands_recipe_data, sizeof sands_recipe_data) != SANDS_RECIPE_SUM) return NULL;
    SandsRecipe *r = sands_recipe_open(sands_recipe_data, sizeof sands_recipe_data);
    if (!r) return NULL;
    if (resot_path_kind(xbox_path_get_game_dir(), "shaders.bin", path, sizeof path) == 1)
        sands_shaders_bin_load(path, sands_recipe_one, r);
    if (assembled) sands_vsh_assembled(sands_recipe_one, r, 0);
    return r;
}
static SDL_SpinLock sands_recipe_lock;      /* both threads pack with one interpreter */
static void sands_recipe_enter(void) { while (!SDL_TryLockSpinlock(&sands_recipe_lock)) SDL_Delay(1); }

#ifdef NV097_RESOT_DIRECT_RECIPE
/* Ownership goes to the game thread for the generator, then back to the
 * executor with one command in the ring. Neither waits for the other. */
static SandsRecipe *sands_to_make, *sands_made;
static int sands_recipe_was_read;           /* under the lock */
int sands_warm_generate(void (*make)(uint32_t))
{
    const char *e = getenv("SANDS_WARM_SEED"), *cache = getenv("SANDS_VSH_CACHE");
    if ((e && *e == '0') || (cache && *cache == '0')) return 0;
    sands_recipe_enter();
    SandsRecipe *r = __atomic_exchange_n(&sands_to_make, NULL, __ATOMIC_ACQUIRE);
    /* The title asks for its first program seconds before its first picture
     * starts the executor. What is made now is in the file when the list is
     * read, and the picture of prepare.h counts all of it. */
    int early = !r && !sands_recipe_was_read;
    if (early) r = sands_recipe_known(1);
    if (!r) {
        SDL_UnlockSpinlock(&sands_recipe_lock);
        return 0;
    }
    for (uint32_t i = 0; i < r->programs; i++) {
        const SandsRecipeName *missing = sands_recipe_missing(r, i);
        if (missing && missing->key != UINT32_MAX) make(missing->key);
    }
    sands_vsh_assembled(sands_recipe_one, r, 1);
    SDL_UnlockSpinlock(&sands_recipe_lock);
    if (early) {
        free(r);
        return 0;
    }
    __atomic_store_n(&sands_made, r, __ATOMIC_RELEASE);
    return 1;
}

static void sands_warm_generated(void)
{
    SandsRecipe *r = __atomic_exchange_n(&sands_made, NULL, __ATOMIC_ACQUIRE);
    if (!r) return;
    EnterCriticalSection(&s_hw.lock);  /* An idle present can also post a batch. */
    if (s_ngc.async && !sands_warm.stop) {
        ng_join();  /* The encoder also calls ng_pipeline and sees replaying. */
        SDL_LockMutex(s_ngc.lock);
        sands_warm.no_maps = 0;
        SDL_UnlockMutex(s_ngc.lock);
        sands_warm.replaying = sands_warm.maps = 1;
        sands_recipe_visit(r, sands_warm_restore);
        sands_warm.replaying = sands_warm.maps = 0;
    }
    LeaveCriticalSection(&s_hw.lock);
    free(r);
}
#endif

static void sands_warm_known(void)
{
    const char *e = getenv("SANDS_WARM_SEED"), *cache = getenv("SANDS_VSH_CACHE");
    int assembled = !(cache && *cache == '0');
    if (e && *e == '0') return;
    sands_recipe_enter();
    SandsRecipe *r = sands_recipe_known(assembled);
#ifdef NV097_RESOT_DIRECT_RECIPE
    sands_recipe_was_read = 1;
#endif
    SDL_UnlockSpinlock(&sands_recipe_lock);
    if (!r) return;
    unsigned before = sands_warm.queued;
    sands_warm.maps = 1;
    unsigned draws = sands_recipe_visit(r, sands_warm_restore);
    sands_warm.maps = 0;
    fprintf(stderr, "[SANDS] recipe: %u pipelines (%u newly queued), %u of %u vertex programs\n",
            draws, sands_warm.queued - before, r->found, r->programs);
#ifdef NV097_RESOT_DIRECT_RECIPE
    if (assembled && !getenv("SANDS_VSH_ENUM")) {
        for (uint32_t i = 0; i < r->programs; i++) {
            const SandsRecipeName *missing = sands_recipe_missing(r, i);
            if (!missing || missing->key == UINT32_MAX) continue;
            __atomic_store_n(&sands_to_make, r, __ATOMIC_RELEASE);
            return;
        }
    }
#endif
    free(r);
}
#else
static void sands_warm_known(void) {}
#endif

/* Everything known, before the first frame. Until 22 December the built-in
 * list was compiled behind the game: 17 minutes of play were not enough for
 * it, it took cores from the game and its sound, and what a new room needed
 * waited up to 160 s for its turn. A pipeline the driver's cache has takes
 * 2 ms, all of them about a second, and nothing is shown. Without the cache
 * (a first start, new firmware) the picture of prepare.h counts them; B skips
 * the rest, which is then compiled when a draw asks for it, and the next
 * start goes on here. SANDS_PREPARE=0 is the old way, SANDS_PREPARE=only ends
 * the game after this. */
static int SDLCALL sands_prepare_worker(void *unused)
{
    extern void resot_android_thread_cores(int);
    (void)unused;
    resot_android_thread_cores(0);
    SDL_LockMutex(s_ngc.lock);
    while (!sands_warm.stop) {
        Uint64 rest;
        NgPipeline *p = sands_warm.head ? sands_warm_pop() : sands_warm_map_pop(~(Uint64)0, &rest);
        if (!p) break;
        SDL_UnlockMutex(s_ngc.lock);
        p->gpu = ng_pipeline_build(&p->key, 1, 0);
        SDL_SetAtomicInt(&p->state, p->gpu ? NG_PSO_READY : NG_PSO_FAILED);
        SDL_AddAtomicInt(&s_ngc.compiled, 1);
        SDL_AddAtomicInt(&sands_warm.prepared, 1);
        SDL_LockMutex(s_ngc.lock);
    }
    SDL_UnlockMutex(s_ngc.lock);
    return 0;
}

/* The console's B is the game's A: both skip, once they have been up. */
static int sands_prepare_skip(void)
{
    static int up;
    int down = 0, n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n; i++) {
        SDL_Gamepad *pad = SDL_GetGamepadFromID(ids[i]);
        if (pad) down |= SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) | SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST);
    }
    SDL_free(ids);
    if (!down) up = 1;
    return down && up;
}

/* Nothing else presents yet. `total` 0 leaves the screen black. */
static void sands_prepare_show(unsigned done, unsigned total)
{
    static SDL_GPUTexture *picture;
    static SDL_GPUTransferBuffer *upload;
    SDL_GPUTextureCreateInfo ti = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = SANDS_PREPARE_W, .height = SANDS_PREPARE_H,
        .layer_count_or_depth = 1, .num_levels = 1 };
    SDL_GPUTransferBufferCreateInfo bi = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, SANDS_PREPARE_W * SANDS_PREPARE_H * 4, 0 };
    SDL_GPUCommandBuffer *cb;
    SDL_GPUTexture *screen = NULL;
    Uint32 w = 0, h = 0;
    uint32_t *px;
    if (!picture) picture = SDL_CreateGPUTexture(s_ng.device, &ti);
    if (!upload) upload = SDL_CreateGPUTransferBuffer(s_ng.device, &bi);
    if (!picture || !upload || !(px = SDL_MapGPUTransferBuffer(s_ng.device, upload, true))) return;
    if (total) sands_prepare_picture(px, done, total);
    else for (int i = 0; i < SANDS_PREPARE_W * SANDS_PREPARE_H; i++) px[i] = 0xFF000000u;
    SDL_UnmapGPUTransferBuffer(s_ng.device, upload);
    if (!(cb = SDL_AcquireGPUCommandBuffer(s_ng.device))) return;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureTransferInfo from = { .transfer_buffer = upload, .pixels_per_row = SANDS_PREPARE_W, .rows_per_layer = SANDS_PREPARE_H };
    SDL_GPUTextureRegion to = { .texture = picture, .w = SANDS_PREPARE_W, .h = SANDS_PREPARE_H, .d = 1 };
    SDL_UploadToGPUTexture(copy, &from, &to, true);
    SDL_EndGPUCopyPass(copy);
    if (SDL_WaitAndAcquireGPUSwapchainTexture(cb, s_ng.window, &screen, &w, &h) && screen) {
        SDL_GPUBlitInfo blit = { .source = { .texture = picture, .w = SANDS_PREPARE_W, .h = SANDS_PREPARE_H },
            .destination = { .texture = screen, .w = w, .h = h }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR };
        SDL_BlitGPUTexture(cb, &blit);
    }
    SDL_SubmitGPUCommandBuffer(cb);
    if (total) return;
    SDL_ReleaseGPUTexture(s_ng.device, picture);
    SDL_ReleaseGPUTransferBuffer(s_ng.device, upload);
    picture = NULL; upload = NULL;
}

static void sands_prepare(void)
{
    const char *e = getenv("SANDS_PREPARE");
    SDL_Thread *thread[4] = {0};
    unsigned total = sands_warm.queued, done;
    Uint64 start = SDL_GetTicks(), drawn = 0, took;
    int workers = 0, shown = 0;
    for (int i = 0; total && i < 4; i++)
        if ((thread[i] = SDL_CreateThread(sands_prepare_worker, "resot-prepare", NULL)) != NULL) workers++;
    while (workers && (done = (unsigned)SDL_GetAtomicInt(&sands_warm.prepared)) < total && !sands_warm.stop) {
        Uint64 now = SDL_GetTicks();
        if (now - start >= SANDS_PREPARE_AFTER_MS && now - drawn >= 200) {
            if (sands_prepare_skip()) {
                SDL_LockMutex(s_ngc.lock);
                sands_warm.stop = 1;
                SDL_UnlockMutex(s_ngc.lock);
            }
            sands_prepare_show(done, total);
            shown = 1;
            drawn = now;
        }
        SDL_Delay(10);
    }
    for (int i = 0; i < 4; i++) if (thread[i]) SDL_WaitThread(thread[i], NULL);
    took = SDL_GetTicks() - start;
    done = (unsigned)SDL_GetAtomicInt(&sands_warm.prepared);
    if (total) fprintf(stderr, "[SANDS] %u of %u pipelines prepared in %.1f s by %d threads%s\n",
                       done, total, took / 1000.0, workers, sands_warm.stop ? ", the rest skipped" : "");
    if (done && !s_ng_cache_save(s_ng.device))   /* writes only what the card does not have */
        fprintf(stderr, "[HW native] pipeline cache save failed: %s\n", SDL_GetError());
    if (shown) sands_prepare_show(0, 0);
    if (e && !strcmp(e, "only")) {
        fflush(NULL);
        _exit(0);
    }
}

/* New pipelines go to the card while a loading picture is up, and at the end
 * (linux.c): each time it is 15-18 MB. Any thread. */
void sands_save_pipelines(void)
{
    if (!s_ng_cache_save || !s_ngc.running) return;
    SDL_LockMutex(s_ngc.lock);
    s_ngc.save = 1;
    SDL_BroadcastCondition(s_ngc.cond);
    SDL_UnlockMutex(s_ngc.lock);
}

/* ng_init sets the Vulkan cache path from this same working directory. */
#define SANDS_WARM_PATH "vulkan-prewarm.bin"
static void sands_warm_start(void)
{
    const char *enabled = getenv("SANDS_PIPELINE_PREWARM");
#ifndef SANDS_STAND_IN
    sands_warm.nowait = s_ngc.async && s_ng.active == 100 && sands_env_on("SANDS_NO_PSO_WAIT");
    /* The list has eight depth-tested shader 4 states. Bound the extra work
     * even if a player's journal has many more. */
    if (sands_warm.nowait && sands_compact_wait_mode() == 2 && sands_env_on("SANDS_PS_PREWARM"))
        sands_warm.vs_refs_left = 8;
#endif
    if (s_ng.active != 100 || !s_ng_cache_save) return;
    sands_pretranslate_shaders();
    if (enabled && *enabled == '0') return;
    sands_warm.writer = SDL_CreateMutex();
    if (!sands_warm.writer) return;
    SandsWarmLog *log = &sands_warm.log;
    log->file = fopen(SANDS_WARM_PATH, "rb");
    Uint64 start = SDL_GetTicks();
    const char *prepare = getenv("SANDS_PREPARE");
    int before = s_ngc.async && !(prepare && *prepare == '0');
    if (before) {
        SDL_LockMutex(s_ngc.lock);
        sands_warm.preparing = sands_warm.no_maps = 1;
        SDL_UnlockMutex(s_ngc.lock);
    }
    sands_warm.replaying = 1;
    if (log->file) sands_warm_read(log, s_ngc.async ? sands_warm_restore : NULL);
    if (s_ngc.async) sands_warm_known();
    /* Behind every specialization and all live jobs. These are speculative
     * and never recorded back into the guest journal. */
    const char *refs = getenv("SANDS_PS_PREWARM");
    if (sands_compact_wait_mode() == 2 && !(refs && *refs == '0')) {
        for (unsigned i = 0; i < sands_warm.refs.count; ++i)
            ng_pipeline(&sands_warm.refs.key[i], 1);
    }
#ifdef SANDS_STAND_IN
    for (unsigned i = 0; i < sands_warm.bone_count; ++i)
        ng_pipeline(&sands_warm.bones[i], 1);
    if (sands_warm.bone_count) fprintf(stderr, "[SANDS] programs for any model with bones: %u\n", sands_warm.bone_count);
#endif
    sands_warm.replaying = 0;
    if (log->file) fclose(log->file);
    log->file = NULL;
    if (sands_warm.queued)
        fprintf(stderr, "[HW native] pipeline prewarm: %u queued in %llu ms\n",
                sands_warm.queued, (unsigned long long)(SDL_GetTicks() - start));
    if (before) {
        sands_prepare();
        SDL_LockMutex(s_ngc.lock);
        sands_warm.preparing = 0;
        SDL_BroadcastCondition(s_ngc.cond);
        SDL_UnlockMutex(s_ngc.lock);
    }
}

/* Called once per successful live guest build, after publishing READY and
 * waking waiters. Never hold the compiler queue lock across filesystem I/O. */
static void sands_warm_record(const NgPipelineKey *key)
{
    if (!sands_warm.writer || (key->shader && key->shader < 4)) return;
    SDL_LockMutex(sands_warm.writer);
    SandsWarmLog *log = &sands_warm.log;
    if (!sands_warm.failed) {
        if (!log->file) log->file = fopen(SANDS_WARM_PATH, log->next ? "r+b" : "wb");
        /* A timed benchmark can end without ng_shutdown. Push the worker's
         * last record to the OS too, without forcing a sync to the card. */
        if (!log->file || !sands_warm_append(log, key) ||
            (s_ngc.async && fflush(log->file))) sands_warm.failed = 1;
    }
    SDL_UnlockMutex(sands_warm.writer);
}

static void sands_warm_stop(void)
{
#ifdef NV097_RESOT_DIRECT_RECIPE
    free(__atomic_exchange_n(&sands_to_make, NULL, __ATOMIC_ACQUIRE));
    free(__atomic_exchange_n(&sands_made, NULL, __ATOMIC_ACQUIRE));
#endif
    if (sands_warm.log.file) fclose(sands_warm.log.file);
    if (sands_warm.writer) SDL_DestroyMutex(sands_warm.writer);
    memset(&sands_warm, 0, sizeof sands_warm);
}
