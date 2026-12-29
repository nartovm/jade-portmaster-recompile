/* Model the encoder's two ways of taking uploads, including a held pass
 * whose first command asks the executor to drain the queue again. */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int pixels, released; } SDL_GPUTexture;
typedef struct {
    SDL_GPUTexture *image;
    struct { int cube; } guest;
    uint32_t up_w, up_h, up_levels, packed;
} NgTexture;
typedef struct {
    SDL_GPUTexture *image;
    uint32_t *pixels;
    uint32_t w, h, layers, bpp;
    int mips, cycle;
} SandsUpload;
static struct { int device, texture_probe; } s_ng;
static struct { int encoding, pass[1]; } s_late;
static struct {
    int cur;
    struct { SandsUpload uploads[256]; uint32_t nuploads; } set[1];
} s_enc;
static int s_enc_self, ready = 1, joins, forgotten;
static SDL_GPUTexture *held;
static void sands_uploads_now(void);
static int sands_encoder_ready(void) { return ready; }
static int sands_env_on(const char *name) { assert(!strcmp(name, "SANDS_ROOM_TEX")); return 1; }
static void ng_join(void) { joins++; }
static void sands_dt_forget(SDL_GPUTexture *t) { assert(!t->released); forgotten++; }
static void SDL_ReleaseGPUTexture(int device, SDL_GPUTexture *t)
{
    assert(!device && !t->released && held != t);
    t->released = 1;
}
static void sands_room_apply(int k);
static void sands_late_settle(void)
{
    if (!s_late.encoding && held) sands_room_apply(0);
}
static void sands_late_apply(int *pass)
{
    assert(pass == s_late.pass);
    s_late.encoding = 1;
    sands_uploads_now();
    assert(!held->released && held->pixels == 42);
    held = NULL;
    s_late.encoding = 0;
}
static void sands_upload_owned(SDL_GPUTexture *image, uint32_t *pixels, uint32_t w,
                               uint32_t h, uint32_t layers, int mips, int cycle, uint32_t bpp)
{
    uint32_t n = s_enc.set[0].nuploads++;
    assert(n < 256);
    s_enc.set[0].uploads[n] = (SandsUpload){image, pixels, w, h, layers, bpp, mips, cycle};
}
#include "roomtex.inc"

static void replace(const NgTexture *c)
{
    if (sands_room_release_now(c, 0)) {
        ng_join();
        sands_uploads_now();
        SDL_ReleaseGPUTexture(s_ng.device, c->image);
    }
}

static void run(SandsUpload *u, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        assert(!u[i].image->released);
        if (u[i].pixels) u[i].image->pixels = *u[i].pixels;
        else sands_room_retire(u[i].image, u[i].w);
    }
}
static void sands_uploads_now(void)
{
    unsigned n = s_enc.set[0].nuploads;
    s_enc.set[0].nuploads = 0;
    run(s_enc.set[0].uploads, n);
}

int main(void)
{
    SDL_GPUTexture old[90] = {0}, fresh[90] = {0};
    NgTexture c = {.image = old, .up_w = 64, .up_h = 64, .up_levels = 7, .packed = 1};
    uint32_t pixels[90], cost = sands_room_charge(&c, NULL, 0);
    assert(!sands_room_release_now(&(NgTexture){0}, 0));
    assert(!sands_room_release_now(&c, 1));
    assert(!s_room_bytes && !s_enc.set[0].nuploads);
    assert(cost == 2 * (4096 + 1024 + 256 + 64 + 16 + 4 + 1) + 7 * 4096);
    c.guest.cube = 1;
    assert(sands_room_charge(&c, NULL, 0) == 6 * cost);
    c.guest.cube = 0;
    c.up_levels = 1;
    c.packed = 0;
    assert(sands_room_take(&s_room_bytes, SANDS_ROOM_BYTES));
    assert(!sands_room_take(&s_room_bytes, 1));
    s_room_bytes = 0;
    assert(!sands_room_take(&s_room_bytes, 0));

    /* Each release charges only the uploads since the preceding release. */
    for (unsigned i = 0; i < 90; i++) {
        pixels[i] = i + 1;
        sands_upload_owned(&fresh[i], &pixels[i], 64, 64, 1, 0, 0, 4);
        c.image = &old[i];
        replace(&c);
        assert(s_room_bytes == (i+1) * 2 * (64 * 64 * 4 + 4096));
    }
    assert(!joins && s_enc.set[0].nuploads == 180);
    s_enc_self = s_late.encoding = 1;
    run(s_enc.set[0].uploads, 180);
    s_enc.set[0].nuploads = 0;
    s_enc_self = s_late.encoding = 0;
    assert(!s_room_bytes && forgotten == 90);
    for (unsigned i = 0; i < 90; i++) assert(old[i].released && fresh[i].pixels == (int)i + 1);

    /* The executor records an older reader before retiring its texture. */
    c.image = held = &fresh[41];
    replace(&c);
    sands_late_settle();
    assert(!held && !c.image->released);
    sands_uploads_now();
    assert(c.image->released && !s_room_bytes);

    /* A large image forces the old synchronous drain, including a release
     * for an image with an earlier upload in this same queue. */
    c.image = &fresh[0];
    sands_upload_owned(c.image, pixels + 1, 64, 64, 1, 0, 1, 4);
    replace(&c);
    c.image = &fresh[1];
    c.up_w = c.up_h = 4096;
    replace(&c);
    assert(joins == 1 && !s_room_bytes && !s_enc.set[0].nuploads);
    assert(fresh[0].pixels == 2 && fresh[0].released && fresh[1].released);
    c.up_w = c.up_h = 1;
    c.image = &fresh[3];
    sands_upload_owned(c.image, malloc(4), 1, 1, 1, 0, 0, 4);
    replace(&c);
    assert(s_enc.set[0].nuploads == 2);
    sands_room_cancel(&s_enc.set[0].uploads[0]);
    sands_room_cancel(&s_enc.set[0].uploads[1]);
    s_enc.set[0].nuploads = 0;
    assert(!s_room_bytes && c.image->released);
    ready = 0;
    c.image = &fresh[2];
    replace(&c);
    assert(joins == 2 && c.image->released);
    return 0;
}
