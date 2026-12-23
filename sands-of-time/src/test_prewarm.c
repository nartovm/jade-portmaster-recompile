#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <unistd.h>

#define NV2A_VSH_SLOTS 136
#define RESOT_PS_KEY_WORDS 41
#define SANDS_WARM_BUILD 12345
enum { SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM = 42, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM = 43 };
typedef struct { uint32_t count, words[NV2A_VSH_SLOTS * 4]; } NgTranslatedVertex;
typedef struct { uint32_t key[RESOT_PS_KEY_WORDS]; } NgTranslatedFragment;
typedef struct {
    uint32_t composite, shader, mask, blend, src, dst, op, depth, write, cmp, cull, ccw;
    uint32_t vertex_stride, small_vsh, clear_stencil, sands_fast;
    NgTranslatedFragment *specialized_ps;
    NgTranslatedVertex *translated_vs;
    uint32_t format;
} NgPipelineKey;

#include "fast_ps.h"
#include "prewarm.h"

static NgTranslatedVertex vs;
static NgTranslatedFragment ps;
static NgPipelineKey original = {
    0, 4, 15, 1, 0x302, 0x303, 0x8006, 3, 1, 0x203, 2, 1, 64, 0, 0, 0,
    &ps, &vs, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM
};
static uint32_t ids[SANDS_WARM_LIMIT], count;

static void collect(const SandsWarmKey *saved)
{
    NgPipelineKey restored, expected = original;
    memset(&restored, 0xff, sizeof restored);
    assert(sands_warm_unpack(&restored, saved));
    assert(!restored.specialized_ps && !restored.translated_vs);
    assert(saved->has_ps && !memcmp(saved->ps, ps.key, sizeof ps.key));
    assert(saved->count == vs.count && !memcmp(saved->vs, vs.words, vs.count * 16));
    expected.specialized_ps = NULL;
    expected.translated_vs = NULL;
    expected.src = restored.src;
    assert(!memcmp(&expected, &restored, sizeof restored));
    assert(count < SANDS_WARM_LIMIT);
    ids[count++] = restored.src;
}

static void read_log(SandsWarmLog *log)
{
    count = log->next = 0;
    sands_warm_read(log, collect);
}

static void add(SandsWarmLog *log, uint32_t id)
{
    NgPipelineKey key = original;
    key.src = id;
    assert(sands_warm_append(log, &key));
}

int main(void)
{
    vs.count = NV2A_VSH_SLOTS;
    for (size_t i = 0; i < vs.count * 4; i++) vs.words[i] = 1234 + i;
    for (size_t i = 0; i < RESOT_PS_KEY_WORDS; i++) ps.key[i] = i + 5;
    SandsWarmLog log = { .file = tmpfile() };
    assert(log.file);
    read_log(&log);
    assert(!count);
    add(&log, 10); add(&log, 20); add(&log, 10); add(&log, 30);
    read_log(&log);
    assert(count == 3 && ids[0] == 30 && ids[1] == 10 && ids[2] == 20);

    /* A short tail must not swallow the next append. */
    assert(!ftruncate(fileno(log.file), sizeof sands_warm_header + 4 * sizeof(SandsWarmRecord) - 1));
    read_log(&log);
    assert(count == 2 && ids[0] == 10 && ids[1] == 20);
    add(&log, 40);
    assert(!fseek(log.file, sizeof sands_warm_header + sizeof(SandsWarmRecord) +
                  offsetof(SandsWarmRecord, key.ps), SEEK_SET));
    assert(fputc(0xff, log.file) == 0xff);
    read_log(&log);
    assert(count == 2 && ids[0] == 40 && ids[1] == 10);

    for (uint32_t i = 1; i <= SANDS_WARM_LIMIT + 10; i++) add(&log, i);
    read_log(&log);
    assert(count == SANDS_WARM_LIMIT);
    for (uint32_t i = 0; i < count; i++) assert(ids[i] == SANDS_WARM_LIMIT + 10 - i);
    assert(ftell(log.file) == (long)(sizeof sands_warm_header + count * sizeof(SandsWarmRecord)));
    for (size_t i = 0; i < 4; i++) {
        assert(!fseek(log.file, i * 4, SEEK_SET));
        assert(fputc(0xfe, log.file) == 0xfe);
        read_log(&log);
        assert(!count);
        assert(!fseek(log.file, 0, SEEK_SET));
        assert(fwrite(sands_warm_header, sizeof sands_warm_header, 1, log.file) == 1);
    }
    fclose(log.file);

    SandsWarmKey saved;
    NgPipelineKey key = original, restored;
    key.specialized_ps = NULL;
    key.translated_vs = NULL;
    key.composite = 4;
    key.small_vsh = 1;
    assert(sands_warm_pack(&saved, &key) && !saved.has_ps && !saved.count);
    {   /* a specialized one-stage program travels as its mode */
        NgPipelineKey fast = original, back;
        SandsWarmKey packed;
        fast.shader = 7; fast.specialized_ps = NULL; fast.sands_fast = SANDS_FAST_ON | SANDS_FAST_GEQUAL | SANDS_FAST_TWICE;
        assert(sands_warm_pack(&packed, &fast) && packed.has_ps > 1 && sands_warm_unpack(&back, &packed));
        fast.translated_vs = NULL;
        assert(!memcmp(&fast, &back, sizeof back));
        packed.has_ps |= SANDS_FAST_GREATER << 8;
        assert(!sands_warm_unpack(&back, &packed));
        packed.has_ps = 2;
        assert(!sands_warm_unpack(&back, &packed));
        /* Without a vertex program: only the shaders for vertices the runtime has transformed. */
        fast.vertex_stride = fast.small_vsh = 0;
        for (fast.shader = 5; fast.shader <= 8; fast.shader++) {
            assert(sands_warm_pack(&packed, &fast) && !packed.count);
            if (fast.shader == 5 || fast.shader == 7) { assert(!sands_warm_unpack(&back, &packed)); continue; }
            assert(sands_warm_unpack(&back, &packed) && !memcmp(&fast, &back, sizeof back));
            packed.has_ps |= SANDS_FAST_MODES << 8; assert(!sands_warm_unpack(&back, &packed));
        }
        /* A bloom composite: its general program, its plain one, nothing else. */
        fast = original; fast.specialized_ps = NULL; fast.shader = 4; fast.composite = 2; fast.sands_fast = SANDS_COMPOSITE_PLAIN;
        assert(sands_warm_pack(&packed, &fast) && sands_warm_unpack(&back, &packed));
        fast.translated_vs = NULL;
        assert(!memcmp(&fast, &back, sizeof back));
        packed.has_ps = (SANDS_FAST_ON | SANDS_FAST_FOG) << 8; assert(!sands_warm_unpack(&back, &packed));
        packed.has_ps = 1; assert(!sands_warm_unpack(&back, &packed));
        /* The same with vertices the runtime transformed, and for the display's image. */
        fast.shader = fast.vertex_stride = fast.small_vsh = 0; fast.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        assert(sands_warm_pack(&packed, &fast) && !packed.count && sands_warm_unpack(&back, &packed) && !memcmp(&fast, &back, sizeof back));
        packed.has_ps = SANDS_FAST_ON << 9; assert(!sands_warm_unpack(&back, &packed));
        packed.has_ps = SANDS_COMPOSITE_PLAIN << 8; packed.format++; assert(!sands_warm_unpack(&back, &packed));
    }
    assert(sands_warm_unpack(&restored, &saved) && !memcmp(&restored, &key, sizeof key));
    saved.count = NV2A_VSH_SLOTS + 1;
    assert(!sands_warm_unpack(&restored, &saved));
    key.shader = 2;
    assert(!sands_warm_pack(&saved, &key));
    vs.count = 1;
    assert(sands_warm_pack(&saved, &original) && saved.vs[3] && !saved.vs[4]);
}
