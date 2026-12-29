/* Included by encoder.inc. Workers never touch the cache, guest or SDL. */
#include "roompack.h"
static SandsPack s_pack = SANDS_PACK_INIT;
static int sands_encoder_ready(void);

static __attribute__((noinline)) uint32_t *sands_pack_begin(const Texture *t, uint32_t *levels, unsigned *kind)
{
    static int failed;
    uint32_t w = t->width, h = t->height;
    if (failed || t->cube || s_ng.texture_probe || s_enc_self || sands_gfx_tex_max() ||
        !sands_pack_accept(w, h, t->color, t->palette != 0) || !sands_encoder_ready()) return NULL;
    if (!s_pack.count && !sands_pack_start(&s_pack)) {
        failed = 1;
        return NULL;
    }
    uint32_t m = 1;
    if (t->levels > 1 && sands_gfx_mipmaps_enabled())
        for (uint32_t size = w > h ? w : h; size > 1; size >>= 1) m++;
    const uint8_t *mem = (const uint8_t *)xbox_GetMemoryOffset();
    uint32_t *px = sands_pack_post(&s_pack, mem + t->offset, hw_tex_bytes(t),
                                  t->palette ? mem + t->palette : NULL, w, h, t->color,
                                  sands_supported[0][m > 1], kind);
    if (px) *levels = m;
    return px;
}

/* The command after a drain may sample any upload. Within a drain
 * replace the individual transfer buffers with one of their combined
 * size, up to SDL's small allocation limit. Keep no extra pool. */
static uint32_t sands_pack_batch(SandsUpload *u, uint32_t n)
{
    uint32_t bytes, count;
    uint32_t end = sands_pack_span(u, n, &bytes, &count);
    if (!end) return 0;
    uint64_t start = sands_mono_ns();
    SDL_GPUTransferBufferCreateInfo ci = {SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
    SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(s_ng.device, &ci);
    if (!transfer) return 0;
    uint8_t *mapped = SDL_MapGPUTransferBuffer(s_ng.device, transfer, false);
    if (!mapped) {
        (SDL_ReleaseGPUTransferBuffer)(s_ng.device, transfer);
        return 0;
    }
    uint32_t offset = 0;
    for (uint32_t i = 0; i < end; i++) {
        if (!u[i].pixels) continue;
        sands_pack_wait(&s_pack, u[i].pixels);
        memcpy(mapped + offset, u[i].pixels, u[i].w * u[i].h * u[i].bpp);
        offset += sands_pack_stride(&u[i]);
    }
    SDL_UnmapGPUTransferBuffer(s_ng.device, transfer);
    SDL_GPUCommandBuffer *cmd = ng_cmd();
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    offset = 0;
    for (uint32_t i = 0; i < end; i++) {
        if (!u[i].pixels) continue;
        SDL_GPUTextureTransferInfo src = {transfer, offset, u[i].w, u[i].h};
        SDL_GPUTextureRegion dst = {0};
        dst.texture = u[i].image; dst.w = u[i].w; dst.h = u[i].h; dst.d = 1;
        SDL_UploadToGPUTexture(copy, &src, &dst, u[i].cycle);
        offset += sands_pack_stride(&u[i]);
    }
    SDL_EndGPUCopyPass(copy);
    /* Only this command buffer refers to the temporary. SDL keeps its
     * backing alive until completion, without a join on the executor. */
    (SDL_ReleaseGPUTransferBuffer)(s_ng.device, transfer);

    /* A release can name an earlier upload. Finish its mips first.
     * Held readers were settled by sands_late_before or ng_cmd. */
    for (uint32_t i = 0; i < end; i++) {
        if (!u[i].pixels) sands_room_retire(u[i].image, u[i].w);
        else {
            if (u[i].mips) SDL_GenerateMipmapsForGPUTexture(cmd, u[i].image);
            free(u[i].pixels);
            u[i].pixels = NULL;
        }
    }
    sands_spike_add_ns(&s_spike.tex_upload_ns, sands_mono_ns() - start);
    s_hw.tex_uploads += count;
    return end;
}
