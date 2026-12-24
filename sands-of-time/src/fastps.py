"""One-stage combiner programs specialized per draw state (fast_ps.h)."""


def edit(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f'Unexpected renderer layout at {old!r}')
    return text.replace(old, new)


def shaders(text, source):
    """tools/build-native-shaders.py: compile fast_ps.hlsl after the shared code."""
    text = edit(text, '    src.write_text(hlsl, encoding="ascii")\n',
                '    src.write_text(hlsl, encoding="ascii")\n'
                '    fast_src = output / "nv2a-native-fast.hlsl"\n'
                f'    fast_src.write_text(hlsl + {source!r}, encoding="ascii")\n')
    text = edit(text, 'source_path = small_src if entry == "vs_uber_small" else src',
                'source_path = small_src if entry == "vs_uber_small" else fast_src if entry == "ps_fast" else src')
    return edit(text, 'entries = check.ENTRIES + [', 'entries = check.ENTRIES + [("ps_fast", "ps_4_0"), ')


def d3d11(text):
    """nv2a_hw_d3d11.inc: vs_finish, which every vertex program ends with. The
    other fragment programs read fog.x alone."""
    return edit(text, '  o.d0 = saturate(d0); o.d1 = saturate(d1); o.fog = float4(fog, 0, 0, 0);',
                '  o.d0 = saturate(d0); o.d1 = saturate(d1); o.fog = float4(fog, vpad.rgb * (1.0 - fog));')


def native(text):
    """nv2a_hw_native.inc, after the other Sands edits."""
    text = edit(text, 'typedef struct NgTranslatedVertex {\n', '#include "fast_ps.h"\n#include "border.h"\ntypedef struct NgTranslatedVertex {\n')
    text = edit(text, '    char *source;\n    SDL_Mutex *lock;\n    SDL_GPUShader *shader;\n    int attempted;\n} NgTranslatedVertex;\n',
                '    char *source;\n    SDL_Mutex *lock;\n    SDL_GPUShader *shader;\n    int attempted;\n'
                '    uint32_t q; /* sands_vs_q */\n'
                '    SDL_GPUShader *lean[2]; /* without the outputs a fast program ignores, [1] with fog */\n'
                '} NgTranslatedVertex;\n')
    # The four bytes before the pointers were padding.
    text = edit(text, '    uint32_t clear_stencil; /* RE-SoT: scissored depth/stencil clears preserve other pixels. */\n',
                '    uint32_t clear_stencil; /* RE-SoT: scissored depth/stencil clears preserve other pixels. */\n'
                '    uint32_t sands_fast; /* sands_fast_mode, 0 for the general program */\n')
    text = edit(text, '    entry->count=count; memcpy(entry->words,words,count*16);\n    entry->next=s_ng.translated_vs[bucket];',
                '    entry->count=count; memcpy(entry->words,words,count*16);\n    entry->q=sands_vs_q(words,count);\n'
                '    entry->next=s_ng.translated_vs[bucket];')
    text = edit(text, '          if(code) { entry->shader=ng_shader(NULL,0,(const unsigned char*)code,bytes,"main",1,0,2); free(code); } }\n',
                '          if(code) {\n'
                '              entry->shader=ng_shader(NULL,0,(const unsigned char*)code,bytes,"main",1,0,2);\n'
                '              for(int fog=0;fog<2 && sands_lean_vs();fog++) {\n'
                '                  size_t n; uint32_t *lean=sands_lean_vertex(code,bytes,fog,&n);\n'
                '                  if(lean) entry->lean[fog]=ng_shader(NULL,0,(const unsigned char*)lean,n,"main",1,0,2);\n'
                '                  free(lean);\n'
                '              }\n'
                '              free(code); } }\n')
    text = edit(text, '                if(vertex->shader) SDL_ReleaseGPUShader(s_ng.device,vertex->shader);\n',
                '                if(vertex->shader) SDL_ReleaseGPUShader(s_ng.device,vertex->shader);\n'
                '                for(int fog=0;fog<2;fog++) if(vertex->lean[fog]) SDL_ReleaseGPUShader(s_ng.device,vertex->lean[fog]);\n')
    text = edit(text, '        if (s_ng.simple_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.simple_ps);',
                '        sands_fast_release();\n'
                '        if (s_ng.simple_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.simple_ps);')
    text = edit(text, 'static SDL_GPUShader *ng_vertex_compile(NgTranslatedVertex *entry)\n{\n',
                '#include "fast_ps.inc"\nstatic SDL_GPUShader *ng_vertex_compile(NgTranslatedVertex *entry)\n{\n')
    text = edit(text, '        if(translated) ci.vertex_shader=translated;\n',
                '        if(translated) ci.vertex_shader=translated;\n'
                '        if(translated && key->sands_fast && !key->composite) {\n'
                '            SDL_GPUShader *lean=key->translated_vs->lean[(key->sands_fast & SANDS_FAST_FOG)!=0];\n'
                '            if(lean) ci.vertex_shader=lean;\n'
                '        }\n')
    text = edit(text, '    if(key->specialized_ps) {\n        uint64_t _tp0 = sands_mono_ns();\n',
                '    if(key->sands_fast) {\n'
                '        uint64_t _tf0 = sands_mono_ns();\n'
                '        SDL_GPUShader *fast=sands_key_shader(key);\n'
                '        sd_ps_ns = sands_mono_ns() - _tf0;\n'
                '        if(!fast) return NULL;\n'
                '        ci.fragment_shader=fast;\n'
                '    }\n'
                '    if(key->specialized_ps) {\n        uint64_t _tp0 = sands_mono_ns();\n')
    text = edit(text, '    s_ng.simple_ps = NG_SHADER(ps_simple, 0, 1, 1);',
                '    sands_fast_init();\n    s_ng.simple_ps = NG_SHADER(ps_simple, 0, 1, 1);')
    # Until the fast pipeline is built the draw uses the general one, exactly
    # as before; without either, the usual fallback starts from the general key.
    text = edit(text, '        ready[i] = ng_pipeline(key,1);\n        if (!ready[i] && sands_ps_reference(',
                '        ready[i] = ng_pipeline(key,1);\n'
                '        NgPipelineKey general;\n'
                '        if (!ready[i] && key->sands_fast) {\n'
                '            general = *key; general.sands_fast = 0; key = &general;\n'
                '            ready[i] = ng_pipeline(key,SANDS_PSO_LOOKUP_ONLY);\n'
                '        }\n'
                '        if (!ready[i] && sands_ps_reference(')
    text = edit(text, '            NgPipelineKey reference = B->queued[i].key;\n            Uint64 start = SDL_GetPerformanceCounter();\n',
                '            NgPipelineKey reference = B->queued[i].key;\n'
                '            /* Without a vertex program the fast one is no more to compile. */\n'
                '            if (reference.translated_vs || reference.composite) reference.sands_fast = 0;\n'
                '            Uint64 start = SDL_GetPerformanceCounter();\n')
    text = edit(text, '                reference_draw[i] = 1;\n                ready[i] = ng_pipeline(&reference,0);\n            }\n',
                '                reference_draw[i] = 1;\n                ready[i] = ng_pipeline(&reference,0);\n            }\n'
                '            if (!ready[i] && reference.sands_fast) {\n'
                '                reference.sands_fast = 0;\n                ready[i] = ng_pipeline(&reference,0);\n            }\n')
    text = edit(text, '    draw->vc.fogp[0] = s_gpu.fog_param[0]; draw->vc.fogp[1] = s_gpu.fog_param[1];\n',
                '    draw->key.sands_fast = draw->key.composite ? sands_composite_plain(draw,inputs,ninputs,NULL,0) : sands_fast_draw(draw,inputs,ninputs,NULL,0);\n'
                '    sands_fast_fog(draw);\n'
                '    draw->vc.fogp[0] = s_gpu.fog_param[0]; draw->vc.fogp[1] = s_gpu.fog_param[1];\n')
    text = edit(text, '        fprintf(stderr,"[HW native] cold reference waits: %llu, %.1f ms total (draws preserved)\\n",\n',
                '        sands_fast_stats();\n'
                '        fprintf(stderr,"[HW native] cold reference waits: %llu, %.1f ms total (draws preserved)\\n",\n')
    # Borders by the sampler (border.h): the same samplers again per colour.
    text = edit(text, 'for (l = 0; l < 24; l++)', 'for (l = 0; l < 24*SANDS_BORDER_KINDS; l++)')
    text = edit(text, 'static SDL_GPUSampler *ng_sampler(const Texture *t)\n{\n',
                '#include "border.inc"\nstatic SDL_GPUSampler *ng_sampler_border(const Texture *t, uint32_t border)\n{\n')
    text = edit(text, '    int idx = mode * 7 + lod_b;\n', '    int idx = mode * 7 + lod_b + 24 * (int)border;\n')
    text = edit(text, '        ci.max_lod = 1000;\n        s_ng.samplers[u][v][idx] = SDL_CreateGPUSampler(s_ng.device, &ci);\n',
                '        ci.max_lod = 1000;\n'
                '        if (border) {\n'
                '            ci.props = SDL_CreateProperties();\n'
                '            if (!ci.props || !SDL_SetNumberProperty(ci.props, "RESOT.sampler.border",\n'
                '                    sands_border_property(border, u == 4, v == 4))) ng_fail("sampler border");\n'
                '        }\n'
                '        s_ng.samplers[u][v][idx] = SDL_CreateGPUSampler(s_ng.device, &ci);\n'
                '        if (ci.props) SDL_DestroyProperties(ci.props);\n')
    text = edit(text, '    return s_ng.samplers[u][v][idx];\n}\n',
                '    return s_ng.samplers[u][v][idx];\n}\n'
                'static SDL_GPUSampler *ng_sampler(const Texture *t) { return ng_sampler_border(t, 0); }\n#include "composite.inc"\n#include "screen_copy.inc"\n')
    text = edit(text, '    NgDraw draw = {0};\n    uint32_t bytes = count*sizeof(HwVertex);\n',
                '    NgDraw draw = {0};\n    int copy = 0;\n    float copy_scale[2];\n    uint32_t bytes = count*sizeof(HwVertex);\n')
    text = edit(text, '    if(draw.key.shader==0) draw.key.specialized_ps=ng_specialized_ps(&draw.pc); /* RE-SoT */\n',
                '    if (draw.key.shader) { draw.key.sands_fast = sands_fast_draw(&draw,NULL,0,vertices,count); sands_fast_fog(&draw); }\n'
                '    else if (!(copy = sands_screen_copy(&draw,vertices,count,copy_scale)))\n'
                '        draw.key.specialized_ps=ng_specialized_ps(&draw.pc); /* RE-SoT */\n')
    text = edit(text, '    memcpy(s_ng.queued_vertices+s_ng.queued_bytes,vertices,bytes);\n    s_ng.queued_bytes += bytes;\n',
                '    memcpy(s_ng.queued_vertices+s_ng.queued_bytes,vertices,bytes);\n'
                '    if (copy) sands_copy_vertices((HwVertex *)(s_ng.queued_vertices + draw.offset), count, copy, copy_scale[0], copy_scale[1]);\n'
                '    s_ng.queued_bytes += bytes;\n')
    text = edit(text, '        if (t->valid && !tex_size_from_format(t->color)) {\n'
                '            pc->tscale[0][0] = 1.0f/t->width; pc->tscale[0][1] = 1.0f/t->height;\n        }\n',
                '        if (t->valid && !tex_size_from_format(t->color)) sands_texel_scale(pc, 0, t, image);\n')
    text = edit(text, '                if (!tex_size_from_format(t->color)) {\n'
                '                    pc->tscale[i][0] = 1.0f/t->width; pc->tscale[i][1] = 1.0f/t->height;\n                }\n',
                '                if (!tex_size_from_format(t->color)) sands_texel_scale(pc, i, t, image);\n')
    text = edit(text, '        tex[0].sampler = ng_sampler(t);\n        return;\n',
                '        tex[0].sampler = ng_sampler_border(t, sands_border_simple(pc, t, image != NULL));\n        return;\n')
    return text
