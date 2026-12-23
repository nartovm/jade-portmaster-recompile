"""Build both VPs from the same pinned runtime. No lift or disc needed."""
from pathlib import Path
import os
import subprocess
import apu

here = Path(__file__).resolve().parent
local = here.parent / 'local'
rt = local / 'deps/upstream/port/third_party/xboxrecomp/src'
src = rt / 'apu'
out = local / 'test-apu'
out.mkdir(exist_ok=True)
os.environ['TMPDIR'] = str(out)
for path in src.glob('*.h'):
    data = path.read_bytes().replace(b'__ANDROID__', b'RESOT_LINUX')
    if path.name == 'apu_shim.h':
        data = apu.long_uptime(apu.add_bus_cache(data).decode(), 1000000).encode()
    (out / path.name).write_bytes(data)

base = apu.add_apu_vp_fast((src / 'apu_vp.c').read_text())
for name, data in apu.extras(base):
    (out / name).write_bytes(data)
for name, body in [('ref', base), ('fast', apu.optimize(base))]:
    if name == 'ref':
        for sym in ['mcpx_apu_vp_frame', 'mcpx_apu_vp_read', 'mcpx_apu_vp_write',
                    'mcpx_apu_vp_reset', 'mcpx_apu_vp_init', 'mcpx_apu_vp_finalize',
                    'xbox_DiagAudio', 's_vp_diag', 'sands_voice_wanted']:
            body = f'#define {sym} ref_{sym}\n' + body
    (out / f'{name}.c').write_text(body + f'''
void {name}_config(bool hrtf, int diag[6], bool save)
{{
    g_config.audio.hrtf = hrtf;
    for (int i = 0; i < 6; ++i)
        if (save) diag[i] = s_vp_diag[i];
        else s_vp_diag[i] = diag[i];
}}
''')

flags = ['clang-21', '-std=gnu11', '-O2', '-D_GNU_SOURCE', '-DRESOT_LINUX=1',
         '-DRESOT_RUNTIME_RETAIL=1', '-fwrapv', '-fsigned-char', '-ffp-contract=off',
         '-fno-strict-aliasing', '-isystem', str(out), '-isystem', str(src), '-isystem', str(rt)]
subprocess.run(flags + ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-c', here / 'test_apu.c', '-o', 'test.o'], cwd=out, check=True)
subprocess.run(flags + ['-DNDEBUG', 'ref.c', 'fast.c', 'apu_capture.c', 'test.o',
                        '-lm', '-o', 'test'], cwd=out, check=True)
subprocess.run([out / 'test', out / 'synthetic.apu'], check=True)
