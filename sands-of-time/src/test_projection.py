"""Run the pinned interpreter GPU probe plus the Xbox projection epilogue on Vulkan."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
local = here.parent / 'local'
up = local / 'deps/upstream'
stage = local / os.getenv('SANDS_STAGE', 'linux-src')
kernel = stage / 'port/third_party/xboxrecomp/src/kernel'
host = local / 'host-vsh-build'
compiler = host / 'compiler'
sdk = up / 'build/deps'
tests = up / 'port/third_party/xboxrecomp/tests'
src = (tests / 'nv2a_native_gpu/test_native_vsh.c').read_text()
src = src[:src.index('#include <d3dcompiler')] + '#include <math.h>\n' + src[src.index('#include <SDL3/'):]
src = src.replace('../../src/kernel/', '').replace('_dxbc', '_spirv')
start = src.index('        if(dx) {\n            /* RE-SoT: the production D3D12')
src = src[:start] + '        uint32_t cbytes = 0;\n        {\n' + src[src.index('            char *source=resot_translate_vertex(', start):]
src = src.replace('resot_translate_vertex(ng_translated_vertex_head,&instructions[0][0],5);',
                  'sands_translate_vertex(ng_translated_vertex_head,&instructions[0][0],5,0,&cbytes);\n'
                  '            REQUIRE(cbytes == (operand_mode == 2 ? 3072 : 48));')
src = src.replace('constants,sizeof constants);', 'constants,variant==2 ? cbytes : sizeof constants);')
src = src.replace('    REQUIRE(covered > 0);', '    REQUIRE(covered > 0);\n#include "test_projection.inc"')
src = src.replace('    REQUIRE(SDL_Init(SDL_INIT_VIDEO));',
                  '    extern void sands_prime_glslang(void); sands_prime_glslang();\n    REQUIRE(SDL_Init(SDL_INIT_VIDEO));')
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    run = lambda *args: subprocess.run(args, cwd=work, check=True)
    run(sys.executable, stage / 'tools/build-native-shaders.py', '--dxc', local / 'deps/dxc/bin/dxc',
        '--output', work, '--test-border')
    for shader in ('vs_uber', 'vs_uber_small', 'vs_main', 'ps_simple', 'ps_main',
                   'ps_specialized_1', 'ps_specialized_2', 'ps_specialized_4', 'ps_specialized_8'):
        assert (work / (shader + '.spirv')).read_bytes() == (Path(sys.argv[1]) / (shader + '.spirv')).read_bytes()
    (work / 'probe.c').write_text(src)
    run('clang-21', '-O2', '-I', kernel, '-I', here, '-I', up / 'port/render',
        '-I', local / 'deps/SDL3-3.4.18/include', '-c', 'probe.c')
    # Use the same frozen-SPIR-V path and samplers as ng_fragment_compile.
    comparisons = (tests / 'nv2a_native_gpu/test_simple_combiner.inc').read_text()
    # Keep upstream's generic comparison and also require byte-identical
    # optimized results between the two SPIRV-Tools configurations.
    anchor = 'if(specialized && !(iteration&1)) memcpy(reference,pixels,sizeof reference);'
    assert comparisons.count(anchor) == 1
    comparisons = comparisons.replace(anchor, '''
        if(iteration&1) {
            FILE *out=fopen("optimized.rgba","ab");
            REQUIRE(out && fwrite(pixels,1,sizeof reference,out)==sizeof reference);
            REQUIRE(fclose(out)==0);
        }
        ''' + anchor)
    (work / 'test_simple_combiner.inc').write_text(
        comparisons.replace('../../src/kernel/', '').replace('_dxbc', '_spirv'))
    run('clang-21', '-O2', '-I', kernel, '-I', work, '-I', up / 'port/render',
        '-I', local / 'deps/SDL3-3.4.18/include', '-c', here / 'test_fragment.c')
    run('clang++-21', '-O2', '-std=c++17', '-I', up / 'port/render', '-I', sdk / 'glslang',
        '-I', sdk / 'spirv-tools/include', '-I', sdk / 'spirv-headers/include', '-I', host / 'include',
        '-c', here / 'shader_compiler.cpp')
    for exe in ('probe', 'test_fragment'):
        run('clang++-21', 'shader_compiler.o', exe + '.o', compiler / 'glslang/glslang/libglslang.a',
            compiler / 'glslang/glslang/libglslang-default-resource-limits.a',
            compiler / 'spirv-tools/source/opt/libSPIRV-Tools-opt.a', compiler / 'spirv-tools/source/libSPIRV-Tools.a',
            local / 'host-sdl/libSDL3.so', '-Wl,-rpath,' + str(local / 'host-sdl'), '-lm', '-pthread', '-o', exe)
    images = []
    for mode in '01':
        print('SANDS_PS_FAST_OPT=' + mode, flush=True)
        output = work / 'optimized.rgba'
        output.write_bytes(b'')
        run('env', 'SANDS_PS_FAST_OPT=' + mode, 'SDL_VIDEODRIVER=offscreen', './test_fragment')
        images.append(output.read_bytes())
    assert len(images[0]) == 64*128*128*4 and images[0] == images[1]
    print('All 64 optimized fragment outputs byte-identical', flush=True)
    for mode in '012':
        print('SANDS_VS_FAST_OPT=' + mode, flush=True)
        run('env', 'SANDS_VS_FAST_OPT=' + mode, 'SDL_VIDEODRIVER=offscreen', './probe')
