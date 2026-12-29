#ifndef SANDS_ROOMPACK_H
#define SANDS_ROOMPACK_H

#include <pthread.h>
#include <stdatomic.h>
#include "texture16.h"
#include "sands_tex_neon.h"

/* Jobs own the guest bytes only until decode finishes. The output belongs
 * to the normal upload queue, which can move as it grows.
 * glibc puts the game's static TLS (about 454 KiB) on each stack too. */
enum { SANDS_PACK_WORKERS = 3, SANDS_PACK_SLOTS = 6, SANDS_PACK_BYTES = 256 << 10,
       SANDS_PACK_STACK = 768 << 10, SANDS_PACK_TRANSFER = 2 << 20 };
typedef struct {
    uint32_t *pixels;
    uint32_t w, h, color, kind;
    uint32_t palette[256];
    uint8_t src[SANDS_PACK_BYTES];
} SandsPackJob;

/* Only full DXT blocks enter here. In three-colour mode a pair of set
 * selector bits means transparent black. The image format must be known
 * before the worker finishes, even if only one pixel is transparent. */
static inline unsigned sands_pack_dxt1_kind(const uint8_t *src, size_t bytes, unsigned supported)
{
    unsigned kind = SANDS_565;
    for (size_t i = 0; i < bytes; i += 8) {
        uint32_t endpoints = sands_tex_u32(src + i);
        uint32_t indices = sands_tex_u32(src + i + 4);
        if ((endpoints & 65535) <= (endpoints >> 16) && (indices & (indices >> 1) & 0x55555555u)) {
            kind = SANDS_1555;
            break;
        }
    }
    return supported & (1u << kind) ? kind : SANDS_BGRA8;
}

static inline int sands_pack_accept(uint32_t w, uint32_t h, uint32_t color, int palette)
{
    if (!w || !h || w > 4096 || h > 4096 || w*h < 4096 || (w == 256 && h == 64))
        return 0; /* The menu logo is recognised by its decoded pixels. */
    switch (color) {
    case 0x0c: case 0x0e: case 0x0f:
        return !((w | h) & 3) && w*h <= SANDS_PACK_BYTES * (color == 0x0c ? 2u : 1u);
    case 0x06: case 0x07: case 0x0b:
        return !(w & (w-1)) && !(h & (h-1)) && (color != 0x0b || palette) &&
               w*h <= SANDS_PACK_BYTES / (color == 0x0b ? 1u : 4u);
    default: return 0;
    }
}

static inline void sands_pack_decode(SandsPackJob *j)
{
    if (!j->kind) {
        /* Admission above guarantees that the bulk decoder handles the face. */
        sands_decode_texture_fast(j->pixels, j->src, j->w, j->h, 0, j->color, j->palette);
        return;
    }
    /* A block row at a time keeps the BGRA intermediate off the queue.
     * Use the same interpolation and rounding as the synchronous path. */
    uint32_t row[4 * 4096];
    for (uint32_t y = 0; y < j->h; y += 4) {
        sands_tex_dxt_full(row, j->src + y*j->w/2, j->w, 4, 0x0c);
        sands_pack_texture(row, 4*j->w, j->kind);
        memcpy(j->pixels + y*j->w/2, row, 8*j->w);
    }
}

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t work, done;
    pthread_t threads[SANDS_PACK_WORKERS];
    unsigned count, head, pending;
    _Atomic unsigned live;
    int stop;
    SandsPackJob *queue[SANDS_PACK_SLOTS];
    SandsPackJob slots[SANDS_PACK_SLOTS];
} SandsPack;
#define SANDS_PACK_INIT { .lock = PTHREAD_MUTEX_INITIALIZER, .work = PTHREAD_COND_INITIALIZER, \
                          .done = PTHREAD_COND_INITIALIZER }

static void *sands_pack_worker(void *arg)
{
    SandsPack *p = arg;
    pthread_mutex_lock(&p->lock);
    for (;;) {
        while (!p->pending && !p->stop) pthread_cond_wait(&p->work, &p->lock);
        if (!p->pending) break;
        SandsPackJob *j = p->queue[p->head];
        p->head = (p->head + 1) % SANDS_PACK_SLOTS;
        p->pending--;
        pthread_mutex_unlock(&p->lock);
        sands_pack_decode(j);
        pthread_mutex_lock(&p->lock);
        j->pixels = NULL;
        atomic_fetch_sub_explicit(&p->live, 1, memory_order_release);
        pthread_cond_signal(&p->done);
    }
    pthread_mutex_unlock(&p->lock);
    return NULL;
}

static int sands_pack_start(SandsPack *p)
{
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) return 0;
    if (!pthread_attr_setstacksize(&attr, SANDS_PACK_STACK)) {
        while (p->count < SANDS_PACK_WORKERS &&
               !pthread_create(&p->threads[p->count], &attr, sands_pack_worker, p)) p->count++;
    }
    pthread_attr_destroy(&attr);
    return p->count != 0;
}

/* The sole producer can fill a free slot outside the lock. Workers
 * only take slots published in the queue, never a guest address. */
static uint32_t *sands_pack_post(SandsPack *p, const uint8_t *src, uint32_t bytes,
                                const void *palette, uint32_t w, uint32_t h, uint32_t color,
                                unsigned supported, unsigned *kind)
{
    SandsPackJob *j = NULL;
    if (bytes > SANDS_PACK_BYTES) return NULL;
    pthread_mutex_lock(&p->lock);
    for (unsigned i = 0; i < SANDS_PACK_SLOTS; i++)
        if (!p->slots[i].pixels) { j = &p->slots[i]; break; }
    pthread_mutex_unlock(&p->lock);
    if (!j) return NULL;
    memcpy(j->src, src, bytes);
    if (color == 0x0b) memcpy(j->palette, palette, sizeof j->palette);
    j->w = w; j->h = h; j->color = color;
    j->kind = color == 0x0c ? sands_pack_dxt1_kind(j->src, bytes, supported) : SANDS_BGRA8;
    uint32_t *pixels = malloc((size_t)w*h * (j->kind ? 2 : 4));
    if (!pixels) return NULL;
    *kind = j->kind;
    pthread_mutex_lock(&p->lock);
    atomic_fetch_add_explicit(&p->live, 1, memory_order_relaxed);
    j->pixels = pixels;
    p->queue[(p->head + p->pending++) % SANDS_PACK_SLOTS] = j;
    pthread_cond_signal(&p->work);
    pthread_mutex_unlock(&p->lock);
    return pixels;
}

/* Only one thread drains uploads at a time. A slot can already have
 * another job, but the allocation cannot be reused until this drain. */
static void sands_pack_wait(SandsPack *p, const uint32_t *pixels)
{
    /* The last worker publishes the result even when we skip the lock. */
    if (!atomic_load_explicit(&p->live, memory_order_acquire)) return;
    pthread_mutex_lock(&p->lock);
    for (unsigned i = 0; i < SANDS_PACK_SLOTS; i++)
        while (p->slots[i].pixels == pixels) pthread_cond_wait(&p->done, &p->lock);
    pthread_mutex_unlock(&p->lock);
}

static void sands_pack_stop(SandsPack *p)
{
    pthread_mutex_lock(&p->lock);
    p->stop = 1;
    pthread_cond_broadcast(&p->work);
    pthread_mutex_unlock(&p->lock);
    while (p->count) pthread_join(p->threads[--p->count], NULL);
    p->stop = 0;
}

static inline uint32_t sands_pack_stride(const SandsUpload *u)
{
    return (u->w * u->h * u->bpp + 3u) & ~3u;
}

/* A second upload to the same handle must follow the first one's mips.
 * Release markers have no bytes. They stay charged until the pass ends. */
static inline uint32_t sands_pack_span(const SandsUpload *u, uint32_t n, uint32_t *bytes, uint32_t *count)
{
    uint32_t i;
    *bytes = *count = 0;
    for (i = 0; i < n; i++) {
        if (!u[i].pixels) continue;
        if (u[i].layers != 1 || (uint64_t)u[i].w * u[i].h * u[i].bpp > SANDS_PACK_TRANSFER - *bytes)
            break;
        uint32_t k = 0;
        while (k < i && u[k].image != u[i].image) k++;
        if (k < i) break;
        *bytes += sands_pack_stride(&u[i]);
        ++*count;
    }
    return *count >= 4 ? i : 0;
}
#endif
