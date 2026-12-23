    // RE-SoT: SDL cycles a transfer buffer while previous uploads are
    // pending. A single video-sized pool costs over 1 MiB per tiny texture
    // during the level load. Keep independent size classes on the RK3326.
    unsigned bucket = 0;
    SDL_GPUTransferBufferCreateInfo alloc = ci;
    alloc.size = 4096;
    while (alloc.size < ci.size && bucket < 19) {
        ++bucket;
        alloc.size *= 2;
    }
    if (alloc.size < ci.size) ng_fail("oversized texture upload");
    transfer = s_ng.texture_transfer[bucket];
    if (!transfer) {
        transfer = SDL_CreateGPUTransferBuffer(s_ng.device, &alloc);
        if (!transfer) ng_fail("texture transfer buffer");
        s_ng.texture_transfer[bucket] = transfer;
    }
