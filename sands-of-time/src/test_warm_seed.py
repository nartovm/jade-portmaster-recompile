"""The merged pipeline list: every key once, damaged records and the vertex
form of older builds left out, and the journal's own reader (prewarm.h)
accepts it from memory."""
from pathlib import Path
import struct
import subprocess
import tempfile

import warm_seed

here = Path(__file__).resolve().parent
KEY = 15 + 3 + 136 * 4 + 41     # words, as in test_prewarm.c


def journal(ids, build=12345, stride=0x8000009B):
    out = [warm_seed.HEADER.pack(warm_seed.MAGIC, 1, build, KEY * 4 + 8, warm_seed.LIMIT)]
    for serial, ident in enumerate(ids, 1):
        words = [ident, *range(1, KEY)]
        words[warm_seed.STRIDE] = stride
        record = struct.pack(f'={KEY + 1}I', serial, *words)
        out.append(record + struct.pack('=I', warm_seed.checksum(record)))
    return b''.join(out)


size = KEY * 4 + 8
first, second = journal([1, 2, 3]), bytearray(journal([3, 4, 5, 6]))
second[20 + size * 2 + 40] ^= 1     # 5 is damaged
second += b'\1' * 100               # and the tail is torn
data, count = warm_seed.merge([journal([7, 8], stride=64), first, bytes(second)])
header, keys = warm_seed.read(data)
assert count == 5 and [struct.unpack_from('=I', k)[0] for k in keys] == [1, 2, 3, 4, 6]
assert header == warm_seed.read(first)[0] and len(data) == 20 + 5 * size
assert warm_seed.merge([journal([1, 2], stride=0)])[1] == 2     # no vertex buffer at all
for bad in ([first, journal([1], build=9)], [b'\0' * 64]):
    try:
        warm_seed.merge(bad)
    except ValueError:
        continue
    raise AssertionError('accepted a foreign journal')

source = (here / 'test_prewarm.c').read_text()
main = source.index('int main(void)')
source = source[:main] + r'''
static uint32_t met[8], nmet;
static void note(const SandsWarmKey *k) { met[nmet++] = k->state[0]; }
int main(int argc, char **argv)
{
    static unsigned char data[1 << 20];
    FILE *f = fopen(argv[1], "rb");
    size_t n = fread(data, 1, sizeof data, f);
    SandsWarmLog log = { .file = fmemopen(data, n, "rb") };
    (void)argc; (void)collect; (void)read_log; (void)add;
    assert(sizeof(SandsWarmRecord) == ''' + str(size) + r''' && log.file);
    sands_warm_read(&log, note);
    assert(nmet == 5 && met[0] == 6 && met[1] == 4 && met[4] == 1);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp / 'seed').write_bytes(data)
    (tmp / 't.c').write_text(source)
    subprocess.run(['clang-21', '-std=c11', '-O2', '-I' + str(here), tmp / 't.c', '-o', tmp / 't'], check=True)
    subprocess.run([tmp / 't', tmp / 'seed'], check=True)
print('merged pipeline list OK')
