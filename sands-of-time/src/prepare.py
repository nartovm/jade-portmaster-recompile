"""Stage POSIX/AArch64 host sources from pinned rePOP. Never edit upstream or guest C."""
import actors
import apu
import compact
import depth_offset
import track_open
import direct
import direct3d
import expand
import cull
import faint
import hashlib
import os
from pathlib import Path
import re
import shutil
import localize
import psflags
import lists
import water
import warm_seed
import recipe
import bindings
import moving
import sse
import mesh
import pace
import pcpool
import polls
import quiet
import fastps
import followup
import hidden
import hookregs
import level
import hotpaths
import scene
import icalls
import shared_counts
import extended
import splitflags
import textrack
import uitext

local = Path(__file__).resolve().parents[1] / 'local'
up = local / 'deps/upstream'
# SANDS_STAGE: another staging directory under local/, for a build beside this one.
out = local / os.environ.get('SANDS_STAGE', 'linux-src')
target = 'source/xbox-retail'
apu_fast = os.environ.get('SANDS_APU_FAST', '1') != '0'
digest = hashlib.sha256((local/'xbox-retail/default.xbe').read_bytes()).hexdigest().upper()
if digest.lower() not in ('e033b6d8b768dbf38730a7d32a73161c47865d943a9b88fc72b2c68a6b5df567',
                           '753c58b191279bf4d1a8b28a936df36aa222ed566487ab1fbdfcd090e91ee379'):
    raise ValueError('Unrecognized Xbox retail executable')
# The table of every routine the translator found. The hooks name some of them.
if hashlib.sha256((local/'lift/gen/recomp_dispatch.c').read_bytes()).hexdigest() != \
        '0ce20c66f74dde0781f6a3c51e7e304565fe26c80487779a7c2bb79177b61917':
    raise ValueError('Generated dispatch table does not match the retail hooks')


def emit(name, data):
    dest = out / name
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not dest.exists() or dest.read_bytes() != data:
        dest.write_bytes(data)


def replace(text, start, end, new=''):
    a = text.index(start)
    return text[:a] + new + text[text.index(end, a+len(start)):]


def add_audio_gain(text):
    # The boost goes where the samples leave for the sound card: the APU's own
    # peak report and RECOMP_APU_WAV keep showing the unboosted mix.
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected audio backend layout at {old[:60]!r}')
        text = text.replace(old, new)
    change('#include "apu_xaudio2.h"\n', '#include "apu_xaudio2.h"\n#include <stdatomic.h>\n#include "audio_gain.h"\n')
    change('static SDL_AudioStream *s_stream;\n',
           'static SDL_AudioStream *s_stream;\n_Atomic int g_sands_audio_gain = SANDS_AUDIO_GAIN_DEFAULT;\n')
    change('    if (!SDL_PutAudioStreamData(s_stream, samples, num_samples * XA2_CHANNELS * 2)) {\n',
           """    static int16_t boosted[XA2_BUF_SAMPLES * XA2_CHANNELS];
    sands_audio_boost(boosted, samples, num_samples * XA2_CHANNELS,
                      atomic_load_explicit(&g_sands_audio_gain, memory_order_relaxed));
    if (!SDL_PutAudioStreamData(s_stream, boosted, num_samples * XA2_CHANNELS * 2)) {\n""")
    change('#include "audio_gain.h"\n', '#include "audio_gain.h"\n#include "audio_reserve.h"\n')
    change('    s_stream = SDL_OpenAudioDeviceStream(', '    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, SANDS_AUDIO_RESERVE);\n'
           '    s_stream = SDL_OpenAudioDeviceStream(')
    change('    SDL_ResumeAudioStreamDevice(s_stream);\n', '    SDL_ResumeAudioStreamDevice(s_stream);\n    sands_audio_carrier_first();\n')
    return text


def add_composite(text):
    def before(anchor, body):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError(f'Unexpected shader anchor {anchor!r}')
        text = text.replace(anchor, body + anchor)

    before('    uint32_t shader, mask, blend, src, dst, op, depth, write, cmp, cull, ccw;',
           '    uint32_t composite;\n')
    before('    SDL_GPUShader *simple_ps, *simple_alpha_ps;', '    SDL_GPUShader *pair_ps, *quad_ps, *pair_plain_ps, *quad_plain_ps, *sum_ps, *level_ps, *bright_ps;\n')
    before('    s_ng.simple_ps = NG_SHADER', '    s_ng.pair_ps = NG_SHADER(ps_pair, 0, 2, 1);\n'
           '    s_ng.quad_ps = NG_SHADER(ps_quad, 0, 4, 1);\n'
           '    s_ng.pair_plain_ps = NG_SHADER(ps_pair_plain, 0, 2, 1);\n'
           '    s_ng.quad_plain_ps = NG_SHADER(ps_quad_plain, 0, 4, 1);\n'
           '    s_ng.sum_ps = NG_SHADER(ps_sum, 0, 2, 0);\n'
           '    s_ng.level_ps = NG_SHADER(ps_level, 0, 1, 1);\n'
           '    s_ng.bright_ps = NG_SHADER(ps_bright, 0, 1, 1);\n')
    before('        if (s_ng.simple_ps) SDL_ReleaseGPUShader',
           '        if (s_ng.pair_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.pair_ps);\n'
           '        if (s_ng.quad_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.quad_ps);\n'
           '        if (s_ng.pair_plain_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.pair_plain_ps);\n'
           '        if (s_ng.quad_plain_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.quad_plain_ps);\n'
           '        if (s_ng.sum_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.sum_ps);\n'
           '        if (s_ng.level_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.level_ps);\n'
           '        if (s_ng.bright_ps) SDL_ReleaseGPUShader(s_ng.device,s_ng.bright_ps);\n')
    before('    if(key->translated_vs) {',
           '    if (key->composite) ci.fragment_shader = key->composite == 2 ? s_ng.pair_ps : s_ng.quad_ps;\n')
    before('static NgTranslatedFragment *ng_specialized_ps(',
           '#include "composite.h"\nstatic uint64_t composite_draws;\n')
    before('    if(draw.key.shader==0) draw.key.specialized_ps=',
           '    if (!draw.key.shader && s_ng.pair_ps && s_ng.quad_ps && (draw.key.composite = sands_composite(&draw.pc))) {\n        composite_draws++;\n        draw.key.sands_fast = sands_composite_plain(&draw,NULL,0,vertices,count);\n    } else\n')
    before('    if(draw->key.shader==4) draw->key.specialized_ps=',
           '    if (draw->key.shader == 4 && s_ng.pair_ps && s_ng.quad_ps && (draw->key.composite = sands_composite(&draw->pc))) composite_draws++;\n    else\n')
    before('        last_log = now; last_frame = s_hw.frame; last_draws = s_hw.draws;',
           '        fprintf(stderr,"[SANDS] composites %llu, %llu of them plain\\n", (unsigned long long)composite_draws,(unsigned long long)s_plain_composites);\n')
    return text


def add_half_bloom(text):
    # The two bloom composites drawn at half size and added in one pass
    # (halfbloom.inc). Runs on the encoder's draw order, after the pass
    # scheduler, so no draw moves.
    kernel = Path('port/third_party/xboxrecomp/src/kernel')
    for name in ('halfbloom.h', 'halfbloom.inc'):
        emit(kernel / name, Path(__file__).with_name(name).read_bytes())
    def after(anchor, body):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError(f'Unexpected encoder anchor {anchor!r}')
        text = text.replace(anchor, anchor + body)
    def before(anchor, body):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError(f'Unexpected encoder anchor {anchor!r}')
        text = text.replace(anchor, body + anchor)
    before('static void ng_shutdown(void)\n{', '#include "halfbloom.h"\n')
    before('        if (sands_meter) SDL_ReleaseGPUTexture(s_ng.device, sands_meter);\n',
           '        sands_half_release(s_ng.device);\n')
    before('static void ng_encode_batch(NgBatch *B)\n{', '#include "halfbloom.inc"\n')
    after('        if (!pipeline) continue; /* RE-SoT: no program the driver accepts (counted above). */\n',
          '        if (draw->key.composite == 4 && !query)\n'
          '            sands_half_redirect(B, order, oi, ready, next_event, pass && last_color == draw->color);\n')
    after('            ng_take_clears_batch(B,&ct,&ds); /* RE-SoT: no separate pass for a waiting clear. */\n',
          '            if (ct.texture && ct.texture == sands_half.image) sands_half_clear(&ct,&ds);\n')
    after('        ng_boot_stage(64,"first guest draw encoded"); /* RE-SoT */\n', '''\
        if (sands_half.pending && oi == sands_half.at) { /* halfbloom.inc */
            SDL_GPUColorTargetInfo ct = {0};
            SDL_GPUDepthStencilTargetInfo ds = {0};
            NG_END_PASS();
            sands_half_targets(&ct,&ds);
            ng_take_clears_batch(B,&ct,&ds);
            pass = SDL_BeginGPURenderPass(ng_cmd(),&ct,1,ds.texture ? &ds : NULL);
            if (!pass) ng_fail("half-size bloom pass");
            s_ng.stat_passes++;
            if (s_ng.indices) {
                SDL_GPUBufferBinding ib = {s_ng.indices,0};
                SDL_BindGPUIndexBuffer(pass,&ib,SDL_GPU_INDEXELEMENTSIZE_16BIT);
                bound_ib = s_ng.indices;
            }
            sands_half_draw(pass);
            last_color = ct.texture; last_depth = ds.texture;
            bound_pipeline = NULL; bound_textures = NULL; bound_dynamic = NULL;
        }
''')
    after('        fprintf(stderr,"[SANDS] composites %llu, %llu of them plain\\n", (unsigned long long)composite_draws,(unsigned long long)s_plain_composites);\n',
          '        fprintf(stderr,"[SANDS] half-size bloom %llu (frame pass split %llu, kept full %llu)\\n",\n'
          '            (unsigned long long)sands_half.runs, (unsigned long long)sands_half.split,\n'
          '            (unsigned long long)sands_half.skipped);\n')
    return text


def add_partitions(text):
    """The Xbox's disk partitions, which the game formats at every start, live in
    memory. As files they are 5.2 GB, all of it taken on a card with exFAT."""
    a = text.index('        /* RE-SoT: raw device compatibility is separate from visible saves. */\n')
    b = text.index('        fprintf(stderr, "  [DISK] Partition%d backing %s\\n"', a)
    text = text[:a] + '''        char name[16];
        snprintf(name, sizeof name, "Partition%d", p);
        int fd = s_partition[p] = memfd_create(name, MFD_CLOEXEC);
        if (fd < 0) {
            fprintf(stderr, "  [DISK] no memory for %s: %s\\n", name, strerror(errno));
            continue;
        }
        if (p == 0) ok = pwrite(fd, sector, sizeof sector, 0x800) == (ssize_t)sizeof sector;
        else ok = ftruncate(fd, (off_t)sectors[p] * 512) == 0;
''' + text[b:]
    for old, new in [
            ('static void android_partition_images(void)\n',
             '#include <sys/mman.h>\nstatic int s_partition[6];\n'
             'const char *sands_save_dir(void) { return s_save_dir; }\n'
             'static void android_partition_images(void)\n'),
            ('    char path[MAX_PATH];\n    unsigned char sector[512] = {0};\n', '    unsigned char sector[512] = {0};\n'),
            ('        FILE *f;\n        int ok;\n', '        int ok;\n'),
            ('    return snprintf(out, size, "%s/.devices/Partition%c.img", s_save_dir, path[n]) < (int)size;\n',
             '    int fd = s_partition[path[n] - \'0\'];\n'
             '    return fd > 0 && snprintf(out, size, "/proc/self/fd/%d", fd) < (int)size;\n')]:
        if text.count(old) != 1:
            raise ValueError('Unexpected partition images: ' + old)
        text = text.replace(old, new)
    return text


def add_partition_volume(text):
    """How much room is left is a question about the folder of the saves."""
    old = '''                char *slash = strrchr(host_path, '/');
                if (slash && slash != host_path) {
                    *slash = 0;
                    fprintf(stderr, "  [FILE] partition volume query -> %s\\n", host_path);
                }
'''
    if text.count(old) != 1:
        raise ValueError('Unexpected partition volume query')
    return text.replace(old, '''                extern const char *sands_save_dir(void);
                snprintf(host_path, MAX_PATH, "%s", sands_save_dir());
''')


def add_graphics_menu(name, text):
    # Left and Right on the menu's Graphics page (graphicsmenu.h) plus 10
    # granular individual graphics settings (gfx_settings.h).
    def swap(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected menu anchor {old!r}')
        text = text.replace(old, new)
    if name == 'options.h' and '#define RESOT_NATIVE_GRAPHICS_ITEMS 4' in text:
        swap('#define RESOT_NATIVE_GRAPHICS_ITEMS 4', '#define RESOT_NATIVE_GRAPHICS_ITEMS 12')
    if name == 'options_android.c':
        text = bindings.options(text)
        emit(Path('port/android/src/gfx_settings.h'), Path(__file__).with_name('gfx_settings.h').read_bytes())
        for header in ('graphicsmenu.h',):
            emit(Path('port/android/src') / header, Path(__file__).with_name(header).read_bytes())
        emit(Path('port/android/src/audio_gain.h'), Path(__file__).with_name('audio_gain.h').read_bytes())
        emit(Path('port/android/src/audio_reserve.h'), Path(__file__).with_name('audio_reserve.h').read_bytes())
        swap('static int ini_get(const char *section, const char *key, int fallback)\n',
             '#include <stdatomic.h>\n#include "audio_gain.h"\nextern _Atomic int g_sands_audio_gain;\n'
             'static int s_audio_gain = SANDS_AUDIO_GAIN_DEFAULT;   /* the ini value, percent */\n\n'
             'static int ini_get(const char *section, const char *key, int fallback)\n')
        swap('    s_fps = ini_get("Graphics", "FPSLimit", 0);\n',
             '    s_audio_gain = ini_get("Audio", "GainPercent", SANDS_AUDIO_GAIN_DEFAULT);\n'
             '    if (s_audio_gain < 0 || s_audio_gain > SANDS_AUDIO_GAIN_MAX) s_audio_gain = SANDS_AUDIO_GAIN_DEFAULT;\n'
             '    {\n'
             '        int gain = sands_audio_gain_parse(getenv("SANDS_AUDIO_GAIN"), s_audio_gain);\n'
             '        atomic_store_explicit(&g_sands_audio_gain, gain, memory_order_relaxed);\n'
             '        fprintf(stderr, "[OPTIONS] audio gain %d%%\\n", gain);\n'
             '    }\n'
             '    s_fps = ini_get("Graphics", "FPSLimit", 0);\n')
        swap('#include "../../windows/src/options.h"\n',
             '#include "../../windows/src/options.h"\n#include "gfx_settings.h"\nSandsGfxSettings g_sands_gfx;\nextern void sands_set_counter(int on);\n')
        swap('static const int s_render_scales[] = {50,75,100,150,225,300};\n'
             'static const char *const s_render_names[] = {"240p (0.5x)","360p (0.75x)","480p (1x)","720p (1.5x)","1080p (2.25x)","1440p (3x)"};\n'
             'static int s_resolution = 2; /* Android default: guest-sized main targets. */',
             'static const int s_render_scales[] = {50,60,70,75,80,85,90,100,150,225,300};\n'
             'static const char *const s_render_names[] = {\n'
             '    "240p (50%)","288p (60%)","336p (70%)","360p (75%)",\n'
             '    "384p (80%)","408p (85%)","432p (90%)","480p (100%)",\n'
             '    "720p (150%)","1080p (225%)","1440p (300%)"\n'
             '};\n'
             'static int s_resolution = 7; /* Android default: guest-sized main targets (480p). */')
        swap('    fprintf(f,"[Diagnostics]\\nConsoleLogs=%d\\n",s_console_logs);\n',
             '    fprintf(f,"[CustomGraphics]\\nPostFX=%d\\nBloomScalePercent=%d\\nShadows=%d\\nTextureGlow=%d\\n"\n'
             '              "MaxTextureSize=%d\\nTextureFilter=%d\\nMipmaps=%d\\nMipLodBias=%d\\nDetailDistance=%d\\nSkipLayers=%d\\nShowFPS=%d\\nTextSize=%d\\n",\n'
             '            atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.bloom_scale, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.shadows, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.glow, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.tex_max, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.tex_filter, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.mipmaps, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.lod_bias_x10, memory_order_relaxed),\n'
             '            sands_detail_level(atomic_load_explicit(&g_sands_gfx.lod_bias_x10, memory_order_relaxed)),\n'
             '            atomic_load_explicit(&g_sands_gfx.skip_layers, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.show_fps, memory_order_relaxed),\n'
             '            atomic_load_explicit(&g_sands_gfx.text_size, memory_order_relaxed));\n'
             '    fprintf(f,"[Audio]\\nGainPercent=%d\\n",s_audio_gain);\n'
             '    fprintf(f,"[Diagnostics]\\nConsoleLogs=%d\\n",s_console_logs);\n')
        swap('    if (page == RESOT_NATIVE_GRAPHICS) {\n'
             '        switch (item) {\n'
             '        case 0: snprintf(out, size, "FPS limit: %s", s_cap_names[s_fps == 30 ? 0 : s_fps == 60 ? 1 : s_fps == 120 ? 2 : 3]); break;\n'
             '        case 1: snprintf(out, size, "VSync: %s", s_vsync ? "On" : "Off"); break;\n'
             '        case 3: snprintf(out,size,"Graphics preset: %s",s_post_quality?s_quality_names[s_post_quality]:"Debug Off"); break;\n'
             '        default: snprintf(out, size, "Internal resolution: %s",s_render_names[s_resolution]); break;\n'
             '        }\n'
             '    }',
             '    if (page == RESOT_NATIVE_GRAPHICS) {\n'
             '        sands_gfx_init_defaults();\n'
             '        switch (item) {\n'
             '        case 0: snprintf(out, size, "FPS limit: %s", s_fps == 30 ? "30" : s_fps == 60 ? "60" : s_fps == 120 ? "120" : "Unlimited"); break;\n'
             '        case 1: snprintf(out, size, "VSync: %s", s_vsync ? "On" : "Off"); break;\n'
             '        case 2: snprintf(out, size, "Resolution: %s", s_render_names[s_resolution]); break;\n'
             '        case 3: snprintf(out, size, "Graphics preset: %s", s_post_quality == 0 ? "Off" : s_post_quality == 1 ? "Low" : s_post_quality == 2 ? "Medium" : "High"); break;\n'
             '        case 4: {\n'
             '            int v = atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed);\n'
             '            const char *s = v == 0 ? "Off" : v == 1 ? "Medium" : v == 2 ? "Low" : v == 3 ? "Full" : v == 4 ? "Fast" : "Auto";\n'
             '            snprintf(out, size, "Bloom: %s", s); break;\n'
             '        }\n'
             '        case 5: {\n'
             '            int v = atomic_load_explicit(&g_sands_gfx.bloom_scale, memory_order_relaxed);\n'
             '            if (v > 0) snprintf(out, size, "Bloom quality: %d%%", v);\n'
             '            else snprintf(out, size, "Bloom quality: Auto");\n'
             '            break;\n'
             '        }\n'
             '        case 6: {\n'
             '            int v = atomic_load_explicit(&g_sands_gfx.shadows, memory_order_relaxed);\n'
             '            if (v == 0) snprintf(out, size, "Shadows: Off");\n'
             '            else if (v > 0) snprintf(out, size, "Shadows: %d%%", v);\n'
             '            else snprintf(out, size, "Shadows: Auto");\n'
             '            break;\n'
             '        }\n'
             '        case 7: {\n'
             '            int v = atomic_load_explicit(&g_sands_gfx.tex_max, memory_order_relaxed);\n'
             '            if (v > 0) snprintf(out, size, "Texture size: %d", v);\n'
             '            else snprintf(out, size, "Texture size: Native");\n'
             '            break;\n'
             '        }\n'
             '        case 8: {\n'
             '            int v = atomic_load_explicit(&g_sands_gfx.tex_filter, memory_order_relaxed);\n'
             '            snprintf(out, size, "Texture filter: %s", v == 1 ? "Bilinear" : "Trilinear"); break;\n'
             '        }\n'
             '        case 9: {\n'
             '            int b = atomic_load_explicit(&g_sands_gfx.lod_bias_x10, memory_order_relaxed);\n'
             '            snprintf(out, size, "Detail distance: %s", ((const char *const[]){"Low", "Medium", "High", "Max"})[sands_detail_level(b)]); break;\n'
             '        }\n'
             '        case 10: {\n'
             '            int v = atomic_load_explicit(&g_sands_gfx.show_fps, memory_order_relaxed);\n'
             '            snprintf(out, size, "FPS counter: %s", v ? "On" : "Off"); break;\n'
             '        }\n'
             '        case 11:\n'
             '            snprintf(out, size, "Text size: %d%%", atomic_load_explicit(&g_sands_gfx.text_size, memory_order_relaxed)); break;\n'
             '        case 12:\n'
             '            snprintf(out, size, "Bloom: %s", atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed) ? "On" : "Off"); break;\n'
             '        case 13:\n'
             '            snprintf(out, size, "Soft glow: %s", sands_gfx_glow_enabled(s_post_quality) ? "On" : "Off"); break;\n'
             '        default: if (size) out[0] = 0; break;\n'
             '        }\n'
             '    }')
        swap('        int percent=ini_get("Graphics","InternalResolutionPercent",100);\n'
             '        s_resolution=2;\n'
             '        for (int r=0;r<6;r++) if (s_render_scales[r]==percent) s_resolution=r;\n'
             '        xbox_SetRenderScalePercent(s_render_scales[s_resolution]);\n',
             '        int percent=ini_get("Graphics","InternalResolutionPercent",100);\n'
             '        s_resolution=7;\n'
             '        for (int r=0;r<11;r++) if (s_render_scales[r]==percent) s_resolution=r;\n'
             '        xbox_SetRenderScalePercent(s_render_scales[s_resolution]);\n'
             '    }\n'
             '    {\n'
             '        sands_gfx_init_defaults();\n'
             '        if (!g_sands_gfx.env_postfx)\n'
             '            atomic_store_explicit(&g_sands_gfx.postfx, sands_gfx_clamp_postfx(ini_get("CustomGraphics","PostFX",-1)), memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_bloom_scale) {\n'
             '            int bs = ini_get("CustomGraphics","BloomScalePercent",-99);\n'
             '            if (bs == -99) bs = ini_get("CustomGraphics","EffectScalePercent",-1);\n'
             '            atomic_store_explicit(&g_sands_gfx.bloom_scale, sands_gfx_clamp_eff(bs), memory_order_relaxed);\n'
             '        }\n'
             '        if (!g_sands_gfx.env_shadows)\n'
             '            atomic_store_explicit(&g_sands_gfx.shadows, sands_gfx_clamp_shadows(ini_get("CustomGraphics","Shadows",-1)), memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_glow)\n'
             '            atomic_store_explicit(&g_sands_gfx.glow, sands_gfx_clamp_tri(ini_get("CustomGraphics","TextureGlow",-1)), memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_tex_max)\n'
             '            atomic_store_explicit(&g_sands_gfx.tex_max, sands_gfx_clamp_texmax(ini_get("CustomGraphics","MaxTextureSize",0)), memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_tex_filter)\n'
             '            atomic_store_explicit(&g_sands_gfx.tex_filter, sands_gfx_clamp_filter(ini_get("CustomGraphics","TextureFilter",2)), memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_mipmaps)\n'
             '            atomic_store_explicit(&g_sands_gfx.mipmaps, 1, memory_order_relaxed);   /* Mipmaps=0 was the old Max */\n'
             '        if (!g_sands_gfx.env_lod_bias)\n'
             '            atomic_store_explicit(&g_sands_gfx.lod_bias_x10, sands_detail_saved(ini_get("CustomGraphics","DetailDistance",-1), ini_get("CustomGraphics","Mipmaps",1), ini_get("CustomGraphics","MipLodBias",0)), memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_skip_layers)\n'
             '            atomic_store_explicit(&g_sands_gfx.skip_layers, ini_get("CustomGraphics","SkipLayers",0) & 31, memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_show_fps)\n'
             '            atomic_store_explicit(&g_sands_gfx.show_fps, ini_get("CustomGraphics","ShowFPS",1) != 0 ? 1 : 0, memory_order_relaxed);\n'
             '        if (!g_sands_gfx.env_text_size)\n'
             '            atomic_store_explicit(&g_sands_gfx.text_size, sands_gfx_clamp_text(ini_get("CustomGraphics","TextSize",120)), memory_order_relaxed);\n'
             '        sands_set_counter(atomic_load_explicit(&g_sands_gfx.show_fps, memory_order_relaxed));\n'
             '        fprintf(stderr, "[SANDS] custom gfx: postfx=%d bscale=%d shd=%d glow=%d texmax=%d filt=%d mips=%d lod=%d skip=%d fps=%d\\n",\n'
             '                atomic_load_explicit(&g_sands_gfx.postfx, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.bloom_scale, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.shadows, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.glow, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.tex_max, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.tex_filter, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.mipmaps, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.lod_bias_x10, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.skip_layers, memory_order_relaxed),\n'
             '                atomic_load_explicit(&g_sands_gfx.show_fps, memory_order_relaxed));\n')
        start = text.index('        switch (item) {\n        case 0: s_fps = s_fps == 30')
        end = text.index('        save_config();\n', start)
        text = text[:start] + '        gfx_activate(item);\n' + text[end + len('        save_config();\n'):]
        swap('void resot_native_activate(int page, int item)\n{',
             '#include "graphicsmenu.h"\n\nvoid resot_native_activate(int page, int item)\n{')
    if name == 'usb_gamepad.c':
        swap('    pad_script_apply((int)port, rep);\n    /* The title\'s input layer',
             '    pad_script_apply((int)port, rep);\n'
             '    {\n        extern void sands_graphics_pad(unsigned, uint8_t *);\n'
             '        sands_graphics_pad(port, rep);\n    }\n    /* The title\'s input layer')
    if name == 'target_hooks.c':
        swap('#define RESOT_TEXTS        128u\n', '#define RESOT_TEXTS        192u\n')
        swap('T_RESET, T_GFX = 10, T_LOOK = 15,', 'T_RESET, T_GFX = 150, T_LOOK = 15,')
        swap('p = &pages[P_GFX]; p->title = T_GRAPHICS; p->top = 0.3833f; p->step = 0.0667f;',
             'p = &pages[P_GFX]; p->title = T_GRAPHICS; p->top = 0.06f; p->step = 0.0567f;')
        # As much room between the lines as the screen has (text_size.inc makes them larger).
        swap('p->title = T_CONTROLS; p->top = 0.3f; p->step = 0.05f; p->n = 8;', 'p->title = T_CONTROLS; p->top = 0.17f; p->step = 0.0667f; p->n = 8;')
        swap('p->top = 0.24f; p->step = 0.05f; p->n = MAP_PER_PART;', 'p->top = 0.12f; p->step = 0.06f; p->n = MAP_PER_PART;')
        swap('p->title = T_KEY0 + (uint32_t)i; p->top = 0.26f; p->step = 0.05f;', 'p->title = T_KEY0 + (uint32_t)i; p->top = 0.14f; p->step = 0.0625f;')
        swap('#define MSG_CHEATS 0xFE00u\n', '#define MSG_CHEATS 0xFE00u\n#define MSG_GFX_PAGE 0xFD00u\n'
             'extern void sands_graphics_open(void);\n')
        swap('            all++;\n            ok += c->what == DO_OPEN',
             '            all++;\n            if (c->what == DO_OPEN && c->arg == P_GFX)\n'
             '                menu_bind_message(c->choice, MSG_GFX_PAGE);   /* before the page opens */\n'
             '            ok += c->what == DO_OPEN')
        swap('        resot_cheats_toggle();\n    else if', '        resot_cheats_toggle();\n'
             '    else if (id == MSG_GFX_PAGE)\n        sands_graphics_open();\n    else if')
    return text


def add_granular_gfx_d3d11(text):
    # Decouple individual graphics knobs (postfx, effect scale, shadows, glow,
    # arbitrary handheld resolution percent 50..300) from the 0/1/2/3 preset.
    kernel = Path('port/third_party/xboxrecomp/src/kernel')
    emit(kernel / 'gfx_settings.h', Path(__file__).with_name('gfx_settings.h').read_bytes())
    emit(kernel / 'sands_tex_neon.h', Path(__file__).with_name('sands_tex_neon.h').read_bytes())
    emit(kernel / 'sands_vfetch_neon.h', Path(__file__).with_name('sands_vfetch_neon.h').read_bytes())
    def swap(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected d3d11 gfx anchor {old!r}')
        text = text.replace(old, new)
    swap('#include "resot_effect_quality.h"', '#include "resot_effect_quality.h"\n#include "gfx_settings.h"')
    swap('#include "nv2a_texture_upload.h"', '#include "nv2a_texture_upload.h"\n#include "sands_tex_neon.h"')
    swap('    if (resot_decode_swizzled(px, mem+t->offset+face, t->width, t->height,\n'
         '            t->color, t->palette ? (const uint32_t *)(mem+t->palette) : NULL))\n'
         '        return;',
         '    if (sands_decode_texture_fast(px, mem+t->offset+face, t->width, t->height,\n'
         '            t->pitch, t->color, t->palette ? (const uint32_t *)(mem+t->palette) : NULL))\n'
         '        return;')
    swap('void xbox_SetRenderScalePercent(int percent)\n{\n'
         '    if (percent!=50 && percent!=75 && percent!=100 && percent!=150 &&\n'
         '        percent!=225 && percent!=300) percent=100;\n'
         '    InterlockedExchange(&s_render_percent,percent);\n}',
         'void xbox_SetRenderScalePercent(int percent)\n{\n'
         '    if (percent < 50 || percent > 300) percent = 100;\n'
         '    InterlockedExchange(&s_render_percent, percent);\n}')
    swap('unsigned fx = resot_effect_percent(hw_post_quality(),s_gpu.clip_w,s_gpu.clip_h);',
         'unsigned fx = sands_gfx_effect_percent(hw_post_quality(),s_gpu.clip_w,s_gpu.clip_h);')
    swap('if(hw_post_quality()!=0 || n!=4 || s_gpu.prim!=NV_PRIM_QUADS',
         'if(sands_gfx_postfx_enabled(hw_post_quality()) || n!=4 || s_gpu.prim!=NV_PRIM_QUADS')
    swap('if ((hw_post_quality()!=0 && xbox_FramebufferPostProcessing() && s_ftrace != 2)',
         'if ((sands_gfx_postfx_enabled(hw_post_quality()) && sands_gfx_glow_enabled(hw_post_quality()) && s_ftrace != 2)')
    swap('if(!resot_preset_shadows(hw_post_quality()) && (hw_depthless_shadow() || hw_shadow_receiver(t)))return 1;',
         'if(!sands_gfx_shadows_enabled(hw_post_quality()) && (hw_depthless_shadow() || hw_shadow_receiver(t)))return 1;')
    emit(Path('port/third_party/xboxrecomp/src/kernel/coverage.h'), Path(__file__).with_name('coverage.h').read_bytes())
    swap('static int hw_skip_postprocess(const Nv2aVshOutput *v, uint32_t n)\n{',
         '#include "coverage.h"\nstatic int hw_skip_postprocess(const Nv2aVshOutput *v, uint32_t n)\n{')
    swap('    if (hw_skip_shadow() || hw_skip_postprocess(v, n)) return;',
         '    s_hw.batch_full_overwrite = 0; s_hw.batch_post_chain = 0;\n'
         '    if (hw_skip_shadow() || hw_skip_postprocess(v, n)) return;')
    swap('    if(hw_post_chain_candidate(n)) {\n'
         '        hw_post_mark(dma_resolve(s_gpu.color_offset),s_gpu.clip_w,s_gpu.clip_h);\n',
         '    if(hw_post_chain_candidate(n)) {\n'
         '        hw_post_mark(dma_resolve(s_gpu.color_offset),s_gpu.clip_w,s_gpu.clip_h);\n'
         '        s_hw.batch_post_chain = 1;\n'
         '        s_hw.batch_full_overwrite = !s_gpu.blend_enable && !s_gpu.alpha_test && !s_hw.cull_enable &&\n'
         '            sands_quad_rect(v, hw_zmax_bits(), s_hw.batch_rect);\n')
    swap('        if(s_ftrace==2)fprintf(stderr,"[POSTFX] chain %ux%u quality=%d %s\\n",\n'
         '            s_gpu.clip_w,s_gpu.clip_h,hw_post_quality(),hw_post_quality()?"drawn":"skipped");\n'
         '        return hw_post_quality()==0;',
         '        if(s_ftrace==2)fprintf(stderr,"[POSTFX] chain %ux%u quality=%d %s\\n",\n'
         '            s_gpu.clip_w,s_gpu.clip_h,hw_post_quality(),sands_gfx_postfx_enabled(hw_post_quality())?"drawn":"skipped");\n'
         '        if (!sands_gfx_postfx_enabled(hw_post_quality())) return 1;\n'
         '        if (!sands_gfx_bloom_blur_enabled(hw_post_quality()) &&\n'
         '            (s_gpu.rc.stage_program & 0x7FFFu) == 0x0421u && !s_gpu.blend_enable &&\n'
         '            s_gpu.texs[0].width == s_gpu.clip_w && s_gpu.texs[0].height == s_gpu.clip_h &&\n'
         '            dma_resolve(s_gpu.texs[0].offset) != dma_resolve(s_gpu.color_offset)) return 1;\n'
         '        return 0;')
    swap('    enabled = hw_post_quality()!=0 && xbox_FramebufferPostProcessing();',
         '    enabled = sands_gfx_postfx_enabled(hw_post_quality()) && sands_gfx_glow_enabled(hw_post_quality());')
    swap('    int batch_hud;                       /* RE-SoT: projected HUD: -1 left, +1 right, 0 none */\n',
         '    int batch_hud;                       /* RE-SoT: projected HUD: -1 left, +1 right, 0 none */\n'
         '    int batch_full_overwrite;            /* Sands: proven opaque fullscreen chain quad */\n'
         '    int batch_post_chain;                /* Sands: post-FX pyramid chain draw */\n'
         '    float batch_rect[4];                 /* Sands: its screen rectangle (coverage.h) */\n')
    return text


def add_granular_gfx_native(text):
    # Live texture max size (downsampling), mipmaps on/off, texture filter
    # (Nearest/Bilinear/Trilinear) + LOD bias, and draw-layer skip bitmask.
    def swap(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected native gfx anchor {old!r}')
        text = text.replace(old, new)
    swap('#include "spike_diag.h"\n', '#include "spike_diag.h"\n#include "gfx_settings.h"\n')
    swap('    uint32_t hash, checked, used;\n    int hd;',
         '    uint32_t hash, checked, used, gen, up_w, up_h, up_levels;\n    int hd, ui;')
    swap('SDL_GPUSampler *samplers[6][6][2], *linear;',
         'SDL_GPUSampler *samplers[6][6][24*SANDS_BORDER_KINDS], *linear;')
    swap('for (u = 0; u < 6; u++) for (v = 0; v < 6; v++) for (l = 0; l < 2; l++)',
         'for (u = 0; u < 6; u++) for (v = 0; v < 6; v++) for (l = 0; l < 24; l++)')
    swap('    int reuse_image = 0; /* RE-SoT: SDL cycling preserves earlier sampled versions. */\n'
         '    if (!t->valid || !t->width || !t->height || t->width > 4096 || t->height > 4096) return NULL;\n',
         '    int reuse_image = 0; /* RE-SoT: SDL cycling preserves earlier sampled versions. */\n'
         '    uint32_t cur_gen = sands_gfx_tex_gen();\n'
         '    int is_ui = (target && target->w >= 640 && ((!s_gpu.depth_test && (!s_gpu.depth_mask || s_gpu.blend_enable)) || s_hw.batch_hud || s_hw.batch_projected_2d) && !t->cube);\n'
         '    s_ng_last_tex_ui = 0;\n'
         '    { static uint32_t last_gfx_gen = 0; if (last_gfx_gen != cur_gen) { last_gfx_gen = cur_gen; sands_texture_gen++; } }\n'
         '    if (!t->valid || !t->width || !t->height || t->width > 4096 || t->height > 4096) return NULL;\n')
    swap('        if (sands_tex_memo[k].image && sands_tex_memo[k].frame == s_hw.frame &&\n'
         '            sands_tex_memo[k].sgen == sands_surface_gen && sands_tex_memo[k].tgen == sands_texture_gen &&\n'
         '            sands_tex_memo[k].target == target && !memcmp(&sands_tex_memo[k].t, t, sizeof *t))\n'
         '            return sands_tex_memo[k].image;',
         '        if (sands_tex_memo[k].image && sands_tex_memo[k].frame == s_hw.frame &&\n'
         '            sands_tex_memo[k].sgen == sands_surface_gen && sands_tex_memo[k].tgen == sands_texture_gen &&\n'
         '            sands_tex_memo[k].target == target && (!is_ui || sands_tex_memo[k].ui) &&\n'
         '            !memcmp(&sands_tex_memo[k].t, t, sizeof *t)) {\n'
         '            s_ng_last_tex_ui = sands_tex_memo[k].ui;\n'
         '            return sands_tex_memo[k].image;\n'
         '        }')
    swap('            g->palette == t->palette && g->cube == t->cube && g->levels == t->levels) { c = e; break; }',
         '            g->palette == t->palette && g->cube == t->cube && g->levels == t->levels) { c = e; break; }')
    swap('    if (c && c->checked == s_hw.frame) { c->used = s_hw.frame; sands_tex_remember(stage, t, target, c->image); return c->image; }\n',
         '    if (c && c->gen == cur_gen && (!is_ui || c->ui) && c->checked == s_hw.frame) { c->used = s_hw.frame; s_ng_last_tex_ui = c->ui; sands_tex_remember(stage, t, target, c->image, c->ui); return c->image; }\n'
         '    if (c && c->gen == cur_gen && (!is_ui || c->ui) && (t->color == 0x0C || t->color == 0x0E || t->color == 0x0F) &&\n'
         '        (uint32_t)(s_hw.frame - c->checked) < 16u && sands_fast_texhash_enabled()) {\n'
         '        c->used = s_hw.frame; s_ng_last_tex_ui = c->ui; sands_tex_remember(stage, t, target, c->image, c->ui); return c->image;\n'
         '    }\n')
    swap('    if (c && c->hash == hash) { c->checked = c->used = s_hw.frame; sands_tex_remember(stage, t, target, c->image); return c->image; }\n',
         '    if (c && c->gen == cur_gen && (!is_ui || c->ui) && c->hash == hash) { c->checked = c->used = s_hw.frame; s_ng_last_tex_ui = c->ui; sands_tex_remember(stage, t, target, c->image, c->ui); return c->image; }\n')
    swap('        px = resot_ui_texture_pixels(px, &w, &h, t->cube, &hd);\n'
         '        if (reuse_image && c->hd != hd) reuse_image = 0;\n'
         '        c->hd = hd;\n'
         '    }\n'
         '    if (c->image && !reuse_image) SDL_ReleaseGPUTexture(s_ng.device, c->image);\n'
         '    if (t->levels > 1 && tex_size_from_format(t->color)) {\n'
         '        uint32_t extent = w > h ? w : h;\n'
         '        while ((extent >>= 1) != 0) levels++;\n'
         '    }\n',
         '        px = resot_ui_texture_pixels(px, &w, &h, t->cube, &hd);\n'
         '        c->ui = (is_ui || hd) ? 1 : 0;\n'
         '        if (!c->ui && !t->cube) px = sands_downsample_fast(px, &w, &h, sands_gfx_tex_max());\n'
         '        if (reuse_image && c->hd != hd) reuse_image = 0;\n'
         '        c->hd = hd;\n'
         '    }\n'
         '    if (t->levels > 1 && tex_size_from_format(t->color) && (sands_gfx_mipmaps_enabled() || c->ui)) {\n'
         '        uint32_t extent = w > h ? w : h;\n'
         '        while ((extent >>= 1) != 0) levels++;\n'
         '    }\n'
         '    if (reuse_image && (c->up_w != w || c->up_h != h || c->up_levels != levels)) reuse_image = 0;\n'
         '    if (sands_room_release_now(c, reuse_image)) {\n'
         '        ng_join(); sands_uploads_now();\n'
         '        SDL_ReleaseGPUTexture(s_ng.device, c->image);\n'
         '    }\n')
    swap('    free(px); c->guest = *t; c->hash = hash; c->checked = c->used = s_hw.frame;\n',
         '    free(px); c->guest = *t; c->hash = hash; c->checked = c->used = s_hw.frame;\n'
         '    c->gen = cur_gen; c->up_w = w; c->up_h = h; c->up_levels = levels; s_ng_last_tex_ui = c->ui;\n')
    swap('    int linear = mag == 2 || (min >= 2 && min <= 6);\n'
         '    if (!s_ng.samplers[u][v][linear]) {\n'
         '        SDL_GPUSamplerCreateInfo ci = {0};\n'
         '        ci.min_filter = ci.mag_filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;\n'
         '        ci.mipmap_mode = linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;\n'
         '        ci.address_mode_u = addr[u]; ci.address_mode_v = addr[v]; ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;\n'
         '        ci.max_lod = 1000;\n'
         '        s_ng.samplers[u][v][linear] = SDL_CreateGPUSampler(s_ng.device, &ci);\n'
         '        if (!s_ng.samplers[u][v][linear]) ng_fail("create sampler");\n'
         '    }\n'
         '    return s_ng.samplers[u][v][linear];',
         '    int linear = mag == 2 || (min >= 2 && min <= 6);\n'
         '    /* Keep HD fonts/logos, 2D/projected UI/HUD sprites, and linear render targets crisp. */\n'
         '    int keep_native = s_ng_last_tex_ui || (!s_gpu.depth_test && !s_gpu.depth_mask) ||\n'
         '                      s_hw.batch_hud || s_hw.batch_projected_2d || !tex_size_from_format(t->color);\n'
         '    int mode = linear ? (keep_native ? 2 : sands_gfx_tex_filter()) : 0; /* 0=the title asked for nearest, 1=bilinear, 2=trilinear */\n'
         '    int lod_b = (mode && !keep_native) ? (sands_gfx_lod_bias_x10() + 20) / 5 : 4; /* 0..7: -2.0..+1.5 */\n'
         '    if (lod_b > 7) lod_b = 7;\n'
         '    /* Linear guest images and sampled render targets have exactly one level. */\n'
         '    if (mode == 2 && !tex_size_from_format(t->color)) mode = 1;\n'
         '    int idx = mode * 8 + lod_b;\n'
         '    if (!s_ng.samplers[u][v][idx]) {\n'
         '        SDL_GPUSamplerCreateInfo ci = {0};\n'
         '        ci.min_filter = ci.mag_filter = mode ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;\n'
         '        ci.mipmap_mode = (mode == 2) ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;\n'
         '        ci.mip_lod_bias = (float)(lod_b - 4) * 0.5f;\n'
         '        ci.address_mode_u = addr[u]; ci.address_mode_v = addr[v]; ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;\n'
         '        ci.max_lod = 1000;\n'
         '        s_ng.samplers[u][v][idx] = SDL_CreateGPUSampler(s_ng.device, &ci);\n'
         '        if (!s_ng.samplers[u][v][idx]) ng_fail("create sampler");\n'
         '    }\n'
         '    return s_ng.samplers[u][v][idx];')
    swap('        if (!pipeline) continue; /* RE-SoT: no program the driver accepts (counted above). */\n',
         '        if (!pipeline) continue; /* RE-SoT: no program the driver accepts (counted above). */\n'
         '        { int skip = batch_skip;\n'
         '          if (skip && !draw->sands_host && !draw->key.composite && !query) {\n'
         '              int is_add = draw->key.blend && draw->key.dst == 1;\n'
         '              int is_mul = draw->key.blend && (draw->key.dst == 0x300 || draw->key.src == 0x306 || (draw->key.src == 0 && draw->key.dst == 0x301));\n'
         '              int is_alpha = draw->key.blend && draw->key.src == 0x302 && draw->key.dst == 0x303;\n'
         '              int is_atest = draw->key.shader == 7 || (draw->key.shader == 0 && !draw->key.blend && draw->pc.atest[0] != 0);\n'
         '              int is_blend_noz = draw->key.blend && !draw->key.write;\n'
         '              if (((skip & 1) && is_add) || ((skip & 2) && is_mul) ||\n'
         '                  ((skip & 4) && is_alpha) || ((skip & 8) && is_atest) ||\n'
         '                  ((skip & 16) && is_blend_noz)) continue;\n'
         '          } }\n')
    # Zero-visual-loss Mali-G31 tile bandwidth + CPU constant fast-path:
    # - SANDS_TILE_OPT=0 disables tile-bandwidth optimizations for A/B.
    # - SANDS_FAST_CONST=0 disables single-stage constant fast-path for A/B.
    swap('#include "gfx_settings.h"\n',
         '#include "gfx_settings.h"\n'
         'static int sands_tile_opt_enabled(void) {\n'
         '    static int on = -1;\n'
         '    if (on < 0) {\n'
         '        const char *e = getenv("SANDS_TILE_OPT");\n'
         '        on = !(e && e[0] == \'0\' && e[1] == \'\\0\');\n'
         '        fprintf(stderr, "[SANDS] Mali tile-bandwidth opt: %s\\n", on ? "on" : "off");\n'
         '    }\n'
         '    return on;\n'
         '}\n'
         'static int sands_fast_const_enabled(void) {\n'
         '    static int on = -1;\n'
         '    if (on < 0) {\n'
         '        const char *e = getenv("SANDS_FAST_CONST");\n'
         '        on = !(e && e[0] == \'0\' && e[1] == \'\\0\');\n'
         '        fprintf(stderr, "[SANDS] fast simple constants: %s\\n", on ? "on" : "off");\n'
         '    }\n'
         '    return on;\n'
         '}\n'
         'static int sands_fast_texhash_enabled(void) {\n'
         '    static int on = -1;\n'
         '    if (on < 0) {\n'
         '        const char *e = getenv("SANDS_FAST_TEXHASH");\n'
         '        on = !(e && e[0] == \'0\' && e[1] == \'\\0\');\n'
         '        fprintf(stderr, "[SANDS] static DXT tex-hash throttle: %s\\n", on ? "on" : "off");\n'
         '    }\n'
         '    return on;\n'
         '}\n')
    swap('    uint32_t sands_stencil; /* Sands: stencil reference of a queued depth/stencil clear. */\n',
         '    uint32_t sands_stencil; /* Sands: stencil reference of a queued depth/stencil clear. */\n'
         '    uint8_t sands_full_overwrite, sands_full_zs, sands_post_chain;\n')
    swap('static void ng_constants(NgSurface *s, NgVsConst *vc, HwPsConst *pc, SDL_GPUTextureSamplerBinding tex[8])\n'
         '{\n'
         '    uint32_t i;\n'
         '    int main_view = s->w == 640 && s_gpu.clip_w == 640 && s_gpu.clip_h >= 448;\n'
         '    memset(vc, 0, sizeof *vc); memset(pc, 0, sizeof *pc);\n'
         '    vc->vp[0] = 2.0f/s->w; vc->vp[1] = 2.0f/s->h; vc->vp[2] = 1.0f/hw_zmax_bits();\n'
         '    vc->vp[3] = (float)hw_depthless_shadow(); /* RE-SoT: preserve depthless shadow casters on Vulkan/D3D12 too. */\n'
         '    vc->ws[0] = main_view && !s_hw.batch_full_width ? 1.0f/s_hw.widen : 1;\n'
         '    if (main_view && s_hw.batch_projected_screen) vc->ws[0] = s_hw.widen;\n'
         '    if (main_view && s_hw.batch_projected_2d) vc->ws[0] = 1; /* RE-SoT: hw_classify_screen */\n'
         '    vc->ws[1] = (float)s->w; vc->ws[2] = 1;\n'
         '    if (main_view && s_hw.batch_hud) { vc->ws[0] = 1; vc->ws[3] = hw_hud_shift(); }\n'
         '    for (i = 0; i < 8; i++) {\n'
         '        pc->cw[i][0] = s_gpu.rc.color_icw[i]; pc->cw[i][1] = s_gpu.rc.alpha_icw[i];\n'
         '        pc->cw[i][2] = s_gpu.rc.color_ocw[i]; pc->cw[i][3] = s_gpu.rc.alpha_ocw[i];\n'
         '        hw_color4(s_gpu.rc.factor0[i], pc->fac0[i]); hw_color4(s_gpu.rc.factor1[i], pc->fac1[i]);\n'
         '    }\n'
         '    pc->ctl[0] = s_gpu.rc.control; pc->ctl[1] = s_gpu.rc.stage_program;\n'
         '    pc->ctl[2] = s_gpu.rc.final0; pc->ctl[3] = s_gpu.rc.final1;\n'
         '    pc->atest[0] = s_gpu.alpha_test; pc->atest[1] = s_gpu.alpha_func;\n'
         '    pc->atest[2] = s_gpu.alpha_ref; pc->atest[3] = s_gpu.clip_plane_mode;\n'
         '    hw_color4(s_gpu.rc.final_c0, pc->finc0); hw_color4(s_gpu.rc.final_c1, pc->finc1);\n'
         '    hw_color4(s_gpu.fog_color, pc->fogc);\n'
         '    { float r = pc->fogc[2]; pc->fogc[2] = pc->fogc[0]; pc->fogc[0] = r; }\n'
         '    pc->misc[0] = (uint32_t)s_gpu.rc_seen;\n'
         '    pc->misc[3] = (uint32_t)s_hw.batch_debug;\n'
         '    for (i = 0; i < 4; i++) {\n'
         '        const Texture *t = &s_gpu.texs[i];\n'
         '        uint32_t mode = (s_gpu.rc.stage_program >> (5*i))&31;\n'
         '        hw_border_constants(pc, i, t); /* RE-SoT: same guest border as D3D11. */\n'
         '        SDL_GPUTexture *image = NULL;\n'
         '        if ((s_gpu.rc_seen ? mode >= 1 && mode <= 3 : i == 0) && t->valid) image = ng_texture(i, s);\n'
         '        pc->tscale[i][0] = pc->tscale[i][1] = 1;\n'
         '        if (t->valid && !tex_size_from_format(t->color)) {\n'
         '            pc->tscale[i][0] = 1.0f/t->width; pc->tscale[i][1] = 1.0f/t->height;\n'
         '        }\n'
         '        pc->tscale[i][2] = image ? 1.0f : 0;\n'
         '        pc->tscale[i][3] = image && t->cube ? 1.0f : 0;\n'
         '        /* RE-SoT: RGB565 target alpha is implicit one, not the BGRA clear\n'
         '         * alpha left by RGB-only casters. Clip only proven shadow receivers. */\n'
         '        if(t->valid && (t->color==0x05 || t->color==0x11)) pc->misc[2]|=1u<<i;\n'
         '        if(hw_shadow_receiver(t)) pc->misc[1]|=1u<<i;\n'
         '        tex[i].texture = image && !t->cube ? image : s_ng.white;\n'
         '        tex[i+4].texture = image && t->cube ? image : s_ng.white_cube;\n'
         '        tex[i].sampler = tex[i+4].sampler = ng_sampler(t);\n'
         '    }\n'
         '}',
         'static int ng_simple_combiner(void);\n'
         'static void ng_constants(NgSurface *s, NgVsConst *vc, HwPsConst *pc, SDL_GPUTextureSamplerBinding tex[8])\n'
         '{\n'
         '    uint32_t i;\n'
         '    int main_view = s->w == 640 && s_gpu.clip_w == 640 && s_gpu.clip_h >= 448;\n'
         '    int fast_simple = sands_fast_const_enabled() ? ng_simple_combiner() : 0;\n'
         '    /* Both callers (ng_draw, ng_draw_program) zero vc/pc beforehand. */\n'
         '    vc->vp[0] = 2.0f/s->w; vc->vp[1] = 2.0f/s->h; vc->vp[2] = 1.0f/hw_zmax_bits();\n'
         '    vc->vp[3] = (float)hw_depthless_shadow(); /* RE-SoT: preserve depthless shadow casters on Vulkan/D3D12 too. */\n'
         '    vc->ws[0] = main_view && !s_hw.batch_full_width ? 1.0f/s_hw.widen : 1;\n'
         '    if (main_view && s_hw.batch_projected_screen) vc->ws[0] = s_hw.widen;\n'
         '    if (main_view && s_hw.batch_projected_2d) vc->ws[0] = 1; /* RE-SoT: hw_classify_screen */\n'
         '    vc->ws[1] = (float)s->w; vc->ws[2] = 1;\n'
         '    if (main_view && s_hw.batch_hud) { vc->ws[0] = 1; vc->ws[3] = hw_hud_shift(); }\n'
         '    if (fast_simple) {\n'
         '        const Texture *t = &s_gpu.texs[0];\n'
         '        uint32_t mode = s_gpu.rc.stage_program & 31;\n'
         '        SDL_GPUTexture *image = NULL;\n'
         '        pc->cw[0][0] = s_gpu.rc.color_icw[0]; pc->cw[0][1] = s_gpu.rc.alpha_icw[0];\n'
         '        pc->cw[0][2] = s_gpu.rc.color_ocw[0];\n'
         '        if (pc->cw[0][0] == 0x08010000u || pc->cw[0][1] == 0x18110000u)\n'
         '            hw_color4(s_gpu.rc.factor0[0], pc->fac0[0]);\n'
         '        pc->ctl[1] = s_gpu.rc.stage_program; pc->ctl[2] = s_gpu.rc.final0;\n'
         '        if (fast_simple == 2) { pc->atest[1] = s_gpu.alpha_func; pc->atest[2] = s_gpu.alpha_ref; pc->atest[3] = sands_alpha_floor(s_gpu.alpha_func, s_gpu.alpha_ref); }\n'
         '        if (s_gpu.rc.final0 == 0x130C0300u) {\n'
         '            hw_color4(s_gpu.fog_color, pc->fogc);\n'
         '            { float r = pc->fogc[2]; pc->fogc[2] = pc->fogc[0]; pc->fogc[0] = r; }\n'
         '        }\n'
         '        if (mode >= 1 && mode <= 3 && t->valid) {\n'
         '            hw_border_constants(pc, 0, t);\n'
         '            image = ng_texture(0, s);\n'
         '        }\n'
         '        pc->tscale[0][0] = pc->tscale[0][1] = 1;\n'
         '        if (t->valid && !tex_size_from_format(t->color)) {\n'
         '            pc->tscale[0][0] = 1.0f/t->width; pc->tscale[0][1] = 1.0f/t->height;\n'
         '        }\n'
         '        pc->tscale[0][2] = image ? 1.0f : 0;\n'
         '        if (t->valid && (t->color==0x05 || t->color==0x11)) {\n'
         '            pc->misc[2] |= 1u;\n'
         '            if (hw_shadow_receiver(t)) pc->misc[1] |= 1u;\n'
         '        }\n'
         '        tex[0].texture = image ? image : s_ng.white;\n'
         '        tex[0].sampler = ng_sampler(t);\n'
         '        return;\n'
         '    }\n'
         '    for (i = 0; i < 8; i++) {\n'
         '        pc->cw[i][0] = s_gpu.rc.color_icw[i]; pc->cw[i][1] = s_gpu.rc.alpha_icw[i];\n'
         '        pc->cw[i][2] = s_gpu.rc.color_ocw[i]; pc->cw[i][3] = s_gpu.rc.alpha_ocw[i];\n'
         '        hw_color4(s_gpu.rc.factor0[i], pc->fac0[i]); hw_color4(s_gpu.rc.factor1[i], pc->fac1[i]);\n'
         '    }\n'
         '    pc->ctl[0] = s_gpu.rc.control; pc->ctl[1] = s_gpu.rc.stage_program;\n'
         '    pc->ctl[2] = s_gpu.rc.final0; pc->ctl[3] = s_gpu.rc.final1;\n'
         '    pc->atest[0] = s_gpu.alpha_test; pc->atest[1] = s_gpu.alpha_func;\n'
         '    pc->atest[2] = s_gpu.alpha_ref; pc->atest[3] = s_gpu.clip_plane_mode;\n'
         '    hw_color4(s_gpu.rc.final_c0, pc->finc0); hw_color4(s_gpu.rc.final_c1, pc->finc1);\n'
         '    hw_color4(s_gpu.fog_color, pc->fogc);\n'
         '    { float r = pc->fogc[2]; pc->fogc[2] = pc->fogc[0]; pc->fogc[0] = r; }\n'
         '    pc->misc[0] = (uint32_t)s_gpu.rc_seen;\n'
         '    pc->misc[3] = (uint32_t)s_hw.batch_debug;\n'
         '    for (i = 0; i < 4; i++) {\n'
         '        const Texture *t = &s_gpu.texs[i];\n'
         '        uint32_t mode = (s_gpu.rc.stage_program >> (5*i))&31;\n'
         '        hw_border_constants(pc, i, t); /* RE-SoT: same guest border as D3D11. */\n'
         '        SDL_GPUTexture *image = NULL;\n'
         '        if ((s_gpu.rc_seen ? mode >= 1 && mode <= 3 : i == 0) && t->valid) image = ng_texture(i, s);\n'
         '        pc->tscale[i][0] = pc->tscale[i][1] = 1;\n'
         '        if (t->valid && !tex_size_from_format(t->color)) {\n'
         '            pc->tscale[i][0] = 1.0f/t->width; pc->tscale[i][1] = 1.0f/t->height;\n'
         '        }\n'
         '        pc->tscale[i][2] = image ? 1.0f : 0;\n'
         '        pc->tscale[i][3] = image && t->cube ? 1.0f : 0;\n'
         '        /* RE-SoT: RGB565 target alpha is implicit one, not the BGRA clear\n'
         '         * alpha left by RGB-only casters. Clip only proven shadow receivers. */\n'
         '        if(t->valid && (t->color==0x05 || t->color==0x11)) pc->misc[2]|=1u<<i;\n'
         '        if(hw_shadow_receiver(t)) pc->misc[1]|=1u<<i;\n'
         '        tex[i].texture = image && !t->cube ? image : s_ng.white;\n'
         '        tex[i+4].texture = image && t->cube ? image : s_ng.white_cube;\n'
         '        tex[i].sampler = tex[i+4].sampler = ng_sampler(t);\n'
         '    }\n'
         '}')
    swap('            ct.texture = draw->color; ct.load_op = SDL_GPU_LOADOP_LOAD; ct.store_op = SDL_GPU_STOREOP_STORE;\n'
         '            ds.texture = draw->depth; ds.load_op = ds.stencil_load_op = SDL_GPU_LOADOP_LOAD;\n'
         '            ds.store_op = ds.stencil_store_op = SDL_GPU_STOREOP_STORE;\n'
         '            ng_take_clears_batch(B,&ct,&ds); /* RE-SoT: no separate pass for a waiting clear. */\n',
         '            ct.texture = draw->color; ct.load_op = SDL_GPU_LOADOP_LOAD; ct.store_op = SDL_GPU_STOREOP_STORE;\n'
         '            ds.texture = draw->depth; ds.load_op = ds.stencil_load_op = SDL_GPU_LOADOP_LOAD;\n'
         '            ds.store_op = ds.stencil_store_op = SDL_GPU_STOREOP_STORE;\n'
         '            ng_take_clears_batch(B,&ct,&ds); /* RE-SoT: no separate pass for a waiting clear. */\n'
         '            if (sands_tile_opt_enabled() && draw->sands_full_overwrite && ct.load_op == SDL_GPU_LOADOP_LOAD)\n'
         '                ct.load_op = SDL_GPU_LOADOP_DONT_CARE;\n'
         '            if (sands_tile_opt_enabled() && draw->sands_full_zs)\n'
         '                ds.load_op = ds.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;\n'
         '            if (plan[oi] & SANDS_DROP_COLOR) ct.store_op = SDL_GPU_STOREOP_DONT_CARE;\n'
         '            if (plan[oi] & SANDS_DROP_ZS) ds.store_op = ds.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;\n')
    swap('    if (hw_postprocess_candidate(n)) {\n',
         '    s_hw.batch_full_overwrite = 0; s_hw.batch_post_chain = 0;\n'
         '    if (hw_postprocess_candidate(n)) {\n')
    # ng_draw_state enables writes only with the depth test. An inherited
    # write mask alone must not allocate a depth image for a scratch target.
    # Match the preceding depth pass where detaching would split it.
    decl = 'static void ng_draw_state(NgSurface *s, SDL_GPUTexture *depth, NgDraw *out);'
    swap(decl, """static SDL_GPUTexture *sands_draw_depth(NgSurface *s)
{
    if (sands_tile_opt_enabled() && !s_gpu.depth_test) {
        if (s->w < 640 && !s->depth) return NULL;
        if (!s_gpu.depth_mask && (!s_ng.queued_count ||
            s_ng.queued[s_ng.queued_count - 1].color != s->color ||
            !s_ng.queued[s_ng.queued_count - 1].depth)) return NULL;
    }
    return ng_depth(s);
}
""" + decl)
    swap('    depth = ng_depth(s);\n'
         '    ng_constants(s,&draw.vc,&draw.pc,draw.textures);',
         '    depth = sands_draw_depth(s);\n'
         '    ng_constants(s,&draw.vc,&draw.pc,draw.textures);')
    swap('    depth = ng_depth(s);\n'
         '    /* ng_constants may flush (a texture changed), so the queue position is',
         '    depth = sands_draw_depth(s);\n'
         '    /* ng_constants may flush (a texture changed), so the queue position is')
    # Fast ng_pipeline lookup (1-entry last-PSO cache + word-wise hash instead of 80-byte byte FNV).
    swap('    NgPipeline *p;\n'
         '    uint32_t i, bucket = 2166136261u;\n'
         '    int state;\n'
         '    /* RE-SoT: retail scenes issue hundreds/thousands of draws and accumulate\n'
         '     * many pipelines. Hash the entire initialized key, retaining full-key\n'
         '     * comparison so collisions never substitute a different pipeline. */\n'
         '    for (i = 0; i < sizeof *key; i++) bucket = (bucket ^ ((const uint8_t *)key)[i])*16777619u;\n'
         '    bucket &= 255;\n'
         '    for (p = s_ng.pipeline_buckets[bucket]; p; p = p->bucket_next)\n'
         '        if (!memcmp(&p->key, key, sizeof *key)) break;',
         '    static NgPipeline *s_last_pso;\n'
         '    static NgPipeline *s_last_head;\n'
         '    NgPipeline *p = NULL;\n'
         '    uint32_t bucket = 0;\n'
         '    int state;\n'
         '    if (s_last_head != s_ng.pipelines) { s_last_pso = NULL; s_last_head = s_ng.pipelines; }\n'
         '    if (s_last_pso && !memcmp(&s_last_pso->key, key, sizeof *key)) {\n'
         '        p = s_last_pso;\n'
         '    } else {\n'
         '        uint64_t h = sands_digest(0x811C9DC5u, (const uint8_t *)key, sizeof *key);\n'
         '        bucket = (uint32_t)(h ^ (h >> 32)) & 255u;\n'
         '        for (p = s_ng.pipeline_buckets[bucket]; p; p = p->bucket_next)\n'
         '            if (!memcmp(&p->key, key, sizeof *key)) break;\n'
         '    }')
    swap('        return NULL;\n    }\n    return p->gpu;\n}',
         '        return NULL;\n    }\n    s_last_pso = p;\n    return p->gpu;\n}')
    # Both paths reset the post flags before classifying this exact draw.
    swap('    ng_draw_state(s,depth,&draw);',
         '    ng_draw_state(s,depth,&draw);\n'
         '    draw.sands_post_chain = (uint8_t)s_hw.batch_post_chain;')
    swap('    s_ng.spec_ps_draws+=draw.key.specialized_ps!=0;',
         '    draw.sands_full_overwrite = s_hw.batch_full_overwrite && draw.key.mask == 15 &&\n'
         '        s->w == s_gpu.clip_w && s->h == s_gpu.clip_h && draw.vc.ws[0] == 1 && draw.vc.ws[3] == 0 &&\n'
         '        sands_rect_covers(s_hw.batch_rect, s->w, s->h, ng_px(s->w, s->sc), ng_py(s->h, s->sc)) &&\n'
         '        sands_no_discard(draw.key.shader, draw.key.composite, draw.pc.atest[0], draw.pc.ctl[1]);\n'
         '    s_ng.spec_ps_draws+=draw.key.specialized_ps!=0;')
    swap('    ng_draw_state(s,depth,draw);\n'
         '    draw->key.vertex_stride = stride;',
         '    ng_draw_state(s,depth,draw);\n'
         '    draw->sands_full_overwrite = s_hw.batch_full_overwrite && draw->key.mask == 15 &&\n'
         '        s->w == s_gpu.clip_w && s->h == s_gpu.clip_h && draw->vc.ws[0] == 1 && draw->vc.ws[3] == 0 &&\n'
         '        sands_rect_covers(s_hw.batch_rect, s->w, s->h, ng_px(s->w, s->sc), ng_py(s->h, s->sc));\n'
         '    draw->sands_post_chain = (uint8_t)s_hw.batch_post_chain;\n'
         '    draw->key.vertex_stride = stride;')
    # Test the actual shader and stage modes, including the fallback combiner.
    swap('    draw->vc.fogp[0] = s_gpu.fog_param[0];',
         '    if (!sands_no_discard(draw->key.shader, draw->key.composite, draw->pc.atest[0], draw->pc.ctl[1])) draw->sands_full_overwrite = 0;\n'
         '    draw->vc.fogp[0] = s_gpu.fog_param[0];')
    return text


def add_cpu_fast_paths(text):
    # Wave A CPU fast paths for executor (resot-1002) and encoder (sands-encode):
    # A1: 1-entry cache in ng_surface()
    # A2: 1-entry cache in ng_depth()
    # A3: ng_constants() skip disabled combiner & texture stages (canonical pc/samplers)
    # A4: ng_encode_batch() skip D3D12 sampler-budget memcmp on Vulkan
    # A5: ng_draw_program() write directly into s_ng.queued[queued_count] (skip 1KB double-copy)
    def swap(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected cpu_fast_paths anchor ({text.count(old)}): {old!r}')
        text = text.replace(old, new)

    swap('static int sands_fast_texhash_enabled(void) {\n',
         'static int sands_postfx_dce_enabled(void) {\n'
         '    static int on = -1;\n'
         '    if (on < 0) {\n'
         '        const char *e = getenv("SANDS_POSTFX_DCE");\n'
         '        on = !(e && e[0] == \'0\' && e[1] == \'\\0\');\n'
         '        fprintf(stderr, "[SANDS] post-FX dead-pass elimination: %s\\n", on ? "on" : "off");\n'
         '    }\n'
         '    return on;\n'
         '}\n'
         'static int sands_fast_texhash_enabled(void) {\n')

    # A1: ng_surface() 1-entry fast cache
    swap('static NgSurface *ng_surface(void)\n'
         '{\n'
         '    uint32_t bpp = surface_bpp(), w, h, off, i;\n'
         '    NgSurface *out = NULL, *old = &s_ng.surfaces[0];\n'
         '    /* RE-SoT: retire old targets only after their queued draws are submitted.\n'
         '     * SDL retains in-flight resources; the independent composed frame remains\n'
         '     * available while the guest begins drawing at its new internal size. */\n'
         '    int percent = (int)InterlockedCompareExchange(&s_render_percent,0,0);\n',
         'static NgSurface *ng_surface(void)\n'
         '{\n'
         '    sands_snapshot_before_write();\n'
         '    static NgSurface *s_surf_last;\n'
         '    static uint32_t s_surf_off, s_surf_pitch, s_surf_fmt, s_surf_gen, s_surf_sc;\n'
         '    static int s_surf_pct;\n'
         '    uint32_t bpp, w, h, off, i;\n'
         '    NgSurface *out = NULL, *old = &s_ng.surfaces[0];\n'
         '    int percent = (int)InterlockedCompareExchange(&s_render_percent,0,0);\n'
         '    h = s_gpu.clip_y + s_gpu.clip_h;\n'
         '    if (s_surf_last && percent == s_applied_render_percent && percent == s_surf_pct &&\n'
         '        s_surf_gen == sands_surface_gen && s_gpu.color_offset == s_surf_off &&\n'
         '        s_gpu.pitch == s_surf_pitch && s_gpu.format == s_surf_fmt &&\n'
         '        h && h <= s_surf_last->h && s_surf_sc == hw_surface_scale(s_surf_last->w)) {\n'
         '        return s_surf_last;\n'
         '    }\n'
         '    bpp = surface_bpp();\n')
    swap('            if (s->h >= h && s->sc == hw_surface_scale(w)) return s;\n',
         '            if (s->h >= h && s->sc == hw_surface_scale(w)) {\n'
         '                s_surf_last = s; s_surf_off = s_gpu.color_offset; s_surf_pitch = s_gpu.pitch;\n'
         '                s_surf_fmt = s_gpu.format; s_surf_gen = sands_surface_gen;\n'
         '                s_surf_sc = s->sc; s_surf_pct = percent;\n'
         '                return s;\n'
         '            }\n')
    swap('        SDL_EndGPURenderPass(pass);\n'
         '    }\n'
         '    return out;\n'
         '}',
         '        SDL_EndGPURenderPass(pass);\n'
         '    }\n'
         '    s_surf_last = out; s_surf_off = s_gpu.color_offset; s_surf_pitch = s_gpu.pitch;\n'
         '    s_surf_fmt = s_gpu.format; s_surf_gen = sands_surface_gen;\n'
         '    s_surf_sc = out->sc; s_surf_pct = percent;\n'
         '    return out;\n'
         '}')

    # Initialize on the first attachment use. Sampling and snapshots already
    # settle pending clears. Leave the explicit non-folding debug path intact.
    swap('    {\n        SDL_GPUColorTargetInfo target = {0};\n'
         '        SDL_GPURenderPass *pass;\n        target.texture = out->color;',
         '    if (s_ng.fold_clears) {\n'
         '        out->clear_pending = 1; out->clear_color.a = 1;\n'
         '    } else {\n        SDL_GPUColorTargetInfo target = {0};\n'
         '        SDL_GPURenderPass *pass;\n        target.texture = out->color;')
    swap('        ds.texture = s->depth; ds.clear_depth = 1;',
         '        if (s_ng.fold_clears) {\n'
         '            depth->clear_mask = 3; depth->clear_depth = 1; depth->clear_stencil = 0;\n'
         '        } else {\n        ds.texture = s->depth; ds.clear_depth = 1;')
    swap('        if (!pass) ng_fail("initialize depth");\n        SDL_EndGPURenderPass(pass);',
         '        if (!pass) ng_fail("initialize depth");\n        SDL_EndGPURenderPass(pass);\n        }')
    swap('            if (!pass) ng_fail("draw render pass");',
         '            if (!pass) ng_fail("draw render pass");\n'
         '            if (draw->sands_post_chain) sands_spike_inc(&s_spike.post_pass);\n'
         '            else if (draw->depth) sands_spike_inc(&s_spike.depth_pass);\n'
         '            else sands_spike_inc(&s_spike.color_pass);')

    # A2: ng_depth() 1-entry fast cache
    swap('static SDL_GPUTexture *ng_depth(NgSurface *s)\n'
         '{\n'
         '    NgDepth *depth = NULL;\n'
         '    uint32_t i, w = ng_px(s->w,s->sc), h = ng_py(s->h,s->sc);\n'
         '    static uint32_t next;\n'
         '    if (!s_gpu.zeta_offset) return NULL;\n',
         'static SDL_GPUTexture *ng_depth(NgSurface *s)\n'
         '{\n'
         '    static NgDepth *s_depth_last;\n'
         '    static uint32_t s_depth_gen;\n'
         '    NgDepth *depth = NULL;\n'
         '    uint32_t i, w = ng_px(s->w,s->sc), h = ng_py(s->h,s->sc);\n'
         '    static uint32_t next;\n'
         '    if (!s_gpu.zeta_offset) return NULL;\n'
         '    if (s_depth_last && s_depth_gen == sands_surface_gen && s_depth_last->image &&\n'
         '        s_depth_last->offset == s_gpu.zeta_offset && s_depth_last->w == w && s_depth_last->h == h) {\n'
         '        s->depth = s_depth_last->image; return s_depth_last->image;\n'
         '    }\n')
    swap('        if (d->image && d->offset == s_gpu.zeta_offset && d->w == w && d->h == h) {\n'
         '            s->depth = d->image; return d->image;\n'
         '        }',
         '        if (d->image && d->offset == s_gpu.zeta_offset && d->w == w && d->h == h) {\n'
         '            s_depth_last = d; s_depth_gen = sands_surface_gen;\n'
         '            s->depth = d->image; return d->image;\n'
         '        }')
    swap('    if (depth->image) SDL_ReleaseGPUTexture(s_ng.device,depth->image);\n',
         '    if (depth->image) { SDL_ReleaseGPUTexture(s_ng.device,depth->image); sands_surface_gen++; }\n')
    swap('    depth->offset = s_gpu.zeta_offset; depth->w = w; depth->h = h;\n'
         '    return s->depth;\n'
         '}',
         '    depth->offset = s_gpu.zeta_offset; depth->w = w; depth->h = h;\n'
         '    s_depth_last = depth; s_depth_gen = sands_surface_gen;\n'
         '    return s->depth;\n'
         '}')

    # A3: ng_constants() skip disabled combiner stages & disabled texture stages
    swap('    for (i = 0; i < 8; i++) {\n'
         '        pc->cw[i][0] = s_gpu.rc.color_icw[i]; pc->cw[i][1] = s_gpu.rc.alpha_icw[i];\n'
         '        pc->cw[i][2] = s_gpu.rc.color_ocw[i]; pc->cw[i][3] = s_gpu.rc.alpha_ocw[i];\n'
         '        hw_color4(s_gpu.rc.factor0[i], pc->fac0[i]); hw_color4(s_gpu.rc.factor1[i], pc->fac1[i]);\n'
         '    }\n',
         '    {\n'
         '        uint32_t stages = s_gpu.rc_seen ? (s_gpu.rc.control & 0xFFu) : 0u;\n'
         '        if (stages > 8u) stages = 8u;\n'
         '        for (i = 0; i < stages; i++) {\n'
         '            pc->cw[i][0] = s_gpu.rc.color_icw[i]; pc->cw[i][1] = s_gpu.rc.alpha_icw[i];\n'
         '            pc->cw[i][2] = s_gpu.rc.color_ocw[i]; pc->cw[i][3] = s_gpu.rc.alpha_ocw[i];\n'
         '            hw_color4(s_gpu.rc.factor0[i], pc->fac0[i]); hw_color4(s_gpu.rc.factor1[i], pc->fac1[i]);\n'
         '        }\n'
         '    }\n')
    swap('    for (i = 0; i < 4; i++) {\n'
         '        const Texture *t = &s_gpu.texs[i];\n'
         '        uint32_t mode = (s_gpu.rc.stage_program >> (5*i))&31;\n'
         '        hw_border_constants(pc, i, t); /* RE-SoT: same guest border as D3D11. */\n'
         '        SDL_GPUTexture *image = NULL;\n'
         '        if ((s_gpu.rc_seen ? mode >= 1 && mode <= 3 : i == 0) && t->valid) image = ng_texture(i, s);\n'
         '        pc->tscale[i][0] = pc->tscale[i][1] = 1;\n'
         '        if (t->valid && !tex_size_from_format(t->color)) {\n'
         '            pc->tscale[i][0] = 1.0f/t->width; pc->tscale[i][1] = 1.0f/t->height;\n'
         '        }\n'
         '        pc->tscale[i][2] = image ? 1.0f : 0;\n'
         '        pc->tscale[i][3] = image && t->cube ? 1.0f : 0;\n'
         '        /* RE-SoT: RGB565 target alpha is implicit one, not the BGRA clear\n'
         '         * alpha left by RGB-only casters. Clip only proven shadow receivers. */\n'
         '        if(t->valid && (t->color==0x05 || t->color==0x11)) pc->misc[2]|=1u<<i;\n'
         '        if(hw_shadow_receiver(t)) pc->misc[1]|=1u<<i;\n'
         '        tex[i].texture = image && !t->cube ? image : s_ng.white;\n'
         '        tex[i+4].texture = image && t->cube ? image : s_ng.white_cube;\n'
         '        tex[i].sampler = tex[i+4].sampler = ng_sampler(t);\n'
         '    }',
         '    for (i = 0; i < 4; i++) {\n'
         '        const Texture *t = &s_gpu.texs[i];\n'
         '        uint32_t mode = (s_gpu.rc.stage_program >> (5*i))&31;\n'
         '        SDL_GPUTexture *image = NULL;\n'
         '        pc->tscale[i][0] = pc->tscale[i][1] = 1;\n'
         '        if ((s_gpu.rc_seen ? mode >= 1 && mode <= 3 : i == 0) && t->valid) {\n'
         '            image = ng_texture(i, s);\n'
         '            if (image) {\n'
         '                hw_border_constants(pc, i, t);\n'
         '                if (!tex_size_from_format(t->color)) {\n'
         '                    pc->tscale[i][0] = 1.0f/t->width; pc->tscale[i][1] = 1.0f/t->height;\n'
         '                }\n'
         '                pc->tscale[i][2] = 1.0f;\n'
         '                pc->tscale[i][3] = t->cube ? 1.0f : 0;\n'
         '                if (t->color == 0x05 || t->color == 0x11) pc->misc[2] |= 1u << i;\n'
         '                if (hw_shadow_receiver(t)) pc->misc[1] |= 1u << i;\n'
         '                tex[i].texture = !t->cube ? image : s_ng.white;\n'
         '                tex[i+4].texture = t->cube ? image : s_ng.white_cube;\n'
         '                tex[i].sampler = tex[i+4].sampler = ng_sampler(t);\n'
         '                continue;\n'
         '            }\n'
         '        }\n'
         '        tex[i].texture = s_ng.white;\n'
         '        tex[i+4].texture = s_ng.white_cube;\n'
         '        tex[i].sampler = tex[i+4].sampler = s_ng.linear;\n'
         '    }')

    # Analyze only the final order. Visibility, missing pipelines and debug
    # layer masks can prevent an apparently unconditional overwrite.
    swap('    sands_flush_order(B->queued, B->queued_count, B->vis_events, B->vis_event_count, order);\n'
         '    for (oi = 0; oi < B->queued_count; oi++) {',
         """    sands_flush_order(B->queued, B->queued_count, B->vis_events, B->vis_event_count, order);
    /* A draw that visibility counts is never left out (passes.inc). */
    uint8_t *counted = sands_flush_counted(B->vis_events, B->vis_event_count, B->queued_count, s_ng_visibility.enabled);
    if (counted)
        sands_pass_sunk += sands_flush_sink(brief, B->queued, B->queued_count, B->vis_events, B->vis_event_count, order, counted);
    const uint32_t queued_all = B->queued_count;    /* what sands_late_aside holds leaves order[] */
    sands_late_aside(B, brief, order, ready, reference_draw, counted);
    uint8_t plan[NG_DRAW_QUEUE] = {0};
    int batch_skip = sands_gfx_skip_layers();
    if (sands_tile_opt_enabled() && !batch_skip && s_ng.active != 12 && B->queued_count > 1) {
        for (i = 0; i < queued_all && ready[i]; ++i) {}
        if (i == queued_all) {
            sands_pass_lifetime(B->queued, B->queued_count, order, plan, sands_postfx_dce_enabled(), counted);
        }
    }
    for (oi = 0; oi < B->queued_count; oi++) {""")
    swap('        if (!pipeline) continue; /* RE-SoT: no program the driver accepts (counted above). */\n',
         '        if (plan[oi] & SANDS_SKIP_DRAW) continue;\n'
         '        if (!pipeline) continue; /* RE-SoT: no program the driver accepts (counted above). */\n')
    swap('        new_samplers = !pass || last_color != draw->color || last_depth != draw->depth ||\n'
         '            pipeline != bound_pipeline ||\n'
         '            memcmp(bound_textures->textures,draw->textures,sampler_count*sizeof draw->textures[0]);\n'
         '        if (new_samplers && ng_sampler_budget(sampler_count)) {\n'
         '            if (pass) NG_END_PASS();\n'
         '            pass = NULL; last_color = last_depth = NULL;\n'
         '            ng_submit_encoded();\n'
         '        }',
         '        if (s_ng.active == 12) {\n'
         '            new_samplers = !pass || last_color != draw->color || last_depth != draw->depth ||\n'
         '                pipeline != bound_pipeline ||\n'
         '                memcmp(bound_textures->textures,draw->textures,sampler_count*sizeof draw->textures[0]);\n'
         '            if (new_samplers && ng_sampler_budget(sampler_count)) {\n'
         '                if (pass) NG_END_PASS();\n'
         '                pass = NULL; last_color = last_depth = NULL;\n'
         '                ng_submit_encoded();\n'
         '            }\n'
         '        } else { (void)new_samplers; }')

    # A5: ng_draw_program() write directly into s_ng.queued[queued_count]
    swap('    memset(&local, 0, sizeof local);\n'
         '    draw = &local;\n'
         '    ng_constants(s,&draw->vc,&draw->pc,draw->textures);',
         '    NgDraw *sands_orig_q = s_ng.queued;\n'
         '    uint32_t sands_orig_c = s_ng.queued_count;\n'
         '    draw = &sands_orig_q[sands_orig_c];\n'
         '    memset(draw, 0, sizeof *draw);\n'
         '    ng_constants(s,&draw->vc,&draw->pc,draw->textures);\n'
         '    if (s_ng.queued != sands_orig_q || s_ng.queued_count != sands_orig_c) {\n'
         '        local = *draw; draw = &s_ng.queued[s_ng.queued_count]; *draw = local;\n'
         '        sands_orig_q = s_ng.queued; sands_orig_c = s_ng.queued_count;\n'
         '    }')
    swap('        draw->cslot = s_ng.ccount - 1; draw->pslot = s_ng.pcount - 1; draw->pcount = pcount;\n'
         '        draw->count=nv; draw->index_count=ni; /* RE-SoT: cache hits retain their absolute ranges. */\n'
         '        s_ng.queued[s_ng.queued_count++] = local;',
         '        draw->cslot = s_ng.ccount - 1; draw->pslot = s_ng.pcount - 1; draw->pcount = pcount;\n'
         '        draw->count=nv; draw->index_count=ni; /* RE-SoT: cache hits retain their absolute ranges. */\n'
         '        if (s_ng.queued != sands_orig_q || s_ng.queued_count != sands_orig_c) {\n'
         '            s_ng.queued[s_ng.queued_count] = *draw;\n'
         '        }\n'
         '        s_ng.queued_count++;')

    # Wave E: L1-tiled NEON bulk vertex unpacker (sands_vfetch_neon.h),
    # 2.1-3.4x faster than per-vertex fetch_planned() on Cortex-A35.
    # Reuses iout as temporary unique-index storage before NG_IDX writes it.
    swap('    if (++batch_id == 0) { memset(stamp, 0, sizeof stamp); batch_id = 1; }\n'
         '    for (i = 0; i < n; i++) {\n'
         '        uint16_t ix = s_gpu.idx[i];\n'
         '        float (*slot)[4];\n'
         '        if (stamp[ix] == batch_id) continue;\n'
         '        stamp[ix] = batch_id;\n'
         '        remap[ix] = (uint16_t)nv;\n'
         '        slot = (float (*)[4])(vout + (size_t)nv * stride);\n'
         '        for (a = 0; a < ninputs; a++)\n'
         '            fetch_planned(&plan[a], ix, slot[a]);\n'
         '        for (; a < slots; a++)\n'
         '            slot[a][0] = slot[a][1] = slot[a][2] = slot[a][3] = 0.0f;\n'
         '        nv++;\n'
         '    }\n'
         '#define NG_IDX(x, y, z) do { iout[ni] = remap[s_gpu.idx[x]]; \\\n'
         '        iout[ni + 1] = remap[s_gpu.idx[y]]; iout[ni + 2] = remap[s_gpu.idx[z]]; \\\n'
         '        ni += 3; } while (0)\n',
         '    if (s_gpu.inline_active) {\n'
         '        sands_vfetch_inline_bulk(vout, n, slots, ninputs, plan, sands_u8_unit);\n'
         '        nv = n;\n'
         '    } else {\n'
         '        uint32_t max_ix = 0;\n'
         '        if (++batch_id == 0) { memset(stamp, 0, sizeof stamp); batch_id = 1; }\n'
         '        for (i = 0; i < n; i++) {\n'
         '            uint16_t ix = s_gpu.idx[i];\n'
         '            if (stamp[ix] == batch_id) continue;\n'
         '            stamp[ix] = batch_id;\n'
         '            remap[ix] = (uint16_t)nv;\n'
         '            iout[nv++] = ix;\n'
         '            if (ix > max_ix) max_ix = ix;\n'
         '        }\n'
         '        sands_vfetch_indexed_bulk(vout, iout, nv, max_ix, slots, ninputs, plan, sands_u8_unit);\n'
         '    }\n'
         '#define NG_IDX(x, y, z) do { if (s_gpu.inline_active) { iout[ni] = (uint16_t)(x); \\\n'
         '        iout[ni + 1] = (uint16_t)(y); iout[ni + 2] = (uint16_t)(z); } else { \\\n'
         '        iout[ni] = remap[s_gpu.idx[x]]; iout[ni + 1] = remap[s_gpu.idx[y]]; \\\n'
         '        iout[ni + 2] = remap[s_gpu.idx[z]]; } ni += 3; } while (0)\n')
    # Wave E: track last pushed vc/pc by pointer within a batch and sync to
    # s_ng.last_vc/last_pc once at batch end, avoiding ~500 KB/frame of memcpy.
    # Always honor s_ng.vc_valid / s_ng.pc_valid so mid-batch submits or
    # sands_half_draw() uniform pushes immediately invalidate cur_vc/cur_pc!
    swap('    const NgDraw *bound_textures = NULL;\n',
         '    const NgDraw *bound_textures = NULL;\n'
         '    const HwVsConst *cur_vc = s_ng.vc_valid ? &s_ng.last_vc : NULL;\n'
         '    const HwPsConst *cur_pc = s_ng.pc_valid ? &s_ng.last_pc : NULL;\n')
    swap('        if (!s_ng.vc_valid || memcmp(&s_ng.last_vc,&draw->vc,64)) {\n'
         '            SDL_PushGPUVertexUniformData(s_ng.cmd,0,&draw->vc,64);\n'
         '            memcpy(&s_ng.last_vc,&draw->vc,64); s_ng.vc_valid = 1;\n'
         '        }\n'
         '        if (!s_ng.pc_valid || memcmp(&s_ng.last_pc,&draw->pc,sizeof draw->pc)) {\n'
         '            SDL_PushGPUFragmentUniformData(s_ng.cmd,0,&draw->pc,sizeof draw->pc);\n'
         '            s_ng.last_pc = draw->pc; s_ng.pc_valid = 1;\n'
         '        }\n',
         '        if (!s_ng.vc_valid || !cur_vc || memcmp(cur_vc,&draw->vc,64)) {\n'
         '            SDL_PushGPUVertexUniformData(s_ng.cmd,0,&draw->vc,64);\n'
         '            cur_vc = &draw->vc; s_ng.vc_valid = 1;\n'
         '        }\n'
         '        if (!s_ng.pc_valid || !cur_pc || memcmp(cur_pc,&draw->pc,sizeof draw->pc)) {\n'
         '            SDL_PushGPUFragmentUniformData(s_ng.cmd,0,&draw->pc,sizeof draw->pc);\n'
         '            cur_pc = &draw->pc; s_ng.pc_valid = 1;\n'
         '        }\n')
    swap('            sands_half_draw(pass);\n',
         '            sands_half_draw(pass);\n'
         '            cur_vc = NULL; cur_pc = NULL; s_ng.vc_valid = 0; s_ng.pc_valid = 0;\n')
    swap('    /* RE-SoT: pool slots are reused by the next run; force fresh pushes. */\n'
         '    s_ng.last_cslot = s_ng.last_pslot = -1;\n',
         '    if (s_ng.vc_valid && cur_vc && cur_vc != &s_ng.last_vc) memcpy(&s_ng.last_vc,cur_vc,64);\n'
         '    if (s_ng.pc_valid && cur_pc && cur_pc != &s_ng.last_pc) s_ng.last_pc = *cur_pc;\n'
         '    /* RE-SoT: pool slots are reused by the next run; force fresh pushes. */\n'
         '    s_ng.last_cslot = s_ng.last_pslot = -1;\n')
    return text


def add_transfer_size_classes(text):
    # Unify texture_transfer, vertex_transfer, and res_transfer into a single
    # shared power-of-two size-class table s_ng.texture_transfer[0..8] for
    # transfers <= 1 MiB (sum of all 9 buckets = 2.0 MiB total!) while keeping
    # native cycle=true and offset=0 (zero Mali acq sawtooth). Rare uploads
    # > 1 MiB use a one-shot transfer buffer released right after the copy pass
    # so 4-16 MiB staging buffers are never pinned permanently.
    # Pair with sdl3-trim-buffers.patch to reclaim idle cycled clones.
    # SANDS_TRANSFER_CLASSES=0 restores the original buffers for A/B.
    def change(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError(f'Unexpected xfer-class anchor ({text.count(old)} != {count}): {old!r}')
        text = text.replace(old, new)

    change(
        'static SDL_GPUTexture *ng_image(uint32_t w, uint32_t h, int cube, uint32_t levels,\n',
        'static int sands_xfer_classes_enabled(void) {\n'
        '    static int on = -1;\n'
        '    if (on < 0) {\n'
        '        const char *e = getenv("SANDS_TRANSFER_CLASSES");\n'
        '        on = !(e && e[0] == \'0\' && e[1] == \'\\0\');\n'
        '        fprintf(stderr, "[SANDS] transfer size classes: %s\\n", on ? "on" : "off");\n'
        '    }\n'
        '    return on;\n'
        '}\n'
        'static SDL_GPUTransferBuffer *sands_xfer_acquire(uint32_t bytes, const char *what, int *is_temp) {\n'
        '    unsigned bucket = 0;\n'
        '    SDL_GPUTransferBufferCreateInfo ci = {SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 4096u, 0};\n'
        '    *is_temp = 0;\n'
        '    if (bytes > (1u << 20)) {\n'
        '        ci.size = bytes;\n'
        '        SDL_GPUTransferBuffer *tmp = SDL_CreateGPUTransferBuffer(s_ng.device, &ci);\n'
        '        if (!tmp) ng_fail(what);\n'
        '        *is_temp = 1;\n'
        '        return tmp;\n'
        '    }\n'
        '    while (ci.size < bytes && bucket < 19) { ++bucket; ci.size *= 2u; }\n'
        '    if (ci.size < bytes) ng_fail(what);\n'
        '    if (!s_ng.texture_transfer[bucket]) {\n'
        '        s_ng.texture_transfer[bucket] = SDL_CreateGPUTransferBuffer(s_ng.device, &ci);\n'
        '        if (!s_ng.texture_transfer[bucket]) ng_fail(what);\n'
        '    }\n'
        '    return s_ng.texture_transfer[bucket];\n'
        '}\n'
        'static SDL_GPUTexture *ng_image(uint32_t w, uint32_t h, int cube, uint32_t levels,\n',
    )
    # Texture uploads (ng_upload_now): also use one-shot temp for > 1 MiB.
    change(
        '    transfer = s_ng.texture_transfer[bucket];\n'
        '    if (!transfer) {\n'
        '        transfer = SDL_CreateGPUTransferBuffer(s_ng.device, &alloc);\n'
        '        if (!transfer) ng_fail("texture transfer buffer");\n'
        '        s_ng.texture_transfer[bucket] = transfer;\n'
        '    }\n'
        '    mapped = SDL_MapGPUTransferBuffer(s_ng.device, transfer, true);\n'
        '    if (!mapped) ng_fail("map texture transfer");\n'
        '    memcpy(mapped, pixels, ci.size);\n'
        '    SDL_UnmapGPUTransferBuffer(s_ng.device, transfer);\n'
        '    copy = SDL_BeginGPUCopyPass(ng_cmd());\n'
        '    for (layer = 0; layer < layers; layer++) {\n'
        '        SDL_GPUTextureTransferInfo src = {transfer, w*h*4*layer, w, h};\n'
        '        SDL_GPUTextureRegion dst = {0};\n'
        '        dst.texture = image; dst.layer = layer; dst.w = w; dst.h = h; dst.d = 1;\n'
        '        /* Do not cycle between faces: all faces belong to the same image. */\n'
        '        SDL_UploadToGPUTexture(copy, &src, &dst, cycle && layers == 1);\n'
        '    }\n'
        '    SDL_EndGPUCopyPass(copy);\n',
        '    {\n'
        '        int is_temp = 0;\n'
        '        if (sands_xfer_classes_enabled()) {\n'
        '            transfer = sands_xfer_acquire(ci.size, "texture transfer buffer", &is_temp);\n'
        '        } else {\n'
        '            transfer = s_ng.texture_transfer[bucket];\n'
        '            if (!transfer) {\n'
        '                transfer = SDL_CreateGPUTransferBuffer(s_ng.device, &alloc);\n'
        '                if (!transfer) ng_fail("texture transfer buffer");\n'
        '                s_ng.texture_transfer[bucket] = transfer;\n'
        '            }\n'
        '        }\n'
        '        mapped = SDL_MapGPUTransferBuffer(s_ng.device, transfer, true);\n'
        '        if (!mapped) ng_fail("map texture transfer");\n'
        '        memcpy(mapped, pixels, ci.size);\n'
        '        SDL_UnmapGPUTransferBuffer(s_ng.device, transfer);\n'
        '        copy = SDL_BeginGPUCopyPass(ng_cmd());\n'
        '        for (layer = 0; layer < layers; layer++) {\n'
        '            SDL_GPUTextureTransferInfo src = {transfer, w*h*bpp*layer, w, h};\n'
        '            SDL_GPUTextureRegion dst = {0};\n'
        '            dst.texture = image; dst.layer = layer; dst.w = w; dst.h = h; dst.d = 1;\n'
        '            /* Do not cycle between faces: all faces belong to the same image. */\n'
        '            SDL_UploadToGPUTexture(copy, &src, &dst, cycle && layers == 1);\n'
        '        }\n'
        '        SDL_EndGPUCopyPass(copy);\n'
        '        if (is_temp) SDL_ReleaseGPUTransferBuffer(s_ng.device, transfer);\n'
        '    }\n',
    )
    # Non-batch ng_resident_flush
    change(
        '    if(s_ng.res_upload_bytes>s_ng.res_transfer_size) {\n'
        '        SDL_GPUTransferBufferCreateInfo ti={SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,s_ng.res_transfer_size,0};\n'
        '        SDL_GPUTransferBuffer *transfer;\n'
        '        while(ti.size<s_ng.res_upload_bytes) ti.size*=2;\n'
        '        transfer=SDL_CreateGPUTransferBuffer(s_ng.device,&ti);\n'
        '        if(!transfer) ng_fail("grow resident staging");\n'
        '        SDL_ReleaseGPUTransferBuffer(s_ng.device,s_ng.res_transfer);\n'
        '        s_ng.res_transfer=transfer; s_ng.res_transfer_size=ti.size;\n'
        '    }\n'
        '    mapped=(uint8_t *)SDL_MapGPUTransferBuffer(s_ng.device,s_ng.res_transfer,true);\n'
        '    if(!mapped) ng_fail("resident transfer mapping");\n'
        '    memcpy(mapped,s_ng.res_upload,s_ng.res_upload_bytes);\n'
        '    SDL_UnmapGPUTransferBuffer(s_ng.device,s_ng.res_transfer);\n'
        '    copy=SDL_BeginGPUCopyPass(ng_cmd());\n'
        '    for(uint32_t i=0;i<s_ng.res_upload_count;i++) {\n'
        '        const NgResidentUpload *u=&s_ng.res_uploads[i];\n'
        '        SDL_GPUTransferBufferLocation src={s_ng.res_transfer,u->staged};\n'
        '        SDL_GPUBufferRegion dst={s_ng.res_vertices,u->vertex_offset,u->vertex_bytes};\n'
        '        /* Only offset 0 can be read by a frame in flight (see ng_resident_reserve). */\n'
        '        SDL_UploadToGPUBuffer(copy,&src,&dst,u->vertex_offset==0);\n'
        '        src.offset=u->staged+u->vertex_bytes;\n'
        '        dst.buffer=s_ng.res_indices; dst.offset=u->index_offset; dst.size=u->index_bytes;\n'
        '        SDL_UploadToGPUBuffer(copy,&src,&dst,u->index_offset==0);\n'
        '    }\n'
        '    SDL_EndGPUCopyPass(copy);\n',
        '    {\n'
        '        SDL_GPUTransferBuffer *transfer;\n'
        '        int is_temp=0;\n'
        '        if(sands_xfer_classes_enabled()) {\n'
        '            transfer=sands_xfer_acquire(s_ng.res_upload_bytes,"resident transfer bucket",&is_temp);\n'
        '        } else {\n'
        '            if(s_ng.res_upload_bytes>s_ng.res_transfer_size) {\n'
        '                SDL_GPUTransferBufferCreateInfo ti={SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,s_ng.res_transfer_size,0};\n'
        '                while(ti.size<s_ng.res_upload_bytes) ti.size*=2;\n'
        '                transfer=SDL_CreateGPUTransferBuffer(s_ng.device,&ti);\n'
        '                if(!transfer) ng_fail("grow resident staging");\n'
        '                SDL_ReleaseGPUTransferBuffer(s_ng.device,s_ng.res_transfer);\n'
        '                s_ng.res_transfer=transfer; s_ng.res_transfer_size=ti.size;\n'
        '            }\n'
        '            transfer=s_ng.res_transfer;\n'
        '        }\n'
        '        mapped=(uint8_t *)SDL_MapGPUTransferBuffer(s_ng.device,transfer,true);\n'
        '        if(!mapped) ng_fail("resident transfer mapping");\n'
        '        memcpy(mapped,s_ng.res_upload,s_ng.res_upload_bytes);\n'
        '        SDL_UnmapGPUTransferBuffer(s_ng.device,transfer);\n'
        '        copy=SDL_BeginGPUCopyPass(ng_cmd());\n'
        '        for(uint32_t i=0;i<s_ng.res_upload_count;i++) {\n'
        '            const NgResidentUpload *u=&s_ng.res_uploads[i];\n'
        '            SDL_GPUTransferBufferLocation src={transfer,u->staged};\n'
        '            SDL_GPUBufferRegion dst={s_ng.res_vertices,u->vertex_offset,u->vertex_bytes};\n'
        '            /* Only offset 0 can be read by a frame in flight (see ng_resident_reserve). */\n'
        '            SDL_UploadToGPUBuffer(copy,&src,&dst,u->vertex_offset==0);\n'
        '            src.offset=u->staged+u->vertex_bytes;\n'
        '            dst.buffer=s_ng.res_indices; dst.offset=u->index_offset; dst.size=u->index_bytes;\n'
        '            SDL_UploadToGPUBuffer(copy,&src,&dst,u->index_offset==0);\n'
        '        }\n'
        '        SDL_EndGPUCopyPass(copy);\n'
        '        if(is_temp) SDL_ReleaseGPUTransferBuffer(s_ng.device,transfer);\n'
        '    }\n',
    )
    # Batch vertex/index upload (ng_encode_batch)
    change(
        '    if (staged > s_ng.vertex_transfer_size) {\n'
        '        SDL_GPUTransferBufferCreateInfo ti = {SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, s_ng.vertex_transfer_size, 0};\n'
        '        SDL_GPUTransferBuffer *transfer;\n'
        '        while (ti.size < staged) ti.size *= 2;\n'
        '        transfer = SDL_CreateGPUTransferBuffer(s_ng.device,&ti);\n'
        '        if (!transfer) ng_fail("grow vertex staging");\n'
        '        SDL_ReleaseGPUTransferBuffer(s_ng.device,s_ng.vertex_transfer);\n'
        '        s_ng.vertex_transfer = transfer; s_ng.vertex_transfer_size = ti.size;\n'
        '    }\n'
        '    /* RE-SoT: every supported vertex pitch divides HwVertex\'s 128 bytes. */\n'
        '    B->vertex_offset = (B->vertex_offset + sizeof(HwVertex)-1) & ~(uint32_t)(sizeof(HwVertex)-1);\n'
        '    /* RE-SoT: admission reserves space before queuing any draw, including\n'
        '     * cached draws referring to older ranges. Never cycle underneath them. */\n'
        '    if (B->vertex_offset + B->queued_bytes > HW_VB_BYTES ||\n'
        '        B->index_offset + B->queued_index_bytes > HW_IB_BYTES) ng_fail("unreserved geometry ring wrap");\n'
        '    if (staged) { /* RE-SoT: an all-cache-hit run needs no map/copy pass. */\n'
        '    mapped = SDL_MapGPUTransferBuffer(s_ng.device,s_ng.vertex_transfer,true);\n'
        '    if (!mapped) ng_fail("vertex transfer mapping");\n'
        '    memcpy(mapped,B->queued_vertices,B->queued_bytes);\n'
        '    if (B->queued_index_bytes)\n'
        '        memcpy((uint8_t *)mapped+B->queued_bytes,B->queued_indices,B->queued_index_bytes);\n'
        '    SDL_UnmapGPUTransferBuffer(s_ng.device,s_ng.vertex_transfer);\n'
        '    copy = SDL_BeginGPUCopyPass(ng_cmd());\n'
        '    src.transfer_buffer = s_ng.vertex_transfer; dst.buffer = s_ng.vertices; dst.size = B->queued_bytes;\n'
        '    dst.offset = B->vertex_offset;\n'
        '    /* RE-SoT: only the first run after wrapping needs fresh backing storage. */\n'
        '    if (B->queued_bytes) SDL_UploadToGPUBuffer(copy,&src,&dst,B->vertex_offset == 0);\n'
        '    if (B->queued_index_bytes) {\n'
        '        src.offset = B->queued_bytes;\n'
        '        dst.buffer = s_ng.indices; dst.size = B->queued_index_bytes; dst.offset = B->index_offset;\n'
        '        SDL_UploadToGPUBuffer(copy,&src,&dst,B->index_offset == 0);\n'
        '    }\n'
        '    SDL_EndGPUCopyPass(copy);\n'
        '    }\n',
        '    if (!sands_xfer_classes_enabled() && staged > s_ng.vertex_transfer_size) {\n'
        '        SDL_GPUTransferBufferCreateInfo ti = {SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, s_ng.vertex_transfer_size, 0};\n'
        '        SDL_GPUTransferBuffer *transfer;\n'
        '        while (ti.size < staged) ti.size *= 2;\n'
        '        transfer = SDL_CreateGPUTransferBuffer(s_ng.device,&ti);\n'
        '        if (!transfer) ng_fail("grow vertex staging");\n'
        '        SDL_ReleaseGPUTransferBuffer(s_ng.device,s_ng.vertex_transfer);\n'
        '        s_ng.vertex_transfer = transfer; s_ng.vertex_transfer_size = ti.size;\n'
        '    }\n'
        '    /* RE-SoT: every supported vertex pitch divides HwVertex\'s 128 bytes. */\n'
        '    B->vertex_offset = (B->vertex_offset + sizeof(HwVertex)-1) & ~(uint32_t)(sizeof(HwVertex)-1);\n'
        '    /* RE-SoT: admission reserves space before queuing any draw, including\n'
        '     * cached draws referring to older ranges. Never cycle underneath them. */\n'
        '    if (B->vertex_offset + B->queued_bytes > HW_VB_BYTES ||\n'
        '        B->index_offset + B->queued_index_bytes > HW_IB_BYTES) ng_fail("unreserved geometry ring wrap");\n'
        '    if (staged && !sands_ring_write(B)) { /* RE-SoT: an all-cache-hit run needs no map/copy pass. */\n'
        '    int is_temp = 0;\n'
        '    SDL_GPUTransferBuffer *transfer = sands_xfer_classes_enabled()\n'
        '        ? sands_xfer_acquire(staged, "vertex transfer bucket", &is_temp)\n'
        '        : s_ng.vertex_transfer;\n'
        '    mapped = SDL_MapGPUTransferBuffer(s_ng.device,transfer,true);\n'
        '    if (!mapped) ng_fail("vertex transfer mapping");\n'
        '    memcpy(mapped,B->queued_vertices,B->queued_bytes);\n'
        '    if (B->queued_index_bytes)\n'
        '        memcpy((uint8_t *)mapped+B->queued_bytes,B->queued_indices,B->queued_index_bytes);\n'
        '    SDL_UnmapGPUTransferBuffer(s_ng.device,transfer);\n'
        '    copy = SDL_BeginGPUCopyPass(ng_cmd());\n'
        '    src.transfer_buffer = transfer; src.offset = 0; dst.buffer = s_ng.vertices; dst.size = B->queued_bytes;\n'
        '    dst.offset = B->vertex_offset;\n'
        '    /* RE-SoT: only the first run after wrapping needs fresh backing storage. */\n'
        '    if (B->queued_bytes) SDL_UploadToGPUBuffer(copy,&src,&dst,B->vertex_offset == 0);\n'
        '    if (B->queued_index_bytes) {\n'
        '        src.offset = B->queued_bytes;\n'
        '        dst.buffer = s_ng.indices; dst.size = B->queued_index_bytes; dst.offset = B->index_offset;\n'
        '        SDL_UploadToGPUBuffer(copy,&src,&dst,B->index_offset == 0);\n'
        '    }\n'
        '    SDL_EndGPUCopyPass(copy);\n'
        '    if (is_temp) SDL_ReleaseGPUTransferBuffer(s_ng.device, transfer);\n'
        '    }\n',
    )
    change('    if (B->queued_bytes) SDL_UploadToGPUBuffer(copy,&src,&dst,B->vertex_offset == 0);',
           '''    if (B->queued_bytes) {
        uint64_t start = B->vertex_offset ? 0 : sands_mono_ns();
        SDL_UploadToGPUBuffer(copy,&src,&dst,B->vertex_offset == 0);
        if (start) {
            sands_spike_inc(&s_spike.vb_cycles);
            sands_spike_add_ns(&s_spike.vb_cycle_ns, sands_mono_ns()-start);
        }
    }''')
    return text


def add_stutter_opts(text):
    # Spike diagnostics (spike_diag.h), compile-stage timing, compiler thread
    # tuning (SANDS_PSO_THREADS / SANDS_PSO_LIVE_THREADS / SANDS_PSO_NICE),
    # SANDS_COMPACT_WAIT=wait|simple|all, SANDS_CACHE_SAVE_MS, and
    # SANDS_ASYNC_VIS support for ng_visibility_poll / ng_visibility_kick.
    kernel = Path('port/third_party/xboxrecomp/src/kernel')
    emit(kernel / 'spike_diag.h', Path(__file__).with_name('spike_diag.h').read_bytes())

    def change(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError(f'Unexpected stutter anchor ({text.count(old)} != {count}): {old!r}')
        text = text.replace(old, new)

    change('#include "nv2a_native_compat.h"',
           '#include "nv2a_native_compat.h"\n#include "spike_diag.h"\n'
           '#if defined(__linux__)\n#include <sys/resource.h>\n#endif')

    # Queue timestamp for resot-pso workers so we can distinguish queue wait
    # from glslang/SPIRV-Tools and vkCreateGraphicsPipelines.
    change('    struct NgPipeline *job_next;\n',
           '    struct NgPipeline *job_next;\n    uint64_t enqueued_ns;\n')

    # Helper policy for cold translated_vs / specialized_ps draws (placed after
    # NgPipelineKey and NG_COMPILERS are defined).
    change('static int ng_compiler_ready(int reference_only)',
           'static int sands_compact_wait_mode(void) {\n'
           '    static int mode = -1; /* 0=wait, 1=simple fallback, 2=matching fallback (default) */\n'
           '    if (mode < 0) {\n'
           '        const char *e = getenv("SANDS_COMPACT_WAIT");\n'
           '        if (e && !strcmp(e, "wait")) mode = 0;\n'
           '        else if (e && !strcmp(e, "simple")) mode = 1;\n'
           '        else mode = 2;\n'
           '        fprintf(stderr, "[SANDS] cold compact policy: %s\\n",\n'
           '                mode == 2 ? "matching fallback" : mode == 1 ? "fallback simple (vs_uber+ps_simple)" : "wait");\n'
           '    }\n'
           '    return mode;\n'
           '}\n'
           'static int sands_fallback_allowed(const NgPipelineKey *k) {\n'
           '    return sands_can_interpret(sands_compact_wait_mode(), k);\n'
           '}\n'
           'static int sands_adaptive_pso;\n'
           'static int sands_pso_threads(int live) {\n'
           '    static int init_n = -1, live_n = -1;\n'
           '    if (init_n < 0) {\n'
           '        const char *e = getenv("SANDS_PSO_THREADS");\n'
           '        init_n = (e && *e) ? atoi(e) : NG_COMPILERS;\n'
           '        if (init_n < 1) init_n = 1; if (init_n > NG_COMPILERS) init_n = NG_COMPILERS;\n'
           '        e = getenv("SANDS_PSO_LIVE_THREADS");\n'
           '        sands_adaptive_pso = !(e && *e);\n'
           '        live_n = (e && *e) ? atoi(e) : 1;\n'
           '        if (live_n < 1) live_n = 1; if (live_n > init_n) live_n = init_n;\n'
           '        fprintf(stderr, "[SANDS] pso workers: %d init, %d live%s\\n", init_n, live_n, sands_adaptive_pso ? " (2 on backlog)" : "");\n'
           '    }\n'
           '    return live ? live_n : init_n;\n'
           '}\n'
           'static int ng_compiler_ready(int reference_only)')

    # Visibility safety when SANDS_ASYNC_VIS=1: encoder thread owns
    # s_ng_visibility exclusively whenever s_enc.busy > 0.
    change('static void ng_visibility_poll(void)\n{\n',
           'static void ng_visibility_poll(void)\n{\n'
           '    if (!sands_encoder_is_self() && sands_encoder_busy()) return;\n')
    change('    if (!s_ng_visibility.pending && !s_ng.vis_event_count) return; /* RE-SoT: reports still queued count. */\n'
           '    now = SDL_GetPerformanceCounter();\n'
           '    if (!force && now-s_ng.last_query_submit < SDL_GetPerformanceFrequency()/125) return;\n'
           '    ng_flush_draws();\n'
           '    ng_submit_encoded();\n'
           '    s_ng.last_query_submit = now;',
           '    if (sands_async_vis()) {\n'
           '        if (!s_ng_visibility.pending && !s_ng.vis_event_count) return;\n'
           '        now = SDL_GetPerformanceCounter();\n'
           '        /* On handheld (12-60 fps), let frame-end submit carry visibility queries;\n'
           '         * only kick asynchronously if >50 ms (forced) or >100 ms elapsed without submit. */\n'
           '        if (now-s_ng.last_query_submit < SDL_GetPerformanceFrequency()/(force ? 20 : 10)) return;\n'
           '        sands_vis_kick_async();\n'
           '        s_ng.last_query_submit = now;\n'
           '        return;\n'
           '    }\n'
           '    if (!s_ng_visibility.pending && !s_ng.vis_event_count) return; /* RE-SoT: reports still queued count. */\n'
           '    now = SDL_GetPerformanceCounter();\n'
           '    if (!force && now-s_ng.last_query_submit < SDL_GetPerformanceFrequency()/10) return;\n'
           '    ng_flush_draws();\n'
           '    ng_submit_encoded();\n'
           '    s_ng.last_query_submit = now;')

    # Separate timers for vertex/fragment compile and driver compile in ng_pipeline_build.
    change('static SDL_GPUGraphicsPipeline *ng_pipeline_build(const NgPipelineKey *key, int background)\n{',
           'static SDL_GPUGraphicsPipeline *ng_pipeline_build(const NgPipelineKey *key, int background, uint64_t enqueued_ns)\n{\n'
           '    uint64_t sd_vs_ns = 0, sd_ps_ns = 0, sd_q_ns = enqueued_ns ? (sands_mono_ns() - enqueued_ns) : 0;')
    change('        SDL_GPUShader *translated=ng_vertex_compile(key->translated_vs);\n'
           '        if(translated) ci.vertex_shader=translated;',
           '        uint64_t _tv0 = sands_mono_ns();\n'
           '        SDL_GPUShader *translated=ng_vertex_compile(key->translated_vs);\n'
           '        sd_vs_ns = sands_mono_ns() - _tv0;\n'
           '        if(translated) ci.vertex_shader=translated;')
    change('        SDL_GPUShader *translated=ng_fragment_compile(key->specialized_ps);\n'
           '        if(translated) ci.fragment_shader=translated;',
           '        uint64_t _tp0 = sands_mono_ns();\n'
           '        SDL_GPUShader *translated=ng_fragment_compile(key->specialized_ps);\n'
           '        sd_ps_ns = sands_mono_ns() - _tp0;\n'
           '        if(translated) ci.fragment_shader=translated;')
    change('        ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart;\n'
           '        if (log_begin || ms >= 50.0)\n'
           '            fprintf(stderr, "[HW native] pipeline %d (shader %u) created in %.1f ms%s\\n",\n'
           '                    n, key->shader, ms, background ? " (background)" : "");',
           '        ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart;\n'
           '        double _vs_ms = sd_vs_ns / 1e6, _ps_ms = sd_ps_ns / 1e6, _q_ms = sd_q_ns / 1e6;\n'
           '        sands_spike_inc(&s_spike.pso_built);\n'
           '        sands_spike_add_ns(&s_spike.pso_drv_ns, (uint64_t)(ms * 1e6));\n'
           '        sands_spike_add_ns(&s_spike.pso_vs_ns, sd_vs_ns);\n'
           '        sands_spike_add_ns(&s_spike.pso_ps_ns, sd_ps_ns);\n'
           '        sands_spike_queue(sd_q_ns);\n'
           '        if (log_begin || ms >= 50.0 || _vs_ms >= 20.0 || _ps_ms >= 20.0 || _q_ms >= 50.0)\n'
           '            fprintf(stderr, "[HW native] pipeline %d (shader %u) created in %.1f ms (q=%.1f vs=%.1f ps=%.1f)%s\\n",\n'
           '                    n, key->shader, ms, _q_ms, _vs_ms, _ps_ms, background ? " (background)" : "");')

    # Worker priority, dedicated reference lane, live-thread cap, and cache save timing.
    change('    int reference_only = reserved != NULL;',
           '    int worker_id = (int)(intptr_t)reserved;\n'
           '    int total_workers = s_ngc.async ? sands_pso_threads(0) : 1;\n'
           '    int reserve = total_workers >= 2 && (sands_compact_wait_mode() != 0 || !s_ng_compact_pipelines);\n'
           '    int reference_only = reserve && worker_id == 0;\n'
           '    int live_cap = sands_pso_threads(1);')
    change('    resot_android_thread_cores(0); /* RE-SoT: compiles may use any core, not the executor\'s. */',
           '    resot_android_thread_cores(0); /* RE-SoT: compiles may use any core, not the executor\'s. */\n'
           '    { const char *ne = getenv("SANDS_PSO_NICE"); int nv = (ne && *ne) ? atoi(ne) : 10;\n'
           '      if (nv > 0) setpriority(PRIO_PROCESS, 0, nv); }')
    change('        while (!s_ngc.quit && !ng_compiler_ready(reference_only) && (reference_only || !s_ngc.save))\n'
           '            SDL_WaitCondition(s_ngc.cond, s_ngc.lock);\n'
           '        if (s_ngc.quit) break;\n'
           '        if (ng_compiler_ready(reference_only)) {',
           '        int job_ok, save_ok;\n'
           '        Uint64 rest = 0, began = 0;\n'
           '        NgPipeline *map_job = NULL;\n'
           '        for (;;) {\n'
           '#ifdef SANDS_NOWAIT_H\n'
           '            if (sands_warm.waiting && !s_ngc.quit) {\n'
           '                /* Even the reserved worker can take the blocking job. */\n'
           '                if (s_ngc.head == sands_warm.waiting) { job_ok = 1; break; }\n'
           '                SDL_WaitCondition(s_ngc.cond, s_ngc.lock);\n'
           '                continue;\n'
           '            }\n'
           '#endif\n'
           '            int head_is_ref = s_ngc.head && !s_ngc.head->key.translated_vs && !s_ngc.head->key.specialized_ps;\n'
           '            int backlog = s_ngc.head && s_ngc.head->job_next && s_ngc.head->job_next->job_next;\n'
           '            int slow_worker = sands_live_worker(worker_id, reserve, live_cap, sands_adaptive_pso, backlog);\n'
           '            job_ok = ng_compiler_ready(reference_only) &&\n'
           '                (head_is_ref || (!reference_only && sands_warm.head && !s_ngc.head) || slow_worker);\n'
           '            if (sands_warm.preparing) job_ok = 0;\n'
           '            save_ok = !reference_only && s_ngc.save;\n'
           '            /* Background preparation must not hold the cache back from the card. */\n'
           '            if (save_ok && !s_ngc.head) job_ok = 0;\n'
           '            if (s_ngc.quit || job_ok || save_ok) break;\n'
           '            /* The last worker: a live request keeps its own one free. */\n'
           '            if (s_ngc.async && worker_id == total_workers - 1 && !sands_warm.no_maps && !sands_warm.head && !s_ngc.head) {\n'
           '                began = sands_mono_ns();\n'
           '                if ((map_job = sands_warm_map_pop(began, &rest))) break;\n'
           '            }\n'
           '            if (rest) SDL_WaitConditionTimeout(s_ngc.cond, s_ngc.lock, (Sint32)(rest / 1000000) + 1);\n'
           '            else SDL_WaitCondition(s_ngc.cond, s_ngc.lock);\n'
           '            rest = 0;\n'
           '        }\n'
           '        if (s_ngc.quit) break;\n'
           '        if (job_ok || map_job) {')
    change('            p->gpu = ng_pipeline_build(&p->key, 1);',
           '            p->gpu = ng_pipeline_build(&p->key, 1, p->enqueued_ns);')
    change('            if (!s_ng_cache_save(s_ng.device))\n'
           '                fprintf(stderr, "[HW native] pipeline cache save failed: %s\\n", SDL_GetError());',
           '            Uint64 _sv0 = sands_mono_ns();\n'
           '            if (!s_ng_cache_save(s_ng.device))\n'
           '                fprintf(stderr, "[HW native] pipeline cache save failed: %s\\n", SDL_GetError());\n'
           '            Uint64 _sv_dt = sands_mono_ns() - _sv0;\n'
           '            sands_spike_inc(&s_spike.cache_saves);\n'
           '            sands_spike_add_ns(&s_spike.cache_save_ns, _sv_dt);\n'
           '            if (_sv_dt >= 15000000ull)\n'
           '                fprintf(stderr, "[SANDS] pipeline cache save took %.1f ms\\n", _sv_dt / 1e6);')

    # Start configured number of pso workers and pass worker_id.
    change('    for (i = 0; i < (s_ngc.async ? NG_COMPILERS : 1); i++) {\n'
           '        /* RE-SoT: Mali waits for compact keys, not references: nothing to reserve. */\n'
           '        s_ngc.thread[i] = SDL_CreateThread(ng_compiler, "resot-pso",\n'
           '            s_ngc.async && i == 0 && !s_ng_compact_pipelines ? (void *)&s_ngc : NULL);',
           '    (void)sands_compact_wait_mode(); /* initialize policy before creating threads */\n'
           '    int workers = sands_pso_threads(0);\n'
           '    if (!s_ngc.async) workers = 1;\n'
           '    for (i = 0; i < workers; i++) {\n'
           '        /* Start the general worker first, even if later thread creation fails. */\n'
           '        int id = workers >= 2 && i < 2 && (sands_compact_wait_mode() || !s_ng_compact_pipelines) ? 1-i : i;\n'
           '        s_ngc.thread[i] = SDL_CreateThread(ng_compiler, "resot-pso", (void *)(intptr_t)id);\n'
           '        if (!s_ngc.thread[i] && !i) break;')
    change('    SDL_LockMutex(s_ngc.lock);\n    for (;;) {\n        NgPipeline *p;',
           '    if (worker_id == 2) { extern void sands_prime_glslang(void); sands_prime_glslang(); }\n'
           '    SDL_LockMutex(s_ngc.lock);\n    for (;;) {\n        NgPipeline *p;')
    change('        SDL_GPUGraphicsPipeline *pipeline = ready[i]; /* RE-SoT: resolved before encoding. */',
           '        SDL_GPUGraphicsPipeline *pipeline = ready[i]; /* RE-SoT: resolved before encoding. */\n'
           '        if (reference_draw[i]) { /* compilation may have finished during waits/uploads */\n'
           '            SDL_GPUGraphicsPipeline *direct = ng_pipeline(&draw->key,1);\n'
           '            if (direct) { pipeline=direct; reference_draw[i]=0; }\n'
           '        }')

    # Enqueue timestamp & synchronous build signature.
    change('        if (may_defer && s_ngc.async) {\n'
           '            SDL_SetAtomicInt(&p->state, NG_PSO_PENDING);',
           '        if (may_defer && s_ngc.async) {\n'
           '            p->enqueued_ns = sands_mono_ns();\n'
           '            SDL_SetAtomicInt(&p->state, NG_PSO_PENDING);')
    change('            p->gpu = ng_pipeline_build(key, 0);',
           '#ifdef SANDS_NOWAIT_H\n'
           '            sands_blocking_job(p);\n'
           '#endif\n'
           '            p->gpu = ng_pipeline_build(key, 0, 0);\n'
           '#ifdef SANDS_NOWAIT_H\n'
           '            sands_blocking_job(NULL);\n'
           '#endif')

    change('        p = (NgPipeline *)calloc(1, sizeof *p);',
           '        if (may_defer == SANDS_PSO_LOOKUP_ONLY) return NULL;\n'
           '        p = (NgPipeline *)calloc(1, sizeof *p);')
    # Non-blocking fallback policy in ng_encode_batch (keeps small_vsh=0 so ppool stays exact).
    change('        if (!ready[i] && !s_ng_compact_pipelines && (key->translated_vs || key->specialized_ps)) {\n'
           '            NgPipelineKey reference = *key;\n'
           '            reference.translated_vs = NULL; reference.specialized_ps = NULL;\n'
           '            ready[i] = ng_pipeline(&reference,1);\n'
           '            reference_draw[i] = 1;\n'
           '        }',
           '        if (!ready[i] && sands_ps_reference(sands_compact_wait_mode(), key)) {\n'
           '            NgPipelineKey reference = sands_reference_key(key);\n'
           '#ifdef SANDS_NOWAIT_H\n'
           '            NgPipelineKey interpreter;\n'
           '            if (sands_warm.nowait && sands_vs_reference(key, &interpreter))\n'
           '                ready[i] = ng_pipeline(&interpreter,SANDS_PSO_LOOKUP_ONLY);\n'
           '#endif\n'
           '            if (!ready[i]) ready[i] = ng_pipeline(&reference,SANDS_PSO_LOOKUP_ONLY);\n'
           '            reference_draw[i] = ready[i] != NULL;\n'
           '        } else if (!ready[i] && sands_fallback_allowed(key)) {\n'
           '            NgPipelineKey reference = *key;\n'
           '            reference.translated_vs = NULL;\n'
           '            if (key->shader != 5 && key->shader != 7) reference.specialized_ps = NULL;\n'
           '            reference.small_vsh = 0;\n'
           '            ready[i] = ng_pipeline(&reference,1);\n'
           '            reference_draw[i] = 1;\n'
           '        }')
    change('            if(!s_ng_compact_pipelines) {\n'
           '                reference_draw[i] = (reference.translated_vs || reference.specialized_ps) != 0;\n'
           '                reference.translated_vs = NULL; reference.specialized_ps = NULL;\n'
           '            } /* RE-SoT: Mali waits for the original compact key, preserving all draw state. */',
           '            if (sands_fallback_allowed(&reference)) {\n'
           '                reference_draw[i] = 1;\n'
           '                reference.translated_vs = NULL;\n'
           '                if (reference.shader != 5 && reference.shader != 7) reference.specialized_ps = NULL;\n'
           '                reference.small_vsh = 0;\n'
           '            } /* RE-SoT: Mali waits unless SANDS_COMPACT_WAIT=simple|all. */')
    change('            s_ng.pipeline_wait_ticks += SDL_GetPerformanceCounter()-start;\n'
           '            s_ng.pipeline_waits++;',
           '            Uint64 _pw_ticks = SDL_GetPerformanceCounter() - start;\n'
           '            s_ng.pipeline_wait_ticks += _pw_ticks;\n'
           '            s_ng.pipeline_waits++;\n'
           '            sands_spike_inc(&s_spike.pso_waits);\n'
           '            sands_spike_add_ns(&s_spike.pso_wait_ns, _pw_ticks * 1000000000ull / SDL_GetPerformanceFrequency());')

    # The cache goes to the card on loading screens and at the end
    # (sands_save_pipelines), not during play; SANDS_CACHE_SAVE_MS=30000 is the
    # old interval.
    change('        if (s_ng_cache_save && t - last_save >= 5000) {',
           '        static DWORD save_ms;\n'
           '        if (!save_ms) { const char *e = getenv("SANDS_CACHE_SAVE_MS"); save_ms = (e && *e && atoi(e) >= 1000) ? (DWORD)atoi(e) : INFINITE; }\n'
           '        if (s_ng_cache_save && save_ms != INFINITE && t - last_save >= save_ms) {')

    # Texture decode / hash, surface create / stale, ring wraps / resident resets.
    change('    hash = hw_tex_hash(t);',
           '    { uint64_t _th0 = sands_mono_ns(); hash = hw_tex_hash(t); sands_spike_add_ns(&s_spike.tex_hash_ns, sands_mono_ns() - _th0); }')
    change('    layers = t->cube ? 6 : 1;\n'
           '    px = (uint32_t *)malloc((size_t)t->width*t->height*layers*4);',
           '    uint64_t _td0 = sands_mono_ns();\n'
           '    layers = t->cube ? 6 : 1;\n'
           '    px = (uint32_t *)malloc((size_t)t->width*t->height*layers*4);')
    change('    free(px); c->guest = *t; c->hash = hash; c->checked = c->used = s_hw.frame;',
           '    sands_spike_inc(&s_spike.tex_n);\n'
           '    free(px); c->guest = *t; c->hash = hash; c->checked = c->used = s_hw.frame;')
    change('    out->color = ng_image(ng_px(w, out->sc), ng_py(h,out->sc), 0, 1,',
           '    sands_spike_inc(&s_spike.surf_n);\n'
           '    out->color = ng_image(ng_px(w, out->sc), ng_py(h,out->sc), 0, 1,')
    change('    if (ng_surface_ram_hash(s) == s->ram_hash) return 0;',
           '    { uint64_t _st0 = sands_mono_ns(); uint32_t _rh = ng_surface_ram_hash(s); sands_spike_add_ns(&s_spike.stale_ns, sands_mono_ns() - _st0); if (_rh == s->ram_hash) return 0; }')
    emit(Path('port/third_party/xboxrecomp/src/kernel/ring.inc'), Path(__file__).with_name('ring.inc').read_bytes())
    change('static void ng_queue_reserve(uint32_t vertices,uint32_t indices)\n{',
           '#include "ring.inc"\nstatic void ng_queue_reserve(uint32_t vertices,uint32_t indices)\n{')
    change('''        ng_flush_draws();
        s_ng.vertex_offset=s_ng.index_offset=0;
        if(++s_ng.geometry_generation==0) {
            resot_geometry_destroy(&s_ng.geometry); s_ng.geometry_generation=1;
        }
    }
}''', '''        ng_flush_draws_async();
        sands_spike_inc(&s_spike.ring_wraps);
        sands_ring_reset();
    }
    sands_ring_request(&sands_vb_usage, ((s_ng.vertex_offset+127u)&~127u)+s_ng.queued_bytes+vertices);
    sands_ring_request(&sands_ib_usage, s_ng.index_offset+s_ng.queued_index_bytes+indices);
}''')
    change('    if (sands_present_async(sands_requested)) return;',
           '    if (sands_present_async(sands_requested)) { sands_ring_finish(); return; }')
    change('        s_direct_res_resets++;',
           '        sands_spike_inc(&s_spike.res_resets);\n        s_direct_res_resets++;')

    # Emit [SPIKE] line from ng_flip() whenever frame_ms >= SANDS_SPIKE_MS,
    # skipping frames that spanned native hwvideo playback (so movies/loading
    # never produce bogus multi-second [SPIKE] totals). Also wrap geometry
    # rings cleanly at the end of ng_present() (right after ng_submit(), when
    # queued_count == 0) instead of splitting a render pass mid-frame.
    change('    QueryPerformanceCounter(&after);\n'
           '    s_hw.present_ticks += (uint64_t)(after.QuadPart-before.QuadPart);\n'
           '    s_hw.pending_present = 0; s_hw.last_flip_ms = GetTickCount();',
           '    sands_ring_finish();\n'
           '    QueryPerformanceCounter(&after);\n'
           '    s_hw.present_ticks += (uint64_t)(after.QuadPart-before.QuadPart);\n'
           '    s_hw.pending_present = 0; s_hw.last_flip_ms = GetTickCount();')
    # Share the flip timestamp with the event loop. Finish a sample before
    # printing anything: the title can already be working on the next frame.
    change('    Uint64 last_flip_counter; /* RE-SoT: frame spikes, which a 5 s average hides. */\n', '')
    change('        if (s_ng.last_flip_counter) {\n',
           '        extern _Atomic uint64_t sands_flip_counter;\n'
           '        extern void sands_stall_end(uint64_t, uint32_t, double, int);\n'
           '        uint64_t start = atomic_load_explicit(&sands_flip_counter, memory_order_relaxed);\n'
           '        if (start) {\n')
    change('counter-s_ng.last_flip_counter', 'counter-start')
    change('        s_ng.last_flip_counter=counter;', '        else atomic_store(&sands_flip_counter, counter);')
    change('            if (ms>s_ng.worst_frame_ms) s_ng.worst_frame_ms=ms;\n'
           '            s_ng.frames_over_33ms+=ms>33.0; s_ng.frames_over_100ms+=ms>100.0;',
           '            {\n'
           '                extern int sands_hwvideo_is_active(void);\n'
           '                extern int sands_hwvideo_take_ran(void);\n'
           '                static uint64_t sp_drw, sp_pas, sp_ref;\n'
           '                uint64_t _d = s_hw.draws - sp_drw, _p = s_ng.stat_passes - sp_pas;\n'
           '                uint32_t _r = (uint32_t)(s_ng.reference_draws - sp_ref);\n'
           '                int _vid = sands_hwvideo_is_active() || sands_hwvideo_take_ran();\n'
           '                if (ms > 100.0) sands_stall_end(start, s_hw.frame, ms, _vid);\n'
           '                atomic_store_explicit(&sands_flip_counter, counter, memory_order_release);\n'
           '                sp_drw = s_hw.draws; sp_pas = s_ng.stat_passes; sp_ref = s_ng.reference_draws;\n'
           '                if (_vid) {\n'
           '                    SandsSpikeSnap _drop;\n'
           '                    sands_spike_take(&_drop);\n'
           '                } else {\n'
           '                    if (ms>s_ng.worst_frame_ms) s_ng.worst_frame_ms=ms;\n'
           '                    s_ng.frames_over_33ms+=ms>33.0; s_ng.frames_over_100ms+=ms>100.0;\n'
           '                    sands_spike_report(s_hw.frame, ms, _d, _p, (uint64_t)s_ng.vis_queue_enabled, _r);\n'
           '                }\n'
           '            }')
    return text


def use_recipe():
    return os.environ.get('SANDS_RECIPE') == '1' or not (local / 'pgo/pipelines.seed').exists()


def add_prewarm(text):
    kernel = Path('port/third_party/xboxrecomp/src/kernel')
    # The journal contains PSO state and packed programs, no compiled code.
    # Preserve the e53c92c identifiers across unrelated renderer changes.
    # Bump for incompatible packed instruction or PSO layout changes.
    journal = {'e033b6d8': 'e1ec7c21', '753c58b1': '5870f02a'}[digest[:8].lower()]
    for name in ('prewarm.h', 'recipe.h', 'depth_offset.h', 'shaders_bin.h', 'prepare.h', 'prepare_font.h'):
        data = Path(__file__).with_name(name).read_bytes()
        emit(kernel / name, data)
    # Merged on the host from consoles' journals, not in the repository.
    source = Path(__file__).with_name('prewarm.inc').read_bytes()
    seed = local / 'pgo/pipelines.seed'
    extra = local / 'pgo/pipelines-extra.seed'
    if use_recipe():
        (out / kernel / 'warm_seed.bin').unlink(missing_ok=True)
        data = recipe.table(Path(__file__).with_name('pipelines.recipe').read_text())
        source = f'#define SANDS_RECIPE_SUM 0x{warm_seed.checksum(data):08x}u\n'.encode() + source
        emit(kernel / 'recipe.bin', data)
    else:
        (out / kernel / 'recipe.bin').unlink(missing_ok=True)
        data = seed.read_bytes()
        if extra.exists():
            source = f'#define SANDS_WARM_BASE_BYTES {len(data)}u\n'.encode() + source
            data = warm_seed.extend(data, extra.read_bytes())
        emit(kernel / 'warm_seed.bin', data)
    emit(kernel / 'prewarm.inc', source)
    # The title's own vertex programs, assembled beforehand (vsh_table.py).
    programs = local / 'pgo/vertex-programs.bin'
    if programs.exists():
        emit(kernel / 'vertex-programs.bin', programs.read_bytes())
        emit(kernel / 'vertex_programs.inc', b'static const _Alignas(16) unsigned char sands_vsh_table[] = {\n'
             b'#embed "vertex-programs.bin"\n};\n')
    else:
        (out / kernel / 'vertex_programs.inc').unlink(missing_ok=True)
        (out / kernel / 'vertex-programs.bin').unlink(missing_ok=True)

    def change(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError(f'Unexpected pipeline layout at {old!r}')
        text = text.replace(old, new)

    # Share the actual interning tables and feature gates. Saved programs
    # have no guest generation and must neither hit nor seed that shortcut.
    ps = 'static NgTranslatedFragment *ng_specialized_ps(const HwPsConst *pc)'
    change(ps, 'static NgTranslatedFragment *ng_intern_ps(const HwPsConst *pc, const uint32_t *saved)')
    change('s_ng_compat || pc->misc[3]', 's_ng_compat || (pc && pc->misc[3])')
    change('    resot_ps_key(key,pc);', '    if (saved) memcpy(key, saved, sizeof key); else resot_ps_key(key,pc);')
    vs = 'static NgTranslatedVertex *ng_translated_vs(const uint32_t *words,uint32_t count)'
    anchor = '/* RE-SoT: only immutable packed words'
    change(anchor, ps + ' { return ng_intern_ps(pc, NULL); }\n' + anchor)
    change(vs, 'static NgTranslatedVertex *ng_intern_vs(const uint32_t *words,uint32_t count,int live)')
    change('    generation=nv2a_vsh_program_generation();', '    generation=live ? nv2a_vsh_program_generation() : 0;')
    change('if(s_ng.last_translated_vs &&', 'if(live && s_ng.last_translated_vs &&')
    remember = 's_ng.last_translated_generation=generation; s_ng.last_translated_vs=entry;'
    change(remember, 'if (live) { ' + remember + ' }', 2)
    anchor = '/* RE-SoT: called on the existing pipeline workers'
    change(anchor, vs + ' { return ng_intern_vs(words, count, 1); }\n' + anchor)

    change('    InterlockedExchange(&s_hw_backend, s_ng.active);',
           '    sands_warm_start();\n    InterlockedExchange(&s_hw_backend, s_ng.active);')
    change('        if (s_ng_cache_save) s_ng_cache_save(s_ng.device);',
           '        sands_warm_stop();\n        if (s_ng_cache_save) s_ng_cache_save(s_ng.device);')

    # Workers drain real requests first. A reserved reference-only worker
    # must not take translations from the speculative queue.
    change('    int reported; /* RE-SoT: a driver rejection',
           '    int prewarmed; /* Already in the journal even if promoted. */\n'
           '    int reported; /* RE-SoT: a driver rejection')
    change('    return s_ngc.head &&', '    if (!reference_only && sands_warm.head) return 1;\n    return s_ngc.head &&')
    change('''            p = s_ngc.head;
            s_ngc.head = p->job_next;
            if (!s_ngc.head) s_ngc.tail = NULL;''', '''            if (map_job) p = map_job;
            else if (!s_ngc.head) p = sands_warm_pop();
            else {
                p = s_ngc.head;
                s_ngc.head = p->job_next;
                if (!s_ngc.head) s_ngc.tail = NULL;
            }''')
    change('''            SDL_BroadcastCondition(s_ngc.cond);
        } else {
            s_ngc.save = 0;''', '''            SDL_BroadcastCondition(s_ngc.cond);
            if (map_job) sands_warm_map_done(began, sands_mono_ns());
            if (!p->prewarmed && p->gpu && sands_warm.writer) {
                SDL_UnlockMutex(s_ngc.lock);
                sands_warm_record(&p->key);
                SDL_LockMutex(s_ngc.lock);
            }
        } else {
            s_ngc.save = 0;''')
    change('        if (!p) ng_fail("pipeline allocation");',
           '        if (!p && sands_warm.replaying) return NULL;\n        if (!p) ng_fail("pipeline allocation");')
    change('            if (!key->translated_vs && !key->specialized_ps) {',
           '            if (sands_warm.replaying) sands_warm_queue(p);\n'
           '            else if (!key->translated_vs && !key->specialized_ps) {')
    change('            p->gpu = ng_pipeline_build(key, 0);',
           '            p->gpu = ng_pipeline_build(key, 0);\n            if (p->gpu) sands_warm_record(key);')
    change('        if (may_defer) return NULL; /* RE-SoT: caller obtains',
           '        if (may_defer && p->prewarmed == 1 && !sands_warm.replaying && may_defer != SANDS_PSO_LOOKUP_ONLY) {\n'
           '            SDL_LockMutex(s_ngc.lock);\n'
           '            sands_warm_wanted(p);\n'
           '            SDL_UnlockMutex(s_ngc.lock);\n'
           '        }\n'
           '        if (may_defer) return NULL; /* RE-SoT: caller obtains')
    # One signal could wake only the reference worker, which never saves.
    change('                s_ngc.save = 1;\n                SDL_SignalCondition(s_ngc.cond);',
           '                s_ngc.save = 1;\n                SDL_BroadcastCondition(s_ngc.cond);')
    change('        while (SDL_GetAtomicInt(&p->state) == NG_PSO_PENDING) {',
           '        sands_warm_promote(p);\n        while (SDL_GetAtomicInt(&p->state) == NG_PSO_PENDING) {')
    for image in ('s_ng.panel', 's_ng.overlay'):
        change(f'            if ({image}) SDL_ReleaseGPUTexture(s_ng.device,{image});',
               f'            if ({image}) {{ ng_join(); sands_uploads_now(); SDL_ReleaseGPUTexture(s_ng.device,{image}); }}')
    change('static void ng_shutdown(void)\n{',
           f'#define SANDS_WARM_BUILD 0x{journal}u\n'
           '#include "prewarm.inc"\nstatic void ng_shutdown(void)\n{')
    return text


def add_counter(text):
    # Only the swapchain blit gets an overlay, never a guest texture.
    for name in ('counter.h', 'counter.inc', 'textures.inc', 'composite.h'):
        emit(Path('port/third_party/xboxrecomp/src/kernel') / name,
             Path(__file__).with_name(name).read_bytes())
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected renderer layout at {old!r}')
        text = text.replace(old, new)
    change('static void ng_shutdown(void)\n{',
           '#include "counter.inc"\n#include "textures.inc"\nstatic void ng_shutdown(void)\n{')
    change('                    timing[8],timing[9],timing[10],timing[11],timing[12],timing[6],timing[7]);\n',
           '                    timing[8],timing[9],timing[10],timing[11],timing[12],timing[6],timing[7]);\n'
           '            sands_texture_stats();\n')
    change('        if (s_ng.composed) SDL_ReleaseGPUTexture(s_ng.device,s_ng.composed);',
           '        if (sands_meter) SDL_ReleaseGPUTexture(s_ng.device, sands_meter);\n'
           '        sands_meter = NULL; sands_stats = (SandsCounter){0};\n'
           '        if (s_ng.composed) SDL_ReleaseGPUTexture(s_ng.device,s_ng.composed);')
    change('static void ng_blit(SDL_GPUTexture *target_image,',
           'static void sands_blit(SDL_GPUTexture *meter, SDL_GPUTexture *target_image,')
    change('    if (shader != 2) s_ng.command_samplers++;',
           '    if (shader != 2) s_ng.command_samplers++;\n'
           '    if (meter) sands_draw_meter(pass, meter, vp->w);')
    change('ng_blit(swap,SDL_GetGPUSwapchainTextureFormat',
           'sands_blit(sands_update_meter(),swap,SDL_GetGPUSwapchainTextureFormat')
    return text.replace('ng_blit(', 'sands_blit(NULL,')


def add_resident_digest(text):
    # Resident draws keep a 64-bit digest of their vertex spans in place of
    # a copy. Validation then reads the guest bytes once (resident.h).
    emit(Path('port/third_party/xboxrecomp/src/kernel/resident.h'),
         Path(__file__).with_name('resident.h').read_bytes())
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected resident geometry layout at {old!r}')
        text = text.replace(old, new)
    change('#include "resot_geometry_cache.h"',
           '#include "resident.h"\n#include "resot_geometry_cache.h"')
    # Even synchronous flushes rotate the staging set. Check the upload
    # limit before growing the destination, never after selecting it.
    flush = '    if(s_ng.res_upload_count==NG_RES_UPLOADS) ng_flush_draws();\n'
    change(flush, '')
    change('    s_ng.res_vertex_used=vertex_at;\n', flush + '    s_ng.res_vertex_used=vertex_at;\n')
    change('''        s_direct_source_bytes+=bytes-r->bytes;
        r->source=(uint8_t *)realloc(r->source,bytes?bytes:1);''', '''        uint8_t *source=(uint8_t *)realloc(r->source,bytes);
        if(!source) return 0;
        r->source=source;
        s_direct_source_bytes+=bytes-r->bytes;''')
    change('the entry still describes the guest\'s bytes. Every byte is compared:',
           'validate every referenced range against its saved digest:')
    change('    uint32_t at=0;\n    if(!r->source ||', '    if(!r->source ||')
    change('    uint32_t bytes=0,at=0;\n    NgResidentUpload', '    uint32_t bytes=0;\n    NgResidentUpload')
    change('''    for(uint32_t i=0;i<key->spans;i++) {
        if(memcmp(r->source+at,mem+key->span[i].offset,key->span[i].bytes)) return 0;
        at+=key->span[i].bytes;
    }
    return 1;
}''', '''    uint64_t saved;
    uint32_t count;
    memcpy(&saved,r->source,8);
    memcpy(&count,r->source+8,4);
    if(saved != sands_validate_ranges(check,mem,r->source+12,count)) return 0;
    r->segment=g_nv2a_scan_serial;
    return 1;
}''')
    # One check per pushbuffer segment (the rule hw_span_hash already uses):
    # every draw of a segment was submitted before its scan began, so a title
    # that changed the vertices between two of them raced its own GPU.
    change('static int ng_resident_valid(const NvDirectResident *r,',
           '''extern uint32_t g_nv2a_scan_serial; /* one per scanned segment, 0 before the first */
static int sands_segment_memo(void)
{
    static int on=-1;
    if(on<0) {
        const char *e=getenv("SANDS_SEGMENT_MEMO");
        on=!(e && *e=='0');
        fprintf(stderr,"[SANDS] resident vertices checked %s\\n",on ? "once per pushbuffer segment" : "for every draw");
    }
    return on;
}
static int ng_resident_valid(NvDirectResident *r,''')
    change('memcmp(&r->key,key,sizeof *key)) return 0;\n    uint64_t saved;',
           'memcmp(&r->key,key,sizeof *key)) return 0;\n'
           '    if(r->segment && r->segment==g_nv2a_scan_serial && sands_segment_memo()) { s_enc.segment_hits++; return 1; }\n'
           '    uint64_t saved;')
    change('    r->key=*key; r->generation=s_ng.res_generation;\n',
           '    r->key=*key; r->generation=s_ng.res_generation; r->segment=g_nv2a_scan_serial;\n')
    change('''    for(uint32_t i=0;i<key->spans;i++) bytes+=key->span[i].bytes;
    if(bytes!=r->bytes) {''', '''    SandsRange ranges[SANDS_MAX_RANGES];
    uint32_t nranges=0;
    {
        /* The index list cannot change under a stored draw: only the bytes of
         * vertices it references are watched (resident.h, sands_runs). */
        const NvDirectDraw *direct=g_nv2a_direct_draw;
        int runs=direct && direct->count==s_gpu.idx_count;
        _Static_assert(sizeof key->span[0] == 8, "span is offset and bytes");
        for(uint32_t i=0;i<key->spans;i++) {
            uint32_t left=SANDS_MAX_RANGES-nranges-(key->spans-1-i);
            uint32_t step=runs ? sands_span_stride((const uint32_t (*)[5])key->attributes,key->inputs,
                                                   direct->lo,key->span[i].offset,key->span[i].bytes) : 0;
            unsigned got=step ? sands_runs(ranges+nranges,left,s_gpu.idx,s_gpu.idx_count,direct->lo,direct->hi,
                                           key->span[i].offset,key->span[i].bytes,step) : 0;
            if(got) nranges+=got;
            else { ranges[nranges].offset=key->span[i].offset; ranges[nranges].bytes=key->span[i].bytes; nranges++; }
        }
    }
    bytes=sizeof(uint64_t)+sizeof nranges+nranges*sizeof ranges[0];
    if(bytes!=r->bytes) {''')
    change('''    for(uint32_t i=0;i<key->spans;i++) {
        memcpy(r->source+at,mem+key->span[i].offset,key->span[i].bytes);
        at+=key->span[i].bytes;
    }
    r->key=*key;''', '''    {
        uint64_t digest=sands_validate_ranges(check,mem,ranges,nranges);
        memcpy(r->source,&digest,sizeof digest);
        memcpy(r->source+8,&nranges,sizeof nranges);
        memcpy(r->source+12,ranges,nranges*sizeof ranges[0]);
        check->ranges=r->source+12;
    }
    r->key=*key;''')
    change('    ResotGeometryKey resident_key;', '    ResotGeometryKey resident_key;\n    SandsDrawDigest check = {0};')
    for fn in ('ng_resident_valid', 'ng_resident_store'):
        change('static int ' + fn + '(', 'static int ' + fn + '(SandsDrawDigest *check,')
        change(fn + '(&direct->resident,', fn + '(&check,&direct->resident,')
    change('        uint8_t *source=(uint8_t *)realloc(r->source,bytes);',
           '        check->ranges=NULL; /* old record can move */\n'
           '        uint8_t *source=(uint8_t *)realloc(r->source,bytes);')
    change('xbox_GetMemoryOffset(),s_ng.geometry_generation))', 'xbox_GetMemoryOffset(),s_ng.geometry_generation,&check))')
    change('resot_geometry_store(&s_ng.geometry,geometry,&geometry_key,s_gpu.idx,\n'
           '            (const uint8_t*)xbox_GetMemoryOffset()))',
           'resot_geometry_store(&s_ng.geometry,geometry,&geometry_key,s_gpu.idx,\n'
           '            (const uint8_t*)xbox_GetMemoryOffset(),&check))')
    return text


def add_write_tracking(text):
    # Vertices that stopped changing are not read again every frame: their
    # pages are read-only until the first store to them (writetrack.h).
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected resident check at {old!r}')
        text = text.replace(old, new)
    change('#include "resident.h"\n', '#include "resident.h"\n#include "writetrack.h"\n')
    change('''    if(saved != sands_validate_ranges(check,mem,r->source+12,count)) return 0;
    r->segment=g_nv2a_scan_serial;
    return 1;
''', '''    const uint32_t (*ranges)[2]=(const uint32_t (*)[2])(r->source+12);
    g_sands_track.frame=s_hw.frame;
    if(!sands_track_same(&g_sands_track,&r->track,ranges,count)) {
        int equal=saved == sands_validate_ranges(check,mem,r->source+12,count);
        sands_track_read(&r->track,equal);
        if(!equal) return 0;
    }
    r->segment=g_nv2a_scan_serial;
    return 1;
''')
    change('r->generation=s_ng.res_generation; r->segment=g_nv2a_scan_serial;\n',
           'r->generation=s_ng.res_generation; r->segment=g_nv2a_scan_serial;\n    memset(&r->track,0,sizeof r->track);\n')
    return text


def add_pass_order(text):
    # Each flush's draws are encoded target by target where no draw depends
    # on another target's pixels (passes.inc): one shadow pass instead of nine.
    emit(Path('port/third_party/xboxrecomp/src/kernel/passes.inc'),
         Path(__file__).with_name('passes.inc').read_bytes())
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected draw queue layout at {old!r}')
        text = text.replace(old, new)
    change('static void ng_flush_draws(void)\n{',
           '#include "passes.inc"\nstatic void ng_flush_draws(void)\n{')
    change('''    uint32_t i;
    void *mapped;
    uint32_t staged;
    if (!s_ng.queued_count) {''', '''    uint32_t i, oi;
    static uint16_t order[NG_DRAW_QUEUE];
    void *mapped;
    uint32_t staged;
    if (!s_ng.queued_count) {''')
    change('''    for (i = 0; i < s_ng.queued_count; i++) {
        NgDraw *draw = &s_ng.queued[i];
        SDL_GPUGraphicsPipeline *pipeline = ready[i];''', '''    sands_flush_order(order);
    for (oi = 0; oi < s_ng.queued_count; oi++) {
        i = order[oi];
        NgDraw *draw = &s_ng.queued[i];
        SDL_GPUGraphicsPipeline *pipeline = ready[i];''')
    # Events sit between stretches, at the same position in either order.
    change('s_ng.vis_events[next_event].draw == i) {', 's_ng.vis_events[next_event].draw == oi) {')
    change('last_submits=s_ng.stat_submits; last_folded=s_ng.stat_folded_clears;\n',
           'last_submits=s_ng.stat_submits; last_folded=s_ng.stat_folded_clears;\n'
           '            sands_pass_stats(frames);\n')
    return text


def add_direct_payload(text):
    # The direct path's recorded packets run word by word through
    # nv2a_pb_exec_method: ~9000 vertex program words a frame on the first
    # street, each paying the dispatcher's full prologue. Pure payload goes to
    # nv2a_pb_exec_payload, the bulk executor the pushbuffer scan already uses
    # for the same methods; it takes only a homogeneous prefix and leaves
    # everything else, and traced or verbose runs, to the scalar path.
    old_pb = """                for (uint32_t i = 0; i < count && at < run->end; i++)
                    nv2a_pb_exec_method((w >> 13) & 7u, noninc ? (w & 0x1FFCu) : (w & 0x1FFCu) + i * 4, r->data[at++]);"""
    new_pb = """                uint32_t subch = (w >> 13) & 7u, base_m = w & 0x1FFCu;
                for (uint32_t i = 0; i < count && at < run->end; ) {
                    uint32_t m = noninc ? base_m : base_m + i * 4;
                    if (!subch && ((m >= 0x0B00u && m < 0x0C00u) || m == 0x1800u || m == 0x1808u || m == 0x1818u)) {
                        uint32_t n = count - i < run->end - at ? count - i : run->end - at;
                        uint32_t took = nv2a_pb_exec_payload(0, m, r->data + at, n, noninc);
                        if (took) { at += took; i += took; continue; }
                    }
                    nv2a_pb_exec_method(subch, m, r->data[at++]);
                    i++;
                }"""
    old_up = """        for (uint32_t i = 0; i < count && at < words; i++)
            nv2a_pb_exec_method((w >> 13) & 7u, noninc ? (w & 0x1FFCu) : (w & 0x1FFCu) + i * 4, data[at++]);"""
    new_up = """        uint32_t subch = (w >> 13) & 7u, base_m = w & 0x1FFCu;
        for (uint32_t i = 0; i < count && at < words; ) {
            uint32_t m = noninc ? base_m : base_m + i * 4;
            if (!subch && ((m >= 0x0B00u && m < 0x0C00u) || m == 0x1800u || m == 0x1808u || m == 0x1818u)) {
                uint32_t n = count - i < words - at ? count - i : words - at;
                uint32_t took = nv2a_pb_exec_payload(0, m, data + at, n, noninc);
                if (took) { at += took; i += took; continue; }
            }
            nv2a_pb_exec_method(subch, m, data[at++]);
            i++;
        }"""
    decl = 'void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);\n'
    for old in (old_pb, old_up, decl):
        if text.count(old) != 1:
            raise ValueError(f'Unexpected direct packet loop {old[:60]!r}')
    text = text.replace(old_pb, new_pb).replace(old_up, new_up)
    # Fix pink screen ([PB] walk left physical memory after 100ms timeout):
    # On R36S (15-25 fps + HD-font/texture decode spikes >100 ms), timing out
    # nv2a_direct_flip_wait() at 100 ms let the title thread overwrite the live
    # NV2A pushbuffer ring while resot-1002 was still scanning it, corrupting
    # viewport c58/c59 and leaving only pink clear_color 0x00E32C46.
    # xbox_Nv2aExecutorIdle() already exits immediately if the executor is idle.
    old_to = 'if (GetTickCount() - start > 100) { s_direct_flip_timeouts++; break; }'
    if text.count(old_to) != 1:
        raise ValueError('Unexpected nv2a_direct_flip_wait timeout')
    text = text.replace(old_to, 'if (GetTickCount() - start > 5000) { s_direct_flip_timeouts++; break; }', 1)
    old_to_log = 'title waited %llu times, %llu after 100 ms\\n'
    if text.count(old_to_log) != 1:
        raise ValueError('Unexpected nv2a_direct_flip_wait log line')
    text = text.replace(old_to_log, 'title waited %llu times, %llu after 5000 ms\\n', 1)
    return text.replace(decl, decl + 'uint32_t nv2a_pb_exec_payload(uint32_t subch, uint32_t method,\n'
                        '                              const uint32_t *data, uint32_t count, int noninc);\n')


# The guest registers live in one thread-local structure (regs.h); these
# are the separate definitions it replaces, in xbox_memory_layout.c.
REGS_DEFINED = [
    'RECOMP_TLS uint32_t g_fs_base = XBOX_TIB_MAIN;\n',
    'RECOMP_TLS uint32_t g_ebx = 0, g_esi = 0, g_edi = 0;\n',
    'RECOMP_TLS uint32_t g_seh_ebp = 0;\n',
    'RECOMP_TLS double g_fp_stack[8];\n',
    'RECOMP_TLS int g_fp_top = 0;\n',
    'RECOMP_TLS uint16_t g_fp_control_word = 0x037Fu;\n',
    'RECOMP_TLS int g_fp_cmp = 0;\n',
    'RECOMP_TLS uint16_t g_fp_cc = 0x4000;\n',
    'RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3;\n',
    'RECOMP_TLS RecompMmx g_mm4, g_mm5, g_mm6, g_mm7;\n',
    'RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3;\n',
    'RECOMP_TLS RecompXmm g_xmm4, g_xmm5, g_xmm6, g_xmm7;\n',
    'RECOMP_TLS uint32_t g_ebp = 0;\n',
    'RECOMP_TLS int g_df = 0;\n',
]


def add_async_encode(text):
    # Encoding queued draws moves to a thread of its own where the executor
    # can go on decoding (encoder.h, encoder.inc): ng_flush_draws becomes
    # ng_encode_batch over a handed-over NgBatch.
    kernel = Path('port/third_party/xboxrecomp/src/kernel')
    for name in ('encoder.h', 'roomtex.h', 'roomtex.inc', 'roompack.h', 'roompack.inc'):
        emit(kernel / name, Path(__file__).with_name(name).read_bytes())
    encoder = hotpaths.room_uploads(Path(__file__).with_name('encoder.inc').read_text())
    emit(kernel / 'encoder.inc', encoder.encode())
    def change(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError(f'Unexpected encoder layout at {old!r}')
        text = text.replace(old, new)
    change('typedef struct { uint32_t staged,vertex_offset,vertex_bytes,index_offset,index_bytes; } NgResidentUpload;\n',
           'typedef struct { uint32_t staged,vertex_offset,vertex_bytes,index_offset,index_bytes; } NgResidentUpload;\n'
           '#include "encoder.h"\n'
           'static int sands_room_release_now(const NgTexture *c, int reuse_image);\n'
           'static void sands_room_retire(SDL_GPUTexture *image, uint32_t charge);\n'
           'static void sands_room_apply(int k);\n')
    head = 'static void ng_flush_draws(void)\n{'
    if text.count(head) != 1:
        raise ValueError('Unexpected flush definition')
    start = text.index(head)
    end = text.index('\n}\n', start) + 3
    body = text[start:end]
    body = body.replace(head, 'static void ng_encode_batch(NgBatch *B)\n{')
    body = re.sub(r's_ng\.queued(?![_a-zA-Z])', 'B->queued', body)
    for field in ('queued_count', 'queued_bytes', 'queued_index_bytes', 'queued_vertices', 'queued_indices',
                  'vertex_offset', 'index_offset', 'vis_event_count', 'vis_events', 'cpool', 'ppool'):
        body = body.replace('s_ng.' + field, 'B->' + field)
    def body_change(old, new):
        nonlocal body
        if body.count(old) != 1:
            raise ValueError(f'Unexpected flush body at {old!r}')
        body = body.replace(old, new)
    # The executor reset its own counts at hand-over.
    body_change('    s_ng.ccount = s_ng.pcount = 0;\n', '')
    body_change('ng_resident_flush();', 'ng_resident_flush_batch(B);')
    body_change('ng_take_clears(&ct,&ds);', 'ng_take_clears_batch(B,&ct,&ds);')
    body_change('sands_flush_order(order);',
                'sands_flush_order(B->queued, B->queued_count, B->vis_events, B->vis_event_count, order);')
    body_change('#undef NG_END_PASS\n', '#undef NG_END_PASS\n    sands_batch_leftover_clears(B);\n')
    if re.search(r's_ng\.(queued|vertex_offset|index_offset|vis_event|cpool|ppool|ccount|pcount|res_upload)', body):
        raise ValueError('Flush body still reads the executor queue')
    text = text[:start] + body + '#include "encoder.inc"\n' + text[end:]
    # Whatever records into the command buffer or builds a pipeline waits for
    # the encoder; the encoder thread itself passes straight through.
    change('static SDL_GPUCommandBuffer *ng_cmd(void)\n{\n',
           'static SDL_GPUCommandBuffer *ng_cmd(void)\n{\n    ng_join();\n    sands_late_settle();\n    sands_uploads_now();\n')
    change('static void ng_submit_encoded(void)\n{\n',
           'static void ng_submit_encoded(void)\n{\n    ng_join();\n    sands_uploads_now();\n')
    # Texture uploads go in queue order (SandsUpload): ng_upload_cycle is now
    # encoder.inc's, recording through ng_upload_now; a changed texture's
    # readers go to the encoder ahead of its upload.
    change('static void ng_upload_cycle(SDL_GPUTexture *image, const uint32_t *pixels,\n'
           '                            uint32_t w, uint32_t h, uint32_t layers, int mips, int cycle)\n{\n',
           'static void ng_upload_now(SDL_GPUTexture *image, const uint32_t *pixels,\n'
           '                          uint32_t w, uint32_t h, uint32_t layers, int mips, int cycle, uint32_t bpp)\n{\n'
           '    if (!pixels) { sands_room_retire(image, w); return; }\n'
           '    uint64_t upload_start = sands_mono_ns();\n')
    change('    s_hw.tex_uploads++;',
           '    sands_spike_add_ns(&s_spike.tex_upload_ns, sands_mono_ns() - upload_start);\n'
           '    s_hw.tex_uploads++;')
    change('    if (c->image) ng_flush_draws(); /* RE-SoT: retire a sampled version only after encoding its draws. */',
           '    if (c->image && sands_queue_touches(c->image, NULL)) ng_flush_draws_async(); /* only flush queued readers */')
    change('static SDL_GPUGraphicsPipeline *ng_pipeline(const NgPipelineKey *key, int may_defer)\n{\n',
           'static SDL_GPUGraphicsPipeline *ng_pipeline(const NgPipelineKey *key, int may_defer)\n{\n    ng_join();\n')
    change('static void ng_shutdown(void)\n{\n    uint32_t i,u,v,l;\n    NgPipeline *pipeline;\n',
           'static void ng_shutdown(void)\n{\n    uint32_t i,u,v,l;\n    NgPipeline *pipeline;\n    sands_encoder_forget();\n')
    # A previous posted batch can still reference an image even when the
    # executor's current draw list is empty. Finish encoding before release.
    for image in ('out->color', 'depth->image'):
        change(f'if ({image}) ng_flush_draws();', f'if ({image}) {{ ng_flush_draws(); ng_join(); }}')
    change('if(s_ng.composed) SDL_ReleaseGPUTexture(s_ng.device,s_ng.composed);',
           'if(s_ng.composed) { ng_join(); SDL_ReleaseGPUTexture(s_ng.device,s_ng.composed); }')
    change('if (s_ng.composed) SDL_ReleaseGPUTexture(s_ng.device, s_ng.composed);',
           'if (s_ng.composed) { ng_join(); SDL_ReleaseGPUTexture(s_ng.device, s_ng.composed); }')
    change('static void ng_shutdown(void)\n{', """static void sands_release_resident(void)
{
    if (s_ng.res_vertices) SDL_ReleaseGPUBuffer(s_ng.device, s_ng.res_vertices);
    if (s_ng.res_indices) SDL_ReleaseGPUBuffer(s_ng.device, s_ng.res_indices);
    if (s_ng.res_transfer) SDL_ReleaseGPUTransferBuffer(s_ng.device, s_ng.res_transfer);
    s_ng.res_vertices = s_ng.res_indices = NULL;
    s_ng.res_transfer = NULL;
}
static void ng_shutdown(void)
{""")
    change('        s_ng.res_vertices=NULL;', '        sands_release_resident();')
    change('        if (s_ng.vertices) SDL_ReleaseGPUBuffer(s_ng.device,s_ng.vertices);',
           '        sands_release_resident();\n'
           '        if (s_ng.lines) SDL_ReleaseGPUTexture(s_ng.device, s_ng.lines);\n'
           '        if (s_ng.label) SDL_ReleaseGPUTexture(s_ng.device, s_ng.label);\n'
           '        if (s_ng.vertices) SDL_ReleaseGPUBuffer(s_ng.device,s_ng.vertices);')
    change('    free(s_ng.queued_vertices); free(s_ng.queued);',
           '    free(s_ng.res_upload);\n    free(s_ng.queued_vertices); free(s_ng.queued);')
    # Flushes after which the executor records no command of its own.
    change('static void ng_settle_color(NgSurface *s)\n{\n    if (!s->clear_pending) return;\n    ng_flush_draws();',
           'static void ng_settle_color(NgSurface *s)\n{\n    if (!s->clear_pending) return;\n    if (sands_queue_touches(s->color, NULL)) ng_flush_draws_async();')
    change('    ng_flush_draws(); /* RE-SoT: the clear follows all preceding guest draws. */',
           '    { NgSurface *sands_s = ng_surface(); /* the clear follows the queued draws that touch its target */\n'
           '      if (!sands_s || sands_queue_touches(sands_s->color, sands_s->depth)) ng_flush_draws_async(); }')
    change('       s_ng.queued_index_bytes+indices>HW_IB_BYTES) ng_flush_draws();',
           '       s_ng.queued_index_bytes+indices>HW_IB_BYTES) ng_flush_draws_async();')
    change('            sands_pass_stats(frames);\n', '            sands_pass_stats(frames);\n            sands_encoder_stats(frames);\n')
    # The frame's end as queued work too (sands_compose_async/sands_present_async).
    change('static void ng_compose(void)\n{\n', 'static void ng_compose(void)\n{\n    sands_snapshot_before_write();\n    if (sands_compose_async()) return;\n')
    # The frame renders while the executor waits for an image (sands_early_submit).
    change('    if (s_ng.active == 12) ng_submit();\n    if (!SDL_WaitAndAcquireGPUSwapchainTexture(ng_cmd(),s_ng.window,&swap,&w,&h)) ng_fail("acquire swapchain");',
           '    if (s_ng.active == 12 || sands_early_submit()) ng_submit();\n    if (!SDL_WaitAndAcquireGPUSwapchainTexture(ng_cmd(),s_ng.window,&swap,&w,&h)) ng_fail("acquire swapchain");')
    change('    if (!s_hw.pending_present || !s_ng.composed) return;\n',
           '    if (!s_hw.pending_present || !s_ng.composed) return;\n'
           '    int sands_requested = (int)mode;\n'
           '    if (sands_present_async(sands_requested)) return;\n'
           '    sands_snapshot_before_write();\n')
    change('    ng_submit();\n    QueryPerformanceCounter(&after);\n    s_hw.present_ticks += (uint64_t)(after.QuadPart-before.QuadPart);\n',
           '    ng_submit();\n    s_enc.mode_ok = sands_requested;\n    QueryPerformanceCounter(&after);\n    s_hw.present_ticks += (uint64_t)(after.QuadPart-before.QuadPart);\n')
    return text


def add_surface_hash(text):
    # The fingerprint of a render target's guest RAM (ng_surface_ram_hash,
    # taken when a target is first drawn in a frame and when it is sampled)
    # ran one serial FNV chain over up to 2048 words far apart: a cache miss
    # per word on the in-order Cortex-A35. The same samples now go through
    # sands_sample_digest (four CRC chains, prefetched), about a third of the
    # time; the value is only ever compared with itself.
    old = """    uint32_t n = s->bytes / 4, step = n > 2048 ? n / 2048 : 1, i, h = 2166136261u;
    if (!n || !hw_mem_ok(s->offset, s->bytes)) return 0;
    for (i = 0; i < n; i += step) h = (h ^ p[i]) * 16777619u;
    return h;"""
    if text.count(old) != 1:
        raise ValueError('Unexpected surface fingerprint layout')
    return text.replace(old, """    uint32_t n = s->bytes / 4, step = n > 512 ? n / 512 : 1;
    if (!n || !hw_mem_ok(s->offset, s->bytes)) return 0;
    return sands_sample_digest(p, n, step);""")


def add_texture_memo(text):
    # ng_texture ran for every enabled stage of every draw: a walk over the
    # 32 render targets, then a probe of up to 16 texture cache entries (about
    # 3 % of the executor). Within a frame a texture is checked once anyway
    # (checked == frame), so the same lookup again gives the same image as
    # long as no render target was created or reset and no cache entry was
    # replaced since: a 64-entry memo keyed by the whole Texture, the target
    # and two generation counts. Only lookups that found no render target at
    # that address are kept; those have side effects (clears, staleness).
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected texture lookup layout at {old[:60]!r}')
        text = text.replace(old, new)
    change('static SDL_GPUTexture *ng_texture(int stage, NgSurface *target)\n{\n',
           """static int s_ng_last_tex_ui;
static void sands_tex_remember(int stage, const Texture *t, NgSurface *target, SDL_GPUTexture *image, int ui)
{
    uint32_t k = sands_tex_slot(t);
    (void)stage;
    sands_tex_memo[k].t = *t; sands_tex_memo[k].target = target; sands_tex_memo[k].image = image;
    sands_tex_memo[k].frame = s_hw.frame; sands_tex_memo[k].ui = ui;
    sands_tex_memo[k].sgen = sands_surface_gen; sands_tex_memo[k].tgen = sands_texture_gen;
}
static SDL_GPUTexture *ng_texture(int stage, NgSurface *target)
{
""")
    change("""    if (!t->valid || !t->width || !t->height || t->width > 4096 || t->height > 4096) return NULL;
    for (i = 0; !t->cube && i < HW_MAX_SURFACES; i++) {""",
           """    if (!t->valid || !t->width || !t->height || t->width > 4096 || t->height > 4096) return NULL;
    {
        uint32_t k = sands_tex_slot(t);
        if (sands_tex_memo[k].image && sands_tex_memo[k].frame == s_hw.frame &&
            sands_tex_memo[k].sgen == sands_surface_gen && sands_tex_memo[k].tgen == sands_texture_gen &&
            sands_tex_memo[k].target == target && !memcmp(&sands_tex_memo[k].t, t, sizeof *t))
            return sands_tex_memo[k].image;
    }
    for (i = 0; !t->cube && i < HW_MAX_SURFACES; i++) {""")
    change("""    if (c && c->checked == s_hw.frame) { c->used = s_hw.frame; return c->image; }
    hash = hw_tex_hash(t);
    if (c && c->hash == hash) { c->checked = c->used = s_hw.frame; return c->image; }""",
           """    if (c && c->checked == s_hw.frame) { c->used = s_hw.frame; sands_tex_remember(stage, t, target, c->image); return c->image; }
    hash = hw_tex_hash(t);
    if (c && c->hash == hash) { c->checked = c->used = s_hw.frame; sands_tex_remember(stage, t, target, c->image); return c->image; }
    sands_texture_gen++;""")
    # Every place a render target appears, changes or goes away.
    change("""        memset(s_ng.surfaces,0,sizeof s_ng.surfaces);
        memset(s_ng.depths,0,sizeof s_ng.depths);""",
           """        memset(s_ng.surfaces,0,sizeof s_ng.surfaces);
        memset(s_ng.depths,0,sizeof s_ng.depths);
        sands_surface_gen++;""")
    change("""    memset(out, 0, sizeof *out);
    out->offset = off; out->w = w; out->h = h; out->sc = hw_surface_scale(w);""",
           """    memset(out, 0, sizeof *out);
    sands_surface_gen++;
    out->offset = off; out->w = w; out->h = h; out->sc = hw_surface_scale(w);""")
    change('static void ng_shutdown(void)\n{\n', """/* Sands: see add_texture_memo in prepare.py. */
static uint32_t sands_surface_gen = 1, sands_texture_gen = 1;
static struct { Texture t; NgSurface *target; SDL_GPUTexture *image; uint32_t frame, sgen, tgen; int ui; } sands_tex_memo[64];
static inline uint32_t sands_tex_slot(const Texture *t) { return (t->offset >> 6) * 2654435761u >> 26; }
static void ng_shutdown(void)
{
    sands_surface_gen++; sands_texture_gen++;
""")
    return text


def add_frame_log(text):
    # SANDS_FRAME_LOG=path: the CLOCK_MONOTONIC time of every guest frame, one
    # line each in microseconds, so that runs compare over a whole route at
    # any interval (benchmarks/frames.py) rather than by one five-second
    # report in one scene. The first line pairs the monotonic and real-time
    # clocks for events stamped with `date` (the benchmark's map load).
    old = '    s_ng.largest = NULL; s_hw.frame++;\n'
    if text.count(old) != 1:
        raise ValueError('Unexpected frame end layout')
    return text.replace('static void ng_compose(void)\n{\n', """/* Sands: see add_frame_log in prepare.py. */
static void sands_frame_log(void)
{
    static FILE *f;
    static int state;
    static long long flushed;
    struct timespec m, r;
    long long us;
    if (!state) {
        const char *path = getenv("SANDS_FRAME_LOG");
        f = path && *path ? fopen(path, "w") : NULL;
        state = f ? 1 : 2;
        if (f) {
            clock_gettime(CLOCK_MONOTONIC, &m); clock_gettime(CLOCK_REALTIME, &r);
            fprintf(f, "# monotonic_us %lld realtime_us %lld\\n",
                    (long long)m.tv_sec * 1000000 + m.tv_nsec / 1000, (long long)r.tv_sec * 1000000 + r.tv_nsec / 1000);
        }
    }
    if (state != 1) return;
    clock_gettime(CLOCK_MONOTONIC, &m);
    us = (long long)m.tv_sec * 1000000 + m.tv_nsec / 1000;
    fprintf(f, "%lld\\n", us);
    if (us - flushed >= 1000000) { fflush(f); flushed = us; }   /* a killed run keeps all but the last second */
}
static void ng_compose(void)
{
""", 1).replace(old, '    s_ng.largest = NULL; s_hw.frame++;\n    sands_frame_log();\n', 1)


def add_queued_clears(text):
    # A colour clear that cannot become a load op (a channel mask or a
    # rectangle) was a flush, then sands_blit's solid fill in a pass of its
    # own, which had to wait for the encoder thread (~5 ms a frame on the first
    # street). The same fill is now a queued draw in guest order.
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected clear layout at {old!r}')
        text = text.replace(old, new)
    change('    double pixel_scale; /* RE-SoT: guest pixel count normalization. */\n',
           '    double pixel_scale; /* RE-SoT: guest pixel count normalization. */\n'
           '    uint32_t sands_host; /* Sands: a queued fill (sands_clear_queued): no samplers, vertices 0-2. */\n'
           '    uint32_t sands_stencil; /* Sands: stencil reference of a queued depth/stencil clear. */\n')
    change('        uint32_t sampler_count = draw->key.shader >= 5 ? 1 : 8; /* RE-SoT */',
           '        uint32_t sampler_count = draw->sands_host ? 0 : draw->key.composite ? draw->key.composite : draw->key.shader >= 5 ? 1 : 8; /* RE-SoT */')
    change('        if (!bound_textures || memcmp(bound_textures->textures,draw->textures,sampler_count*sizeof draw->textures[0])) {',
           '        if (sampler_count && (!bound_textures || memcmp(bound_textures->textures,draw->textures,sampler_count*sizeof draw->textures[0]))) {')
    change('            SDL_SetGPUBlendConstants(pass,draw->blend);\n',
           '            SDL_SetGPUBlendConstants(pass,draw->blend);\n'
           '        if (draw->sands_host && draw->key.clear_stencil) SDL_SetGPUStencilReference(pass,(Uint8)draw->sands_stencil);\n')
    change('SDL_DrawGPUPrimitives(pass,draw->count,1,(B->vertex_offset+draw->offset)/(uint32_t)sizeof(HwVertex),0);',
           'SDL_DrawGPUPrimitives(pass,draw->count,1,draw->sands_host ? 0 : (B->vertex_offset+draw->offset)/(uint32_t)sizeof(HwVertex),0);')
    change('static void ng_clear(uint32_t param)\n{\n', """/* The depth image the queued draws on s render with: a fill attached to it
 * stays in their render pass (a different attachment would end the pass). */
static SDL_GPUTexture *sands_fill_depth(NgSurface *s)
{
    for (uint32_t i = s_ng.queued_count; i-- > 0;)
        if (s_ng.queued[i].color == s->color) return s_ng.queued[i].depth;
    return s->depth;
}
/* Sands: the fill sands_blit draws for a colour clear of s, queued (see
 * add_queued_clears). The pixels are the same: solid colour through the
 * channel mask, inside the scissor; the depth image is attached untested. */
static void sands_queue_fill(NgSurface *s, uint32_t param, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    NgDraw *d;
    float color[4];
    ng_queue_alloc();
    ng_queue_reserve(0, 0);
    d = &s_ng.queued[s_ng.queued_count];
    memset(d, 0, sizeof *d);
    d->key.shader = 2; d->key.mask = (param >> 4) & 15; d->key.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    d->color = s->color;
    d->depth = sands_fill_depth(s);
    if (d->depth) d->key.depth = 2;
    d->sands_full_overwrite = d->key.mask == 15 && !x0 && !y0 && x1 >= s->w && y1 >= s->h;
    hw_color4(s_gpu.clear_color, color);
    memcpy(d->pc.finc0, color, sizeof color);
    d->vp.w = (float)ng_px(s->w, s->sc); d->vp.h = (float)ng_py(s->h, s->sc); d->vp.max_depth = 1;
    d->sc.x = (int)ng_px(x0, s->sc); d->sc.y = (int)ng_py(y0, s->sc);
    d->sc.w = (int)ng_px(x1, s->sc) - d->sc.x; d->sc.h = (int)ng_py(y1, s->sc) - d->sc.y;
    d->count = 3; d->sands_host = 1; d->pixel_scale = 1;
    s_ng.queued_count++;
}
/* A colour-only clear that cannot fold into a load op needs no flush at all:
 * the fill keeps its place in the queue. Not while the guest counts
 * visibility: the separate pass kept the fill's pixels out of the queries. */
static int sands_clear_queued(uint32_t param)
{
    NgSurface *s;
    uint32_t x0, y0, x1, y1;
    if ((param & 3) || !(param & 0xF0) || s_ng.vis_queue_enabled) return 0;
    s = ng_surface();
    if (!s) return 0;
    x0 = s_gpu.clip_x; y0 = s_gpu.clip_y; x1 = x0 + s_gpu.clip_w; y1 = y0 + s_gpu.clip_h;
    if (s_hw.clear_rect_set) {
        uint32_t cx0 = s_hw.clear_rect_h & 65535, cx1 = (s_hw.clear_rect_h >> 16) + 1;
        uint32_t cy0 = s_hw.clear_rect_v & 65535, cy1 = (s_hw.clear_rect_v >> 16) + 1;
        if (cx0 > x0) x0 = cx0;
        if (cy0 > y0) y0 = cy0;
        if (cx1 < x1) x1 = cx1;
        if (cy1 < y1) y1 = cy1;
    }
    if (!(x1 > x0 && y1 > y0)) return 0;
    if (s_ng.fold_clears && (param & 0xF0) == 0xF0 && x0 == 0 && y0 == 0 && x1 >= s->w && y1 >= s->h) return 0;
    sands_queue_fill(s, param, x0, y0, x1, y1);
    ng_mark(s);
    s_gpu.clears++;
    return 1;
}
/* A depth/stencil clear of a target the queued draws use, queued after them
 * as ng_clear's rectangle clear draws it: a triangle through the scissor
 * with an ALWAYS depth test at a constant viewport depth, and stencil
 * replaced by the clear value. The render pass stays open; flushing ended it
 * in the middle of the main target's frame (Z, stencil and alpha are
 * cleared there once a frame on the first street). */
static void sands_queue_depth_clear(NgSurface *s, uint32_t param, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    NgDraw *d;
    float depth = (float)(hw_zmax_bits() == 65535 ? s_gpu.zstencil_clear&65535 : s_gpu.zstencil_clear>>8)/hw_zmax_bits();
    ng_queue_alloc();
    ng_queue_reserve(0, 0);
    d = &s_ng.queued[s_ng.queued_count];
    memset(d, 0, sizeof *d);
    d->key.shader = 2; d->key.mask = 0; d->key.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    d->key.depth = 2 | ((param & 1) != 0); d->key.write = (param & 1) != 0;
    d->key.cmp = 0x207; d->key.clear_stencil = (param & 2) != 0;
    d->color = s->color; d->depth = s->depth;
    d->vp.w = (float)ng_px(s->w, s->sc); d->vp.h = (float)ng_py(s->h, s->sc);
    d->vp.min_depth = d->vp.max_depth = depth;
    d->sc.x = (int)ng_px(x0, s->sc); d->sc.y = (int)ng_py(y0, s->sc);
    d->sc.w = (int)ng_px(x1, s->sc) - d->sc.x; d->sc.h = (int)ng_py(y1, s->sc) - d->sc.y;
    d->count = 3; d->sands_host = 1; d->pixel_scale = 1;
    d->sands_full_zs = (param & 3) == 3 && !x0 && !y0 && x1 >= s->w && y1 >= s->h;
    d->sands_stencil = s_gpu.zstencil_clear & 255;
    s_ng.queued_count++;
}
/* A clear of a target that queued draws touch, kept in the queue (depth and
 * stencil as above, colour as a fill). 0: take ng_clear's own path. */
static int sands_clear_in_queue(NgSurface *s, uint32_t param)
{
    uint32_t x0, y0, x1, y1;
    if (s_ng.vis_queue_enabled || ((param & 3) && !s->depth)) return 0;
    x0 = s_gpu.clip_x; y0 = s_gpu.clip_y; x1 = x0 + s_gpu.clip_w; y1 = y0 + s_gpu.clip_h;
    if (s_hw.clear_rect_set) {
        uint32_t cx0 = s_hw.clear_rect_h & 65535, cx1 = (s_hw.clear_rect_h >> 16) + 1;
        uint32_t cy0 = s_hw.clear_rect_v & 65535, cy1 = (s_hw.clear_rect_v >> 16) + 1;
        if (cx0 > x0) x0 = cx0;
        if (cy0 > y0) y0 = cy0;
        if (cx1 < x1) x1 = cx1;
        if (cy1 < y1) y1 = cy1;
    }
    if (!(x1 > x0 && y1 > y0)) return 0;
    if (param & 3) sands_queue_depth_clear(s, param, x0, y0, x1, y1);
    if (param & 0xF0) {
        sands_queue_fill(s, param, x0, y0, x1, y1);
        ng_mark(s);
    }
    s_gpu.clears++;
    return 1;
}
static void ng_clear(uint32_t param)
{
    if (sands_clear_queued(param)) return;
""")
    change('      if (!sands_s || sands_queue_touches(sands_s->color, sands_s->depth)) ng_flush_draws_async(); }',
           '      if (!sands_s || sands_queue_touches(sands_s->color, sands_s->depth)) {\n'
           '          if (sands_s && sands_clear_in_queue(sands_s, param)) return;\n'
           '          ng_flush_draws_async();\n'
           '      } }')
    # With depth in the same clear the flush stays (for the folded depth
    # clear); the colour fill after it is queued the same way.
    change("""            ng_settle_color(s);
            ng_blit(s->color, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, NULL, &vp, &sc, 2, (param>>4)&15, color, 0);""",
           """            if (!s_ng.vis_queue_enabled) sands_queue_fill(s, param, x0, y0, x1, y1);
            else {
            ng_settle_color(s);
            ng_blit(s->color, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, NULL, &vp, &sc, 2, (param>>4)&15, color, 0);
            }""")
    # A surface sampled while its full clear waits was flushed with the queue
    # once a frame: the shadow image, read after ~390 draws of the main
    # picture and its shadow casters. When a queued draw renders to it, that
    # draw's pass loads the clear (sands_batch_clears), and the sampling draw,
    # queued later and reading it, is ordered after that pass (passes.inc).
    change('        ng_settle_color(best); /* RE-SoT: sampled, so its clear cannot wait for a pass. */',
           '        if (!best->clear_pending || !sands_queue_renders_to(best->color))\n'
           '            ng_settle_color(best); /* RE-SoT: sampled, so its clear cannot wait for a pass. */')
    # (add_counter renames ng_blit to sands_blit afterwards.)
    return text


def add_limit_due(text):
    """xbox_FramebufferLimitDue: the FPS limit asked without sleeping. 1 when
    no pause is left to make, and the next interval then starts here as after
    a pause; 0 changes nothing (sands_present_at_flip)."""
    head = 'static void fb_limit_frame(void)\n{\n'
    start = text.index(head)
    end = text.index('\n}\n', start) + 3
    body = text[start:end]
    loop = '    while ((remaining = deadline - now.QuadPart) > 0) {\n'
    if text.count(head) != 1 or body.count(loop) != 1 or body.count('return;') != 2:
        raise ValueError('Unexpected fb_limit_frame')
    body = body.replace(head, 'static int sands_limit_frame(int wait)\n{\n').replace('return;', 'return 1;')
    body = body.replace(loop, loop + '        if (!wait) return 0;\n')
    body = body[:-2] + '    return 1;\n}\n'
    return (text[:start] + body + 'static void fb_limit_frame(void) { (void)sands_limit_frame(1); }\n'
            'int xbox_FramebufferLimitDue(void) { return sands_limit_frame(0); }\n' + text[end:])


def add_overlay_pick(text):
    # The film overlay shows fresh pictures only (overlay.h): the film at
    # 0101_Entree stepped back and forth between an updated surface and one
    # its decoder had not rewritten yet.
    emit(Path('port/third_party/xboxrecomp/src/video/sands_overlay.h'),
         Path(__file__).with_name('overlay.h').read_bytes())
    emit(Path('port/third_party/xboxrecomp/src/video/loadhold.h'),
         Path(__file__).with_name('loadhold.h').read_bytes())
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected overlay layout at {old!r}')
        text = text.replace(old, new)
    change('static int       s_ovl_active;\n',
           'static int       s_ovl_active;\n'
           'static volatile LONG s_ovl_ext;\n'
           'static volatile LONG s_ovl_ext_idx;\n'
           'static uint32_t  s_ovl_ext_buf[2][640u * 480u];\n'
           'static uint32_t  s_ovl_ext_w, s_ovl_ext_h;\n'
           'static uint32_t  s_ovl_ext_rect[4];\n'
           '#include "loadhold.h"\n'
           'static SandsHold s_ovl_hold;\n')
    change('static void overlay_tick(void)\n{\n',
           'int sands_stall_overlay(void) { return __atomic_load_n(&s_ovl_ext, __ATOMIC_ACQUIRE); }\n'
           'void xbox_FramebufferOverlayExternal(const uint32_t *rgb, uint32_t w, uint32_t h, const uint32_t rect[4])\n'
           '{\n'
           '    if (!rgb || !w || !h || (uint64_t)w * h > 640u * 480u) return;\n'
           '    LONG next = s_ovl_ext_idx ^ 1;\n'
           '    memcpy(s_ovl_ext_buf[next], rgb, (size_t)w * h * 4u);\n'
           '    s_ovl_ext_w = w; s_ovl_ext_h = h;\n'
           '    memcpy(s_ovl_ext_rect, rect, 4u * sizeof(uint32_t));\n'
           '    MemoryBarrier();\n'
           '    s_ovl_hold.on = 0;\n'
           '    InterlockedExchange(&s_ovl_ext_idx, next);\n'
           '    InterlockedExchange(&s_ovl_ext, 1);\n'
           '    InterlockedIncrement(&s_ovl_serial);\n'
           '}\n'
           'void xbox_FramebufferOverlayExternalStop(void)\n'
           '{\n'
           '    s_ovl_hold.on = 0;\n'
           '    InterlockedExchange(&s_ovl_ext, 0);\n'
           '    s_ovl_active = 0;\n'
           '    sands_ovl_forget(&s_ovl_pick);\n'
           '    InterlockedIncrement(&s_ovl_serial);\n'
           '}\n'
           '/* Leave the picture up until `frames` more frames have been flipped. */\n'
           'void xbox_FramebufferOverlayExternalHold(int frames)\n'
           '{\n'
           '    if (frames <= 0 || !s_ovl_ext) { xbox_FramebufferOverlayExternalStop(); return; }\n'
           '    sands_hold_begin(&s_ovl_hold, frames, (uint32_t)s_flips, GetTickCount());\n'
           '}\n'
           '/* 1 while a closed movie is kept up: nothing of the frame below may show. */\n'
           'int xbox_FramebufferOverlayHeld(void)\n'
           '{\n'
           '    return s_ovl_ext && sands_hold_keep(&s_ovl_hold, (uint32_t)s_flips, GetTickCount());\n'
           '}\n'
           '/* 1 while the external picture is to be shown; ends a hold that ran out. */\n'
           'static int overlay_external(void)\n'
           '{\n'
           '    if (!s_ovl_ext) return 0;\n'
           '    if (s_ovl_hold.on && !sands_hold_keep(&s_ovl_hold, (uint32_t)s_flips, GetTickCount())) {\n'
           '        fprintf(stderr, "[HWVIDEO] loading picture held for %u ms, %u frames under it\\n",\n'
           '                (unsigned)(GetTickCount() - s_ovl_hold.tick), (uint32_t)s_flips - s_ovl_hold.flips - 1u);\n'
           '        xbox_FramebufferOverlayExternalStop();\n'
           '        return 0;\n'
           '    }\n'
           '    return 1;\n'
           '}\n'
           'static void overlay_tick(void)\n{\n')
    change('    if (use & 0x01u)\n        overlay_latch(0);',
           '    if (overlay_external()) return;\n    if (use & 0x01u)\n        overlay_latch(0);')
    change('    while (InterlockedCompareExchange(&s_fb_running, 1, 1)) {\n'
           '        overlay_tick();\n'
           '        if (s_hw_mode)\n'
           '            nv2a_hw_idle_present();\n'
           '        Sleep(16);\n'
           '    }\n',
           '    {\n'
           '        LONG last_ext_serial = -1;\n'
           '        while (InterlockedCompareExchange(&s_fb_running, 1, 1)) {\n'
           '            overlay_tick();\n'
           '            if (s_hw_mode) {\n'
           '                if (s_ovl_ext) {\n'
           '                    LONG cur = s_ovl_serial;\n'
           '                    if (cur != last_ext_serial) {\n'
           '                        last_ext_serial = cur;\n'
           '                        nv2a_hw_idle_present();\n'
           '                    }\n'
           '                    Sleep(4);\n'
           '                    continue;\n'
           '                }\n'
           '                last_ext_serial = -1;\n'
           '                nv2a_hw_idle_present();\n'
           '            }\n'
           '            Sleep(16);\n'
           '        }\n'
           '    }\n')
    change('int xbox_FramebufferOverlayGet(const uint32_t **px, uint32_t *w, uint32_t *h,\n'
           '                               uint32_t rect[4], uint32_t *serial)\n'
           '{\n'
           '    if (!s_ovl_active || !s_ovl_rgb || !s_ovl_out_w || !s_ovl_out_h)\n'
           '        return 0;\n',
           'int xbox_FramebufferOverlayGet(const uint32_t **px, uint32_t *w, uint32_t *h,\n'
           '                               uint32_t rect[4], uint32_t *serial)\n'
           '{\n'
           '    if (overlay_external()) {\n'
           '        LONG idx = s_ovl_ext_idx;\n'
           '        MemoryBarrier();\n'
           '        *px = s_ovl_ext_buf[idx];\n'
           '        *w = s_ovl_ext_w; *h = s_ovl_ext_h;\n'
           '        memcpy(rect, s_ovl_ext_rect, 4u * sizeof(uint32_t));\n'
           '        *serial = (uint32_t)s_ovl_serial;\n'
           '        return (*w && *h && rect[2] && rect[3]) ? 1 : 0;\n'
           '    }\n'
           '    if (!s_ovl_active || !s_ovl_rgb || !s_ovl_out_w || !s_ovl_out_h)\n'
           '        return 0;\n')
    change('static volatile LONG s_ovl_serial;     /* bumped whenever s_ovl_rgb changes */\n',
           'static volatile LONG s_ovl_serial;     /* bumped whenever s_ovl_rgb changes */\n'
           '#include "sands_overlay.h"\nstatic SandsOvl s_ovl_pick;           /* Sands: which surface is fresh */\n')
    change('''    if (!w || !h || pitch < w * 2 || addr >= 0x04000000u)
        return;
    if (w != s_ovl_w || h != s_ovl_h || !s_ovl_rgb) {''', '''    if (!w || !h || pitch < w * 2 || addr >= 0x04000000u)
        return;
    if (sands_ovl_keep(&s_ovl_pick, addr,
                       sands_ovl_sum((const uint8_t *)((uintptr_t)(0x80000000u | addr) + xbox_GetMemoryOffset()),
                                     w, h, pitch),
                       s_ovl_active && s_ovl_rgb && w == s_ovl_w && h == s_ovl_h))
        return;
    if (w != s_ovl_w || h != s_ovl_h || !s_ovl_rgb) {''')
    change('''        *buffer = 0;
        *stop = 0;
''', '''        *buffer = 0;
        *stop = 0;
        sands_ovl_forget(&s_ovl_pick);
''')
    change('''    else
        s_ovl_active = 0;
}''', '''    else {
        s_ovl_active = 0;
        sands_ovl_forget(&s_ovl_pick);
    }
}''')
    return text


def add_kick_history(text):
    # Publish the fences of every executed KickOff, not only of the latest.
    # The executor publishes, after a scan up to PUT, the fence the title
    # recorded with that PUT. Only the latest (PUT, fence) pair was kept, so
    # when the title had kicked again during the scan the pair named a later
    # PUT and nothing was published: on the first street 269 of 697 scans
    # published, and Present waited one more scan, ~11 ms a frame
    # (2026-12-16 timeline). A ring of recent pairs keeps each match.
    def change(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Unexpected KickOff pairing at {old!r}')
        text = text.replace(old, new)
    emit(Path('port/third_party/xboxrecomp/src/kernel/pb_ring.h'),
         Path(__file__).with_name('pb_ring.h').read_bytes())
    emit(Path('port/third_party/xboxrecomp/src/kernel/sands_wait.h'), Path(__file__).with_name('wait.h').read_bytes())
    emit(Path('port/third_party/xboxrecomp/src/kernel/writetrack.h'),
         Path(__file__).with_name('writetrack.h').read_bytes())
    emit(Path('port/third_party/xboxrecomp/src/kernel/slots.h'), Path(__file__).with_name('slots.h').read_bytes())
    emit(Path('port/third_party/xboxrecomp/src/kernel/records.h'), Path(__file__).with_name('records.h').read_bytes())
    for name in ('mesh.h', 'lists.h', 'moving.h', 'queued.h', 'pcpool.inc', 'pb_lost.h', 'pb_lost.inc'):
        emit(Path('port/third_party/xboxrecomp/src/kernel') / name, Path(__file__).with_name(name).read_bytes())
    for name in ('kept.h', 'vsh_place.inc'):
        emit(Path('port/third_party/xboxrecomp/src/kernel') / name, Path(__file__).with_name(name).read_bytes())
    emit(Path('port/third_party/xboxrecomp/src/kernel/pb_join.h'), Path(__file__).with_name('pb_join.h').read_bytes())
    emit(Path('port/third_party/xboxrecomp/src/kernel/pb_state.h'), Path(__file__).with_name('pb_state.h').read_bytes())
    # Room for the guest's first and last 64 KB once more (guest_edges.h).
    emit(Path('port/third_party/xboxrecomp/src/kernel/guest_edges.h'),
         Path(__file__).with_name('guest_edges.h').read_bytes())
    change('''        g_span_base = VirtualAlloc(NULL, g_span_size, MEM_RESERVE, PAGE_NOACCESS);
#if defined(RESOT_LINUX)
        if (g_span_base)
            w32_compat_own_range(g_span_base, g_span_size);
#endif
''', '''        g_span_base = VirtualAlloc(NULL, g_span_size + 2 * SANDS_EDGE, MEM_RESERVE, PAGE_NOACCESS);
        if (g_span_base) {
            w32_compat_own_range(g_span_base, g_span_size + 2 * SANDS_EDGE);
            g_span_base = (char *)g_span_base + SANDS_EDGE;
        }
''')
    change('''    if (g_nv2a_memory) {
        xbox_Nv2aAckStart();
    }
''', '''    if (!g_span_base || g_span_base != g_memory_base || g_span_size != 0x100000000ull || XBOX_MAP_START != 0 ||
        !sands_guest_edges((uint8_t *)g_span_base, g_mapping_handle,
                           g_flash_memory && g_flash_size == XBOX_FLASH_MIRROR_SIZE)) {
        /* The game's code relies on them. */
        fprintf(stderr, "[SANDS] no room for the edges of guest memory\\n");
        return FALSE;
    }
    if (g_nv2a_memory) {
        xbox_Nv2aAckStart();
    }
''')
    change('    xbox_WatchInit();\n    fprintf(stderr, "xbox_MemoryLayoutInit: complete\\n");', '''    {
        const char *e = getenv("SANDS_WRITE_TRACK");
        if (!(e && *e == '0') && g_contig_memory && g_tiled_view &&
            XBOX_CONTIG_SIZE == SANDS_TRACK_BYTES && xbox_TiledApertureSize() == SANDS_TRACK_BYTES &&
            sands_track_init(&g_sands_track, g_contig_memory, g_tiled_view, XBOX_CONTIG_BASE))
            fprintf(stderr, "[SANDS] vertices that stay the same are watched, not read again\\n");
    }
    xbox_WatchInit();
    fprintf(stderr, "xbox_MemoryLayoutInit: complete\\n");''')
    change('static uint32_t g_resot_fence_offset;',
           '#include "sands_wait.h"\nunsigned sands_fence_waiters;\nstatic uint32_t g_resot_fence_offset;')
    change('*(volatile uint32_t *)((uintptr_t)get_ptr + g_memory_offset) = value;',
           'sands_publish_word((volatile uint32_t *)((uintptr_t)get_ptr + g_memory_offset), value);')
    change('*(volatile uint32_t *)((uintptr_t)ptr + g_memory_offset) = g_fence_mirrors[i].pending_value;',
           'sands_publish_word((volatile uint32_t *)((uintptr_t)ptr + g_memory_offset), g_fence_mirrors[i].pending_value);')
    change('} else *fence = put;', '} else sands_publish_word(fence, put);')
    change('put = *(volatile uint32_t *)((char *)regs + NV2A_USER_DMA_PUT);',
           'put = __atomic_load_n((uint32_t *)((char *)regs + NV2A_USER_DMA_PUT), __ATOMIC_ACQUIRE);')
    change('''    if (g_memory_base == NULL || va < XBOX_FS_BASE)
        return 0;''', '''    /* Sands: use XBOX_TIB_MAIN (0x4000), not thread-local g_fs_base --
     * worker threads have TIBs above 0x01000000, which falsely rejected
     * D3D's static device pointer at 0x0037B648 and recorded fence=0. */
    if (g_memory_base == NULL || va < XBOX_TIB_MAIN)
        return 0;''')
    change('''static int s_kick_pair_valid;
static uint32_t s_kick_pair_put, s_kick_pair_fence[XBOX_MAX_FENCE_MIRRORS];
''', '''static int s_kick_pair_valid;
static uint32_t s_kick_pair_put, s_kick_pair_fence[XBOX_MAX_FENCE_MIRRORS];
/* Sands: recent pairs, newest at s_kick_hist_n - 1 (kick_pair_fences). */
enum { SANDS_KICK_HISTORY = 256 };
static uint32_t s_kick_hist_put[SANDS_KICK_HISTORY];
static uint32_t s_kick_hist_fence[SANDS_KICK_HISTORY][XBOX_MAX_FENCE_MIRRORS];
static uint32_t s_scanned_fence[XBOX_MAX_FENCE_MIRRORS];
static int s_scanned_fence_valid[XBOX_MAX_FENCE_MIRRORS];
static unsigned s_kick_hist_n;
''')
    change('''static void kick_capture(void)
{
    if (!g_nv2a_memory) return;
    kick_pair_lock();
    s_kick_pair_put = *(volatile uint32_t *)((char *)g_nv2a_memory + NV2A_USER_DMA_PUT);
    for (int i = 0; i < g_fence_mirror_count; i++) {
        uint32_t dev;
        s_kick_pair_fence[i] = 0;
        if (!fence_readable(g_fence_mirrors[i].device_ptr_va, 4)) continue;
        dev = *(volatile uint32_t *)((uintptr_t)g_fence_mirrors[i].device_ptr_va + g_memory_offset);
        if (fence_readable(dev + g_fence_mirrors[i].put_off, 4))
            s_kick_pair_fence[i] = *(volatile uint32_t *)
                ((uintptr_t)(dev + g_fence_mirrors[i].put_off) + g_memory_offset);
    }
    s_kick_pair_valid = 1;
    LeaveCriticalSection(&s_kick_pair_lock);
    InterlockedIncrement(&s_kick_issued);
}''', '''static void kick_capture_put(uint32_t put)
{
    if (!g_nv2a_memory) return;
    kick_pair_lock();
    s_kick_pair_put = put;
    for (int i = 0; i < g_fence_mirror_count; i++) {
        uint32_t dev;
        s_kick_pair_fence[i] = 0;
        if (!fence_readable(g_fence_mirrors[i].device_ptr_va, 4)) continue;
        dev = *(volatile uint32_t *)((uintptr_t)g_fence_mirrors[i].device_ptr_va + g_memory_offset);
        if (fence_readable(dev + g_fence_mirrors[i].put_off, 4))
            s_kick_pair_fence[i] = *(volatile uint32_t *)
                ((uintptr_t)(dev + g_fence_mirrors[i].put_off) + g_memory_offset);
    }
    s_kick_pair_valid = 1;
    {
        unsigned slot = s_kick_hist_n++ % SANDS_KICK_HISTORY;
        s_kick_hist_put[slot] = s_kick_pair_put;
        memcpy(s_kick_hist_fence[slot], s_kick_pair_fence, sizeof s_kick_hist_fence[slot]);
    }
    LeaveCriticalSection(&s_kick_pair_lock);
}

static void kick_capture(void)
{
    if (!g_nv2a_memory) return;
    kick_capture_put(*(volatile uint32_t *)((char *)g_nv2a_memory + NV2A_USER_DMA_PUT));
    InterlockedIncrement(&s_kick_issued);
}

#include "pb_ring.h"
#include "writetrack.h"
#include "guest_edges.h"
SandsTrack g_sands_track, g_sands_heap_track;

static void sands_ack_wait(void)
{
    if (g_nv2a_kick_ev) SetEvent(g_nv2a_kick_ev);
    if (g_nv2a_ack_ev) WaitForSingleObject(g_nv2a_ack_ev, 1);
    else Sleep(1);
}

/* What the title waits for in sands_pb_reserve. The executor reads it only
 * while `on` is set; a wake-up lost to a race costs the 1 ms timeout. */
static struct { uint32_t on, base, end, published, writer, bytes; } s_pb_want;
static uint32_t s_pb_done;              /* physical, written by the executor */
static LONG s_pb_waits;                 /* for kick_report, as s_kick_waits */
static LONGLONG s_pb_wait_ticks;

/* The executor has copied or run every command before va. */
void sands_pb_progress(uint32_t va)
{
    __atomic_store_n(&s_pb_done, va & 0x0FFFFFFFu, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&s_pb_want.on, __ATOMIC_SEQ_CST) && g_nv2a_ack_ev &&
        !sands_pb_wait(s_pb_want.base, s_pb_want.end, va & 0x0FFFFFFFu, s_pb_want.published,
                       s_pb_want.writer, s_pb_want.bytes, SANDS_PB_ROOM))
        SetEvent(g_nv2a_ack_ev);
}

/* Where the executor is, as D3D writes GET. */
uint32_t sands_pb_cursor(uint32_t get)
{
    uint32_t done = __atomic_load_n(&s_pb_done, __ATOMIC_ACQUIRE);
    return done ? done | XBOX_CONTIG_BASE : get;
}

/* MakeSpace enters before writing the wrap JUMP or the next 32-byte
 * fence. Only the producer advances PUT. Wait on work already submitted,
 * never on the reservation, pending guest fence, flip or presentation. */
void sands_pb_reserve(uint32_t dev, uint32_t writer, uint32_t bytes)
{
    if (!g_nv2a_memory || !g_nv2a_ack_thread || !dev) return;
    uint32_t base = *(volatile uint32_t *)(g_memory_offset + dev + 0x24) & 0x0FFFFFFFu;
    uint32_t end = *(volatile uint32_t *)(g_memory_offset + dev + 0x28) & 0x0FFFFFFFu;
    uint32_t published = __atomic_load_n((uint32_t *)g_nv2a_memory + NV2A_USER_DMA_PUT / 4, __ATOMIC_ACQUIRE);
    writer &= 0x0FFFFFFFu;
    if (!sands_pb_wait(base, end, __atomic_load_n(&s_pb_done, __ATOMIC_ACQUIRE), published, writer, bytes, 0))
        return;
    LONGLONG start = kick_now();
    s_pb_want.base = base;
    s_pb_want.end = end;
    s_pb_want.published = published;
    s_pb_want.writer = writer;
    s_pb_want.bytes = bytes;
    __atomic_store_n(&s_pb_want.on, 1, __ATOMIC_SEQ_CST);
    while (!g_nv2a_ack_stop &&
           sands_pb_wait(base, end, __atomic_load_n(&s_pb_done, __ATOMIC_SEQ_CST), published, writer, bytes,
                         SANDS_PB_ROOM))
        sands_ack_wait();
    __atomic_store_n(&s_pb_want.on, 0, __ATOMIC_SEQ_CST);
    s_pb_waits++;
    s_pb_wait_ticks += kick_now() - start;
}

/* Sands: record (put, fence_put) BEFORE DMA_PUT becomes visible to the executor
 * and mirror PFIFO_DMA_PUT (0x3240) so sub_0036AE70 sees true busy state. */
void xbox_Nv2aKickPut(uint32_t dev, uint32_t dma_va, uint32_t put)
{
    int async = kick_ahead();
    sands_pb_reserve(dev, put, 0);
    if (async)
        kick_capture_put(put);
    MemoryBarrier();
    __atomic_store_n((uint32_t *)((uintptr_t)(dma_va + 0x40u) + g_memory_offset), put, __ATOMIC_RELEASE);
    if (g_nv2a_memory)
        *(volatile uint32_t *)((char *)g_nv2a_memory + NV2A_PFIFO_DMA_PUT) = put;
    MemoryBarrier();
    if (async)
        InterlockedIncrement(&s_kick_issued);
    if (g_nv2a_kick_ev)
        SetEvent(g_nv2a_kick_ev);
}

/* The event thread cannot wait for the executor or the title here.
 * Compare what the title wrote, what it kicked and what was scanned. */
extern uint32_t sands_freeze_word(const volatile void *);
static uint32_t sands_freeze_guest(uint32_t va)
{
    return fence_readable(va, 4) ? sands_freeze_word((void *)(g_memory_offset + va)) : UINT32_MAX;
}

void sands_freeze_fences(void)
{
    const char *regs = g_nv2a_memory;
    if (!regs) return;
    fprintf(stderr, "[FREEZE] kick issued=%u done=%u DMA PUT=%08x GET=%08x PFIFO PUT=%08x GET=%08x"
            " ring done=%08x waiting=%u published=%08x writer=%08x bytes=%u\\n",
            sands_freeze_word(&s_kick_issued), sands_freeze_word(&s_kick_done),
            sands_freeze_word(regs + NV2A_USER_DMA_PUT), sands_freeze_word(regs + NV2A_USER_DMA_GET),
            sands_freeze_word(regs + NV2A_PFIFO_DMA_PUT), sands_freeze_word(regs + NV2A_PFIFO_DMA_GET),
            sands_freeze_word(&s_pb_done), sands_freeze_word(&s_pb_want.on), sands_freeze_word(&s_pb_want.published),
            sands_freeze_word(&s_pb_want.writer), sands_freeze_word(&s_pb_want.bytes));
    for (int i = 0; i < g_fence_mirror_count; i++) {
        uint32_t dev = sands_freeze_guest(g_fence_mirrors[i].device_ptr_va);
        uint32_t get = sands_freeze_guest(dev + g_fence_mirrors[i].get_ptr_off);
        fprintf(stderr, "[FREEZE] fence PUT=%08x GET=%08x kicked=%08x scanned=%08x waiters=%u"
                " ring base=%08x end=%08x write=%08x\\n",
                sands_freeze_guest(dev + g_fence_mirrors[i].put_off), sands_freeze_guest(get),
                sands_freeze_word(&s_kick_pair_fence[i]), sands_freeze_word(&s_scanned_fence[i]),
                sands_freeze_word(&sands_fence_waiters), sands_freeze_guest(dev + 0x24),
                sands_freeze_guest(dev + 0x28), sands_freeze_guest(dev));
    }
}

/* Sands: true GPU idle wait for D3DDevice_BlockUntilIdle (sub_00370010). */
void xbox_Nv2aWaitIdle(void)
{
    extern int xbox_Nv2aCaughtUp(void);
    if (!g_nv2a_memory || !g_nv2a_ack_thread) return;
    while (!g_nv2a_ack_stop && !xbox_Nv2aCaughtUp()) sands_ack_wait();
}''')
    change('''    ok = s_kick_pair_valid && s_kick_pair_put == put;
    for (int i = 0; i < g_fence_mirror_count; i++) {
        if (!g_fence_mirrors[i].pending_ptr) continue;
        if (ok) g_fence_mirrors[i].pending_value = s_kick_pair_fence[i];
        else g_fence_mirrors[i].pending_ptr = 0;
    }''', '''    ok = s_kick_pair_valid && s_kick_pair_put == put;
    {
        /* The newest recorded KickOff to this PUT: the title cannot have
         * reached the same PUT again on a later lap before GET passed it.
         * Populate pending_ptr directly from the mirror so fences kicked after
         * fence_mirrors_tick() are still published immediately after scan. */
        const uint32_t *fences = ok ? s_kick_pair_fence : NULL;
        unsigned back, n = s_kick_hist_n;
        for (back = 0; !fences && back < n && back < SANDS_KICK_HISTORY; back++) {
            unsigned slot = (n - 1 - back) % SANDS_KICK_HISTORY;
            if (s_kick_hist_put[slot] == put) fences = s_kick_hist_fence[slot];
        }
        ok = fences != NULL;
        for (int i = 0; i < g_fence_mirror_count; i++) {
            if (!ok) {
                g_fence_mirrors[i].pending_ptr = 0;
                continue;
            }
            if (!g_fence_mirrors[i].pending_ptr &&
                fence_readable(g_fence_mirrors[i].device_ptr_va, 4)) {
                uint32_t dev = *(volatile uint32_t *)
                    ((uintptr_t)g_fence_mirrors[i].device_ptr_va + g_memory_offset);
                if (fence_readable(dev + g_fence_mirrors[i].get_ptr_off, 4)) {
                    uint32_t get_ptr = *(volatile uint32_t *)
                        ((uintptr_t)(dev + g_fence_mirrors[i].get_ptr_off) + g_memory_offset);
                    if (fence_readable(get_ptr, 4))
                        g_fence_mirrors[i].pending_ptr = get_ptr;
                }
            }
            if (g_fence_mirrors[i].pending_ptr) {
                g_fence_mirrors[i].pending_value = fences[i];
                s_scanned_fence[i] = fences[i];
                s_scanned_fence_valid[i] = 1;
            }
        }
    }''')
    change('''                /* Consumed, now that it has actually been executed. */
                {
                    volatile uint32_t *get =
                        (volatile uint32_t *)((char *)regs
                                              + NV2A_USER_DMA_GET);
                    *get = put;
                }
                if (kick_ahead()) {
                    if (put != last_put)
                        kick_pair_fences(put);
                    InterlockedExchange(&s_kick_done, issued);
                    if (g_nv2a_ack_ev)
                        SetEvent(g_nv2a_ack_ev);   /* a title held back by the limit */
                }''', '''                if (kick_ahead()) {
                    if (put != last_put) {
                        kick_pair_fences(put);
                    } else if (last_put) {
                        /* Restore only the last scanned fence (never leak unscanned dev->fence_put). */
                        for (int i = 0; i < g_fence_mirror_count; i++) {
                            if (s_scanned_fence_valid[i] && g_fence_mirrors[i].pending_ptr)
                                g_fence_mirrors[i].pending_value = s_scanned_fence[i];
                            else
                                g_fence_mirrors[i].pending_ptr = 0;
                        }
                    }
                }
                /* Consumed, now that it has actually been executed. */
                {
                    volatile uint32_t *get =
                        (volatile uint32_t *)((char *)regs
                                              + NV2A_USER_DMA_GET);
                    *(volatile uint32_t *)((char *)regs + NV2A_PFIFO_DMA_GET) = put;
                    __atomic_store_n(get, put, __ATOMIC_RELEASE);
                    sands_pb_progress(put);
                }
                if (kick_ahead()) {
                    InterlockedExchange(&s_kick_done, issued);
                    if (g_nv2a_ack_ev)
                        SetEvent(g_nv2a_ack_ev);   /* a title held back by the limit */
                }''')
    change('''            } else if (kick_ahead() && s_kick_done != issued) {
                /* RE-SoT: a KickOff that did not move PUT has nothing to scan. */
                InterlockedExchange(&s_kick_done, issued);
                if (g_nv2a_ack_ev)
                    SetEvent(g_nv2a_ack_ev);
            }
        }
        fence_mirrors_commit(); /* RE-SoT: submitted guest memory has now been consumed. */''', '''            } else if (kick_ahead()) {
                /* Sands: when PUT did not move (after first submission), NEVER
                 * publish raw dev->fence_put via fence_mirrors_commit() -- that
                 * prematurely released MakeSpace's BlockOnFence and let the title
                 * overwrite the live pushbuffer ring ([PB] walk left physical memory). */
                if (last_put) {
                    for (int i = 0; i < g_fence_mirror_count; i++) {
                        if (s_scanned_fence_valid[i] && g_fence_mirrors[i].pending_ptr)
                            g_fence_mirrors[i].pending_value = s_scanned_fence[i];
                        else
                            g_fence_mirrors[i].pending_ptr = 0;
                    }
                }
                if (s_kick_done != issued) {
                    InterlockedExchange(&s_kick_done, issued);
                    if (g_nv2a_ack_ev)
                        SetEvent(g_nv2a_ack_ev);
                }
            }
        }
        fence_mirrors_commit(); /* RE-SoT: submitted guest memory has now been consumed. */
        if (kick_ahead() && g_nv2a_ack_ev)
            SetEvent(g_nv2a_ack_ev);''')
    change('''                    " executor %lld segments, %.0f ms executing, %.0f ms presenting\\n",
''', '''                    " executor %lld segments, %.0f ms executing, %.0f ms presenting;"
                    " ring full %ld times, %.0f ms\\n",
''')
    change('''            s_exec_scan_ticks * ms, s_exec_present_ticks * ms);
''', '''            s_exec_scan_ticks * ms, s_exec_present_ticks * ms,
            (long)s_pb_waits, s_pb_wait_ticks * ms);
    s_pb_waits = 0;
    s_pb_wait_ticks = 0;
    {
        SandsTrack *t = &g_sands_track;
        for (int i = 0; i < 2; i++, t = &g_sands_heap_track) {
            fprintf(stderr, "[TRACK] %s unchanged %u, read %u; pages closed %u times, faults %u, opened for files %u\\n",
                    i ? "bytes of index lists and pushbuffers" : "draws", t->clean, t->read, t->arms, t->faults, t->opened);
            t->clean = t->read = t->arms = t->opened = 0;
            __atomic_store_n(&t->faults, 0, __ATOMIC_RELAXED);
        }
    }
''')
    return text


def add_register_file(text):
    kernel = Path('port/third_party/xboxrecomp/src/kernel')
    emit(kernel / 'sands_regs.h', Path(__file__).with_name('regs.h').read_bytes())
    emit(kernel / 'sands_regs.inc',
         Path(__file__).with_name('regs.inc').read_bytes().replace(b'"regs.h"', b'"sands_regs.h"'))
    first = 'RECOMP_TLS uint32_t g_eax = 0, g_ecx = 0, g_edx = 0, g_esp = 0;\n'
    for line in [first] + REGS_DEFINED:
        if text.count(line) != 1:
            raise ValueError(f'Unexpected register definition {line!r}')
    text = text.replace(first, '#include "sands_regs.inc"\n')
    for line in REGS_DEFINED:
        text = text.replace(line, '')
    return text


for sub in ['port/game', 'port/android', 'port/windows/src', 'port/third_party/xboxrecomp/src',
            'port/third_party/xboxrecomp/include', 'port/third_party/sdl-gpu-query', target]:
    for src in (up/sub).rglob('*'):
        if src.suffix not in ('.h', '.c', '.inc') or 'gen' in src.parts:
            continue
        if src.name.startswith(('resot_hd_font_xbox', 'resot_hd_logo_xbox')):
            # Letters drawn from a face whose terms nobody has checked, and a
            # picture of the game's logo. The title draws its own, from the disc.
            (out / src.relative_to(up)).unlink(missing_ok=True)
            continue
        data = src.read_bytes()
        if b'__ANDROID__' in data:
            # RE-SoT: select the shared AArch64 MMIO/SDL implementation, without
            # setting Android macros in the Linux C library or SDL headers.
            data = data.replace(b'__ANDROID__', b'RESOT_LINUX')
        if src.name == 'audio_android.c':
            # RE-SoT: one block is 5.33 ms. Leave room for the PulseAudio
            # callback and the APU's catch-up burst after a scene change.
            data = data.replace(b'XA2_QUEUE_PRIME  4', b'XA2_QUEUE_PRIME  7')
            data = data.replace(b'XA2_QUEUE_TARGET 6', b'XA2_QUEUE_TARGET 9')
            data = data.replace(b'XA2_QUEUE_MAX    24', b'XA2_QUEUE_MAX    34')
            data = add_audio_gain(data.decode()).encode()
        if src.name == 'apu_shim.h':
            data = apu.long_uptime(apu.add_bus_cache(data).decode(), 1000000).encode()
        if src.name == 'qemu_shim.h':
            data = apu.long_uptime(data.decode(), 1000000000).encode()
        if src.name == 'kernel_bridge.c':
            data = apu.thread_object_priority(data.decode()).encode()
        if src.name == 'win32_compat.c':
            data = apu.poll(apu.mixer_priority(data.decode())).encode()
        if src.name == 'apu_core.c':
            data = apu.frame_thread(data.decode()).encode()
            data = apu.page_cache(data.decode()).encode()
            emit(src.relative_to(up).with_name('apu_page.inc'), Path(__file__).with_name('apu_page.inc').read_bytes())
            if apu_fast:
                data = apu.capture_thread(data.decode()).encode()
        if src.name == 'nv2a_combiner.c':
            # Four single-precision divisions by 255 per colour, some twenty
            # colours a draw (ng_constants): 2.5 % of the executor on the
            # Cortex-A35. The same quotients from a table filled at load by
            # the same expression, so every value keeps its bits.
            old = (b'void nv2a_rc_unpack(uint32_t c, float o[4])\n{\n'
                   b'    o[0] = (float)((c >> 16) & 0xFF) / 255.0f;\n'
                   b'    o[1] = (float)((c >>  8) & 0xFF) / 255.0f;\n'
                   b'    o[2] = (float)( c        & 0xFF) / 255.0f;\n'
                   b'    o[3] = (float)( c >> 24        ) / 255.0f;\n}\n')
            if data.count(old) != 1:
                raise ValueError('Unexpected combiner colour unpack')
            data = data.replace(old, b'static float sands_unit[256];\n'
                b'__attribute__((constructor)) static void sands_unit_init(void)\n{\n'
                b'    for (uint32_t i = 0; i < 256; i++) sands_unit[i] = (float)i / 255.0f;\n}\n'
                b'void nv2a_rc_unpack(uint32_t c, float o[4])\n{\n'
                b'    o[0] = sands_unit[(c >> 16) & 0xFF];\n'
                b'    o[1] = sands_unit[(c >>  8) & 0xFF];\n'
                b'    o[2] = sands_unit[ c        & 0xFF];\n'
                b'    o[3] = sands_unit[ c >> 24        ];\n}\n')
        if src.name == 'scene.c':
            # A level or the menus? late_pass.inc asks. A level's worlds are
            # named by its number (1102_Corridor04), the menus are MenuBoot.
            old = b'    if (!read_name(base, source, name)) return;\n    fprintf(stderr, "[WOW] merge name='
            top = b'/* Called on the guest thread before a world merge, while the source still\n'
            if data.count(old) != 1 or data.count(top) != 1:
                raise ValueError('Unexpected world merge in scene.c')
            data = data.replace(top,
                b'/* Written by the guest thread, read by the encoder. */\n'
                b'static int s_scene_level;\n'
                b'int resot_scene_level(void) { return __atomic_load_n(&s_scene_level, __ATOMIC_RELAXED); }\n\n' + top)
            data = data.replace(old, old.replace(b'return;\n',
                b'return;\n'
                b'    if (name[0] >= \'0\' && name[0] <= \'9\') __atomic_store_n(&s_scene_level, 1, __ATOMIC_RELAXED);\n'
                b'    else if (!strcmp(name, "MenuBoot")) __atomic_store_n(&s_scene_level, 0, __ATOMIC_RELAXED);\n'))
        if src.name == 'target_hooks.c':
            # The page of the port's settings in the main menu and in the pause menu.
            if data.count(b'    "reSOT Options", "Graphics", "Controls",\n') != 1:
                raise ValueError('Unexpected names of the menu pages')
            data = data.replace(b'    "reSOT Options", "Graphics", "Controls",\n', b'    "Port Settings", "Graphics", "Controls",\n')
            # No step shorter than 1/60 s (game_step.h): the frame clock
            # sub_000DB740 has just read the time, so it moves by the wait too.
            old = (b'    if (!raw)\n'
                   b'        g_fp_stack[(unsigned)g_fp_top & 7u] = (double)elapsed;\n')
            if data.count(old) != 1 or data.count(b'#include "target.h"\n') != 1:
                raise ValueError('Unexpected frame step hook in target_hooks.c')
            data = data.replace(b'#include "target.h"\n', b'#include "target.h"\n#include "game_step.h"\n')
            data = data.replace(old,
                b'    if (!raw) {\n'
                b'        uint64_t read = now;\n'
                b'        elapsed = sands_step_take(&now, previous);\n'
                b'        if (now != read) {\n'
                b'            GMEM32(0x007654C8u) = (uint32_t)now;\n'
                b'            GMEM32(0x007654CCu) = (uint32_t)(now >> 32);\n'
                b'        }\n'
                b'        g_fp_stack[(unsigned)g_fp_top & 7u] = (double)elapsed;\n'
                b'    }\n')
            emit(src.relative_to(up).with_name('game_step.h'), Path(__file__).with_name('game_step.h').read_bytes())
            # The 4x4 matrix multiply, 1 % of the game thread. The compiler
            # vectorizes the loop with ld4/st4, which are slow on the A35; by
            # rows it takes 12-14 % less time there. Same order of operations.
            old = data[data.index(b'    float r[16];\n', data.index(b'void sub_00352302(void)\n{')):]
            old = old[:old.index(b'    g_eax = out;\n')]
            if old.count(b'\n') != 13 or b'r[i * 4 + j] = s + p3;' not in old:
                raise ValueError('Unexpected matrix multiply')
            data = data.replace(old, b"""#if defined(__aarch64__)
    float32x4_t b0 = vld1q_f32(b), b1 = vld1q_f32(b + 4), b2 = vld1q_f32(b + 8), b3 = vld1q_f32(b + 12), r[4];
    for (int i = 0; i < 4; i++) {        /* all loads before the stores: out may be a source */
        float32x4_t row = vld1q_f32(a + 4 * i), s = vmulq_laneq_f32(b0, row, 0);
        s = vaddq_f32(s, vmulq_laneq_f32(b1, row, 1));
        s = vaddq_f32(s, vmulq_laneq_f32(b2, row, 2));
        r[i] = vaddq_f32(s, vmulq_laneq_f32(b3, row, 3));
    }
    float *o = (float *)((uintptr_t)g_xbox_mem_offset + out);
    for (int i = 0; i < 4; i++) vst1q_f32(o + 4 * i, r[i]);
#else
""" + old + b'#endif\n', 1)
            data = data.replace(b'#include <math.h>\n', b'#include <math.h>\n#if defined(__aarch64__)\n#include <arm_neon.h>\n#endif\n', 1)
            # Pushbuffer ring safety: pair (PUT, fence) BEFORE writing DMA_PUT
            # via xbox_Nv2aKickPut(), and wait for true executor idle in
            # wait_gpu_idle() instead of polling zeroed PFIFO regs.
            pb_old = (
                b'extern void xbox_Nv2aKick(void);\n'
                b'extern void xbox_Nv2aWaitClear(uint32_t va, uint32_t mask);\n'
                b'extern void sub_0036AE70(void);\n'
                b'\n'
                b'#define D3D_DEVICE_GLOBAL  0x0037B648u   /* [dev] +0x1C28: NV register base */\n'
                b'#define NV_PFB_WC_FLUSH    0x00100410u\n'
                b'#define D3D_SYNC_FLAG      0x0037B1A0u   /* nonzero: wait for an idle GPU */\n'
                b'\n'
                b'static void wait_gpu_idle(uint32_t ret)\n'
                b'{\n'
                b'    do {\n'
                b'        g_esp -= 4;\n'
                b'        GMEM32(g_esp) = ret;\n'
                b'        sub_0036AE70();                  /* eax != 0 while PGRAPH is busy */\n'
                b'    } while (g_eax);\n'
                b'}'
            )
            if data.count(pb_old) != 1:
                raise ValueError('Unexpected wait_gpu_idle block in target_hooks.c')
            pb_new = (
                b'extern void xbox_Nv2aKick(void);\n'
                b'extern void xbox_Nv2aKickPut(uint32_t dev, uint32_t dma_va, uint32_t put);\n'
                b'extern void xbox_Nv2aWaitIdle(void);\n'
                b'extern void xbox_Nv2aWaitClear(uint32_t va, uint32_t mask);\n'
                b'extern void sub_0036AE70(void);\n'
                b'\n'
                b'#define D3D_DEVICE_GLOBAL  0x0037B648u   /* [dev] +0x1C28: NV register base */\n'
                b'#define NV_PFB_WC_FLUSH    0x00100410u\n'
                b'#define D3D_SYNC_FLAG      0x0037B1A0u   /* nonzero: wait for an idle GPU */\n'
                b'\n'
                b'static void wait_gpu_idle(uint32_t ret)\n'
                b'{\n'
                b'    (void)ret;\n'
                b'    xbox_Nv2aWaitIdle();\n'
                b'}'
            )
            data = data.replace(pb_old, pb_new, 1)
            k1_old = b'        GMEM32(g_ecx + 0x40) = g_edx;    /* DMA_PUT */\n        xbox_Nv2aKick();'
            k2_old = b'        GMEM32(g_ecx + 0x40) = g_esi;    /* DMA_PUT */\n        xbox_Nv2aKick();'
            if data.count(k1_old) != 1 or data.count(k2_old) != 1:
                raise ValueError('Unexpected KickOff DMA_PUT store in target_hooks.c')
            data = data.replace(k1_old, b'        xbox_Nv2aKickPut(dev, g_ecx, g_edx);  /* paired PUT + kick */', 1)
            data = data.replace(k2_old, b'        xbox_Nv2aKickPut(dev, g_ecx, g_esi);  /* paired PUT + kick */', 1)
            # Native ARM64 FFmpeg/libavcodec video player hooks for Bink (.int)
            # and optional VIDEO_H264/*.mp4 movies (sands_hwvideo.h in linux.c).
            hwv_old = (
                b'extern int resot_movie_skip_down(void);\n'
                b'extern void sub_0001E970_gen(void);\n'
                b'\n'
                b'void sub_0001E970(void)\n'
                b'{\n'
                b'    static int was_down;\n'
                b'    int down;\n'
                b'    resot_menu_movie(GMEM32(0x0044AA1Cu) != 0); /* handle read by 0x0001E970 */\n'
                b'    down = resot_movie_skip_down() | resot_menu_movie_tap();\n'
                b'    int pressed = down && !was_down;\n'
                b'    was_down = down;\n'
                b'    if (pressed && GMEM32(0x0044AA1Cu)) { /* Bink handle, read at 0x0001E970 */\n'
                b'        GMEM32(0x00758544u) = 0;         /* looping movies must also finish */\n'
                b'        fprintf(stderr, "[VIDEO] skipped movie (Space / A)\\n");\n'
                b'        g_eax = 0;\n'
                b'        g_esp += 4;                     /* original status routine: ret */\n'
                b'        return;\n'
                b'    }\n'
                b'    sub_0001E970_gen();\n'
                b'}'
            )
            if data.count(hwv_old) != 1:
                raise ValueError('Unexpected sub_0001E970 hook in target_hooks.c')
            hwv_new = (
                b'extern int resot_movie_skip_down(void);\n'
                b'extern void sub_0001E5F0_gen(void);\n'
                b'extern void sub_0001E970_gen(void);\n'
                b'extern void sub_0001EA40_gen(void);\n'
                b'extern void sub_0001ED10_gen(void);\n'
                b'extern const char *xbox_path_get_game_dir(void);\n'
                b'extern void xbox_FramebufferOverlayExternal(const uint32_t *rgb, uint32_t w, uint32_t h, const uint32_t rect[4]);\n'
                b'extern void xbox_FramebufferOverlayExternalStop(void);\n'
                b'extern void xbox_FramebufferOverlayExternalHold(int frames);\n'
                b'#include "loadhold.h"\n'
                b'extern int  sands_hwvideo_find_path(const char *game_dir, const char *movie, char *path, size_t capacity);\n'
                b'extern int  sands_hwvideo_open(const char *host_path, int lang_index, int loop);\n'
                b'extern int  sands_hwvideo_is_active(void);\n'
                b'extern int  sands_hwvideo_step(int paused, int loop, uint32_t **out_rgb, uint32_t *out_w, uint32_t *out_h, int *out_new_frame);\n'
                b'extern void sands_hwvideo_get_rect(uint32_t disp_w, uint32_t disp_h, uint32_t rect[4]);\n'
                b'extern void sands_hwvideo_close(void);\n'
                b'\n'
                b'static int s_hwvideo_owned;\n'
                b'static uint64_t s_hwvideo_opened;\n'
                b'\n'
                b'static void sands_movie_black(void);\n'
                b'extern void sands_stall_movie(int);\n'
                b'\n'
                b'void sub_0001E5F0(void)\n'
                b'{\n'
                b'    sands_stall_movie(1);\n'
                b'    if (s_hwvideo_owned || sands_hwvideo_is_active()) {\n'
                b'        sands_hwvideo_close();\n'
                b'        xbox_FramebufferOverlayExternalStop();\n'
                b'        GMEM32(0x0044AA1Cu) = 0;\n'
                b'        s_hwvideo_owned = 0;\n'
                b'    }\n'
                b'    if (!*(const uint8_t *)((uintptr_t)g_xbox_mem_offset + 0x007584FCu)) {\n'
                b'        const char *name = (const char *)((uintptr_t)g_xbox_mem_offset + 0x00758550u);\n'
                b'        char host_path[1024];\n'
                b'        int lang = (int)GMEM32(0x00758F24u);\n'
                b'        int loop = (int)GMEM32(0x00758544u);\n'
                b'        if (name[0] && sands_hwvideo_find_path(xbox_path_get_game_dir(), name, host_path, sizeof host_path) &&\n'
                b'            sands_hwvideo_open(host_path, lang, loop)) {\n'
                b'            uint32_t *rgb = NULL, w = 0, h = 0, rect[4] = {0};\n'
                b'            int fresh = 0;\n'
                b'            s_hwvideo_owned = 1;\n'
                b'            GMEM32(0x0044AA1Cu) = 0x53485631u;\n'
                b'            *(uint8_t *)((uintptr_t)g_xbox_mem_offset + 0x007584FDu) = 1;\n'
                b'            resot_menu_movie(1);\n'
                # New pipelines go to the card while the loading picture is up.
                b'            if (sands_hold_movie(name)) { extern void sands_save_pipelines(void); sands_save_pipelines(); }\n'
                # The bars above and below the 640x448 picture show the title's
                # last frame: like 0x0001E91D..0x0001E938, clear and swap first.
                b'            sands_movie_black();\n'
                b'            if (sands_hwvideo_step(0, loop, &rgb, &w, &h, &fresh) && rgb && w && h) {\n'
                b'                sands_hwvideo_get_rect(640u, 480u, rect);\n'
                b'                xbox_FramebufferOverlayExternal(rgb, w, h, rect);\n'
                b'            }\n'
                b'            fprintf(stderr, "[HWVIDEO] native playback: %s -> %s (lang=%d loop=%d)\\n", name, host_path, lang, loop);\n'
                b'            s_hwvideo_opened = sands_step_now();\n'
                b'            g_eax = 1;\n'
                b'            g_esp += 4;\n'
                b'            return;\n'
                b'        }\n'
                b'    }\n'
                b'    sub_0001E5F0_gen();\n'
                b'    if (!GMEM32(0x0044AA1Cu)) sands_stall_movie(0);\n'
                b'}\n'
                b'\n'
                b'void sub_0001E970(void)\n'
                b'{\n'
                b'    static int was_down;\n'
                b'    int down;\n'
                b'    resot_menu_movie(GMEM32(0x0044AA1Cu) != 0); /* handle read by 0x0001E970 */\n'
                b'    down = resot_movie_skip_down() | resot_menu_movie_tap();\n'
                b'    int pressed = down && !was_down;\n'
                b'    was_down = down;\n'
                b'    if (pressed && GMEM32(0x0044AA1Cu)) { /* Bink handle, read at 0x0001E970 */\n'
                b'        GMEM32(0x00758544u) = 0;         /* looping movies must also finish */\n'
                b'        fprintf(stderr, "[VIDEO] skipped movie (Space / A)\\n");\n'
                b'        g_eax = 0;\n'
                b'        g_esp += 4;                     /* original status routine: ret */\n'
                b'        return;\n'
                b'    }\n'
                b'    if (s_hwvideo_owned) {\n'
                b'        uint32_t *rgb = NULL, w = 0, h = 0, rect[4] = {0};\n'
                b'        int fresh = 0;\n'
                b'        extern int sands_dark(void);\n'
                b'        int paused = (int)GMEM32(0x00758540u) || sands_dark();\n'
                b'        int loop = (int)GMEM32(0x00758544u);\n'
                b'        int playing = sands_hwvideo_step(paused, loop, &rgb, &w, &h, &fresh);\n'
                b'        if (playing && fresh && rgb && w && h) {\n'
                b'            sands_hwvideo_get_rect(640u, 480u, rect);\n'
                b'            xbox_FramebufferOverlayExternal(rgb, w, h, rect);\n'
                b'        } else if (playing && !fresh) {\n'
                b'            Sleep(2);\n'
                b'        }\n'
                b'        g_eax = playing ? 1u : 0u;\n'
                b'        g_esp += 4;\n'
                b'        return;\n'
                b'    }\n'
                b'    sub_0001E970_gen();\n'
                b'}\n'
                b'\n'
                b'void sub_0001EA40(void)\n'
                b'{\n'
                b'    if (s_hwvideo_owned) {\n'
                b'        g_esp += 4;\n'
                b'        return;\n'
                b'    }\n'
                b'    sub_0001EA40_gen();\n'
                b'}\n'
                b'\n'
                b'void sub_0001ED10(void)\n'
                b'{\n'
                b'    if (s_hwvideo_owned) {\n'
                b'        GMEM32(0x0075854Cu) = 1u;\n'
                b'        if (GMEM32(0x00758BBCu) && !GMEM32(0x00440B38u)) {\n'
                b'            uint32_t p = GMEM32(0x00451B4Cu);\n'
                b'            if (p) GMEM32(p + 0x404Cu) = 1u;\n'
                b'        }\n'
                b'        *(uint8_t *)((uintptr_t)g_xbox_mem_offset + 0x007584FDu) = 0;\n'
                b'        GMEM32(0x0044AA1Cu) = 0;\n'
                b'        if (GMEM32(0x00440B38u)) {\n'
                b'            GMEM32(0x00440B98u) = 0;\n'
                b'            GMEM32(0x00440B38u) = 0;\n'
                b'        }\n'
                b'        sands_hwvideo_close();\n'
                b'        fprintf(stderr, "[HWVIDEO] %s closed after %.2f s\\n",\n'
                b'                (const char *)((uintptr_t)g_xbox_mem_offset + 0x00758550u), (sands_step_now() - s_hwvideo_opened) / 1e6);\n'
                b'        {\n'
                b'            static int hold = -1;   /* SANDS_LOAD_HOLD: frames, 0 off */\n'
                b'            if (hold < 0) { const char *e = getenv("SANDS_LOAD_HOLD"); hold = e && *e ? atoi(e) : SANDS_HOLD_FRAMES; }\n'
                b'            xbox_FramebufferOverlayExternalHold(\n'
                b'                sands_hold_movie((const char *)((uintptr_t)g_xbox_mem_offset + 0x00758550u)) ? hold : 0);\n'
                b'        }\n'
                b'        s_hwvideo_owned = 0;\n'
                b'        resot_menu_movie(0);\n'
                b'        sands_stall_movie(0);\n'
                b'        g_esp += 4;\n'
                b'        return;\n'
                b'    }\n'
                b'    sub_0001ED10_gen();\n'
                b'    sands_stall_movie(0);\n'
                b'}'
            )
            data = data.replace(hwv_old, hwv_new, 1)
            # Wave B: bit-exact native replacements for top Palace title-thread
            # hotspots (test_geometry.py checks these against the lift):
            # - sub_00058400 (4.9% title): cloth distance-constraint solver
            # - sub_000E0EF0 (3.5% title): 4x4 transform matrix multiply (NEON fast path)
            wave_b_hooks = b"""
#pragma STDC FP_CONTRACT OFF
extern RESOT_TLS uint16_t g_fp_control_word;
extern void sub_000E0EF0_gen(void);
extern void sub_0035244B_gen(void);
extern void sub_00058400_gen(void);
extern void sub_0036CC00_gen(void);
extern RESOT_TLS int g_fp_cmp;
extern RESOT_TLS GuestXmm g_xmm0, g_xmm2, g_xmm3, g_xmm4;

void sub_0035244B(void)
{
    uint8_t *base = (uint8_t *)g_xbox_mem_offset;
    uint32_t pout = *(const uint32_t *)(base + g_esp + 4u);
    uint32_t pdet = *(const uint32_t *)(base + g_esp + 8u);
    uint32_t pm   = *(const uint32_t *)(base + g_esp + 12u);
    const float *m = (const float *)(base + pm);
    float c00, c01, c02, c03, c10, c11, c12, c13;
    float c20, c21, c22, c23, c30, c31, c32, c33, inv;

    /* PC24 retains x87 exponent range, unlike native float. */
    if (!(g_fp_control_word & 0x300u)) { sub_0035244B_gen(); return; }
    g_ebp = g_seh_ebp = g_esp - 4;
    {
        double m00 = m[0],  m01 = m[1],  m02 = m[2],  m03 = m[3];
        double m10 = m[4],  m11 = m[5],  m12 = m[6],  m13 = m[7];
        double m20 = m[8],  m21 = m[9],  m22 = m[10], m23 = m[11];
        double m30 = m[12], m31 = m[13], m32 = m[14], m33 = m[15];

        double s0 = (float)(m11 * m00 - m10 * m01);
        double s1 = (float)(m21 * m00 - m20 * m01);
        double s2 = (float)(m31 * m00 - m30 * m01);
        double s3 = (float)(m21 * m10 - m20 * m11);
        double s4 = (float)(m31 * m10 - m30 * m11);
        double s5 = (float)(m31 * m20 - m30 * m21);

        c33 = (float)((m02 * s3 - m12 * s1) + m22 * s0);
        c32 = (float)((m12 * s2 - m32 * s0) - m02 * s4);
        c31 = (float)((m02 * s5 - m22 * s2) + m32 * s1);
        c30 = (float)((m22 * s4 - m32 * s3) - m12 * s5);

        c23 = (float)((s1 * m13 - s0 * m23) - s3 * m03);
        c22 = (float)((s4 * m03 - s2 * m13) + s0 * m33);
        c21 = (float)((s2 * m23 - s1 * m33) - s5 * m03);
        c20 = (float)((s5 * m13 - s4 * m23) + s3 * m33);

        double t0 = (float)(m02 * m13 - m12 * m03);
        double t1 = (float)(m02 * m23 - m22 * m03);
        double t2 = m02 * m33 - m32 * m03;
        double t3 = m12 * m23 - m22 * m13;
        double t4 = m12 * m33 - m32 * m13;
        double t5 = m22 * m33 - m32 * m23;

        c03 = (float)((t1 * m11 - t0 * m21) - t3 * m01);
        c02 = (float)((t4 * m01 - t2 * m11) + t0 * m31);
        c01 = (float)((t2 * m21 - t1 * m31) - t5 * m01);
        c00 = (float)((t5 * m11 - t4 * m21) + t3 * m31);

        c13 = (float)((t3 * m00 - t1 * m10) + t0 * m20);
        c12 = (float)((t2 * m10 - t0 * m30) - t4 * m00);
        c11 = (float)((m00 * t5 - t2 * m20) + t1 * m30);
        c10 = (float)((t4 * m20 - t3 * m30) - t5 * m10);

        double det = (((double)c03 * m30 + (double)c02 * m20) + (double)c01 * m10) + (double)c00 * m00;
        if (pdet) *(float *)(base + pdet) = (float)det;
        inv = (float)(1.0 / det);
    }
    /* The two pops after _finite leave the high DWORD of its double argument. */
    double arg = inv;
    memcpy(&g_ecx, (const uint8_t *)&arg + 4, 4);
    if (!isfinite(inv)) {
        g_eax = 0;
        g_esp += 16;
        return;
    }
    float *o = (float *)(base + pout);
#if defined(__aarch64__)
    float32x4_t r0 = {c00, c01, c02, c03};
    float32x4_t r1 = {c10, c11, c12, c13};
    float32x4_t r2 = {c20, c21, c22, c23};
    float32x4_t r3 = {c30, c31, c32, c33};
    vst1q_f32(o + 0,  vmulq_n_f32(r0, inv));
    vst1q_f32(o + 4,  vmulq_n_f32(r1, inv));
    vst1q_f32(o + 8,  vmulq_n_f32(r2, inv));
    vst1q_f32(o + 12, vmulq_n_f32(r3, inv));
#else
    o[0]  = c00 * inv; o[1]  = c01 * inv; o[2]  = c02 * inv; o[3]  = c03 * inv;
    o[4]  = c10 * inv; o[5]  = c11 * inv; o[6]  = c12 * inv; o[7]  = c13 * inv;
    o[8]  = c20 * inv; o[9]  = c21 * inv; o[10] = c22 * inv; o[11] = c23 * inv;
    o[12] = c30 * inv; o[13] = c31 * inv; o[14] = c32 * inv; o[15] = c33 * inv;
#endif
    g_eax = pout;
    g_esp += 16;
}

void sub_00058400(void)
{
    uint8_t *base = (uint8_t *)g_xbox_mem_offset;
    if (!(g_fp_control_word & 0x300u)) { sub_00058400_gen(); return; }
    uint32_t obj = g_ebx;
    uint32_t iters = *(const uint32_t *)(base + obj + 0xCu);
    if (!iters) { g_eax = 0; g_esp += 4; return; }
    float half = *(const float *)(base + 0x429354u);
    float eps  = *(const float *)(base + 0x429350u);
    g_xmm4 = (GuestXmm){.f={half}};
    float x0=0, x1=0, x2=0, x3=0;
    int changed = 0;
    for (uint32_t it = 0; it < iters; it++) {
        uint32_t nconstr = *(const uint32_t *)(base + obj + 0x14u);
        uint32_t verts_va = *(const uint32_t *)(base + obj + 0x1Cu);
        uint32_t c_va = *(const uint32_t *)(base + obj + 0x20u);
        for (uint32_t k = 0; k < nconstr; k++, c_va += 12u) {
            uint32_t i0 = *(const uint32_t *)(base + c_va);
            uint32_t i1 = *(const uint32_t *)(base + c_va + 4u);
            uint8_t *p0 = base + (uint32_t)(verts_va + i0 * 0x44u);
            uint8_t *p1 = base + (uint32_t)(verts_va + i1 * 0x44u);
            float *pos0 = (float *)(base + *(const uint32_t *)(p0 + 8u));
            float *pos1 = (float *)(base + *(const uint32_t *)(p1 + 8u));
            float dx = pos1[0] - pos0[0];
            float dy = pos1[1] - pos0[1];
            /* fst (not fstp) keeps the unrounded z difference on the
             * x87 stack for the first multiply. Only then does SSE take over. */
            double z = (double)pos1[2] - pos0[2];
            float dz = (float)z;
            float len = (float)sqrt((z * dz + (double)dy * dy) + (double)dx * dx);
            g_fp_cmp = (len != len || eps != eps) ? 2 : len < eps ? -1 : len > eps;
            g_edx = (uint32_t)(verts_va + i0 * 0x44u);
            if (len > eps) {
                uint32_t f0 = (*(const uint32_t *)p0) & 1u;
                uint32_t f1 = (*(const uint8_t *)p1) & 1u;
                float rest = *(const float *)(base + c_va + 8u);
                g_edx = f0;
                changed = 1;
                float diff = (len - rest) / len;
                if (!f0 && !f1) {
                    float s = diff * half;
                    float ox = dx * s, oy = dy * s, oz = dz * s;
                    pos0[0] = pos0[0] + ox; pos0[1] = pos0[1] + oy; pos0[2] = pos0[2] + oz;
                    pos1[0] = pos1[0] - ox; pos1[1] = pos1[1] - oy; pos1[2] = pos1[2] - oz;
                    x0 = pos1[2]; x1 = ox; x2 = oy; x3 = oz;
                } else if (!f0) {
                    pos0[0] = pos0[0] + dx * diff;
                    pos0[1] = pos0[1] + dy * diff;
                    pos0[2] = pos0[2] + dz * diff;
                    x0 = pos0[0]; x1 = pos0[1]; x2 = pos0[2]; x3 = dx * diff;
                } else {
                    pos1[0] = pos1[0] - dx * diff;
                    pos1[1] = pos1[1] - dy * diff;
                    pos1[2] = pos1[2] - dz * diff;
                    x0 = pos1[2]; x1 = dy * diff; x2 = dz * diff; x3 = dx * diff;
                }
            }
        }
    }
    if (changed) {
        g_xmm0 = (GuestXmm){.f={x0}}; g_xmm1 = (GuestXmm){.f={x1}};
        g_xmm2 = (GuestXmm){.f={x2}}; g_xmm3 = (GuestXmm){.f={x3}};
    }
    g_eax = g_ecx = iters;
    g_esp += 4;
}

void sub_000E0EF0(void)
{
    uint8_t *base = (uint8_t *)g_xbox_mem_offset;
    uint32_t out_va = g_eax;
    uint32_t m1_va = *(const uint32_t *)(base + g_esp + 4u);
    uint32_t m2_va = *(const uint32_t *)(base + g_esp + 8u);
    /* All three are often out of the cache: ask for them at once. */
    __builtin_prefetch(base + m1_va + 0x40u, 1);
    __builtin_prefetch(base + m2_va + 0x40u, 1);
    __builtin_prefetch(base + m1_va, 1);
    __builtin_prefetch(base + m2_va, 1);
    __builtin_prefetch(base + out_va, 1);
    *(uint32_t *)(base + out_va + 0x40u) = 0;
    if ((*(const uint8_t *)(base + m1_va + 0x40u) & 8u) ||
        (*(const uint8_t *)(base + m2_va + 0x40u) & 8u)) {
        sub_000E0EF0_gen();
        return;
    }
    float one = *(const float *)(base + 0x429344u);
    float *a = (float *)(base + m1_va);
    float *b = (float *)(base + m2_va);
#if defined(__aarch64__)
    float32x4_t p[4], q[4], r[4];
    /* The last column is set first. Two matrices that overlap in part take
     * it from memory; otherwise it goes into the registers, which spares a
     * read of a row right after a write into it. */
    int apart = m1_va == m2_va || m1_va - m2_va + 63u > 126u;
    if (apart)
        for (int i = 0; i < 4; i++) {
            float last = i == 3 ? one : 0.0f;
            p[i] = vsetq_lane_f32(last, vld1q_f32(a + 4 * i), 3);
            q[i] = vsetq_lane_f32(last, vld1q_f32(b + 4 * i), 3);
        }
#endif
    a[3] = 0.0f; a[7] = 0.0f; a[11] = 0.0f; a[15] = one;
    b[3] = 0.0f; b[7] = 0.0f; b[11] = 0.0f; b[15] = one;
#if defined(__aarch64__)
    if (!apart)
        for (int i = 0; i < 4; i++) { p[i] = vld1q_f32(a + 4 * i); q[i] = vld1q_f32(b + 4 * i); }
    for (int i = 0; i < 4; i++) {
        float32x4_t row = p[i], s = vmulq_laneq_f32(q[0], row, 0);
        s = vaddq_f32(s, vmulq_laneq_f32(q[1], row, 1));
        s = vaddq_f32(s, vmulq_laneq_f32(q[2], row, 2));
        r[i] = vaddq_f32(s, vmulq_laneq_f32(q[3], row, 3));
    }
    float *o = (float *)(base + out_va);
    for (int i = 0; i < 4; i++) vst1q_f32(o + 4 * i, r[i]);
#else
    float r[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float p0 = a[i*4+0]*b[0+j], p1 = a[i*4+1]*b[4+j], p2 = a[i*4+2]*b[8+j], p3 = a[i*4+3]*b[12+j];
            float s = p0 + p1; s = s + p2; r[i*4+j] = s + p3;
        }
    memcpy(base + out_va, r, sizeof r);
#endif
    uint32_t f = 0;
    if ((*(const uint8_t *)(base + m1_va + 0x40u) & 4u) ||
        (*(const uint8_t *)(base + m2_va + 0x40u) & 4u)) f |= 4u;
#if defined(__aarch64__)
    uint32x4_t at = vreinterpretq_u32_f32(r[3]);
    uint32_t first = vgetq_lane_u32(at, 0);
    if (vmaxvq_u32(vsetq_lane_u32(0, vshlq_n_u32(at, 1), 3))) f |= 2u;
#else
    const uint32_t *out_u = (const uint32_t *)(base + out_va);
    uint32_t first = out_u[12];
    if ((out_u[12] & 0x7FFFFFFFu) || (out_u[13] & 0x7FFFFFFFu) || (out_u[14] & 0x7FFFFFFFu))
        f |= 2u;
#endif
    *(uint32_t *)(base + out_va + 0x40u) = f;
    g_eax = (f & 2) ? f : 0x7fffffffu;
    g_ecx = first;
    g_ebp = g_seh_ebp = g_esp - 4;
    g_xmm0 = (GuestXmm){0};
    g_xmm1 = (GuestXmm){.f={one}};
    g_esp += 4;
}
"""
            data = data + wave_b_hooks
            # XGAssembleShader (11 stdcall arguments): its programs are kept on
            # disk (vsh_cache.h, linux.c). The buffer object is the one the
            # title's own XGCreateBuffer (0x003C9D6E) makes: count, data, size.
            emit(src.relative_to(up).with_name('loadhold.h'), Path(__file__).with_name('loadhold.h').read_bytes())
            emit(src.relative_to(up).with_name('scenes.inc'), Path(__file__).with_name('scenes.inc').read_bytes())
            for name in ('polls.inc', 'd3d.inc', 'kept.h', 'records.h', 'wave.inc', 'grains.inc', 'mesh.inc', 'mesh.h', 'lights.inc', 'water.inc'):
                emit(src.relative_to(up).with_name(name), Path(__file__).with_name(name).read_bytes())
            data = data + b'\n#include "scenes.inc"\n#include "polls.inc"\n#include "wave.inc"\n#include "grains.inc"\n#include "mesh.inc"\n#include "lights.inc"\n#include "water.inc"\n' + pace.text('sot').encode() + b'''
extern void sub_0036B810(void);
extern void sub_0036C990(void);
static void sands_movie_black(void)
{
    /* D3DDevice_Clear(0, NULL, all colour channels, 0, 0, 0); Swap(0). Both stdcall. */
    static const uint32_t clear[6] = { 0, 0, 0xF0u, 0, 0, 0 };
    GuestRegs saved;
    int i;
    regs_save(&saved);
    for (i = 5; i >= 0; i--) { g_esp -= 4; GMEM32(g_esp) = clear[i]; }
    g_esp -= 4; GMEM32(g_esp) = 0x0001E936u;
    sub_0036B810();
    g_esp -= 4; GMEM32(g_esp) = 0;
    g_esp -= 4; GMEM32(g_esp) = 0x0001E93Du;
    sub_0036C990();
    regs_load(&saved);
}

extern void sub_003CDD97_gen(void);
extern void sub_003C9D6E(void);
extern void sub_000CAB30(void);
extern int sands_vsh_enum(uint32_t *key);
/* The generator takes its map of programs and a key. */
static void sands_vsh_generate(uint32_t key)
{
    g_esp -= 4; GMEM32(g_esp) = key;
    g_esp -= 4; GMEM32(g_esp) = 0x007596E4u;
    g_esp -= 4; GMEM32(g_esp) = 0x000CAEA3u;
    sub_000CAB30();
}
static void sands_vsh_all(void)
{
    static int done;
    GuestRegs saved;
    uint32_t key;
    if (done) return;
    done = 1;
    regs_save(&saved);
    if (getenv("SANDS_VSH_ENUM")) {
        while (sands_vsh_enum(&key)) sands_vsh_generate(key);
    }
#ifdef NV097_RESOT_DIRECT_RECIPE
    else {
        extern int sands_warm_generate(void (*make)(uint32_t));
        if (sands_warm_generate(sands_vsh_generate)) d3d_say(NV097_RESOT_DIRECT_RECIPE, 0);
    }
#endif
    regs_load(&saved);
}
extern const uint8_t *sands_vsh_cached(const void *text, uint32_t size, uint32_t *code_size);
extern void sands_vsh_keep(const void *text, uint32_t size, const void *code, uint32_t code_size);
void sub_003CDD97(void)
{
    uint8_t *base = (uint8_t *)g_xbox_mem_offset;
    uint32_t a[11], i, other = 0, code_size = 0, buffer;
    const uint8_t *code;
    sands_vsh_all();
    for (i = 0; i < 11; i++) a[i] = GMEM32(g_esp + 4u + i * 4u);
    /* name, text, size, flags, constants, program, errors, listing, resolver, its data, type */
    for (i = 3; i < 11; i++) if (i != 5) other |= a[i];
    if (other || !a[1] || !a[2] || !a[5]) { sub_003CDD97_gen(); return; }
    if ((code = sands_vsh_cached(base + a[1], a[2], &code_size)) != NULL) {
        uint32_t esp = g_esp;
        g_esp -= 4; GMEM32(g_esp) = a[5];
        g_esp -= 4; GMEM32(g_esp) = code_size;
        g_esp -= 4; GMEM32(g_esp) = 0x003CDDC7u;
        sub_003C9D6E();
        g_esp = esp;
        if ((int32_t)g_eax >= 0) {
            memcpy(base + GMEM32(GMEM32(a[5]) + 4u), code, code_size);
            g_eax = 0;
            g_esp += 48;
            return;
        }
    }
    sub_003CDD97_gen();
    if ((int32_t)g_eax >= 0 && (buffer = GMEM32(a[5])) != 0) {
        uint32_t eax = g_eax;
        sands_vsh_keep(base + a[1], a[2], base + GMEM32(buffer + 4u), GMEM32(buffer + 8u));
        g_eax = eax;
    }
}
'''
        if src.name in ('options.h', 'options_android.c', 'usb_gamepad.c', 'target_hooks.c'):
            data = add_graphics_menu(src.name, data.decode()).encode()
        if src.name == 'target_hooks.c':
            data = hookregs.hooks(uitext.hooks(hidden.hooks(data.decode()))).encode()
            for name in ('hidden.h', 'hidden_title.inc', 'elems.h', 'elems.inc', 'cull.h', 'writetrack.h', 'walk.inc', 'text_size.inc', 'menu_middle.inc'):
                emit(src.relative_to(up).with_name(name), Path(__file__).with_name(name).read_bytes())
        if src.name == 'resot_hd_font.h':
            text = data.decode()
            first, last = '#if RESOT_RUNTIME_DEMO\n#include "../../../../game/', '_xbox_retail.h"\n#endif\n'
            match = 'static int resot_hd_font_match(const uint32_t *px, uint32_t w, uint32_t h)\n{\n'
            if text.count(first) != 1 or text.count(last) != 1 or text.count(match) != 1:
                raise ValueError('Unexpected HD font')
            text = replace(text, first, last).replace(last, '')
            data = text.replace(match, match + '    return 0; /* Sands: the letters on the disc */\n').encode()
        if src.name == 'nv2a_pb_exec.c':
            data = hotpaths.edit(data, b'        uint32_t at = dma_resolve(param & 0x00FFFFFFu);',
                                 b'        extern uint32_t sands_d3d_report(uint32_t);\n'
                                 b'        uint32_t at = sands_d3d_report(param);\n'
                                 b'        if (!at) break;')
            # One command after the assembler finishes. No polling in play.
            old = b'    case NV097_RESOT_DIRECT_RUN:'
            if data.count(old) != 1:
                raise ValueError('Unexpected direct command switch')
            data = data.replace(old, b'#ifdef NV097_RESOT_DIRECT_RECIPE\n'
                                b'    case NV097_RESOT_DIRECT_RECIPE: sands_warm_generated(); break;\n#endif\n' + old)
            data = depth_offset.execute(direct.methods(hidden.decoder(direct.indices(hotpaths.texture_registers(data.decode()))))).encode()
            # RE-SoT: fixed-size copies inline on Cortex-A35, including the
            # 12-byte float3 case. Never read an unused fourth component.
            # Also replace 4x fdiv/255 in fetch_planned with a bit-exact LUT
            # and skip diagnostic
            # per-draw work (note_texture_use, gate_probe_draw mutex, bring-up
            # fetch_attr) on the hardware path when no diagnostic is active.
            text = data.decode()
            old_gp = 'static struct { uint32_t start, stride, hits, printed; } s_gate_draw_probe[4]; /* door leaves, curtains */'
            if text.count(old_gp) != 1:
                raise ValueError('Unexpected gate probe decl')
            text = text.replace(old_gp, old_gp + '\nstatic volatile LONG s_gate_probe_any;', 1)
            old_gpr = '    if (s_gate_draw_probe[index].start != data || s_gate_draw_probe[index].stride != stride) {'
            if text.count(old_gpr) != 1:
                raise ValueError('Unexpected gate probe range')
            text = text.replace(old_gpr, '    if (data) InterlockedExchange(&s_gate_probe_any, 1);\n' + old_gpr, 1)
            old_gpd = 'static uint32_t gate_probe_draw(void)\n{\n    uint32_t at, leaf=4, matched=4, hit=0;\n    if (s_gpu.inline_active || !s_gpu.idx_count) return 4;'
            if text.count(old_gpd) != 1:
                raise ValueError('Unexpected gate_probe_draw')
            text = text.replace(old_gpd,
                'static uint32_t gate_probe_draw(void)\n{\n    uint32_t at, leaf=4, matched=4, hit=0;\n'
                '    if (!s_gate_probe_any || s_gpu.inline_active || !s_gpu.idx_count) return 4;', 1)
            old_fa = '    {\n        float p[4];\n        if (fetch_attr(&s_gpu.attr[0], s_gpu.idx[0], p)) {'
            if text.count(old_fa) != 1:
                raise ValueError('Unexpected bring-up fetch_attr')
            text = text.replace(old_fa, '    if (!hw_active()) {\n        float p[4];\n        if (fetch_attr(&s_gpu.attr[0], s_gpu.idx[0], p)) {', 1)
            text = text.replace(
                'static void note_texture_use(void)\n{\n    int i;\n\n    if (!s_gpu.texs[0].valid)\n        return;',
                'static void note_texture_use(void)\n{\n    static int active = -1;\n    int i;\n'
                '    if (active < 0) active = (getenv("RECOMP_TEX_DUMP") != NULL || getenv("RECOMP_TEX_DUMP_EVERY") != NULL);\n'
                '    if (!active || !s_gpu.texs[0].valid)\n        return;', 1)
            text = text.replace(
                'static inline void fetch_planned(const FetchPlan *p, uint32_t index, float out[4])\n{',
                'static float sands_u8_unit[256];\n'
                '__attribute__((constructor)) static void sands_u8_unit_init(void)\n{\n'
                '    for (uint32_t i = 0; i < 256; i++) sands_u8_unit[i] = (float)i / 255.0f;\n}\n'
                'static inline void fetch_planned(const FetchPlan *p, uint32_t index, float out[4])\n{', 1)
            text = text.replace(
                '    case FETCH_COLOR:\n'
                '        out[0] = (float)s[2] / 255.0f;\n'
                '        out[1] = (float)s[1] / 255.0f;\n'
                '        out[2] = (float)s[0] / 255.0f;\n'
                '        out[3] = (float)s[3] / 255.0f;\n'
                '        return;',
                '    case FETCH_COLOR:\n'
                '        out[0] = sands_u8_unit[s[2]];\n'
                '        out[1] = sands_u8_unit[s[1]];\n'
                '        out[2] = sands_u8_unit[s[0]];\n'
                '        out[3] = sands_u8_unit[s[3]];\n'
                '        return;', 1)
            text = text.replace(
                '    case FETCH_UBYTE:\n'
                '        for (i = 0; i < p->size; i++)\n'
                '            out[i] = (float)s[i] / 255.0f;\n'
                '        return;\n'
                '    case FETCH_SHORTN:\n'
                '        for (i = 0; i < p->size; i++)\n'
                '            out[i] = (float)((const int16_t *)s)[i] / 32767.0f;\n'
                '        return;',
                '    case FETCH_UBYTE:\n'
                '        for (i = 0; i < p->size; i++)\n'
                '            out[i] = sands_u8_unit[s[i]];\n'
                '        return;\n'
                '    case FETCH_SHORTN:\n'
                '        for (i = 0; i < p->size; i++)\n'
                '            out[i] = (float)((const int16_t *)s)[i] / 32767.0f;\n'
                '        return;', 1)
            text = replace(text, '    case FETCH_FLOAT:\n        out[1] = out[2] = 0.0f;',
                           '    default:', """    case FETCH_FLOAT:
        out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        switch (p->size) {
            case 4: memcpy(out, s, 16); break;
            case 3: memcpy(out, s, 12); break;
            case 2: memcpy(out, s, 8); break;
            case 1: memcpy(out, s, 4); break;
        }
        return;
""")
            # The inline layout and all three decoders must agree on field widths.
            a = text.index('enum { FETCH_VALUE, FETCH_COLOR,')
            b = text.index('} FetchPlan;', a) + len('} FetchPlan;')
            decl = text[a:b] + '\n#define SANDS_VFETCH_HAS_PLAN\n#include "sands_vfetch_neon.h"\n'
            text = text[:a] + text[b:]
            for old, new in (
                ('static int fetch_attr(', decl + '\nstatic int fetch_attr('),
                ('if (at + 4 > (size_t)s_gpu.inline_count * 4)',
                 'if (at + sands_attr_bytes(a->type, a->size) > (size_t)s_gpu.inline_count * 4)'),
                ('if (p->limit && at + 4 > p->limit)', 'if (p->limit && !sands_vfetch_fits(p, index))'),
            ):
                if text.count(old) != 1:
                    raise ValueError(f'Unexpected vertex decoder at {old!r}')
                text = text.replace(old, new)
            # No natural alignment guarantee for float, short or packed fields.
            a = text.index('static int fetch_attr(')
            b = text.index('\n}', text.index('static inline void fetch_planned(', a))
            fetch = text[a:b]
            for old, new, count in (
                ('out[i] = ((const float *)p)[i];', 'memcpy(out + i, p + 4*i, 4);', 1),
                *((f'((const int16_t *){src})[i]', f'sands_vfetch_i16({src} + 2*i)', 2) for src in 'ps'),
                *((f'uint32_t v = *(const uint32_t *){src};', f'uint32_t v; memcpy(&v, {src}, 4);', 1) for src in 'ps'),
            ):
                if fetch.count(old) != count:
                    raise ValueError(f'Unexpected vertex read at {old!r}')
                fetch = fetch.replace(old, new)
            text = text[:a] + fetch + text[b:]
            text = replace(text, '        switch (s_gpu.attr[a].type) {\n        case 0:  bytes = 4;',
                           '        s_gpu.attr[a].offset = off;',
                           '        bytes = sands_attr_bytes(s_gpu.attr[a].type, s_gpu.attr[a].size);\n')
            data = text.encode()
        if src.name == 'nv2a_hw_d3d11.inc':
            # RE-SoT: the texture change check samples the same words with four
            # CRC chains (resident.h) instead of one serial FNV multiply chain.
            fnv = (b'    uint32_t h = 2166136261u;\n'
                   b'    for (i = 0; i < n; i += step)\n'
                   b'        h = (h ^ ((const uint32_t *)p)[i]) * 16777619u;\n')
            if data.count(fnv) != 1 or data.count(b'static uint32_t hw_tex_hash(const Texture *t)\n') != 1:
                raise ValueError('Unexpected texture hash')
            data = data.replace(fnv, b'    uint32_t h = sands_sample_digest((const uint32_t *)p, n, step);\n')
            data = data.replace(b'static uint32_t hw_tex_hash(const Texture *t)\n',
                                b'#include "resident.h"\nstatic uint32_t hw_tex_hash(const Texture *t)\n')
            data = fastps.d3d11(level.d3d11(followup.d3d11(add_granular_gfx_d3d11(data.decode())))).encode()
            emit(src.parent.relative_to(up) / 'glow_dce.h', Path(__file__).with_name('glow_dce.h').read_bytes())
        if src.name == 'resot_geometry_cache.h':
            text = data.decode()
            text = '/* Ring cache with full-span digests. */\n' + text[text.index('#ifndef RESOT_GEOMETRY_CACHE_H'):]
            text = text.replace('uint8_t *source;', 'uint64_t vertex_digest, index_digest;')
            text = replace(text, '    uint32_t capacity;', '} ResotGeometryEntry;')
            text = replace(text, 'static inline int resot_geometry_match(', '#endif',
                           Path(__file__).with_name('geometry_digest.inc').read_text())
            data = hotpaths.geometry(text.replace('compares every byte', 'digests every byte')).encode()
        if src.name == 'resot_native_translate.h':
            emit(src.parent.relative_to(up) / 'uniforms.h', Path(__file__).with_name('uniforms.h').read_bytes())
            data = hotpaths.translator(data.decode()).encode()
        if src.name == 'nv2a_hw_native.inc':
            data = data.replace(b'ng_##entry##_dxbc, sizeof ng_##entry##_dxbc,', b'NULL, 0,')
            data = replace(data.decode(), '    s_ng.device = resot_native_device(',
                           '    fprintf(stderr,"[HW native] GPU:',
                           '    extern SDL_GPUDevice *sands_device;\n    s_ng.device = sands_device;\n').encode()
            text = data.decode().replace('NG_RES_VB_BYTES (64u<<20)', 'NG_RES_VB_BYTES (16u<<20)')
            text = text.replace('NG_RES_IB_BYTES (16u<<20)', 'NG_RES_IB_BYTES (4u<<20)')
            text = text.replace('*texture_transfer;\n    uint32_t texture_transfer_size;',
                                '*texture_transfer[20];')
            text = replace(text, '    /* RE-SoT: avoid a driver allocation/release for every texture',
                           '    mapped = SDL_MapGPUTransferBuffer(s_ng.device, transfer, true);',
                           Path(__file__).with_name('upload.inc').read_text())
            text = text.replace('if (s_ng.texture_transfer) SDL_ReleaseGPUTransferBuffer(s_ng.device,s_ng.texture_transfer);',
                                'for (i=0;i<20;i++) if (s_ng.texture_transfer[i])\n'
                                '            SDL_ReleaseGPUTransferBuffer(s_ng.device,s_ng.texture_transfer[i]);')
            if 's_ng.texture_transfer)' in text or 'texture_transfer_size' in text:
                raise ValueError('Unexpected transfer buffer layout')
            text = add_composite(text)
            text = add_counter(add_queued_clears(add_async_encode(add_pass_order(add_write_tracking(add_resident_digest(text))))))
            text = add_cpu_fast_paths(add_granular_gfx_native(add_transfer_size_classes(add_stutter_opts(add_half_bloom(add_prewarm(add_texture_memo(add_surface_hash(add_frame_log(text)))))))))
            for name in ('texture16.h', 'texture_formats.inc', 'pso_policy.h', 'nowait.h', 'nowait.inc'):
                emit(src.parent.relative_to(up) / name, Path(__file__).with_name(name).read_bytes())
            text = psflags.native(textrack.native(faint.native(uitext.native(hidden.native(level.native(fastps.native(followup.native(text))))))))
            late = hotpaths.edit(Path(__file__).with_name('late_pass.inc').read_bytes(),
                                 b'sands_late_apply(&s_late.pass[k]);', b'sands_room_apply(k);')
            emit(src.parent.relative_to(up) / 'late_pass.inc', late)
            for name in ('discard.h', 'followup.inc', 'fast_ps.h', 'fast_ps.inc', 'border.h', 'border.inc', 'composite.inc', 'screen_copy.h', 'screen_copy.inc', 'level.h', 'level.inc', 'hidden.h', 'hidden.inc', 'ui_sheet.h', 'ui_sheet.inc', 'faint.h', 'faint.inc', 'cull.h', 'cull.inc', 'elems.h', 'textrack.inc', 'ps_flags.h'):
                emit(src.parent.relative_to(up) / name, Path(__file__).with_name(name).read_bytes())
            for name in ('compact.h', 'ring_tags.h'):
                emit(src.parent.relative_to(up) / name, Path(__file__).with_name(name).read_bytes())
            text = compact.native(hotpaths.small_programs(hotpaths.textures(hotpaths.uniforms(text))))
            data = depth_offset.native(hotpaths.ring(text)).encode()
        if src.name == 'target.h' and sub == target:
            data = re.sub(rb'(#define RESOT_XBE_SHA256\s+")[0-9A-F]{64}',rb'\g<1>'+digest.encode(),data)
        if src.name == 'input_android.c':
            data = b'#include <stdio.h>\n#include <stdlib.h>\n' + data
            text = bindings.pad(data.decode().replace('#include <jni.h>', ''))
            text = replace(text, 'JNIEXPORT jint', 'static SDL_Gamepad *s_pads')
            # Latch quick gamepad button taps so low-FPS menu/gameplay polls
            # never miss a press+release that happened between two polls.
            text = text.replace(
                'static SDL_Mutex *s_pad_lock;',
                'static SDL_Mutex *s_pad_lock;\nstatic uint32_t s_pad_latched[XBOX_MAX_CONTROLLERS];', 1)
            text = text.replace(
                '    case SDL_EVENT_GAMEPAD_REMOVED:\n'
                '        SDL_LockMutex(s_pad_lock); close_pad(e->gdevice.which); SDL_UnlockMutex(s_pad_lock);\n'
                '        break;',
                '    case SDL_EVENT_GAMEPAD_REMOVED:\n'
                '        SDL_LockMutex(s_pad_lock); close_pad(e->gdevice.which); SDL_UnlockMutex(s_pad_lock);\n'
                '        break;\n'
                '    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:\n'
                '        if (e->gbutton.button < 32) {\n'
                '            int i;\n'
                '            if (s_pad_lock) SDL_LockMutex(s_pad_lock);\n'
                '            for (i = 0; i < XBOX_MAX_CONTROLLERS; i++)\n'
                '                if (s_pads[i] && SDL_GetGamepadID(s_pads[i]) == e->gbutton.which)\n'
                '                    s_pad_latched[i] |= 1u << e->gbutton.button;\n'
                '            if (s_pad_lock) SDL_UnlockMutex(s_pad_lock);\n'
                '        }\n'
                '        break;', 1)
            text = text.replace(
                '        for (b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; b++)\n'
                '            if (SDL_GetGamepadButton(c, (SDL_GamepadButton)b)) bits |= 1u << b;',
                '        for (b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; b++)\n'
                '            if (SDL_GetGamepadButton(c, (SDL_GamepadButton)b)) bits |= 1u << b;\n'
                '        bits |= s_pad_latched[port];\n'
                '        s_pad_latched[port] = 0;', 1)
            data = text.encode()
        if src.name == 'recomp_manual.c':
            data = b'#include <stddef.h>\n' + data
            eflags = b'#if defined(_MSC_VER)\n__declspec(thread) uint32_t g_recomp_eflags = 0x00000202u;\n#else\n__thread uint32_t g_recomp_eflags = 0x00000202u;\n#endif\n'
            if data.count(eflags) != 1:
                raise ValueError('Unexpected EFLAGS definition')
            data = data.replace(eflags, b'/* g_recomp_eflags: in the guest register file (sands_regs.inc). */\n')
        if src.name == 'kernel_bridge.c':
            data = track_open.bridge(polls.timers(direct.protect(followup.bridge(data.decode())))).encode()
            emit(src.relative_to(up).with_name('timer_wait.h'), Path(__file__).with_name('timer_wait.h').read_bytes())
        if src.name == 'xbox_memory_layout.c':
            data = track_open.layout(add_kick_history(add_register_file(data.decode()))).encode()
        if src.name == 'apu_vp.c':
            base = apu.add_apu_vp_fast(data.decode())
            data = (apu.optimize(base) if apu_fast else base).encode()
            for name, body in apu.extras(base, apu_fast):
                path = src.parent.relative_to(up) / name
                if apu_fast:
                    emit(path, body)
                else:
                    (out / path).unlink(missing_ok=True)
        if src.name == 'fb_present.c':
            data = add_limit_due(add_overlay_pick(data.decode())).encode()
        if src.name == 'nv2a_direct.h':
            data = hotpaths.edit(data, b'} NvDirectDraw;', b'    SandsIndexHash ring;       /* executor only, for the immutable indices */\n} NvDirectDraw;')
            if use_recipe() and not (local / 'pgo/vertex-programs.bin').exists():
                data += b'\n#define NV097_RESOT_DIRECT_RECIPE 0x1F78\n'
            old = b'    uint32_t generation;      /* resident store generation, 0 = never stored */\n'
            if data.count(old) != 1:
                raise ValueError('Unexpected NvDirectResident layout')
            data = data.replace(old, old + b'    uint32_t segment;         /* Sands: scan serial it was last checked in */\n'
                                b'    SandsTracked track;       /* Sands: whether its pages are closed (writetrack.h) */\n')
            data = data.replace(b'typedef struct {\n    ResotGeometryKey key;', b'#include "writetrack.h"\ntypedef struct {\n    ResotGeometryKey key;', 1)
        if src.name == 'nv2a_direct.inc':
            text = depth_offset.direct_inc(direct.state(direct.optimize(add_direct_payload(data.decode()))))
            where = '/* Only while the executor still has submitted work:'
            text = hotpaths.edit(text, where, '#include "pb_lost.inc"\n' + where)
            text = hotpaths.edit(text, '    if (!s_records_writer) {\n',
                                 '    if (__builtin_expect(__atomic_load_n(&s_pb_replay, __ATOMIC_ACQUIRE), 0)) sands_pb_recover();\n'
                                 '    if (!s_records_writer) {\n')
            data = text.encode()
        if src.name == 'kernel_file.c':
            # read() cannot store into pages closed by writetrack.h.
            old = b'    ssize_t n = read(fd, Buffer, Length);\n'
            if data.count(old) != 1:
                raise ValueError('Unexpected NtReadFile')
            data = data.replace(old, b'    sands_track_io_begin(&g_sands_track, Buffer, Length);\n'
                                b'    sands_track_io_begin(&g_sands_heap_track, Buffer, Length);\n' + old +
                                b'    { int e = errno; sands_track_io_end(&g_sands_heap_track);\n'
                                b'      sands_track_io_end(&g_sands_track); errno = e; }\n')
            data = data.replace(b'#include "kernel.h"\n', b'#include "kernel.h"\n#include "writetrack.h"\n', 1)
            data = add_partition_volume(data.decode()).encode()
        if src.name == 'kernel_path.c':
            text = data.decode()
            old = 'static char s_game_dir[MAX_PATH];\n'
            if text.count(old) != 1:
                raise ValueError('Unexpected s_game_dir in kernel_path.c')
            text = text.replace(old, old + 'const char *xbox_path_get_game_dir(void) { return s_game_dir; }\n', 1)
            data = add_partitions(text).encode()
        if src.name == 'nv2a_pb_scan.c':
            # Wave E: keep recent-word ring L1-resident (2 KB instead of 262 KB,
            # which exceeded Cortex-A35's 128 KB L2 cache on every packet header).
            text = data.decode()
            if text.count('#define PB_RECENT_WORDS 32768u') != 1:
                raise ValueError('Unexpected PB_RECENT_WORDS')
            text = text.replace('#define PB_RECENT_WORDS 32768u', '#define PB_RECENT_WORDS 256u', 1)
            # Tell a title that waits for room how far the walk has got
            # (pb_ring.h). Between commands nothing points into the ring.
            old = '    while (va != put_va && words < 0x100000u) {\n        uint32_t w;\n'
            if text.count(old) != 1:
                raise ValueError('Unexpected pb_scan_to')
            text = text.replace(old, '    extern void sands_pb_progress(uint32_t);\n    uint32_t told = va;\n' + old)
            # Never publish an out-of-bounds jump as the reader's position.
            where = '        w = *(const uint32_t *)(mem + va);\n        s_recent_words[s_recent_word].va = va;'
            text = hotpaths.edit(text, where, '        if (va - told >= SANDS_PB_STEP) sands_pb_progress(told = va);\n' + where)
            text = hotpaths.pb_losses(text)
            data = direct.scan(text.replace('static void pb_scan_to(', '#include "pb_ring.h"\nstatic void pb_scan_to(', 1)).encode()
        if src.name == 'guest_vmem.c':
            # Wave E: exact generation-tagged span cache in guest_vmem_query()
            # (was 0.70% of all 4 cores scanning 4 KB pages linearly).
            text = data.decode()
            for old, new in [
                ('static SRWLOCK s_lock = SRWLOCK_INIT;\n',
                 'static SRWLOCK s_lock = SRWLOCK_INIT;\n'
                 'static uint32_t s_vmem_gen = 1;\n'
                 'static struct { uint32_t start, end, gen; guest_page_t page; } s_qcache[16];\n'
                 'static uint32_t s_qcache_next;\n'),
                ('        handled = allocate_locked(base, size, alloc_type, protect, status);\n'
                 '    }\n'
                 '    ReleaseSRWLockExclusive(&s_lock);',
                 '        handled = allocate_locked(base, size, alloc_type, protect, status);\n'
                 '    }\n'
                 '    if (handled) s_vmem_gen++;\n'
                 '    ReleaseSRWLockExclusive(&s_lock);'),
                ('    handled = free_locked(base, size, free_type, status);\n'
                 '    ReleaseSRWLockExclusive(&s_lock);',
                 '    handled = free_locked(base, size, free_type, status);\n'
                 '    if (handled) s_vmem_gen++;\n'
                 '    ReleaseSRWLockExclusive(&s_lock);'),
                ('    AcquireSRWLockExclusive(&s_lock);\n'
                 '    start = address & ~(VMEM_PAGE - 1);\n'
                 '    first = s_pages[page_index(start)];\n'
                 '    end = start + VMEM_PAGE;\n'
                 '    while (end < s_top) {\n'
                 '        const guest_page_t *next = &s_pages[page_index(end)];\n'
                 '        if (next->owner != first.owner || next->state != first.state ||\n'
                 '            next->protect != first.protect)\n'
                 '            break;\n'
                 '        end += VMEM_PAGE;\n'
                 '    }\n'
                 '    ReleaseSRWLockExclusive(&s_lock);',
                 '    AcquireSRWLockExclusive(&s_lock);\n'
                 '    start = address & ~(VMEM_PAGE - 1);\n'
                 '    {\n'
                 '        int hit = 0;\n'
                 '        for (uint32_t ci = 0; ci < 16; ci++) {\n'
                 '            if (s_qcache[ci].gen == s_vmem_gen && start >= s_qcache[ci].start && start < s_qcache[ci].end) {\n'
                 '                first = s_qcache[ci].page;\n'
                 '                end = s_qcache[ci].end;\n'
                 '                hit = 1;\n'
                 '                break;\n'
                 '            }\n'
                 '        }\n'
                 '        if (!hit) {\n'
                 '            first = s_pages[page_index(start)];\n'
                 '            end = start + VMEM_PAGE;\n'
                 '            while (end < s_top) {\n'
                 '                const guest_page_t *next = &s_pages[page_index(end)];\n'
                 '                if (next->owner != first.owner || next->state != first.state ||\n'
                 '                    next->protect != first.protect)\n'
                 '                    break;\n'
                 '                end += VMEM_PAGE;\n'
                 '            }\n'
                 '            s_qcache[s_qcache_next & 15u].start = start;\n'
                 '            s_qcache[s_qcache_next & 15u].end = end;\n'
                 '            s_qcache[s_qcache_next & 15u].gen = s_vmem_gen;\n'
                 '            s_qcache[s_qcache_next & 15u].page = first;\n'
                 '            s_qcache_next++;\n'
                 '        }\n'
                 '    }\n'
                 '    ReleaseSRWLockExclusive(&s_lock);'),
            ]:
                if text.count(old) != 1:
                    raise ValueError(f'Unexpected guest_vmem.c anchor {old[:50]!r}')
                text = text.replace(old, new, 1)
            data = direct.heap(text).encode()
        if src.name == 'main_android.c':
            text = data.decode().replace('#include <jni.h>', '').replace('#include <SDL3/SDL_main.h>', '')
            text = text.replace('#include <android/log.h>', '#define __android_log_print(level,tag,...) fprintf(stderr,__VA_ARGS__)')
            text = replace(text, 'JNIEXPORT void', 'int resot_android_effective_frame_limit')
            text = replace(text, '    JNIEnv *env', 'static uintptr_t s_profile_pc', '    (void)fps;\n}\n')
            text = replace(text, '#if RESOT_RUNTIME_RETAIL\n    {\n        size_t selected_size', '    if (strcmp(hex, RESOT_XBE_SHA256)')
            text = text.replace('#endif\n    *out_data = data;', '    *out_data = data;')
            text = text.replace('int SDL_main(', 'int main(').replace('static recompilation (Android)', 'static recompilation (Linux AArch64)')
            if text.count('int main(') != 1:
                raise ValueError('Unexpected Android main layout')
            text = quiet.change(text, '    s_profile_role = 1;\n',
                                '    s_profile_role = 1;\n'
                                '    { extern void sands_stall_init(void); sands_stall_init(); }\n')
            text = text.replace('static struct sigaction s_old_segv',
                                '#include "../../third_party/xboxrecomp/src/kernel/writetrack.h"\nstatic struct sigaction s_old_segv', 1)
            old = '    ucontext_t *uc = (ucontext_t *)uctx;\n\n'
            if text.count(old) != 1:
                raise ValueError('Unexpected fault handler')
            text = text.replace(old, old + '    /* Sands: the first store to a page of unchanged vertices. */\n'
                                '    if (sig == SIGSEGV && (sands_track_fault(&g_sands_track, fault) ||\n'
                                '                           sands_track_fault(&g_sands_heap_track, fault))) return;\n')
            text = text.replace('int main(', '''// Select + Start quits only after a second held together. A quick press of
// both (pause, skipping a film) used to end the game without a word.
static void sands_quit_check(SDL_JoystickID which, Uint64 *at)
{
    SDL_Gamepad *pad;
    if (!*at) return;
    pad = SDL_GetGamepadFromID(which);
    if (!pad || !SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK) ||
        !SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START)) {
        *at = 0;
    } else if (SDL_GetTicks() >= *at) {
        fprintf(stderr, "[SANDS] Select + Start held: exiting\\n");
        extern void sands_flush_profile(void);
        sands_flush_profile();
        fflush(NULL);
        _exit(0);
    }
}

int main(''')
            text = text.replace('    /* The window\'s events: input, and the activity\'s lifecycle. */\n',
                                '    /* The window\'s events: input, and the activity\'s lifecycle. */\n'
                                '    SDL_JoystickID sands_quit_pad = 0;\n    Uint64 sands_quit_at = 0;\n')
            text = text.replace('            resot_android_input_event(&event);', '''            if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
                static SDL_JoystickID device;
                static unsigned held;
                unsigned bit = event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK ? 1 :
                               event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK ? 2 : 0;
                if (device != event.gbutton.which) {
                    held = 0;
                    device = event.gbutton.which;
                }
                if (event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
                    if (held == 3 && bit) {
                        extern void sands_toggle_counter(void);
                        sands_toggle_counter();
                    }
                    held &= ~bit;
                }
                else held |= bit;
            }
            if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                SDL_Gamepad *pad = SDL_GetGamepadFromID(event.gbutton.which);
                if (pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK) &&
                    SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START)) {
                    sands_quit_pad = event.gbutton.which;
                    sands_quit_at = SDL_GetTicks() + 1000;
                }
            }
            resot_android_input_event(&event);
            sands_quit_check(sands_quit_pad, &sands_quit_at);''')
            if text.count('        if (!s_game_running) {') != 1:
                raise ValueError('Unexpected Android event loop')
            text = text.replace('while (SDL_WaitEventTimeout(&event, 8)) {',
                                'while (SDL_PollEvent(&event)) {')
            text = text.replace('        if (!s_game_running) {',
                                '        { extern int sands_watch_screen(void); SDL_Delay(sands_watch_screen() ? 100 : 8); }\n'
                                '        sands_quit_check(sands_quit_pad, &sands_quit_at);\n'
                                '        if (!s_game_running) {')
            close = ('                fprintf(stderr, "  [FBWIN] close requested; exiting game process\\n");\n'
                     '                fflush(stderr);\n                _exit(0);')
            if text.count(close) != 1:
                raise ValueError('Unexpected Android close path')
            text = text.replace(close, '                fprintf(stderr, "  [FBWIN] close requested; exiting game process\\n");\n'
                                       '                fflush(stderr);\n'
                                       '                { extern void sands_flush_profile(void); sands_flush_profile(); }\n'
                                       '                _exit(0);')
            if text.count('    if (!SDL_Init(SDL_INIT_VIDEO') != 1:
                raise ValueError('Unexpected SDL startup')
            text = text.replace('    if (!SDL_Init(SDL_INIT_VIDEO',
                                '    { extern void sands_panel_start(void); sands_panel_start(); }\n'
                                '    if (!SDL_Init(SDL_INIT_VIDEO')
            text = text.replace('s_window = SDL_CreateWindow("reSOT - " RESOT_TARGET_NAME, 0, 0,',
                                's_window = SDL_CreateWindow(RESOT_TARGET_NAME, 640, 480,')
            text = text.replace('    xbox_FramebufferAndroidSetWindow(s_window);',
                                '    extern int sands_init_gpu(SDL_Window *);\n'
                                '    if (!sands_init_gpu(s_window)) return 1;\n'
                                '    xbox_FramebufferAndroidSetWindow(s_window);')
            text = text.replace('SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "reSOT", message, s_window);','/* Logged to stderr. */')
            data = text.encode()
        if src.name in direct3d.FILES and 'xbox-demo' not in src.parts:
            data = direct3d.FILES[src.name](data.decode()).encode()
        if src.name == 'nv2a_vsh_interp.c':
            # linux.c packs programs with its own interpreter, even while the executor draws.
            names = set(re.findall(rb'\bnv2a_vsh_\w+(?=\()', data + Path(__file__).with_name('vsh_place.inc').read_bytes()))
            emit(src.relative_to(up).with_name('recipe_vsh.inc'),
                 b''.join(b'#define ' + name + b' sands_' + name + b'\n' for name in sorted(names)) +
                 b'#include "nv2a_vsh_interp.c"\n')
        if src.name in mesh.FILES and 'xbox-demo' not in src.parts:
            data = mesh.FILES[src.name](data.decode()).encode()
        if src.name in lists.FILES and 'xbox-demo' not in src.parts:
            data = lists.FILES[src.name](data.decode()).encode()
        if src.name in moving.FILES and 'xbox-demo' not in src.parts:
            data = moving.FILES[src.name](data.decode()).encode()
        if src.name in cull.FILES and 'xbox-demo' not in src.parts:
            data = cull.FILES[src.name](data.decode()).encode()
        if src.name in pcpool.FILES and 'xbox-demo' not in src.parts:
            data = pcpool.FILES[src.name](data.decode()).encode()
        if src.name == 'resot_native_combiner.h':
            data = psflags.combiner(data.decode()).encode()
        if src.name in quiet.FILES:
            data = quiet.FILES[src.name](data.decode()).encode()
        emit(src.relative_to(up), data)
for name in ['check-hlsl.py', 'native-vertex-source.py', 'build-native-shaders.py']:
    text = (up/'tools'/name).read_text()
    if name == 'build-native-shaders.py':
        composite = Path(__file__).with_name('composite.hlsl').read_text()
        if os.environ.get('SANDS_FP16_PS', '1') != '0':
            emit('tools/fp16_shaders.py', Path(__file__).with_name('fp16_shaders.py').read_bytes())
            text = text.replace(
                '    src.write_text(hlsl,',
                f'    hlsl += {composite!r}\n'
                '    import fp16_shaders\n'
                '    hlsl = fp16_shaders.relax_ps_hlsl(hlsl)\n'
                '    src.write_text(hlsl,')
            text = text.replace('"-Wno-ignored-attributes",', '"-Wno-ignored-attributes", "-Wno-conversion",')
        else:
            text = text.replace('    src.write_text(hlsl,', f'    hlsl += {composite!r}\n    src.write_text(hlsl,')
        text = text.replace('entries = check.ENTRIES + [', 'entries = check.ENTRIES + [("ps_pair", "ps_4_0"), ("ps_quad", "ps_4_0"), '
                            '("ps_pair_plain", "ps_4_0"), ("ps_quad_plain", "ps_4_0"), ("ps_sum", "ps_4_0"), '
                            '("ps_level", "ps_4_0"), ("ps_bright", "ps_4_0"), ("ps_far", "ps_4_0"), ')
        text = psflags.shaders(fastps.shaders(text, Path(__file__).with_name('fast_ps.hlsl').read_text()))
        emit('tools/psflags.py', Path(__file__).with_name('psflags.py').read_bytes())
        text = text.replace('fxc = ctypes.WinDLL("d3dcompiler_47.dll")', 'fxc = None')
        text = text.replace('for fmt in ("dxbc", "spirv"):', 'for fmt in ("spirv",):')
    emit('tools/'+name,text.encode())
cmake = (up/'port/android/CMakeLists.txt').read_text()
if apu_fast:
    cmake = apu.change(cmake, '${RT}/apu/apu_vp.c', '${RT}/apu/apu_vp.c ${RT}/apu/apu_capture.c')
emit('runtime.cmake', (cmake[cmake.index('set(RUNTIME_SOURCES'):cmake.index('# What the Windows host')]).encode())

# RE-SoT: lifted routines whose x87 stack and frame slots live in host locals
# (localize.py). Each is compiled next to the original on this machine and
# compared over random and special inputs first; a difference stops here.
# (file, routine, callees it may call, harness inputs)
LOCALIZED = [
    # D3DXMatrixInverse by its shape: (out, determinant, in), 2x2 minors and
    # a _finite check of 1/det (sub_003496CC). About 10% of the title thread.
    ('xdk/libc/libc_0001.c', 'sub_0035244B', ['sub_003496CC'], 'matrix_inputs.c'),
]


# Lifted files whose APU register accesses at constant addresses call the
# APU model directly (apu_mmio.h) instead of faulting.
APU_DIRECT = {'xdk/dsound/dsound_0000.c': 20, 'xdk/dsound/dsound_0001.c': 233, 'xdk/xpp/xpp_0000.c': 1}


def apu_direct(sources):
    gen = local / 'lift/gen'
    const = r'(-?\d+|0x[0-9A-Fa-f]+u?)'
    def apu(text):
        value = int(text.rstrip('u'), 0) & 0xFFFFFFFF
        return 0xFE800000 <= value < 0xFE880000
    for rel, expected in APU_DIRECT.items():
        text = sources.get(rel) or (gen / rel).read_text()
        count = 0
        def store(m):
            nonlocal count
            if not apu(m.group(1)):
                return m.group(0)
            count += 1
            return f'sands_apu_w32((uint32_t)({m.group(1)}), (uint32_t)({m.group(2)}));'
        def load(m):
            nonlocal count
            if not apu(m.group(2)):
                return m.group(0)
            count += 1
            return f'sands_apu_r{m.group(1)}((uint32_t)({m.group(2)}))'
        text = re.sub(r'MEM32\(' + const + r'\) = (?!=)([^;]+);', store, text)
        text = re.sub(r'MEM(8|32)\(' + const + r'\)', load, text)
        if count != expected or re.search(r'MEM16\(' + const + r'\)', text) and any(
                apu(m.group(1)) for m in re.finditer(r'MEM16\(' + const + r'\)', text)):
            raise ValueError(f'{rel}: {count} APU register accesses, expected {expected}')
        if rel == 'xdk/dsound/dsound_0000.c':
            # sub_003E91A9 tells the object of a voice that the voice went idle.
            # Late by a moment, the interrupt can find the object gone. Its null
            # pointer then passes the check for voice 0, because page 0 of the
            # guest reads as zero here, and sub_003EAB64 crashes. Seen in The Two
            # Thrones, which has the same library.
            old = '    ecx = MEM32(ecx + eax * 4 + 0x88);\n    edx = ZX8(MEM8(ecx + 0x64));\n'
            fn = localize.extract(text, 'sub_003E91A9')
            if fn.count(old) != 1 or 'loc_003E91F6: ;\n    esp += 8; return; /* ret 4 */' not in fn:
                raise ValueError(f'{rel}: the idle voice routine changed')
            text = text.replace(fn, fn.replace(old, old.replace('\n', '\n    if (ecx == 0) goto loc_003E91F6;\n', 1)))
        if rel == 'xdk/dsound/dsound_0001.c':
            # sub_003EAF63 stores 31 HRTF words through a pointer it steps
            # from 0xFE820400: 31 faults for each voice that moved.
            old = '    MEM32(ebx) = edx;\n'
            if text.count(old) != 1 or old not in localize.extract(text, 'sub_003EAF63'):
                raise ValueError(f'{rel}: the HRTF loop changed')
            text = text.replace(old, '    sands_apu_store32(ebx, edx);\n')
        include = '#include "../../recomp_funcs.h"\n'
        if text.count(include) != 1:
            raise ValueError(f'{rel}: unexpected include layout')
        sources[rel] = text.replace(include, include + '#include "../../sands_apu_mmio.h"\n')


def localize_lifted():
    import subprocess, tempfile
    gen = local / 'lift/gen'
    sources = {}
    def find(name):
        for path in sorted(gen.rglob('*.c')):
            text = path.read_text()
            if f'void {name}(void)\n{{' in text:
                return text
        raise ValueError(f'{name} not found in the lift')
    for rel, name, safe, inputs in LOCALIZED:
        text = sources.setdefault(rel, (gen / rel).read_text())
        original = localize.extract(text, name)
        local_fn = localize.localize(original, name, safe)
        # SANDS_PREPARE_TEST=0: a computer that has no compiler for itself, only
        # the one for the console. The translation is the same everywhere, and
        # whoever made that kit has run these tests on it.
        if os.environ.get('SANDS_PREPARE_TEST') == '0':
            sources[rel] = text.replace(original, localize.ROUND24 + local_fn)
            continue
        callees = ''.join(localize.extract(find(c), c) for c in safe)
        test = localize.harness(original, local_fn, name, callees,
                                Path(__file__).with_name(inputs).read_text())
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / 'test.c').write_text(test)
            subprocess.run(['clang-21', '-std=gnu11', '-O2', '-fwrapv', '-fsigned-char', '-ffp-contract=off',
                            '-fno-strict-aliasing', '-w', f'-I{gen}', 'test.c', '-o', 'test', '-lm'],
                           cwd=tmp, check=True)
            result = subprocess.run(['./test'], cwd=tmp, capture_output=True, text=True)
            if result.returncode or result.stdout.strip() != 'equivalent':
                raise ValueError(f'{name}: localized routine differs: {result.stdout.strip()}')
        sources[rel] = text.replace(original, localize.ROUND24 + local_fn)
    apu_direct(sources)
    # Wave B: yield sub_00058400, sub_000CF790, sub_000E0EF0 to bit-exact native
    # implementations in target_hooks.c, and direct-call sub_00352302 instead of
    # dynamic recomp_lookup_manual().
    for rel, fn in (('unsorted/unsorted_0003.c', 'sub_00058400'),
                    ('sound/sound_0004.c', 'sub_000CF790'),
                    ('unsorted/unsorted_0007.c', 'sub_000E0EF0'),
                    ('xdk/libc/libc_0001.c', 'sub_0035244B'),
                    ('main/main_0001.c', 'sub_0001E5F0'),
                    ('main/main_0001.c', 'sub_0001EA40'),
                    ('main/main_0001.c', 'sub_0001ED10'),
                    ('scripts/scripts_0008.c', 'sub_00256830'),
                    ('xdk/d3d8/d3d8_0001.c', 'sub_00376920'),
                    ('unsorted/unsorted_0002.c', 'sub_00042D00'),
                    ('unsorted/unsorted_0002.c', 'sub_00045980'),
                    ('unsorted/unsorted_0000.c', 'sub_0002FA00'),
                    ('unsorted/unsorted_0014.c', 'sub_003080C0'),
                    ('unsorted/unsorted_0007.c', 'sub_000DB740'),
                    ('unsorted/unsorted_0003.c', 'sub_0005A390'),
                    ('unsorted/unsorted_0003.c', 'sub_0005D250'),
                    ('xdk/xgraphics/xgraphics_0000.c', 'sub_003CDD97')):
        text = sources.get(rel) or (gen / rel).read_text()
        old = f'void {fn}(void)\n{{'
        if text.count(old) != 1:
            raise ValueError(f'{rel}: expected 1 definition of {fn}')
        text = text.replace(old, f'void {fn}_gen(void)\n{{', 1)
        sources[rel] = text
    text = water.loops(sources['unsorted/unsorted_0002.c'])
    sources['unsorted/unsorted_0002.c'] = text.replace('void sub_00051C00(void)\n{', 'void sub_00051C00_gen(void)\n{', 1)
    rel = 'unsorted/unsorted_0014.c'
    sources[rel], n = pace.lift(sources[rel], 'sot')
    if n != 1:
        raise ValueError('pace: the update of particles')
    # Keep the packer beside its hot caller so Clang can inline it and
    # access the consolidated TLS register file in all three routines.
    for rel, fn, impl in (('sound/sound_0004.c', '000CF790', 'pack_vertex.inc'),
                          ('unsorted/unsorted_0002.c', '00047820', 'project_height.inc'),
                          ('unsorted/unsorted_0007.c', '000E0B30', 'transform_vector.inc')):
        text = sources.get(rel) or (gen / rel).read_text()
        name = 'sub_' + fn
        label = name + '_gen' if fn == '000CF790' else name
        old = localize.extract(text, label)
        sources[rel] = text.replace(old, Path(__file__).with_name(impl).read_text() +
                                    old.replace('void ' + label + '(', 'void ' + name + '_gen('))
    for rel, expected in (('sound/sound_0004.c', 6), ('unsorted/unsorted_0007.c', 2)):
        text = sources.get(rel) or (gen / rel).read_text()
        old = 'RECOMP_ICALL_SAFE(0x00352302u, _icall_esp);'
        if text.count(old) != expected:
            raise ValueError(f'{rel}: expected {expected} icalls to 0x00352302u, got {text.count(old)}')
        sources[rel] = text.replace(old, 'RECOMP_ABI_CALL(0x00352302u, sub_00352302);')
    # What stands behind a wall (hidden.h).
    rel = 'unsorted/unsorted_0000.c'
    sources[rel] = hidden.lift(sources.get(rel) or (gen / rel).read_text())
    for rel, name in (('sound/sound_0004.c', 'sub_000CCD30'), ('unsorted/unsorted_0014.c', 'sub_0030AA80'), ('unsorted/unsorted_0014.c', 'sub_002FF660'), ('unsorted/unsorted_0014.c', 'sub_003030F0'), ('unsorted/unsorted_0015.c', 'sub_0030DF60')):
        sources[rel] = hidden.again(sources.get(rel) or (gen / rel).read_text(), name)
    # The lists of actors, read ahead (actors.h).
    for rel, name in (('unsorted/unsorted_0008.c', 'sub_000E8AD0'), ('unsorted/unsorted_0008.c', 'sub_000E8950'), ('main/main_0002.c', 'sub_00022F40')):
        sources[rel] = actors.lift(sources.get(rel) or (gen / rel).read_text(), name)
    # The size of the letters (text_size.inc) and the place of the menu's lines (menu_middle.inc).
    for rel, change in (('unsorted/unsorted_0014.c', uitext.letters), ('scripts/scripts_0010.c', uitext.pages),
                        ('unsorted/unsorted_0001.c', uitext.lines), ('scripts/scripts_0004.c', uitext.sliders)):
        sources[rel] = change(sources.get(rel) or (gen / rel).read_text())
    # The flat copies of the title's indexed meshes, a run of triangles at a time.
    rel = 'sound/sound_0004.c'
    sources[rel] = mesh.lifted(expand.loops(sources.get(rel) or (gen / rel).read_text()))
    stage_lift(sources)


# Apply storage separation throughout the lift. Off restores this port's
# previous lift, including the original LOCALIZED matrix routine.
# SANDS_LOCALIZE_ALL=0 leaves out x87 and potentially commutative
# floating-point arithmetic (see localize.eligible).
LOCALIZE = os.environ.get('SANDS_LOCALIZE', '1')
if LOCALIZE not in ('0', '1'):
    raise ValueError('SANDS_LOCALIZE must be 0 or 1')
# XMM registers as vectors of the host (sse.py). Off: in this title the
# gain was within the spread, and what was tested on the console is without it.
SSE = os.environ.get('SANDS_SSE', '0')
if SSE not in ('0', '1'):
    raise ValueError('SANDS_SSE must be 0 or 1')
if SSE == '1':
    localize.GUEST = sse.guest(localize.GUEST)
LOCALIZE_ALL = os.environ.get('SANDS_LOCALIZE_ALL', '1')
if LOCALIZE_ALL not in ('0', '1'):
    raise ValueError('SANDS_LOCALIZE_ALL must be 0 or 1')
LOCALIZE_FP = os.environ.get('SANDS_LOCALIZE_FP', '1')
if LOCALIZE_FP not in ('0', '1'):
    raise ValueError('SANDS_LOCALIZE_FP must be 0 or 1')
XAPI = 'xdk/xapi/xapi_0000.c'
D3D = 'xdk/d3d8/d3d8_0000.c'


def optimise(text):
    if SSE == '1':
        text = sse.code(text)
    return localize.optimise(text, LOCALIZE_ALL == '1') if LOCALIZE == '1' else text


# SANDS_NATIVE: a file of routine names whose replacements (native/README.md)
# are built in: local/native/src/NAME.c takes the routine's symbol, and the
# lifted body stays as orig_NAME for the replacement's FALLBACK().
NATIVE = set(Path(os.environ['SANDS_NATIVE']).read_text().split()) if os.environ.get('SANDS_NATIVE') else set()
native_found = set()


def yield_to_native(text):
    def rename(m):
        if m[1] not in NATIVE:
            return m[0]
        native_found.add(m[1])
        return f'void orig_{m[1]}(void)\n{{'
    return re.sub(r'^void (sub_[0-9A-F]{8}(?:_gen)?)\(void\)\n\{', rename, text, flags=re.M) if NATIVE else text


def stage_lift(changed):
    """local/linux-src/gen: the lift as built. Unchanged files are hard links
    to local/lift/gen, which stays as lifted; changed ones are written here."""
    gen, stage = local / 'lift/gen', out / 'gen'
    def write_copy(dest, data):
        if not dest.exists() or dest.read_bytes() != data:
            dest.unlink(missing_ok=True)
            dest.write_bytes(data)

    changed = dict(changed)
    types = (gen / 'recomp_types.h').read_text()
    if LOCALIZE == '1':
        localize.check_guest_helpers(types)
    if SSE == '1':
        types = sse.types(types)
    changed['recomp_types.h'] = icalls.types(extended.types(localize.lift_types(types)))
    changed['recomp_dispatch.c'] = icalls.dispatch((gen / 'recomp_dispatch.c').read_text())
    files = {p.relative_to(gen) for p in gen.rglob('*') if p.is_file()}
    repaired, counted, extended_operands = [], [], 0
    for rel in sorted(files):
        src, dest, name = gen / rel, stage / rel, rel.as_posix()
        dest.parent.mkdir(parents=True, exist_ok=True)
        if rel.suffix == '.c':
            result, jumps = splitflags.repair(changed.get(name) or src.read_text())
            if jumps:
                changed[name] = result
                repaired += jumps
            result, n = extended.repair(changed.get(name) or src.read_text())
            if n:
                changed[name] = result
                extended_operands += n
            result, names = shared_counts.repair(changed.get(name) or src.read_text())
            if names:
                changed[name] = result
                counted += names
        # XAPI and D3D are built from the separately patched copies below.
        if LOCALIZE == '1' and rel.suffix == '.c' and name not in (XAPI, D3D):
            text = changed.get(name) or src.read_text()
            result = optimise(text)
            if name == scene.UNIT and SSE == '0':
                result = scene.transpose(result)
            if result != text:
                changed[name] = result
        if NATIVE and rel.suffix == '.c' and name not in (XAPI, D3D):
            text = changed.get(name) or src.read_text()
            result = yield_to_native(text)
            if result != text:
                changed[name] = result
        if name in changed:
            write_copy(dest, changed[name].encode())
        elif not dest.exists() or dest.stat().st_ino != src.stat().st_ino:
            if dest.exists():
                dest.unlink()
                # Restoring a hard link with its old timestamp can leave
                # Ninja using the object compiled from the modified copy.
                src.touch()
            try:
                os.link(src, dest)
            except OSError:             # a file system without links
                shutil.copy2(src, dest)
    splitflags.check_retail(repaired)
    extended.check_retail(extended_operands)
    shared_counts.check_retail(counted)
    for name, source in (('sands_regs.h', 'regs.h'), ('sands_apu_mmio.h', 'apu_mmio.h'), ('actors.h', 'actors.h')):
        data = Path(__file__).with_name(source).read_bytes()
        if source == 'regs.h' and SSE == '1':
            data = sse.regs(data.decode()).encode()
        write_copy(stage / name, data)
        files.add(Path(name))
    for name in sorted(NATIVE):
        rel = Path('native') / f'{name}.c'
        (stage / rel).parent.mkdir(exist_ok=True)
        write_copy(stage / rel, (f'#define NATIVE_ORIGINAL orig_{name}\n#define native_{name} {name}\nvoid orig_{name}(void);\n' +
                                 (local / f'native/src/{name}.c').read_text()).encode())
        files.add(rel)
    for extra in [p for p in stage.rglob('*') if p.is_file()]:
        if extra.relative_to(stage) not in files:
            extra.unlink()


localize_lifted()

# The start-up of a program from a disc opens the Xbox's DVD drive and stops
# without one. Here the disc is a folder: go on as if the drive had answered.
xapi = (local/'lift/gen'/XAPI).read_text()
startup = localize.extract(xapi, 'sub_00337BF2')
answer = '    if (CMP_GE(_fas, _fbs)) goto loc_00337C57;'
if startup.count(answer) != 1 or xapi.count(startup) != 1:
    raise ValueError('Unexpected XAPI start-up')
xapi = xapi.replace(startup, startup.replace(answer, '    goto loc_00337C57;'))
if xapi.count('void sub_003373CC(void)\n{') != 1:             # Sleep: polls.inc
    raise ValueError('Unexpected Sleep')
xapi = xapi.replace('void sub_003373CC(void)\n{', 'void sub_003373CC_gen(void)\n{')
emit('xapi_0000.c', yield_to_native(optimise(xapi)).replace('"../../recomp_funcs.h"', '"recomp_funcs.h"').encode())

# RE-SoT: lower the two D3D PCRTC interrupt stores to write-one-to-clear.
# Waiting for the Vulkan executor to clear them stalls the timer thread
# under the dispatch lock, sometimes for the entire shader compile.
d3d = (local/'lift/gen'/D3D).read_text()
store = re.compile(r'MEM32\(edi \+ 0x600100\) = (ecx|1);')
if store.findall(d3d) != ['ecx', '1']:
    raise ValueError('Unexpected D3D vblank register accesses')
d3d = d3d.replace('"../../recomp_funcs.h"', '"recomp_funcs.h"\n#include "vblank.h"\n#include "wait.h"')
# The end of a visibility test (0036AF72): keep the address GetVisibilityTestResult
# reads. The Xbox report type replaces bit 24, which our allocator needs.
d3d = hotpaths.edit(d3d, '    esi = esi & 0xEFFFFFF;\n', '')
d3d = hotpaths.edit(d3d, '    esi = esi | 0x1000000;\n', '')
# sub_003702B0 reserves a complete chunk before issuing KickOff. The recording
# branch returns before this label. Direct tokens and sub_00370400 both use
# this slow path when the already reserved room at dev+4 runs out.
anchor = 'loc_003702E5: ;\n    edi = MEM32(esi);'
if d3d.count(anchor) != 1:
    raise ValueError('Unexpected D3D MakeSpace')
d3d = d3d.replace(anchor, anchor + '\n    extern void sands_pb_reserve(uint32_t, uint32_t, uint32_t);'
                                  '\n    sands_pb_reserve(esi, edi, MEM32(esp + 0x14));')
# MakeSpace then compares the new chunk with GET, which moves only after a whole
# submission. Compare with the command the executor has really reached.
anchor = 'loc_00370304: ;\n'
if d3d.count(anchor) != 1:
    raise ValueError('Unexpected GET check in D3D MakeSpace')
d3d = d3d.replace(anchor, anchor + '    extern uint32_t sands_pb_cursor(uint32_t);\n    eax = sands_pb_cursor(eax);\n')
# BlockOnTime asks for a GPU interrupt when the fence is over 9 KB away. For
# that it flushes the write buffer (sub_0036FEE0), which here spins until the
# executor ends its submission: 4.4 ms a frame of a core in the Sultan's
# chamber. Take the other branch, the plain wait for the fence (wait.h).
far = 'loc_003701A9: ;\n'
if d3d.count(far) != 2:
    raise ValueError('Unexpected D3D BlockOnTime')
d3d = d3d.replace(far, far + '    goto loc_00370245;\n')
# The alternate entry into BlockUntilIdle shares the PUT store at 37005C.
idle_put = '    MEM32(ecx + 0x40) = esi;'
if d3d.count(idle_put) != 1:
    raise ValueError('Unexpected alternate D3D BlockUntilIdle')
d3d = d3d.replace(idle_put, '    extern void xbox_Nv2aKickPut(uint32_t, uint32_t, uint32_t);\n'
                            '    xbox_Nv2aKickPut(MEM32(0x37B648), ecx, esi);')
# D3D's fence wait sleeps on the executor's word with a bounded timeout
# (wait.h). Both lifted entries share this tail; the comparison is unchanged.
retry = 'if (CMP_B(_fa, _fb)) goto loc_00370270; /* jb: below (unsigned <) */'
if d3d.count(retry) != 2 or d3d.count('loc_00370270: ;\n    ecx = MEM32(edx);') != 2:
    raise ValueError('Unexpected D3D fence wait')
d3d = d3d.replace(retry, 'if (CMP_B(_fa, _fb)) {\n        sands_wait_word(&MEM32(edx), ecx);\n'
                         '        goto loc_00370270;\n    }')
if d3d.count('void sub_0036CC00(void)\n{') != 1:
    raise ValueError('Unexpected sub_0036CC00 in d3d8_0000.c')
d3d = direct3d.lifted(d3d.replace('void sub_0036CC00(void)\n{', 'void sub_0036CC00_gen(void)\n{', 1))
emit('d3d8_0000.c', yield_to_native(optimise(store.sub(r'sands_crtc_ack(edi, \1);', d3d))).encode())
if native_found != NATIVE:
    raise ValueError(f'Not in the lift: {sorted(NATIVE - native_found)}')

# Only the selected translation units need the late register pass. CMake
# watches this file so switching modes also works with cmake --build.
def stage_fp():
    import localize_fp
    units = []
    remaining = set(localize_fp.HOT) - NATIVE
    if LOCALIZE == LOCALIZE_FP == '1':
        for path in [out / 'd3d8_0000.c', *sorted((out / 'gen').rglob('*.c'))]:
            if path == out / 'gen' / D3D:
                continue
            found = remaining.intersection(re.findall(r'^void (sub_[0-9A-F]{8})(?:_gen)?\(void\)\n\{', path.read_text(), re.M))
            if found:
                units.append(path.relative_to(out).as_posix())
                remaining -= found
        if remaining:
            raise ValueError(f'Missing FP functions: {sorted(remaining)}')
    emit('fp-units.txt', ''.join(unit + '\n' for unit in units).encode())


stage_fp()
