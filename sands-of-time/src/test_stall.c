#include <assert.h>
#include "stall.h"

static void name(char *out, uintptr_t address)
{
    snprintf(out, STALL_NAME, "%s+0x%" PRIxPTR, address < 256 ? "sands" : "libc.so.6", address % 256);
}

int main(void)
{
    uint64_t start = 47000000000ull;
    assert(!stall_due(0, start, 0, 0));
    assert(!stall_due(start, start - 1, 0, 0));
    assert(!stall_due(start, start + 100000000, 0, 0));
    assert(stall_due(start, start + 100000001, 0, 0));
    assert(!stall_due(start, start + 108000000, 1, 0));
    assert(stall_due(start, start + 111000000, 1, 0));
    assert(stall_due(start, start + 490000001, 39, 59));
    assert(!stall_due(start, start + 500000000, 40, 59));
    assert(!stall_due(start, start + 500000000, 0, 60));

    StallPlace p[STALL_SAMPLES];
    StallHit hits[STALL_SAMPLES];
    assert(!stall_top(hits, p, 0));
    for (unsigned i = 0; i < 40; i++) p[i] = (StallPlace){i + 1, 4, 0};
    for (unsigned i = 30; i < 40; i++) p[i] = (StallPlace){9, 8, 0};
    assert(stall_top(hits, p, 40) == 8);
    assert(hits[0].place.pc == 9 && hits[0].place.lr == 8 && hits[0].hits == 10);
    for (unsigned i = 1; i < 8; i++) assert(hits[i].place.pc == i && hits[i].hits == 1);

    StallStat a = stall_stat("234 (some ) name) S 4 5 6 7 -1 9 10 11 12 13 4294967297 82 0 0");
    StallStat b = stall_stat("234 (sands) R 4 5 6 7 -1 9 10 11 12 13 4294967298 82");
    assert(!stall_stat("234 (short) R 1 2").state);
    char line[1024];
    p[0] = (StallPlace){0x1ac, 0x48, 0x48};
    p[1] = p[2] = (StallPlace){0x1ac, 0x48, 0x90};
    stall_line(line, sizeof line, 19410, 192.7, p, 3, a, b, name);
    assert(!strcmp(line, "[STALL] f=19410 ms=192.7 samples=3: libc.so.6+0xac x2 (lr=sands+0x48 fp=sands+0x90)"
                         " libc.so.6+0xac x1 (lr=sands+0x48) state=S->R (waiting->running/runnable)"
                         " utime=4294967297->4294967298 stime=82->82"));
    stall_line(line, sizeof line, 7, 101, p, 0, a, (StallStat){0}, name);
    assert(!strcmp(line, "[STALL] f=7 ms=101.0 samples=0: state=? utime=? stime=?"));
    memset(line, '!', sizeof line);
    stall_line(line, 32, 7, 101, p, 3, a, b, name);
    assert(line[31] == 0 && line[32] == '!');
    return 0;
}
