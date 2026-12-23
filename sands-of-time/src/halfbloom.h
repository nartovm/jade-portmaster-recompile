#ifndef SANDS_HALFBLOOM_H
#define SANDS_HALFBLOOM_H

// The two bloom composites (composite.h) at half size: state shared by the
// renderer's shutdown and its batch encoder (halfbloom.inc).
static struct {
    SDL_GPUTexture *image, *depth;   /* the half-size target and its depth */
    uint32_t w, h;
    SDL_GPUTextureFormat format;
    int enabled;                     /* SANDS_HALF_BLOOM, -1 before reading */
    int pending;                     /* the pair is open; add it at `at` */
    uint32_t at;                     /* order index of the second composite */
    SDL_GPUTexture *color, *frame_depth;
    SDL_GPUViewport vp;
    SDL_Rect sc;
    SDL_GPUGraphicsPipeline *add;
    NgPipelineKey add_key;
    uint64_t runs, split, skipped;
    /* late_pass.inc may keep the image for longer than a frame: the next
     * bloom then goes into another one. */
    SDL_GPUTexture *spare[4];
    uint32_t nspare, size;           /* `size` counts the changes of w, h, format */
    int lent;
} sands_half = { .enabled = -1 };

static SDL_GPUTexture *sands_half_lend(void) { sands_half.lent = 1; return sands_half.image; }
static void sands_half_return(SDL_GPUDevice *device, SDL_GPUTexture *image, uint32_t size)
{
    if (size == sands_half.size && sands_half.nspare < SDL_arraysize(sands_half.spare)) sands_half.spare[sands_half.nspare++] = image;
    else SDL_ReleaseGPUTexture(device, image);
}

static void sands_half_release(SDL_GPUDevice *device)
{
    if (sands_half.image && !sands_half.lent) SDL_ReleaseGPUTexture(device, sands_half.image);
    while (sands_half.nspare) SDL_ReleaseGPUTexture(device, sands_half.spare[--sands_half.nspare]);
    sands_half.lent = 0;
    sands_half.size++;
    if (sands_half.depth) SDL_ReleaseGPUTexture(device, sands_half.depth);
    sands_half.image = sands_half.depth = NULL;
    sands_half.w = sands_half.h = 0;
    sands_half.pending = 0;
    sands_half.add = NULL;
}
#endif
