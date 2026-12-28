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
assert warm_seed.extend(first, bytes(second)) == data
assert warm_seed.extend(first, first) == first
assert data[:len(first)] == first
try:
    warm_seed.extend(first, journal(range(10, 10 + warm_seed.LIMIT)))
except ValueError:
    pass
else:
    raise AssertionError('optional journal evicted a map pipeline')
for bad in ([first, journal([1], build=9)], [b'\0' * 64]):
    try:
        warm_seed.merge(bad)
    except ValueError:
        continue
    raise AssertionError('accepted a foreign journal')

source = (here / 'test_prewarm.c').read_text()
main = source.index('int main(void)')
loader = (here / 'prewarm.inc').read_text().split('static void sands_warm_known(void)', 1)[1]
loader = 'static void sands_warm_known(void)' + loader.split('\n}', 1)[0] + '\n}'
source = source[:main] + f'#define SANDS_WARM_BASE_BYTES {len(first)}u\n' + r'''
static uint32_t met[8], nmet;
static unsigned char sands_warm_seed[''' + str(len(data)) + r'''];
static struct { unsigned maps, queued; } sands_warm;
static void sands_warm_restore(const SandsWarmKey *k) {
    assert(sands_warm.maps && nmet < 8);
    met[nmet++] = k->state[0];
    sands_warm.queued++;
}
''' + loader + r'''
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(sands_warm_seed, sizeof sands_warm_seed, 1, f) == 1);
    fclose(f);
    (void)argc; (void)collect; (void)read_log; (void)add;
    assert(sizeof(SandsWarmRecord) == ''' + str(size) + r''');
    unsetenv("SANDS_WARM_SEED");
    unsetenv("SANDS_WARM_EXTRA");
    sands_warm_known();
    assert(nmet == 5 && met[0] == 6 && met[1] == 4 && met[4] == 1);
    nmet = 0;
    setenv("SANDS_WARM_EXTRA", "0", 1);
    sands_warm_known();
    assert(nmet == 3 && met[0] == 3 && met[1] == 2 && met[2] == 1);
    nmet = 0;
    setenv("SANDS_WARM_SEED", "0", 1);
    sands_warm_known();
    assert(!nmet && !sands_warm.maps);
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
