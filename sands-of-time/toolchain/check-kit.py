#!/usr/bin/env python3
"""check-kit.py FOLDER: is anything of the game in the archive for Windows?

  - pieces of the disc's files: 47 bytes in a row from the program, 4 KB in a row
    from any other file of the disc, at any place of any file in the archive
  - texts of the program, 14 letters or longer
  - the translated game: four lines in a row
  - home folders and addresses of whoever made the archive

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
    '2f634d06caff51c7': 'the same table, in Python',
    '36f2d6d695b8c1cd': 'the distances of Deflate, RFC 1951',
    'cfe575c438471c2c': 'the bits of a byte in reverse order',
    '2c87704bf5d85f2c': 'the constants of MD5, RFC 1321',
    '3b3ac6db7203feb2': 'the prime number of Diffie-Hellman, RFC 2409',
    '0f96f1554fb973bf': 'the digits 0123456789ABCDEF',
    '4a2105583949a06d': 'the steps of IMA ADPCM, the sound format',
    '95ca876a844c4131': r'\Device\Harddisk0\Partition1\TDATA, a folder of every Xbox',
    'c4191d407e088da1': 'a folder of the Xbox development kit, by which rePOP knows a file of its libraries',
    '7b8dd0a117ae98d8': 'the names of the months in the C library',
    'cb5d3cebef7b3481': 'the same',
    '5f364ad1349a92eb': "ranges of letters in Microsoft's C library, which is in Xbox and Windows programs alike",
    '73019f94cf4ed448': 'the same',
    'c71cc263a9ae83df': 'the same',
    '5361594862987dd2': 'the same',
}


def main():
    folder = Path(sys.argv[1]).resolve()
    disc = ROOT / 'local/xbox-retail'
    files = sorted(p for p in folder.rglob('*') if p.is_file())
    bad = []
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
