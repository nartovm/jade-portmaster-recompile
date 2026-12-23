"""vsh_table.py <out> <vertex-assembly.bin>...: the vertex programs those
files hold (vsh_cache.h), as the table that is built into the game. They come
from the player's own game, so the table stays out of the repository:
prepare.py takes it from local/pgo/vertex-programs.bin when it is there."""
import struct
import sys


def read(data):
    if data[:8] != b'SVASM001':
        raise ValueError('not a file of vertex programs')
    at, out = 8, {}
    while at < len(data):
        text, code, want = struct.unpack_from('<3I', data, at)
        body = data[at + 12:at + 12 + text + code]
        h = 2166136261
        for b in body:
            h = (h ^ b) * 16777619 & 0xFFFFFFFF
        token, = struct.unpack_from('<I', body, text)
        if len(body) != text + code or h != want or token & 0xFFFF != 0x2078 or code != 4 + (token >> 16) * 16:
            raise ValueError('damaged record')
        out[body[:text]] = body[text:]
        at += 12 + text + code
    return out


def text_hash(text):
    h = 14695981039346656037
    for b in text:
        h = (h ^ b) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
    return h


def table(programs):
    unique, words, rows = {}, [], []
    for text, code in programs.items():
        first = len(words)
        for at in range(4, len(code), 16):
            words.append(unique.setdefault(code[at:at + 16], len(unique)))
        rows.append((text_hash(text), len(text), first, len(words) - first))
    rows.sort()
    if len(unique) > 65536 or len({r[0] for r in rows}) != len(rows):
        raise ValueError('too many instructions, or two texts with one hash')
    return b''.join([b'SVTABLE1', struct.pack('<3I', len(rows), len(unique), len(words))] +
                    [struct.pack('<5I', h & 0xFFFFFFFF, h >> 32, size, first, count) for h, size, first, count in rows] +
                    list(unique) + [struct.pack(f'<{len(words)}H', *words)])


if __name__ == '__main__':
    programs = {}
    for name in sys.argv[2:]:
        for text, code in read(open(name, 'rb').read()).items():
            if programs.setdefault(text, code) != code:
                raise ValueError(f'{name}: the same text gave another program')
    data = table(programs)
    with open(sys.argv[1], 'wb') as out:
        out.write(data)
    print(f'{len(programs)} vertex programs, {len(data) >> 10} KiB')
