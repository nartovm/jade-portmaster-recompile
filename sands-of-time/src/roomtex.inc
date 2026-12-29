/* Evicting a texture used to join the encoder and drain every waiting
 * upload, even for an image last seen many rooms ago. Put its release
 * where an overwrite would go. Queued readers have already been flushed
 * by ng_texture and sands_late_before sees the old handle too. */
#include "roomtex.h"
static _Atomic uint32_t s_room_bytes;

/* The executor can settle a held pass before draining its uploads.
 * The pass itself calls ng_cmd. Don't let that nested call release
 * the very image the pass is about to bind. */
static __attribute__((noinline)) void sands_room_apply(int k)
{
    if (!s_enc_self && atomic_load_explicit(&s_room_bytes, memory_order_relaxed)) {
        uint32_t *n = &s_enc.set[s_enc.cur].nuploads, saved = *n;
        *n = 0;
        sands_late_apply(&s_late.pass[k]);
        *n = saved;
    } else sands_late_apply(&s_late.pass[k]);
}

/* Keep the queue management out of the texture lookup's hot code. */
static __attribute__((noinline)) int sands_room_release_now(const NgTexture *c, int reuse_image)
{
    static int on = -1;
    if (!c->image || reuse_image) return 0;
    if (on < 0) on = sands_env_on("SANDS_ROOM_TEX");
    if (on && !s_ng.texture_probe && !s_enc_self && sands_encoder_ready()) {
        int k = s_enc.cur;
        uint32_t charge = sands_room_charge(c, s_enc.set[k].uploads, s_enc.set[k].nuploads);
        if (sands_room_take(&s_room_bytes, charge)) {
            /* NULL pixels mark a release. Width carries its charge and
             * zero height keeps it out of the byte count. */
            sands_upload_owned(c->image, NULL, charge, 0, 0, 0, 0, 0);
            return 0;
        }
    }
    return 1;
}

/* On the encoder, or after a join. An executor drain can also come
 * straight from ng_submit_encoded, without going through ng_cmd. */
static void sands_room_retire(SDL_GPUTexture *image, uint32_t charge)
{
    sands_late_settle();
    sands_dt_forget(image);
    (SDL_ReleaseGPUTexture)(s_ng.device, image);
    atomic_fetch_sub_explicit(&s_room_bytes, charge, memory_order_relaxed);
}

/* At shutdown the cache no longer owns an evicted image, even if its
 * replacement never reached the encoder. */
static __attribute__((noinline)) void sands_room_cancel(const SandsUpload *u)
{
    if (u->pixels) free(u->pixels);
    else sands_room_retire(u->image, u->w);
}
