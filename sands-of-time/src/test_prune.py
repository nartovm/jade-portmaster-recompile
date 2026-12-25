"""Build and run test_prune.cpp on the staged pixel templates."""
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
local = here.parent / 'local'
sdk = local / 'deps/upstream/build/deps'
tools = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else local / 'host-vsh-build/compiler/spirv-tools/source'
shaders = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'test_prune'
    subprocess.run(['clang++-21', '-O2', '-std=c++17', '-Wall', '-I', here, '-I', sdk / 'spirv-tools/include', here / 'test_prune.cpp',
                    tools / 'opt/libSPIRV-Tools-opt.a', tools / 'libSPIRV-Tools.a', '-o', exe], check=True)
    subprocess.run([exe, *sorted(shaders.glob('ps_specialized_*.spirv'))], check=True)
