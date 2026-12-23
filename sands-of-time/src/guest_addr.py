"""Build a plugin of the cross compiler: guest_addr.cpp (guest objects' addresses) or code_ahead.cpp."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent


def build(dest, source='guest_addr.cpp'):
    flags = subprocess.check_output(['llvm-config-21', '--cxxflags'], text=True).split()
    subprocess.run(['clang++-21', *flags, '-O2', '-shared', '-fPIC', str(HERE / source), '-o', str(dest)],
                   check=True)


if __name__ == '__main__':
    build(Path(sys.argv[1]), *sys.argv[2:])
