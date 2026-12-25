"""Compiles test_vsh_place.c with the interpreter of the stage that is to be built."""
import os, subprocess, tempfile
from pathlib import Path
here = Path(__file__).resolve().parent
local = here.parent / 'local'
kernel = local / os.environ.get('SANDS_STAGE', 'linux-src') / 'port/third_party/xboxrecomp/src/kernel'
with tempfile.TemporaryDirectory() as work:
    out = Path(work) / 'test'
    subprocess.run(['clang-21', '-std=gnu11', '-O2', '-w', '-ffp-contract=off', '-I' + str(kernel), '-I' + str(here), str(here / 'test_vsh_place.c'), '-lm', '-o', str(out)], check=True)
    subprocess.run([out], check=True)
