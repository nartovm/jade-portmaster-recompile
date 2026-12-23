"""Check the active PSC prefix of the actual Vulkan binaries from DXC."""
from pathlib import Path
import struct
import sys


def check(path):
    data = path.read_bytes()
    words = struct.unpack('<%dI' % (len(data) // 4), data)
    assert words[0] == 0x07230203
    constants, offsets, pointers, blocks, indices = {}, {}, {}, {}, []
    i = 5
    while i < len(words):
        op, size = words[i] & 65535, words[i] >> 16
        assert size and i + size <= len(words)
        a = words[i + 1:i + size]
        if op == 72 and a[2] == 35:  # OpMemberDecorate Offset
            offsets[a[0], a[1]] = a[3]
        elif op == 32:  # OpTypePointer
            pointers[a[0]] = a[2]
        elif op == 43:  # OpConstant
            constants[a[1]] = a[2]
        elif op == 59 and a[2] == 2:  # OpVariable Uniform
            blocks[a[1]] = pointers[a[0]]
        elif op == 65 and a[2] in blocks:  # OpAccessChain, reject dynamic indices
            indices.append(tuple(constants[x] for x in a[3:]))
        i += size
    (block,) = blocks.values()
    assert [offsets[block, i] for i in range(12)] == [
        0, 128, 256, 384, 400, 416, 432, 448, 464, 528, 544, 608]
    for chain in indices:
        if chain[0] in (0, 1, 2, 8, 10, 11):
            assert chain[1] == 0, chain
    assert (11, 0) in indices
    end = max(offsets[block, chain[0]] + 16 for chain in indices)
    assert end == 624
    print(f'{path.name} active prefix {end} bytes')


for name in ('ps_simple', 'ps_simple_alpha'):
    check(Path(sys.argv[1]) / (name + '.spirv'))
