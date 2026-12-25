"""The built game as a PortMaster port, in dist/:
  dist/ports/           what goes into roms/ports on the card, complete
  dist/sandsoftime.zip  the same without the files of the disc, for PortMaster
Both hold the translated code of the game. They are for the console of whoever
built them, and for nobody else.

package.py [--game FILE] [--sdl FILE] [--strip PROGRAM]"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
NAME = 'sandsoftime'
TITLE = 'Prince of Persia The Sands of Time.sh'
UP = 'local/deps/upstream/'
LICENCES = {
    'LICENSE.txt': ('LICENSE', '../LICENSE'),
    'LICENSE-DejaVu.txt': ('LICENSES/LicenseRef-DejaVu.txt', '../LICENSES/LicenseRef-DejaVu.txt'),
    'LICENSE-rePOP.txt': (UP + 'LICENSE',),
    'LICENSE-xboxrecomp.txt': (UP + 'port/third_party/xboxrecomp/LICENSE',),
    'NOTICE-xboxrecomp.txt': (UP + 'port/third_party/xboxrecomp/NOTICE',),
    'LICENSE-xemu-LGPL-2.1.txt': (UP + 'port/third_party/xboxrecomp/LICENSES/LGPL-2.1.txt',),
    'LICENSE-SDL3.txt': ('local/deps/SDL3-3.4.18/LICENSE.txt',),
    'LICENSE-glslang.txt': (UP + 'build/deps/glslang/LICENSE.txt',),
    'LICENSE-SPIRV-Tools.txt': (UP + 'build/deps/spirv-tools/LICENSE',),
    'LICENSE-SPIRV-Headers.txt': (UP + 'build/deps/spirv-headers/LICENSE',),
}
DISC = ('default.xbe', 'prince.bf', 'shaders.bin', 'MEDIA', 'SOUND', 'VIDEO')
PROGRAMS = {'sands.aarch64', 'libSDL3.so.0', TITLE}


def glibc(data):
    """The newest version of the C library that an ELF file for ARM64 asks for."""
    at, size, count, strings = struct.unpack_from('<Q', data, 0x28)[0], *struct.unpack_from('<HHH', data, 0x3A)
    sections = [struct.unpack_from('<IIQQQQIIQQ', data, at + i * size) for i in range(count)]
    newest = (0, 0)
    for _, kind, _, _, start, _, link, entries, _, _ in sections:
        if kind != 0x6FFFFFFE:                          # .gnu.version_r
            continue
        names, need = sections[link][4], start
        for _ in range(entries):
            _, versions, _, first, after = struct.unpack_from('<HHIII', data, need)
            one = need + first
            for _ in range(versions):
                _, _, _, name, step = struct.unpack_from('<IHHII', data, one)
                text = data[names + name:data.index(b'\0', names + name)].decode()
                if text.startswith('GLIBC_2.'):
                    newest = max(newest, (2, int(text[8:].split('.')[0])))
                one += step
            need += after
    return '%d.%d' % newest


def archive(folder, dest):
    """The same files make the same archive, on any computer."""
    with zipfile.ZipFile(dest, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as out:
        for file in sorted(folder.rglob('*'), key=lambda p: p.relative_to(folder).as_posix()):
            name = file.relative_to(folder).as_posix()
            info = zipfile.ZipInfo(name + '/' * file.is_dir(), (2003, 11, 6, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFDIR | 0o755 if file.is_dir() else
                                  stat.S_IFREG | (0o755 if file.name in PROGRAMS else 0o644)) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            out.writestr(info, b'' if file.is_dir() else file.read_bytes())


def bring(src, dest):
    """A file of the disc: linked where that works, so it takes no space twice."""
    dest.parent.mkdir(parents=True, exist_ok=True)
    try:
        os.link(src, dest)
    except OSError:
        shutil.copyfile(src, dest)


def package(game, sdl, strip, root=ROOT, say=print):
    dist = root / 'dist'
    port = dist / 'ports' / NAME
    if dist.exists():
        shutil.rmtree(dist)
    for folder in ('libs.aarch64', 'licenses', 'gamedata'):
        (port / folder).mkdir(parents=True)
    # The name of the compiler goes too: the same code, then, is the same file.
    subprocess.run([strip, '--strip-all', '--remove-section=.comment', '-o', port / 'sands.aarch64', game], check=True)
    shutil.copyfile(sdl, port / 'libs.aarch64/libSDL3.so.0')
    shutil.copyfile(root / 'portmaster/launcher.sh', dist / 'ports' / TITLE)
    for name in ('port.json', 'gameinfo.xml', 'resot-options.ini'):
        shutil.copyfile(root / 'portmaster' / name, port / name)
    shutil.copyfile(root / 'portmaster/README.md', port / f'{NAME}.md')
    shutil.copyfile(root / 'VERSION', port / 'VERSION')
    for name, places in LICENCES.items():
        shutil.copyfile(next(root / p for p in places if (root / p).exists()), port / 'licenses' / name)
    for file in (port / 'sands.aarch64', port / 'libs.aarch64/libSDL3.so.0', dist / 'ports' / TITLE):
        file.chmod(0o755)
    # What the programs ask of the console's C library is what port.json has to say.
    needs = max((glibc((port / f).read_bytes()) for f in ('sands.aarch64', 'libs.aarch64/libSDL3.so.0')),
                key=lambda v: int(v.split('.')[1]))
    if f'"min_glibc": "{needs}"' not in (port / 'port.json').read_text():
        raise SystemExit(f'port.json: min_glibc has to be {needs}')
    archive(dist / 'ports', dist / f'{NAME}.zip')
    for name in DISC:
        src = root / 'local/xbox-retail' / name
        for file in sorted(src.rglob('*')) if src.is_dir() else [src]:
            if file.is_file():
                bring(file, port / 'gamedata' / file.relative_to(root / 'local/xbox-retail'))
    for file in ('sands.aarch64', 'libs.aarch64/libSDL3.so.0'):
        say(f'{hashlib.sha256((port / file).read_bytes()).hexdigest()}  {file}')
    return dist


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--game', default=ROOT / 'local/game-build/sands')
    p.add_argument('--sdl', default=ROOT / 'local/deps/sdl-build/libSDL3.so.0')
    p.add_argument('--strip', default='llvm-strip-21')
    a = p.parse_args()
    package(a.game, a.sdl, a.strip)
    print('Copy what is in dist/ports into roms/ports on the card,\n'
          'or, with the console in the network: bash toolchain/install.sh ADDRESS')
