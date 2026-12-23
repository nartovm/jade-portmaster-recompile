"""Build test_gpu_binds.c's shaders with the pinned DXC and run it with
changed-set binding on and off."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
local = here.parent / 'local'

VS = '''cbuffer A : register(b0, space1) { float4 at; };
#if N > 1
cbuffer B : register(b1, space1) { float4 value; };
#endif
struct O { float4 pos : SV_Position; float red : TEXCOORD0; };
O main(uint id : SV_VertexID) {
  O o; float2 p = (at.xy + float2(id & 1, id >> 1)) / 64.0 - 1.0;
  o.pos = float4(p.x, -p.y, 0, 1);
#if N > 1
  o.red = value.x;
#else
  o.red = 1;
#endif
  return o; }'''
PS = '''#if S > 0
[[vk::combinedImageSampler]][[vk::binding(0, 2)]] Texture2D t0; [[vk::combinedImageSampler]][[vk::binding(0, 2)]] SamplerState s0;
#endif
#if S > 1
[[vk::combinedImageSampler]][[vk::binding(1, 2)]] Texture2D t1; [[vk::combinedImageSampler]][[vk::binding(1, 2)]] SamplerState s1;
#endif
#if N > 0
cbuffer A : register(b0, space3) { float4 a; };
#endif
#if N > 1
cbuffer B : register(b1, space3) { float4 b; };
#endif
float4 main(float4 pos : SV_Position, float red : TEXCOORD0) : SV_Target {
  float4 c = float4(red, 2, 3, 4) / 255.0;
#if S > 0
  c.g = t0.Sample(s0, float2(0.5, 0.5)).g;
#endif
#if S > 1
  c.g += t1.Sample(s1, float2(0.5, 0.5)).g;
#endif
#if N > 0
  c.b = a.x / 255.0;
#endif
#if N > 1
  c.a = b.x / 255.0;
#endif
  return c; }'''

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    for i, (vs, ps, samplers) in enumerate([(2, 1, 1), (1, 0, 0), (2, 2, 2)]):
        for name, source, profile, n in (('vs', VS, 'vs_6_0', vs), ('ps', PS, 'ps_6_0', ps)):
            hlsl = work / f'{name}{i}.hlsl'
            hlsl.write_text(source)
            subprocess.run([local / 'deps/dxc/bin/dxc', '-spirv', '-T', profile, '-E', 'main', f'-DN={n}', f'-DS={samplers}',
                            '-Fo', work / f'{name}{i}.spirv', hlsl], check=True)
    exe = work / 'test_gpu_binds'
    subprocess.run(['clang-21', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', local / 'deps/SDL3-3.4.18/include',
                    here / 'test_gpu_binds.c', '-L', local / 'host-sdl', f"-Wl,-rpath,{local / 'host-sdl'}", '-lSDL3',
                    '-o', exe], check=True)
    for mode in '10':
        env = dict(os.environ, SDL_VIDEODRIVER='offscreen', SANDS_BIND_CHANGED=mode)
        print(f'SANDS_BIND_CHANGED={mode}', flush=True)
        subprocess.run([exe], cwd=work, env=env, check=True)
        if '--time' in sys.argv:
            subprocess.run([exe, 'time'], cwd=work, env=env, check=True)
