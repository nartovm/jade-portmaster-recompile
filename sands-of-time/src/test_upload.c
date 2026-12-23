// Standalone check for texture upload allocation and reuse, without SDL.
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct { uint32_t size; } SDL_GPUTransferBufferCreateInfo;
typedef SDL_GPUTransferBufferCreateInfo SDL_GPUTransferBuffer;

static struct {
    void *device;
    SDL_GPUTransferBuffer *texture_transfer[20];
} s_ng;

static SDL_GPUTransferBuffer *SDL_CreateGPUTransferBuffer(void *device,
                                                        SDL_GPUTransferBufferCreateInfo *ci)
{
    (void)device;
    SDL_GPUTransferBuffer *buf = malloc(sizeof *buf);
    if (buf) *buf = *ci;
    return buf;
}

static void ng_fail(const char *error)
{
    (void)error;
    abort();
}

static SDL_GPUTransferBuffer *reserve(uint32_t size)
{
    SDL_GPUTransferBufferCreateInfo ci = {size};
    SDL_GPUTransferBuffer *transfer;
#include "upload.inc"
    assert(ci.size == size);
    assert(transfer->size >= ci.size);
    return transfer;
}

int main(void)
{
    SDL_GPUTransferBuffer *video = reserve(576 * 480 * 4);
    assert(video->size == 2097152);
    assert(reserve(16)->size == 4096);
    assert(reserve(4096) == reserve(1));
    assert(reserve(4097)->size == 8192);
    assert(reserve(576 * 480 * 4) == video);
    assert(reserve(256 * 256 * 4)->size == 262144);
    for (unsigned i = 0; i < 20; ++i) free(s_ng.texture_transfer[i]);
}
