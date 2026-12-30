#!/usr/bin/env python3
"""check-kit.py FOLDER: is anything of the game in the archive for Windows?

  - pieces of the disc's files: 47 bytes in a row from the program, 4 KB in a row
    from any other file of the disc, at any place of any file in the archive
  - texts of the program, 14 letters or longer
  - the translated game: four lines in a row
  - home folders and addresses of whoever made the archive

And whose is the rest? Every file has to belong to somebody in OWNERS, whose
licence lets anybody pass it on and lies in the archive. Libraries of Microsoft's
and object files of GCC, which would ask for more than that, stop the archive.

What two programs have in common because both follow the same standard is listed
below by its SHA-256, with the reason. Anything else stops the archive."""
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent))
sys.dont_write_bytecode = True
import check

COMMON = {
    '974e173a80ffc7ce': 'the table of CRC-32, in every zlib',
    '36f2d6d695b8c1cd': 'the distances of Deflate, RFC 1951',
    'cfe575c438471c2c': 'the bits of a byte in reverse order',
    '4a2105583949a06d': 'the steps of IMA ADPCM, the sound format',
    '95ca876a844c4131': r'\Device\Harddisk0\Partition1\TDATA, a folder of every Xbox',
    'c4191d407e088da1': 'a folder of the Xbox development kit, by which rePOP knows a file of its libraries',
    '7b8dd0a117ae98d8': 'the names of the months in the C library',
    'cb5d3cebef7b3481': 'the same',
}

X = 'local/deps/upstream/port/third_party/xboxrecomp/'
MSYS = 'compiler/licenses/'
OWNERS = (  # the first that fits; where the licence is
    (r'engine/licenses/|compiler/licenses/|python/licenses/|LICENSES/|LICENSE$|PROVENANCE\.md$|READ ME FIRST\.txt$|build\.bat$', ()),
    (r'src/prepare_font\.h$', ('LICENSES/LicenseRef-DejaVu.txt',)),
    (r'src/(test_)?apu', ('LICENSES/LGPL-2.1-or-later.txt',)),
    (r'toolchain/(sdl-|gpu-trace\.)|local/deps/SDL3-3\.4\.18/|engine/libSDL3\.so\.0$', ('LICENSES/Zlib.txt', 'local/deps/SDL3-3.4.18/LICENSE.txt')),
    (r'(src|toolchain|tools|portmaster|windows)/|VERSION$|engine/engine\.json$|engine/system/', ('LICENSE',)),
    (X + r'src/(apu/|nv2a/nv2a_regs\.h)', (X + 'NOTICE', X + 'LICENSES/LGPL-2.1.txt')),
    (X, (X + 'LICENSE', X + 'NOTICE')),
    (r'local/deps/upstream/build/deps/(glslang|spirv-headers|spirv-tools)/', ()),        # their licences only
    (r'local/deps/upstream/', ('local/deps/upstream/LICENSE', 'local/deps/upstream/docs/LICENSING.md')),
    (r'engine/lib/\d+-(glslang|SPIRV)', ('local/deps/upstream/build/deps/glslang/LICENSE.txt', 'local/deps/upstream/build/deps/spirv-tools/LICENSE')),
    (r'engine/lib/', ('LICENSE', 'engine/licenses/SOURCES.txt', X + 'LICENSES/LGPL-2.1.txt')),
    (r'engine/include/clang/', (MSYS + 'clang-LICENSE',)),
    (r'engine/include/linux/(linux|asm|asm-generic)/', ('engine/licenses/linux.txt', 'engine/licenses/GPL-2.txt')),
    (r'engine/include/linux/', ('engine/licenses/glibc.txt', 'engine/licenses/LGPL-2.1.txt')),
    (r'compiler/(guest_addr|code_ahead|localize_fp|libxml2-16|libffi-8)\.dll$', ('LICENSE', MSYS + 'mingw-w64-COPYING.MinGW-w64-runtime.txt')),
    (r'compiler/(clang|ld\.lld|llvm-nm|llvm-strip)\.exe$|compiler/(libLLVM-21|libclang-cpp)\.dll$', (MSYS + 'LLVM-LICENSE', MSYS + 'clang-LICENSE')),
    (r'compiler/libc\+\+\.dll$', (MSYS + 'libcxx-LICENSE',)),
    (r'compiler/libunwind\.dll$', (MSYS + 'libunwind-LICENSE',)),
    (r'compiler/libwinpthread-1\.dll$', (MSYS + 'winpthreads-COPYING',)),
    (r'(compiler/zlib1|python/bin/libz-1)\.dll$', (MSYS + 'zlib-LICENSE',)),
    (r'compiler/libzstd\.dll$', (MSYS + 'zstd-LICENSE',)),
    (r'python/bin/libffi-8\.dll$', ('python/licenses/libffi.txt',)),
    (r'python/bin/liblzma-5\.dll$', ('python/licenses/liblzma.txt',)),
    (r'python/', ('python/licenses/Python.txt',)),
    (r'local/deps/py/capstone/', ('python/licenses/Capstone.txt',)),
)


def whose(folder, files):
    bad = []
    for path in files:
        name = path.relative_to(folder).as_posix()
        found = next((licences for pattern, licences in OWNERS if re.match(pattern, name)), None)
        if found is None:
            bad.append(f'{name}: whose is it?')
        bad += [f'{name}: its licence is not here: {n}' for n in found or () if not (folder / n).is_file()]
        data = path.read_bytes()
        if data.startswith(b'MZ') and ('Microsoft Corporation'.encode('utf-16-le') in data or re.search(rb'(?i)\b(?:vcruntime|msvcp|vcomp)\d+[\w-]*\.dll', data)):
            bad.append(f'{name}: a library of Microsoft, or it needs one')
        # In a finished library or program their exceptions ask for nothing; on their own they are under the GPL.
        if (data.startswith(b'!<arch>') or data.startswith(b'\x7fELF') and data[16] == 1) and b'GCC: (' in data:
            bad.append(f'{name}: an object file of GCC')
    return bad


def main():
    folder = Path(sys.argv[1]).resolve()
    disc = ROOT / 'local/xbox-retail'
    files = sorted(p for p in folder.rglob('*') if p.is_file())
    bad = whose(folder, files)
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        subprocess.run(['clang-21', '-O2', ROOT / 'toolchain/check-kit.c', '-o', tmp / 'check'], check=True)
        (tmp / 'files').write_text(''.join(f'{p}\n' for p in files))
        games = []
        for file in sorted(p for p in disc.rglob('*') if p.is_file()):
            games += ['16' if file.name.lower() in ('default.xbe', 'shaders.bin') else '4096', str(file)]
        result = subprocess.run([tmp / 'check', tmp / 'files', *games], stdout=subprocess.PIPE, text=True)
        if result.returncode not in (0, 1):
            raise SystemExit('The comparison did not run')
    seen = {}
    for line in result.stdout.splitlines():
        name, at, size, game, where = line.split('\t')
        data = open(name, 'rb')
        data.seek(int(at))
        piece = data.read(int(size))
        digest = hashlib.sha256(piece).hexdigest()[:16]
        if digest not in COMMON:
            seen.setdefault(digest, (piece, []))[1].append(f'{Path(name).relative_to(folder)} at {at}, {Path(game).name} at {where}')
    for digest, (piece, places) in seen.items():
        bad.append(f'{digest}: {len(piece)} bytes of the game, {len(places)} times, first in {places[0]}: {piece[:40].hex()} {piece[:40]!r}')
    texts = [p for p in files if b'\0' not in p.read_bytes()]
    names = [str(p.relative_to(ROOT.parent)) for p in texts]
    found, lines, _ = check.from_the_game(names)
    if not lines:
        raise SystemExit('No translated game here to compare with')
    bad += [f'{name}:{number}: {what}' for name, number, what in found if number]
    home = re.compile(rb'/(?:home|Users)/(?!user\b|you\b)[\w.-]+')
    for p in files:
        if home.search(p.read_bytes()):
            bad.append(f'{p.relative_to(folder)}: {home.search(p.read_bytes()).group()!r}')
    print('\n'.join(bad))
    print(f'{len(files)} files, {sum(p.stat().st_size for p in files) >> 20} MB: {len(bad)} problems')
    return bool(bad)


if __name__ == '__main__':
    sys.exit(main())
