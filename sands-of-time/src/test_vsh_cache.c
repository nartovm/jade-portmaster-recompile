#define _GNU_SOURCE
#include <assert.h>
#include <unistd.h>
#include "vsh_cache.h"

static SandsAsmCache a, b;
static void code(uint32_t *w, uint32_t n, uint32_t seed)
{
    w[0] = n << 16 | 0x2078u;
    for (uint32_t i = 1; i <= n * 4; i++) w[i] = seed * i;
}
static long length(const char *path)
{
    FILE *f = fopen(path, "rb"); long n; assert(f); fseek(f, 0, SEEK_END); n = ftell(f); fclose(f); return n;
}
static void reload(SandsAsmCache *c, const char *path)
{
    for (uint32_t i = 0; i < c->count; i++) free(c->entry[i].data);
    memset(c, 0, sizeof *c); sands_asm_load(c, path);
}

int main(void)
{
    char path[] = "/tmp/vsh-cache-XXXXXX";
    uint32_t x[1 + 8], y[1 + 12], n = 0;
    int fd = mkstemp(path);
    long whole;
    assert(fd >= 0); close(fd); unlink(path);
    code(x, 2, 3); code(y, 3, 5);
    sands_asm_load(&a, path);                       /* no file yet */
    assert(!a.count && !sands_asm_find(&a, "one", 3, &n));
    assert(sands_asm_add(&a, "one", 3, x, sizeof x));
    assert(sands_asm_add(&a, "two!", 4, y, sizeof y));
    assert(!sands_asm_add(&a, "bad", 3, x, sizeof x - 4));      /* size disagrees with the token */
    assert(!sands_asm_add(&a, "", 0, x, sizeof x));
    x[0] ^= 1;
    assert(!sands_asm_add(&a, "bad", 3, x, sizeof x));          /* not a vertex program */
    x[0] ^= 1;
    reload(&b, path);
    assert(b.count == 2 && !b.damaged);
    assert(!memcmp(sands_asm_find(&b, "one", 3, &n), x, sizeof x) && n == sizeof x);
    assert(!memcmp(sands_asm_find(&b, "two!", 4, &n), y, sizeof y) && n == sizeof y);
    assert(!sands_asm_find(&b, "two", 3, &n) && !sands_asm_find(&b, "onE", 3, &n));
    /* A torn last record is dropped, and the next addition repairs the file. */
    whole = length(path);
    assert(!truncate(path, whole - 7));
    reload(&b, path);
    assert(b.count == 1 && b.damaged && sands_asm_find(&b, "one", 3, &n));
    assert(sands_asm_add(&b, "two!", 4, y, sizeof y) && !b.damaged && length(path) == whole);
    reload(&b, path);
    assert(b.count == 2 && !b.damaged);
    /* A flipped bit in the code never reaches the game. */
    { FILE *f = fopen(path, "r+b"); assert(f); fseek(f, whole - 3, SEEK_SET); fputc(0xEE, f); fclose(f); }
    reload(&b, path);
    assert(b.count == 1 && b.damaged);
    /* Some other file is not appended to but replaced. */
    { FILE *f = fopen(path, "wb"); assert(f); fputs("something else", f); fclose(f); }
    reload(&b, path);
    assert(!b.count && b.damaged && sands_asm_add(&b, "one", 3, x, sizeof x));
    reload(&b, path);
    assert(b.count == 1 && !b.damaged);
    unlink(path);
    return 0;
}
