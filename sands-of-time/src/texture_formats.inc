#include "texture16.h"

static const SDL_GPUTextureFormat sands_formats[SANDS_FORMAT_COUNT] = {
    SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM,
    SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM, SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM
};
static unsigned sands_supported[2][2]; /* cube, generated mip chain */

static void sands_probe_formats(SDL_GPUDevice *dev)
{
    for (int cube = 0; cube <= 1; ++cube) {
        SDL_GPUTextureType type = cube ? SDL_GPU_TEXTURETYPE_CUBE : SDL_GPU_TEXTURETYPE_2D;
        unsigned sample = 0, mips = 0;
        for (unsigned i = 1; i < SANDS_FORMAT_COUNT; ++i) {
            if (!SDL_GPUTextureSupportsFormat(dev, sands_formats[i], type, SDL_GPU_TEXTUREUSAGE_SAMPLER))
                continue;
            sample |= 1u << i;
            if (SDL_GPUTextureSupportsFormat(dev, sands_formats[i], type,
                    SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET))
                mips |= 1u << i;
        }
        sands_supported[cube][0] = sample;
        sands_supported[cube][1] = mips;
        fprintf(stderr, "[SANDS] packed %s (565=2 1555=4 4444=8) sample=%x mips=%x\n",
                cube ? "cube" : "2D", sample, mips);
    }
}

/* Only full uploads of decoded textures qualify. SDL's public mipmap
 * contract still requires COLOR_TARGET. No guest uses these as attachments.
 * An unpatched SDL can safely ignore the property. */
static SDL_GPUTexture *sands_sampled_image(SDL_GPUDevice *dev, uint32_t w, uint32_t h,
                                           int cube, uint32_t levels, SDL_GPUTextureFormat format)
{
    SDL_GPUTextureCreateInfo ci = {0};
    ci.type = cube ? SDL_GPU_TEXTURETYPE_CUBE : SDL_GPU_TEXTURETYPE_2D;
    ci.format = format;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (levels > 1 ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
    ci.width = w; ci.height = h; ci.layer_count_or_depth = cube ? 6 : 1;
    ci.num_levels = levels; ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    ci.props = SDL_CreateProperties();
    if (ci.props) SDL_SetBooleanProperty(ci.props, "sands.full_upload", true);
    SDL_GPUTexture *image = SDL_CreateGPUTexture(dev, &ci);
    if (ci.props) SDL_DestroyProperties(ci.props);
    return image;
}
