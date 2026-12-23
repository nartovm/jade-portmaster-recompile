"""Compare fast_ps.hlsl with ps_simple (test_fast_ps.c) and the plain bloom
composites with the general ones (test_composite.c) and the one-pass bloom
levels with the title's passes (test_level.c) on Vulkan, using the staged
binaries and the port's own shader optimizer."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
local = here.parent / 'local'
up = local / 'deps/upstream'
sdk = up / 'build/deps'
host = local / 'host-vsh-build'
compiler = host / 'compiler'
shaders = Path(sys.argv[1]).resolve()

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    run = lambda *args, **kw: subprocess.run(args, cwd=work, check=True, **kw)
    header = ''
    for name, entry in (('simple', 'ps_simple'), ('simple_alpha', 'ps_simple_alpha'), ('fast', 'ps_fast'),
                        *((n, 'ps_' + n) for n in ('pair', 'quad', 'pair_plain', 'quad_plain', 'blit', 'debug', 'sum', 'level', 'bright')), ('vs_blit', 'vs_blit')):
        data = (shaders / f'{entry}.spirv').read_bytes()
        header += f'_Alignas(4) static const unsigned char {name}_spirv[] = {{{",".join(map(str, data))}}};\n'
    (work / 'fast_test_shaders.h').write_text(header)
    for test in ('test_fast_ps', 'test_composite', 'test_level'):
        run('clang-21', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-gnu-statement-expression', '-Wno-unused-const-variable', '-I', work, '-I', here,
            '-I', local / 'deps/SDL3-3.4.18/include', '-c', here / f'{test}.c')
    run('clang++-21', '-O2', '-std=c++17', '-I', up / 'port/render', '-I', sdk / 'glslang',
        '-I', sdk / 'spirv-tools/include', '-I', sdk / 'spirv-headers/include', '-I', host / 'include',
        '-c', here / 'shader_compiler.cpp')
    for test in ('test_fast_ps', 'test_composite', 'test_level'):
        run('clang++-21', 'shader_compiler.o', f'{test}.o', compiler / 'glslang/glslang/libglslang.a',
            compiler / 'glslang/glslang/libglslang-default-resource-limits.a',
            compiler / 'spirv-tools/source/opt/libSPIRV-Tools-opt.a', compiler / 'spirv-tools/source/libSPIRV-Tools.a',
            local / 'host-sdl/libSDL3.so', '-Wl,-rpath,' + str(local / 'host-sdl'), '-lm', '-pthread', '-o', test)
        run('./' + test, env=dict(os.environ, SDL_VIDEODRIVER='offscreen'))
