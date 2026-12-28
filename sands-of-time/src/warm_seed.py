"""warm_seed.py <out> <journal>...: one list of the pipelines that several
vulkan-prewarm.bin journals have (prewarm.h), for the game to prepare on a
console that has not met them. A journal holds the game's vertex programs, so
the list stays out of the repository: prepare.py takes it from
local/pgo/pipelines.seed when it is there. Later journals are prepared first."""
import struct
import sys

HEADER = struct.Struct('=5I')
MAGIC, LIMIT = 0x5350534F, 4096
STRIDE, PACKED = 12, 0x80000000     # vertex_stride in the key, and its mark in compact.h


def checksum(data):
    h = 2166136261
    for word, in struct.iter_unpack('=I', data):
        h = (h ^ word) * 16777619 & 0xFFFFFFFF
    return h


def read(data):
    """The header and the keys of a journal, oldest first."""
    header = HEADER.unpack_from(data)
    size = header[3]
    if header[0] != MAGIC or header[4] != LIMIT or size % 4 or size < 12:
        raise ValueError('not a pipeline journal')
    records = []
    for at in range(HEADER.size, len(data) - size + 1, size):
        record = data[at:at + size]
        serial, = struct.unpack_from('=I', record)
        if serial and (serial - 1) % LIMIT == (at - HEADER.size) // size and \
                struct.unpack_from('=I', record, size - 4)[0] == checksum(record[:-4]):
            records.append((serial, record[4:-4]))
    return header, [key for _, key in sorted(records)]


def usable(key):
    """A journal keeps what older builds drew. No draw asks any more for the
    vertices as they were before compact.h, and the game skips such records."""
    stride, = struct.unpack_from('=I', key, STRIDE * 4)
    return not stride or bool(stride & PACKED)


def merge(journals):
    headers, keys = zip(*map(read, journals))
    if len(set(headers)) != 1:
        raise ValueError('the journals come from different builds')
    unique = list(dict.fromkeys(key for part in keys for key in part if usable(key)))[-LIMIT:]
    out = [HEADER.pack(*headers[0])]
    for serial, key in enumerate(unique, 1):
        record = struct.pack('=I', serial) + key
        out.append(record + struct.pack('=I', checksum(record)))
    return b''.join(out), len(unique)


def extend(seed, extra):
    """Keep the original seed as an exact prefix for SANDS_WARM_EXTRA=0.

    An optional journal from play must never evict a map's existing key.
    A full list needs an explicit choice of what to drop when rebuilding it.
    """
    data, _ = merge([seed, extra])
    if not data.startswith(seed):
        raise ValueError('extra pipelines would replace part of the original seed')
    return data


if __name__ == '__main__':
    data, count = merge([open(name, 'rb').read() for name in sys.argv[2:]])
    with open(sys.argv[1], 'wb') as out:
        out.write(data)
    print(f'{count} pipelines, {len(data) >> 10} KiB')
