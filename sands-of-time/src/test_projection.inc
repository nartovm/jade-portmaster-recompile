/* NV2A packed DP4 rows, paired MUL/RCC (R12 aliases oPos, paired ILU
 * must write R1), MAD viewport epilogue. Exercise three reciprocal ops,
 * c58/c59, partial position masks, non-unit W, perspective interpolation
 * and the 4:3 viewport with or without a letterbox scissor. */
enum { width=640, height=480, count=width*height, border=60 };
SDL_ReleaseGPUTexture(device,target);
SDL_ReleaseGPUTransferBuffer(device,download);
texture_info.width=width;
texture_info.height=height;
target=SDL_CreateGPUTexture(device,&texture_info);
transfer_info.size=count*8;
download=SDL_CreateGPUTransferBuffer(device,&transfer_info);
REQUIRE(target && download);
for (unsigned op=2; op<=4; ++op) for (unsigned mode=0; mode<8; ++mode) {
    const unsigned xyzw=27u<<6, vin=xyzw|2, c=xyzw|3, pos=xyzw|(12u<<2)|1;
    const unsigned output=1u<<24;
    uint32_t program[8][4] = {0};
    memset(constants,0,sizeof constants);
    for (unsigned row=0; row<4; ++row) {
        constants[row][row]=1;
        program[row][0]=7 | output | ((8u>>row)<<19);
        program[row][1]=row<<8;
        program[row][2]=vin|(c<<16);
    }
    const float bias=mode&1 ? .53125f : 0;
    constants[58][0]=320; constants[58][1]=-240; constants[58][2]=1;
    constants[59][0]=320+bias; constants[59][1]=240+bias;
    program[4][0]=2|(op<<4)|(8u<<11)|(7u<<15)|(14u<<19)|output;
    program[4][1]=58u<<8;
    program[4][2]=pos|(c<<16);
    program[4][3]=1|(12u<<2)|(255u<<6);
    program[5][0]=4|(14u<<19)|output;
    program[5][1]=59u<<8;
    program[5][2]=pos|(5u<<16);
    program[5][3]=c;
    program[6][0]=1|(15u<<19)|output;
    program[6][1]=3|(1u<<16);
    program[6][2]=vin;
    /* t0.xy = oPos.zw. The probe returns d0.x, fog, t0.x, t0.y. */
    program[7][0]=1|(15u<<19)|output|(1u<<26);
    program[7][1]=9;
    program[7][2]=1|(12u<<2)|(0xb1u<<6);
    uint32_t cbytes=0;
    char *source=sands_translate_vertex(ng_translated_vertex_head,program[0],8,0,&cbytes);
    REQUIRE(source && cbytes==60*16);
    size_t bytes=0;
    uint32_t *code=resot_compile_vertex(source,&bytes);
    free(source);
    REQUIRE(code);
    shader.code=(const unsigned char*)code; shader.code_size=bytes;
    shader.entrypoint="main"; shader.num_uniform_buffers=2;
    translated=SDL_CreateGPUShader(device,&shader);
    free(code);
    REQUIRE(translated);
    translated_pipeline=make_pipeline(device,translated,fragment,1);
    REQUIRE(translated_pipeline);
    float v[3][8]={{0}};
    const float weight[3]={.5f,2,4};
    for (unsigned i=0; i<3; ++i) {
        float w=mode&2 ? 1 : weight[i];
        float f=op==4 ? sqrtf(w) : w;
        v[i][0]=(i==1 ? .875f : -.875f)*f;
        v[i][1]=(i==2 ? -.875f : .875f)*f;
        v[i][2]=.5f*f; v[i][3]=w;
        v[i][4]=i==1;
    }
    header[0]=2.f/640; header[1]=2.f/480; header[9]=640;
    void *ptr=SDL_MapGPUTransferBuffer(device,upload,true);
    REQUIRE(ptr);
    memcpy(ptr,v,sizeof v);
    SDL_UnmapGPUTransferBuffer(device,upload);
    SDL_GPUCommandBuffer *cmd=SDL_AcquireGPUCommandBuffer(device);
    REQUIRE(cmd);
    SDL_GPUCopyPass *copy=SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUBuffer(copy,&(SDL_GPUTransferBufferLocation){upload,0},
                          &(SDL_GPUBufferRegion){buffer,0,sizeof v},true);
    SDL_EndGPUCopyPass(copy);
    for (unsigned direct=0; direct<2; ++direct) {
        SDL_GPUColorTargetInfo ct={.texture=target,.load_op=SDL_GPU_LOADOP_CLEAR,.store_op=SDL_GPU_STOREOP_STORE};
        SDL_GPURenderPass *pass=SDL_BeginGPURenderPass(cmd,&ct,1,NULL);
        REQUIRE(pass);
        SDL_BindGPUGraphicsPipeline(pass,direct ? translated_pipeline : pipelines[0][1]);
        SDL_BindGPUVertexBuffers(pass,0,&(SDL_GPUBufferBinding){buffer,0},1);
        if (mode&4) SDL_SetGPUScissor(pass,&(SDL_Rect){0,border,width,height-2*border});
        SDL_PushGPUVertexUniformData(cmd,0,header,sizeof header);
        SDL_PushGPUVertexUniformData(cmd,1,constants,direct ? cbytes : sizeof constants);
        if (!direct) SDL_PushGPUVertexUniformData(cmd,2,program,sizeof program);
        SDL_DrawGPUPrimitives(pass,3,1,0,0);
        SDL_EndGPURenderPass(pass);
        copy=SDL_BeginGPUCopyPass(cmd);
        SDL_DownloadFromGPUTexture(copy,&(SDL_GPUTextureRegion){.texture=target,.w=width,.h=height,.d=1},
            &(SDL_GPUTextureTransferInfo){download,direct*count*4,width,height});
        SDL_EndGPUCopyPass(copy);
    }
    REQUIRE(SDL_SubmitGPUCommandBuffer(cmd) && SDL_WaitForGPUIdle(device));
    const uint32_t *px=SDL_MapGPUTransferBuffer(device,download,false);
    REQUIRE(px && !memcmp(px,px+count,4*count));
    /* Near (180,135) the affine red weight is 1/4. Perspective red
     * is (1/4 / 2) / (1/2 / .5 + 1/4 / 2 + 1/4 / 4) = 2/19. */
    int red=(px[135*width+180]>>16)&255;
    REQUIRE(abs(red-(mode&2 ? 64 : 27))<=1);
    REQUIRE(abs((int)(px[135*width+180]&255)-128)<=1);
    if (mode&4) {
        for (int i=0;i<border*width;i++) REQUIRE(!px[i] && !px[count-1-i]);
    } else REQUIRE(px[40*width+50]);
    SDL_UnmapGPUTransferBuffer(device,download);
    SDL_ReleaseGPUGraphicsPipeline(device,translated_pipeline);
    SDL_ReleaseGPUShader(device,translated);
}
puts("PASS: 24 projected 640x480 DP4/RCP/RCC/RSQ cases, perspective and scissor");
