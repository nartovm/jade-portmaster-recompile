"""The list of pipelines a tour of the maps needed (warm_seed.py) without the
game's programs in it, so that it can be in the repository.

    recipe.py <out> <seed>... --shaders <packed> --keys <keys> <packed>

pipelines.recipe is text: states of our own renderer, the few states of the
pixel combiners, and for each vertex program only the FNV-1a sum and length of
its packed words. The words come from the player's own disc when the game
starts: most from shaders.bin, the others from the title's own generator, whose
key stands next to the sum. table() is what the build embeds."""
from pathlib import Path
import struct
import sys

import warm_seed

MAGIC = b'SVRECIP1'
STATE, VS_WORDS, PS_WORDS = 15, 136 * 4, 41
FROM_DISC = 0xFFFFFFFF


def program_sum(words):
    h = 14695981039346656037
    for word in words:
        h = (h ^ word) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
    return h


def packed(path):
    """The programs of a dump: a count of instructions, then four words each."""
    data, at, out = Path(path).read_bytes(), 0, []
    while at < len(data):
        count, = struct.unpack_from('=I', data, at)
        out.append(struct.unpack_from(f'={count * 4}I', data, at + 4))
        at += 4 + count * 16
    return out


def make(seeds, disc, keys, generated):
    disc = set(packed(disc))
    generated = dict(reversed([(p, int(k, 16)) for k, p in zip(Path(keys).read_text().split(), packed(generated))]))
    programs, pixels, rows = {}, {}, {}
    for seed in seeds:
        for key in warm_seed.read(Path(seed).read_bytes())[1]:
            if not warm_seed.usable(key):
                continue
            words = struct.unpack(f'={len(key) // 4}I', key)
            count, has_ps = words[STATE + 1], words[STATE + 2]
            vs = words[STATE + 3:STATE + 3 + count * 4]
            ps = words[STATE + 3 + VS_WORDS:]
            if count and vs not in disc and vs not in generated:
                raise ValueError('a program that neither the disc nor the generator has')
            program = programs.setdefault(vs, len(programs)) if count else -1
            pixel = pixels.setdefault(ps, len(pixels)) if has_ps == 1 else -1
            rows[words[:STATE + 1] + (has_ps, program, pixel)] = None
    out = ['# Pipelines of The Sands of Time, made by recipe.py. No program of the game is in here.']
    for vs in programs:
        out.append(f'program {program_sum(vs):016x} {len(vs) // 4} ' + ('disc' if vs in disc else f'{generated[vs]:x}'))
    out += ['pixel ' + ' '.join(f'{w:x}' for w in ps) for ps in pixels]
    out += ['draw ' + ' '.join(f'{w:x}' if w >= 0 else '-' for w in row) for row in rows]
    return '\n'.join(out) + '\n'


def table(text):
    """MAGIC, three counts, {sum low, sum high, instructions, generator's key or
    FROM_DISC}, the pixel states, {state 15, format, has_ps, program, pixel}."""
    parts = {'program': [], 'pixel': [], 'draw': []}
    for line in text.splitlines():
        kind, *words = line.split()
        if kind == 'program':
            h = int(words[0], 16)
            parts[kind].append((h & 0xFFFFFFFF, h >> 32, int(words[1]), FROM_DISC if words[2] == 'disc' else int(words[2], 16)))
        elif kind != '#':
            parts[kind].append(tuple(FROM_DISC if w == '-' else int(w, 16) for w in words))
    size = {'program': 4, 'pixel': PS_WORDS, 'draw': STATE + 4}
    for kind, rows in parts.items():
        if any(len(row) != size[kind] for row in rows):
            raise ValueError(f'a damaged line: {kind}')
    for row in parts['draw']:
        if row[-2] != FROM_DISC and row[-2] >= len(parts['program']) or row[-1] != FROM_DISC and row[-1] >= len(parts['pixel']):
            raise ValueError('a line names what is not there')
    return MAGIC + struct.pack('=3I', *map(len, parts.values())) + b''.join(
        struct.pack(f'={len(row)}I', *row) for rows in parts.values() for row in rows)


if __name__ == '__main__':
    at = sys.argv.index('--shaders')
    text = make(sys.argv[2:at], sys.argv[at + 1], sys.argv[at + 3], sys.argv[at + 4])
    Path(sys.argv[1]).write_text(text)
    print(text.count('\ndraw '), 'pipelines,', len(text) >> 10, 'KiB,', len(table(text)) >> 10, 'KiB in the game')
