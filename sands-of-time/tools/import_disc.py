"""Take the files out of the image of your own Xbox disc: an .iso, or a .zip that
holds one. The image is checked before anything is written, and only read."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile
import zipfile
import zlib

# The game's executable, American release (NTSC-U). Some images of the disc
# have the second form; those are checked whole.
XBE = '753c58b191279bf4d1a8b28a936df36aa222ed566487ab1fbdfcd090e91ee379'
XBE_2 = 'e033b6d8b768dbf38730a7d32a73161c47865d943a9b88fc72b2c68a6b5df567'
ISO_2 = '2b7cf34cbde5d417da8477b5a92ebd7828d604978c2f2098ba3f34ba0b9cbb66'
MAGIC = b'MICROSOFT*XBOX*MEDIA'
SECTOR = 2048
ISO_SIZE = 7825162240
CHUNK = 2**20
REQUIRED = {'default.xbe', 'prince.bf', 'shaders.bin', 'video', 'sound', 'media'}


def log(message):
    print(message, flush=True)


def bare(archive):
    return archive.suffix.lower() == '.iso'


def region(f, offset, length):
    if offset < 0 or length < 0 or offset + length > os.fstat(f.fileno()).st_size:
        raise ValueError('Disc extent outside image')
    f.seek(offset)
    while length:
        data = f.read(min(length, CHUNK))
        if not data:
            raise ValueError('Truncated image')
        length -= len(data)
        yield data


def index_disc(f):
    # XDVDFS volume descriptor, then binary directory trees. Offsets in directory
    # entries are in four-byte units. https://xboxdevwiki.net/XDVDFS
    for base in (0x30600 * SECTOR, 0, 0x2080000, 0xFD90000):
        if base + 33 * SECTOR > os.fstat(f.fileno()).st_size:
            continue
        header = b''.join(region(f, base + 32 * SECTOR, SECTOR))
        if header.startswith(MAGIC) and header.endswith(MAGIC):
            break
    else:
        raise ValueError('No Xbox game partition')
    files = {}
    seen = set()
    budget = os.fstat(f.fileno()).st_size

    def visit(path, sector, size):
        nonlocal budget
        if not size:
            return
        if sector in seen or len(path.parts) > 24 or size > 8 * CHUNK or size > budget:
            raise ValueError('Invalid directory')
        seen.add(sector)
        budget -= size
        table = b''.join(region(f, base + sector * SECTOR, size))
        todo, visited, names = [0], set(), set()
        while todo:
            pos = todo.pop()
            if pos in visited or pos + 14 > size:
                raise ValueError('Invalid directory link')
            visited.add(pos)
            left, right, start, length, flags, n = struct.unpack_from('<HHIIBB', table, pos)
            todo.extend(x * 4 for x in (left, right) if x)
            name = table[pos + 14:pos + 14 + n].decode('ascii')
            if (not name or len(name) != n or name in ('.', '..') or
                    any(c in name for c in '/\\:\x00') or name.lower() in names or
                    any(ord(c) < 32 for c in name) or name.endswith(('.', ' '))):
                raise ValueError('Unsafe or duplicate disc filename')
            names.add(name.lower())
            child = path / name
            if flags & 0x10:
                visit(child, start, length)
            else:
                budget -= length
                if budget < 0 or len(files) >= 100000:
                    raise ValueError('Disc contents exceed budget')
                files[child] = (base + start * SECTOR, length)

    visit(Path(), *struct.unpack_from('<II', header, 20))
    return files


def import_disc(archive, dest):
    if dest.exists():
        raise FileExistsError(dest)
    dest.parent.mkdir(parents=True, exist_ok=True)
    before = archive.stat()
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        iso, game = archive if bare(archive) else Path(tmp) / 'disc.iso', Path(tmp) / 'xbox-retail'
        checksum = hashlib.sha256()
        if bare(archive):
            if before.st_size != ISO_SIZE:
                raise ValueError(f'Expected the image of a whole Xbox disc: {ISO_SIZE} bytes, not {before.st_size}')
            log('Checking the image')
            with iso.open('rb') as src:
                while data := src.read(CHUNK):
                    checksum.update(data)
        else:
            with zipfile.ZipFile(archive) as z:
                members = [x for x in z.infolist() if not x.is_dir()]
                if len(members) != 1 or members[0].file_size != ISO_SIZE or not bare(Path(members[0].filename)):
                    raise ValueError(f'Expected one .iso of a whole Xbox disc, {ISO_SIZE} bytes, in the .zip')
                log('Unpacking and checking the image')
                with z.open(members[0]) as src, iso.open('xb') as out:
                    while data := src.read(CHUNK):
                        out.write(data)
                        checksum.update(data)
        if before.st_mtime_ns != archive.stat().st_mtime_ns:
            raise ValueError('The image changed while it was read')
        with iso.open('rb') as f:
            files = index_disc(f)
            roots = {p.parts[0].lower(): p.parts[0] for p in files}
            if not REQUIRED.issubset(roots):
                raise ValueError('Files of the game are missing from the disc')
            xbe = hashlib.sha256()
            for data in region(f, *files[Path(roots['default.xbe'])]):
                xbe.update(data)
            second = xbe.hexdigest() == XBE_2 and checksum.hexdigest() == ISO_2
            if not second and xbe.hexdigest() != XBE:
                raise ValueError('Not the American release (NTSC-U): unexpected SHA-256 of default.xbe, ' + xbe.hexdigest())
            log('The American release: taking its files out')
            for name, extent in files.items():
                target = game / name
                target.parent.mkdir(parents=True, exist_ok=True)
                with target.open('xb') as out:
                    for data in region(f, *extent):
                        out.write(data)
        report = {'iso_sha256': checksum.hexdigest(), 'xbe_sha256': xbe.hexdigest(), 'files': len(files)}
        game.rename(dest)
        dest.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
        log(f'{len(files)} files are in {dest}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path, help='your disc: an .iso, or a .zip with one .iso in it')
    image = parser.parse_args().image
    dest = Path(__file__).resolve().parents[1] / 'local/xbox-retail'
    if not image.is_file():
        raise SystemExit(f'No such file: {image}')
    if not bare(image) and not zipfile.is_zipfile(image):
        raise SystemExit(f'Neither an .iso nor a .zip: {image}')
    try:
        import_disc(image, dest)
    except FileExistsError:
        raise SystemExit(f'Already there: {dest}')
    except (ValueError, zipfile.BadZipFile, EOFError, zlib.error) as error:
        raise SystemExit(f'{image}: {error}')


if __name__ == '__main__':
    main()
