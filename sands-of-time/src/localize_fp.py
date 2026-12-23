"""Build the native late-IR pass, including only the audited lifted entries."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
# apu1, tid 158443, at least five self samples. Exclude audio, the existing
# matrix specialisation and ambiguous instruction selections (see benchmarks).
HOT = {'sub_' + addr for addr in (HERE / 'fp_hot.txt').read_text().split()}


def build(dest, names=HOT):
    flags = subprocess.check_output(['llvm-config-21', '--cxxflags'], text=True).split()
    # Embed the list so parallel compiler jobs need no environment variable
    # or paths relative to their working directories.
    with dest.with_suffix('.inc').open('w') as header:
        for name in sorted(names):
            header.write(f'"{name}",\n')
    subprocess.run(['clang++-21', *flags, '-O2', '-shared', '-fPIC',
                    f'-DSANDS_FP_NAMES="{dest.with_suffix(".inc").resolve()}"',
                    str(HERE / 'localize_fp.cpp'), '-o', str(dest)], check=True)


if __name__ == '__main__':
    build(Path(sys.argv[1]))
