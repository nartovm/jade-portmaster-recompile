"""Checked transforms of the pinned native renderer and vertex translator."""


def edit(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Unexpected renderer anchor {old!r}')
    return text.replace(old, new)


def translator(text):
    text = edit(text, 'static inline void resot_vsh_operand(',
                '#include "uniforms.h"\nstatic inline void resot_vsh_operand(')
    text = edit(text, 'resot_translate_vertex_dialect(const char *head,const uint32_t *words,uint32_t count,int hlsl)',
                'sands_translate_vertex(const char *head,const uint32_t *words,uint32_t count,int hlsl,uint32_t *bytes)')
    text = edit(text, '    char *out;', '    char *out;\n    uint32_t prefix = 16;')
    text = edit(text, '        char a[96],b[96],c[96];',
                '        char a[96],b[96],c[96];\n        prefix = sands_vs_prefix(prefix, w);')
    text = edit(text, '            return out;', '            if (bytes) *bytes = prefix;\n            return out;')
    return edit(text, 'static inline char *resot_translate_vertex(', '''static inline char *resot_translate_vertex_dialect(const char *head,const uint32_t *words,uint32_t count,int hlsl)
{
    return sands_translate_vertex(head,words,count,hlsl,NULL);
}
static inline char *resot_translate_vertex(''')


def uniforms(text):
    def change(old, new):
        nonlocal text
        text = edit(text, old, new)

    change('typedef struct NgTranslatedVertex {', """_Static_assert(offsetof(HwPsConst, border_info[1]) == SANDS_PS_SIMPLE &&
               offsetof(HwPsConst, fac0) == SANDS_PC_FACTOR && offsetof(HwPsConst, atest[3]) == SANDS_PC_ALPHA_FLOOR &&
               offsetof(HwPsConst, tscale[1]) == SANDS_PC_READ &&
               sizeof(HwPsConst) == SANDS_PS_FULL && NV2A_VSH_CONSTANTS * 16 == SANDS_VS_FULL,
               "Sands shader constant ABI changed");
typedef struct NgTranslatedVertex {""")
    change('    uint32_t count, words[NV2A_VSH_SLOTS*4];',
           '    uint32_t cbytes, count, words[NV2A_VSH_SLOTS*4];')
    change('entry->source=resot_translate_vertex(ng_translated_vertex_head,words,count);',
           'entry->source=sands_translate_vertex(ng_translated_vertex_head,words,count,0,&entry->cbytes);')
    change('entry->source=resot_translate_vertex_dialect(ng_d3d12_vertex_hlsl,words,count,1);',
           'entry->source=sands_translate_vertex(ng_d3d12_vertex_hlsl,words,count,1,&entry->cbytes);')
    change('    uint32_t ccount, pcount, c_gen, p_gen;', '''    uint32_t ccount, pcount, c_gen, p_gen;
    uint32_t saved_cbytes;  /* executor */
    uint32_t pushed_cbytes, pushed_pcbytes; /* encoder */''')
    change('''        if (!s_ng.ccount || s_ng.c_gen != cgen) {
            memcpy(s_ng.cpool[s_ng.ccount++], nv2a_vsh_constants(), sizeof s_ng.cpool[0]);''',
           '''        uint32_t bytes = draw->key.translated_vs ? draw->key.translated_vs->cbytes : SANDS_VS_FULL;
        if (sands_need_snapshot(s_ng.ccount, s_ng.c_gen, cgen, s_ng.saved_cbytes, bytes)) {
            memcpy(s_ng.cpool[s_ng.ccount++], nv2a_vsh_constants(), bytes);
            s_ng.saved_cbytes = bytes;''')
    change('''            if (s_ng.last_cslot != (int)draw->cslot) {
                SDL_PushGPUVertexUniformData(s_ng.cmd,1,B->cpool[draw->cslot],sizeof B->cpool[0]);''',
           '''            const NgTranslatedVertex *vs = draw->key.translated_vs;
            int interpreter = reference_pipeline || !vs || !vs->shader;
            uint32_t bytes = interpreter ? SANDS_VS_FULL : vs->cbytes;
            if (s_ng.last_cslot != (int)draw->cslot || s_ng.pushed_cbytes < bytes) {
                /* A late fallback interprets exactly the same packed words.
                 * All its reads are within the translated prefix. Bind the
                 * full interpreter block with a defined unused tail. */
                const void *data = B->cpool[draw->cslot];
                float fallback[NV2A_VSH_CONSTANTS][4];
                if (interpreter && vs && vs->cbytes < bytes) {
                    memcpy(fallback, data, vs->cbytes);
                    memset((uint8_t *)fallback + vs->cbytes, 0, bytes - vs->cbytes);
                    data = fallback;
                }
                SDL_PushGPUVertexUniformData(s_ng.cmd,1,data,bytes);
                s_ng.pushed_cbytes = interpreter && vs ? vs->cbytes : bytes;''')
    change('if ((reference_pipeline || !draw->key.translated_vs || !draw->key.translated_vs->shader) &&',
           'if (interpreter &&')

    # Put the variable-length fragment data last so the fast path clears
    # only the bytes it will use. Compute combiner eligibility once per draw.
    change('    NgVsConst vc;\n    HwPsConst pc;', '    NgVsConst vc;')
    change('} NgDraw;', '    HwPsConst pc;\n} NgDraw;')
    change('static void ng_constants(NgSurface *s, NgVsConst *vc, HwPsConst *pc, SDL_GPUTextureSamplerBinding tex[8])',
           'static void ng_constants(NgSurface *s, NgVsConst *vc, HwPsConst *pc, SDL_GPUTextureSamplerBinding tex[8], int fast_simple)')
    change('    int fast_simple = sands_fast_const_enabled() ? ng_simple_combiner() : 0;\n', '')
    change('    ng_constants(s,&draw.vc,&draw.pc,draw.textures);',
           '''    int simple = ng_simple_combiner();
    ng_constants(s,&draw.vc,&draw.pc,draw.textures,sands_fast_const_enabled() ? simple : 0);''')
    change('{ int simple = ng_simple_combiner(); draw.key.shader =', '{ draw.key.shader =')
    change('    simple = ng_simple_combiner();\n    draw->key.translated_vs=', '    draw->key.translated_vs=')
    change('''    memset(draw, 0, sizeof *draw);
    ng_constants(s,&draw->vc,&draw->pc,draw->textures);''',
           '''    simple = ng_simple_combiner();
    int fast_simple = sands_fast_const_enabled() ? simple : 0;
    memset(draw, 0, fast_simple ? offsetof(NgDraw, pc) + SANDS_PS_SIMPLE : sizeof *draw);
    ng_constants(s,&draw->vc,&draw->pc,draw->textures,fast_simple);''')
    change('''        if (!s_ng.pc_valid || !cur_pc || memcmp(cur_pc,&draw->pc,sizeof draw->pc)) {
            SDL_PushGPUFragmentUniformData(s_ng.cmd,0,&draw->pc,sizeof draw->pc);''',
           '''        uint32_t pcbytes = sands_ps_bytes(draw->key.shader);
        s_fast.encoded++;
        if (!s_ng.pc_valid || (reads[i] ? sands_fast_ps_changed(cur_pc,s_ng.pushed_pcbytes,&draw->pc,reads[i]) :
                                          sands_ps_changed(cur_pc,s_ng.pushed_pcbytes,&draw->pc,pcbytes))) {
            SDL_PushGPUFragmentUniformData(s_ng.cmd,0,&draw->pc,pcbytes);
            s_fast.sent++;
            s_ng.pushed_pcbytes = pcbytes;''')
    # A specialized program reads a few words of the block: only those are
    # compared with what was sent (fast_ps.h). A draw that starts on a
    # stand-in keeps the full comparison.
    change('    uint8_t reference_draw[NG_DRAW_QUEUE] = {0};\n',
           '    uint8_t reference_draw[NG_DRAW_QUEUE] = {0};\n'
           '    uint16_t reads[NG_DRAW_QUEUE]; /* the mode, 0: the whole block */\n')
    change('        ready[i] = ng_pipeline(key,1);\n        NgPipelineKey general;\n',
           '        ready[i] = ng_pipeline(key,1);\n'
           '        reads[i] = ready[i] && s_fast.lean_push && !key->composite && key->shader >= 5 ? key->sands_fast : 0;\n'
           '        NgPipelineKey general;\n')
    change('            for (size_t at = offsetof(NgDraw, pc); at < offsetof(NgDraw, pc) + 192; at += 64) __builtin_prefetch(ahead + at);\n',
           '            size_t pc = offsetof(NgDraw, pc) + (reads[order[oi + 2]] ? SANDS_PC_ALPHA_FLOOR & ~63u : 0);\n'
           '            for (size_t at = pc; at < pc + 128; at += 64) __builtin_prefetch(ahead + at);\n')
    # No texture is read: whichever is bound may stay.
    change('        if (sampler_count && (!bound_textures || memcmp(bound_textures->textures,draw->textures,sampler_count*sizeof draw->textures[0]))) {',
           '        if (sampler_count && (!bound_textures || (!(reads[i] & SANDS_FAST_NOTEX) &&\n'
           '                memcmp(bound_textures->textures,draw->textures,sampler_count*sizeof draw->textures[0])))) {')
    change('s_ng.last_pc = *cur_pc;', 'memcpy(&s_ng.last_pc,cur_pc,s_ng.pushed_pcbytes);')
    return text


def geometry(text):
    """Keep the original slot, including the key-dependent seed of the index walk."""
    signature = ('static inline ResotGeometryEntry *resot_geometry_slot(ResotGeometryCache *cache,'
                 'const ResotGeometryKey *key,const uint16_t *indices)')
    text = edit(text, signature, '''/* A direct record owns one immutable list. Its full digest is independent
 * of the draw, but the sampled hash continues where the key hash left off. */
typedef struct { uint64_t digest; uint32_t seed, slot; } SandsIndexHash;
static inline ResotGeometryEntry *sands_geometry_slot(ResotGeometryCache *cache, const ResotGeometryKey *key,
                                                      const uint16_t *indices, SandsIndexHash *saved)''')
    loop = '    for(uint32_t i=0;i<key->indices;i+=step) hash=(hash^indices[i])*16777619u;'
    text = edit(text, loop, '''    if (saved) {
        if (saved->slot && saved->seed == hash) return &cache->entry[saved->slot - 1];
        saved->seed = hash;
    }
''' + loop)
    text = edit(text, '    return &cache->entry[hash&(RESOT_GEOMETRY_ENTRIES-1)];', '''    hash &= RESOT_GEOMETRY_ENTRIES - 1;
    if (saved) saved->slot = hash + 1;
    return &cache->entry[hash];
}
''' + signature + '''
{
    return sands_geometry_slot(cache, key, indices, NULL);''')
    digest = 'sands_digest(0x243f6a8885a308d3ull, (const uint8_t *)idx, key->indices * 2u)'
    text = edit(text, digest, 'sands_index_digest(key, idx)')
    return edit(text, 'static inline void sands_geometry_digest(', '''static inline uint64_t sands_index_digest(const ResotGeometryKey *key, const uint16_t *idx)
{
    return ''' + digest + ''';
}

static inline void sands_geometry_digest(''')


def ring(text):
    text = edit(text, 'const NvDirectDraw *direct,ResotGeometryKey *key)',
                'NvDirectDraw *direct,ResotGeometryKey *key,SandsDrawDigest *check)')
    text = edit(text, 'ng_geometry_find(inputs,ninputs,form,g_nv2a_direct_draw,&geometry_key)',
                'ng_geometry_find(inputs,ninputs,form,g_nv2a_direct_draw,&geometry_key,&check)')
    return edit(text, '    return resot_geometry_slot(&s_ng.geometry,key,s_gpu.idx);', '''    SandsIndexHash *saved = NULL;
    if (direct && direct->count == n) {
        static int on = -1;
        if (on < 0) { const char *e = getenv("SANDS_INDEX_HASH"); on = !(e && *e == '0'); }
        if (on) {
            saved = &direct->ring;
            if (!saved->slot) saved->digest = sands_index_digest(key, s_gpu.idx);
            check->indices = saved->digest;
            check->indexed = 1;
        }
    }
    return sands_geometry_slot(&s_ng.geometry, key, s_gpu.idx, saved);''')


def room_uploads(text):
    """A release travels with the uploads but has no pixels to count or free."""
    text = edit(text, '    s_enc.queued_uploads++;', '    s_enc.queued_uploads += pixels != NULL;')
    text = edit(text, '/* With the renderer: the other buffer sets go too. */',
                '#include "roomtex.inc"\n/* With the renderer: the other buffer sets go too. */')
    return edit(text, 'free(s_enc.set[k].uploads[i].pixels);', 'sands_room_cancel(&s_enc.set[k].uploads[i]);')


def textures(text):
    def change(old, new):
        nonlocal text
        text = edit(text, old, new)

    change('} NgTexture;\n', '} NgTexture;\n#include "ring_tags.h"\n')
    change('    NgTexture textures[HW_MAX_TEXTURES];\n',
           '    NgTexture textures[HW_MAX_TEXTURES];\n    SandsTextureTag tags[HW_MAX_TEXTURES];\n')
    change('static int s_ng_last_tex_ui;', '''static int sands_texture_tags(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("SANDS_TEXTURE_TAGS"); on = !(e && *e == '0'); }
    return on;
}
static uint32_t sands_tex_use(NgTexture *e)
{
    if (sands_texture_tags())
        s_ng.tags[e - s_ng.textures] = (SandsTextureTag){sands_texture_address(&e->guest), s_hw.frame};
    else e->used = s_hw.frame;
    return s_hw.frame;
}
static int s_ng_last_tex_ui;''')
    change('    slot = (t->offset >> 6)*2654435761u >> 22;\n    for (i = 0; i < 16; i++) {',
           '    slot = (t->offset >> 6)*2654435761u >> 22;\n'
           '    if (sands_texture_tags()) c = sands_tag_find(s_ng.textures, s_ng.tags, slot, t, &victim);\n'
           '    else for (i = 0; i < 16; i++) {')
    # Include the cross-frame memo hit and the assignment after replacement.
    change('e->used = s_hw.frame; sands_tex_memo[k].frame', 'sands_tex_use(e); sands_tex_memo[k].frame')
    if text.count('c->used = s_hw.frame;') != 4:
        raise ValueError('Unexpected texture age updates')
    text = text.replace('c->used = s_hw.frame;', 'sands_tex_use(c);')
    change('    int hd, ui;', '    unsigned packed;\n    int hd, ui;')
    # Keep the same branches in the profiled texture lookup when the
    # decision to release an image moves out of line.
    change('    int reuse_image = 0;', '    bool reuse_image = false;')
    change('static int ng_init(const char *backend)', '''#include "texture_formats.inc"
static int s_pack_on;
static uint32_t *sands_pack_begin(const Texture *t, uint32_t *levels, unsigned *kind);
static int ng_init(const char *backend)''')
    change('    s_ng.device = sands_device;', '''    s_ng.device = sands_device;
    sands_probe_formats(s_ng.device);
    s_pack_on = RESOT_RUNTIME_RETAIL && s_ng.active == 100 && sands_env_on("SANDS_ROOM_PACK");''')
    change('    if (reuse_image && (c->up_w != w || c->up_h != h || c->up_levels != levels)) reuse_image = 0;',
           '''    /* The readback diagnostic needs its BGRA source until submission.
     * Keep cube layer offsets four-byte aligned, including tiny faces. */
    size_t pixels = (size_t)w * h * layers;
    if (!c->ui && !s_ng.texture_probe && !sands_gfx_tex_max() && (!t->cube || !(w*h & 1u)))
        kind = sands_texture_kind(t->color, px, pixels, sands_supported[!!t->cube][levels > 1]);
    if (!s_ng.texture_probe) {
        sands_pack_texture(px, pixels, kind);
        /* Trim once after all reductions, so large original BGRA buffers
         * do not stay live while several encoder batches are in flight. */
        size_t kept = pixels * (kind ? 2 : 4);
        if (!c->ui && (size_t)t->width*t->height*layers*4 >= kept + 65536) {
            uint32_t *smaller = (uint32_t *)realloc(px, kept);
            if (smaller) px = smaller;
        }
    }''')
    # Only ordinary world textures can skip recognition, scaling and probing.
    first = text.index('    px = (uint32_t *)malloc((size_t)t->width*t->height*layers*4);')
    last = text.index('    if (sands_room_release_now(c, reuse_image))', first)
    decode = text[first:last]
    change(decode, '''    unsigned kind = SANDS_BGRA8;
    if (s_pack_on && !is_ui && (px = sands_pack_begin(t, &levels, &kind))) {
        w = t->width; h = t->height;
        if (c->hd) reuse_image = 0;
        c->sheet = c->ui = c->hd = c->glow.known = 0;
    } else {
''' + ''.join('    ' + line for line in decode.splitlines(True)) + '''    }
    if (reuse_image && (c->up_w != w || c->up_h != h || c->up_levels != levels || c->packed != kind))
        reuse_image = 0;
    sands_spike_add_ns(&s_spike.tex_dec_ns, sands_mono_ns() - _td0);
''')
    change('''    if (!reuse_image) c->image = ng_image(w, h, t->cube, levels,
        SDL_GPU_TEXTUREUSAGE_SAMPLER | (levels > 1 ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0),
        SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM);
    ng_upload_cycle(c->image, px, w, h, layers, levels > 1, reuse_image);''',
           '''    c->packed = kind;
    if (!reuse_image) {
        uint64_t create_start = sands_mono_ns();
        c->image = sands_sampled_image(s_ng.device, w, h, t->cube, levels, sands_formats[kind]);
        if (!c->image) ng_fail("create sampled image");
        sands_spike_add_ns(&s_spike.tex_create_ns, sands_mono_ns() - create_start);
    }
    if (s_ng.texture_probe) {
        ng_upload_cycle(c->image, px, w, h, layers, levels > 1, reuse_image);
    } else {
        sands_upload_owned(c->image, px, w, h, layers, levels > 1, reuse_image, kind ? 2 : 4);
        px = NULL;
    }''')
    change('if(s_ng.texture_probe && !c->hd && !t->cube && t->color<256',
           'if(s_ng.texture_probe && w==t->width && h==t->height && !c->hd && !t->cube && t->color<256')
    change('w*h*layers*4, 0};', 'w*h*layers*bpp, 0};')
    return text


def texture_registers(text):
    # All stage-zero writes are still recorded. Only offset, dimensions,
    # pitch and format affect validity. Previously stage zero did this twice.
    start = text.index("    /* A pitch is a linear texture's property.")
    end = text.index('    tex_update_valid(&s_gpu.texs[0]);', start)
    text = text[:start] + text[end + len('    tex_update_valid(&s_gpu.texs[0]);\n'):]
    return edit(text, '    tex_update_valid(t);', '''    if (reg == NV097_SET_TEXTURE_OFFSET || reg == NV097_SET_TEXTURE_FORMAT ||
        reg == NV097_SET_TEXTURE_CONTROL1 || reg == NV097_SET_TEXTURE_IMAGE_RECT)
        tex_update_valid(t);''')


def small_programs(text):
    """The compact form of a vertex program is only drawn with when the program
    has no translation. It was made for each program the title loads."""
    old = '        if (generation != checked_generation) {\n            eligible = resot_native_pack_small_vsh('
    if text.count(old) != 1 or text.count('draw->key.small_vsh = !draw->key.translated_vs && s_ng.small_vs && eligible') != 1:
        raise ValueError('unexpected small vertex programs')
    return text.replace(old, old.replace('if (', 'if (!draw->key.translated_vs && '))


def pb_losses(text):
    """Stop a bad CALL at its caller too. The next PUT gives us a fresh boundary."""
    text = edit(text, 'void nv2a_pb_dump_recent(const char *why)\n{\n'
                '    static int done;\n    if (done) return;\n    done = 1;\n',
                '''static int s_lost;
void nv2a_pb_dump_recent(const char *why)
{
    if (s_lost) return;
    s_lost = 1;
''')
    for args in ('jumps, unknown', '&jumps, &unknown'):
        call = f'words += pb_walk(sub, sub + 0x400000u, 1, {args});'
        indent = ' ' * (12 if args.startswith('&') else 16)
        text = edit(text, indent + call, indent + call + '\n' + indent + 'if (s_lost) break;')
    # The kernel reserves physical page zero. In particular 0x302 (a
    # blend factor) must not send the walk through it and into the ring.
    head = '    while (va < end_va && words < 0x100000u) {'
    text = edit(text, head, '''    if (in_call && va < XBOX_CONTIG_BASE + 4096) {
        nv2a_pb_dump_recent("CALL into page zero");
        return 0;
    }
''' + head)
    text = edit(text, '    return words;\n}', '''    if (in_call && words >= 0x100000u) nv2a_pb_dump_recent("CALL budget exhausted");
    return words;
}

static void pb_finish(void)
{
    if (s_lost) {
        extern void sands_pb_lost(void);
        if (s_exec_enabled) sands_pb_lost();
        s_lost = 0;
    }
}''')
    # In a test, withhold the last N words of one contiguous segment
    # after startup. GET still advances to the real PUT.
    start = '    s_recent_segment_word = s_recent_word;\n'
    text = edit(text, start, start + '''    static uint32_t skip;
    static int checked;
    if (!checked) {
        const char *e = getenv("SANDS_TEST_LOSE");
        if (e) skip = (uint32_t)strtoul(e, NULL, 0);
        checked = 1;
    }
    const int inject = skip && g_nv2a_scan_serial >= 64 && put_va > va && skip <= (put_va - va) / 4;
    if (inject) { put_va -= skip * 4; skip = 0; }
''')
    text = edit(text, '            continue;\n        }\n        unknown++;\n    }\n    s_tot_words += words;', '''            if (i < count && va == put_va) nv2a_pb_dump_recent("PUT inside packet");
            continue;
        }
        unknown++;
    }
    if (inject) nv2a_pb_dump_recent("test skipped words");
    if (va != put_va) nv2a_pb_dump_recent("walk stopped before PUT");
    pb_finish();
    s_tot_words += words;''')
    tail = '    words = pb_walk(start_va, end_va, 0, &jumps, &unknown);'
    return edit(text, tail, tail + '\n    pb_finish();')
