/* Local Vulkan PSO journal. Fixed slots bound both the startup read and the
 * amount of speculative driver state. A torn slot never shifts its neighbours.
 * All on-disk fields are 32-bit words in the port's native byte order. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compact.h"

enum { SANDS_WARM_LIMIT = 4096, SANDS_WARM_SCALARS = 15 };
typedef struct {
    uint32_t state[SANDS_WARM_SCALARS], format, count, has_ps;
    uint32_t vs[NV2A_VSH_SLOTS * 4], ps[RESOT_PS_KEY_WORDS];
} SandsWarmKey;
typedef struct {
    uint32_t serial;
    SandsWarmKey key;
    uint32_t checksum;
} SandsWarmRecord;
static const uint32_t sands_warm_header[] = {
    0x5350534f, 1, SANDS_WARM_BUILD, sizeof(SandsWarmRecord), SANDS_WARM_LIMIT
};

_Static_assert(offsetof(NgPipelineKey, clear_stencil) + sizeof(uint32_t) ==
               sizeof(((SandsWarmKey *)0)->state), "Update PSO scalar layout");
_Static_assert(offsetof(NgPipelineKey, specialized_ps) == 64 &&
               offsetof(NgPipelineKey, translated_vs) == 72 &&
               offsetof(NgPipelineKey, format) == 80 && sizeof(NgPipelineKey) == 88,
               "Update PSO journal for the new native key");

static uint32_t sands_warm_hash(const void *data, size_t size)
{
    const uint8_t *bytes = data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < size; i += 4) {
        uint32_t word;
        memcpy(&word, bytes + i, 4);
        h = (h ^ word) * 16777619u;
    }
    return h;
}

static int sands_warm_pack(SandsWarmKey *out, const NgPipelineKey *key)
{
    const NgTranslatedVertex *vs = key->translated_vs;
    if ((key->shader && key->shader < 4) || key->shader > 8 ||
        (vs && (!vs->count || vs->count > NV2A_VSH_SLOTS))) return 0;
    memset(out, 0, sizeof *out);
    memcpy(out->state, key, sizeof out->state);
    out->format = key->format;
    if (vs) {
        out->count = vs->count;
        memcpy(out->vs, vs->words, vs->count * 16);
    }
    if (key->specialized_ps) {
        out->has_ps = 1;
        memcpy(out->ps, key->specialized_ps->key, sizeof out->ps);
    }
    /* Older builds refuse has_ps above 1 and skip the record. */
    if (key->sands_fast) out->has_ps = key->sands_fast << 8;
    return 1;
}

/* Leave padding zero: ng_pipeline hashes and compares the entire native key. */
static int sands_warm_unpack(NgPipelineKey *key, const SandsWarmKey *in)
{
    memset(key, 0, sizeof *key);
    memcpy(key, in->state, sizeof in->state);
    key->format = in->format;
    if (in->has_ps > 1) {
        key->sands_fast = in->has_ps >> 8;
        if ((in->has_ps & 255) || (!in->count && key->shader && key->shader != 6 && key->shader != 8)) return 0;
        if (key->composite ? (key->shader && key->shader != 4) || key->sands_fast != SANDS_COMPOSITE_PLAIN :
            key->shader < 5 || !sands_fast_valid(key->sands_fast)) return 0;
    }
    if (in->count > NV2A_VSH_SLOTS ||
        (key->format != SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM && key->format != SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM) ||
        (key->shader && key->shader < 4) || key->shader > 8 ||
        (key->composite && key->composite != 2 && key->composite != 4 && key->composite != 8 && key->composite != 9) || /* composite.h, level.h */
        key->clear_stencil || key->mask > 15 || (key->depth & 0xFC) ||
        key->cull > 2 || key->small_vsh > 1) return 0;
    uint32_t stride = key->vertex_stride;
    int gpu = key->shader == 4 || key->shader == 5 || key->shader == 7;
    if (gpu ? (stride != 16 && stride != 32 && stride != 64 && stride != 128 && !sands_vl_valid(stride))
            : (stride || in->count || key->small_vsh)) return 0;
    int ps = in->has_ps == 1;
    if ((ps && key->composite) ||
        ((ps || key->composite) && key->shader && key->shader != 4)) return 0;
    return 1;
}

typedef struct {
    FILE *file;
    uint32_t next;
    int positioned;
} SandsWarmLog;

static int sands_warm_newest(const void *a, const void *b)
{
    const SandsWarmRecord *x = *(SandsWarmRecord *const *)a;
    const SandsWarmRecord *y = *(SandsWarmRecord *const *)b;
    return (x->serial < y->serial) - (x->serial > y->serial);
}

/* Read once before any live draws. The callback interns the programs and
 * queues the PSO. Its input is valid only for the duration of the call. */
static void sands_warm_read(SandsWarmLog *log, void (*visit)(const SandsWarmKey *))
{
    uint32_t header[sizeof sands_warm_header / sizeof(uint32_t)];
    log->next = log->positioned = 0;
    if (fseek(log->file, 0, SEEK_END) ||
        ftell(log->file) > (long)(sizeof header + SANDS_WARM_LIMIT * sizeof(SandsWarmRecord)) ||
        fseek(log->file, 0, SEEK_SET) || fread(header, sizeof header, 1, log->file) != 1 ||
        memcmp(header, sands_warm_header, sizeof header)) return;
    SandsWarmRecord *records = malloc(SANDS_WARM_LIMIT * sizeof *records);
    if (!records) return;
    size_t n = fread(records, sizeof *records, SANDS_WARM_LIMIT, log->file);
    SandsWarmRecord **order = malloc(SANDS_WARM_LIMIT * sizeof *order);
    if (!order) { free(records); return; }
    size_t valid = 0;
    for (size_t i = 0; i < n; i++) {
        SandsWarmRecord *r = &records[i];
        if (!r->serial || (r->serial - 1) % SANDS_WARM_LIMIT != i ||
            r->checksum != sands_warm_hash(r, offsetof(SandsWarmRecord, checksum))) continue;
        order[valid++] = r;
    }
    qsort(order, valid, sizeof *order, sands_warm_newest);
    log->next = valid ? order[0]->serial + 1 : 1;
    if (!visit) { free(order); free(records); return; }
    const SandsWarmKey **seen = calloc(2 * SANDS_WARM_LIMIT, sizeof *seen);
    if (!seen) { free(order); free(records); return; }
    for (size_t i = 0; i < valid; i++) {
        const SandsWarmKey *key = &order[i]->key;
        size_t slot = sands_warm_hash(key, sizeof *key) % (2 * SANDS_WARM_LIMIT);
        while (seen[slot] && memcmp(seen[slot], key, sizeof *key))
            slot = (slot + 1) % (2 * SANDS_WARM_LIMIT);
        if (seen[slot]) continue;
        seen[slot] = key;
        visit(key);
    }
    free(seen);
    free(order);
    free(records);
}

/* Start a new journal on the first successful build if there was no usable
 * header. Otherwise overwrite only the oldest slot (or a partial tail). */
static int sands_warm_append(SandsWarmLog *log, const NgPipelineKey *key)
{
    SandsWarmRecord record;
    if (!sands_warm_pack(&record.key, key)) return 1;
    if (!log->next) {
        if (fseek(log->file, 0, SEEK_SET) ||
            fwrite(sands_warm_header, sizeof sands_warm_header, 1, log->file) != 1) return 0;
        log->next = 1;
    }
    uint32_t index = (log->next - 1) % SANDS_WARM_LIMIT;
    /* Seek only on reopen and wrap. Sequential builds share a stdio buffer. */
    if ((!log->positioned || !index) &&
        fseek(log->file, sizeof sands_warm_header + index * sizeof record, SEEK_SET)) return 0;
    log->positioned = 1;
    record.serial = log->next++;
    record.checksum = sands_warm_hash(&record, offsetof(SandsWarmRecord, checksum));
    return fwrite(&record, sizeof record, 1, log->file) == 1;
}
