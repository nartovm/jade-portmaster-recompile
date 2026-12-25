/* check-kit KIT_FILES.txt [STEP GAME_FILE]...: pieces of the game's files in
 * the files listed. Every STEP bytes of a game file, 32 bytes are remembered;
 * then every position of every file is compared with them, so a copy of STEP+31
 * bytes or more cannot hide, wherever it lies. Prints file, place, length and
 * the game file. Runs of a few repeated values and counters are not remembered. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

enum { W = 32, BITS = 24 };
struct piece { uint64_t hash; const unsigned char *at; uint32_t file; };
static struct piece *table;
static size_t pieces;
static struct { const char *name; unsigned char *data; size_t size; } *game;

/* Mapped, not read: the disc is larger than the memory of many a computer. */
static unsigned char *load(const char *name, size_t *size)
{
    struct stat st;
    int f = open(name, O_RDONLY);
    if (f < 0 || fstat(f, &st)) { perror(name); exit(2); }
    *size = (size_t)st.st_size;
    void *data = *size ? mmap(NULL, *size, PROT_READ, MAP_PRIVATE, f, 0) : NULL;
    if (data == MAP_FAILED) { perror(name); exit(2); }
    close(f);
    return data;
}

static const uint64_t P = 0x9E3779B97F4A7C15u | 1;

static uint64_t hash(const unsigned char *p)
{
    uint64_t h = 0;
    for (int i = 0; i < W; i++) h = h * P + p[i] + 1;
    return h;
}

static int plain(const unsigned char *p)
{
    unsigned char seen[256] = { 0 };
    int n = 0;
    for (int i = 0; i < W; i++) n += !seen[p[i]]++;
    if (n < 10) return 1;
    /* 1, 2, 3... in 1, 2 or 4 bytes, either end first, begun anew now and then. */
    for (int k = 1; k <= 4; k *= 2) {
        int up = 0, down = 0, of = W / k - 2;
        for (int i = 0; i + 2 * k <= W; i += k) {
            uint32_t le[2] = { 0 }, be[2] = { 0 };
            for (int j = 0; j < 2; j++)
                for (int n = 0; n < k; n++) {
                    le[j] |= (uint32_t)p[i + j * k + n] << 8 * n;
                    be[j] = be[j] << 8 | p[i + j * k + n];
                }
            up += le[1] == le[0] + 1, down += be[1] == be[0] + 1;
        }
        if (up >= of - 3 || down >= of - 3) return 1;
    }
    return 0;
}

static size_t slot(uint64_t h) { return (size_t)((h ^ h >> 29) * 0xBF58476D1CE4E5B9u >> (64 - BITS)); }

int main(int argc, char **argv)
{
    int games = 0, found = 0;
    uint64_t out = 1;
    for (int i = 0; i < W; i++) out *= P;
    table = calloc((size_t)1 << BITS, sizeof *table);
    game = calloc((size_t)argc, sizeof *game);
    if (!table || !game) return 2;
    for (int a = 2; a + 1 < argc; a += 2, games++) {
        size_t step = strtoul(argv[a], NULL, 0);
        game[games].name = argv[a + 1];
        game[games].data = load(argv[a + 1], &game[games].size);
        for (size_t at = 0; at + W <= game[games].size; at += step) {
            const unsigned char *p = game[games].data + at;
            if (plain(p)) continue;
            uint64_t h = hash(p);
            size_t s = slot(h);
            while (table[s].at && table[s].hash != h) s = (s + 1) & (((size_t)1 << BITS) - 1);
            if (table[s].at) continue;
            table[s] = (struct piece){ h, p, (uint32_t)games };
            if (++pieces > ((size_t)1 << BITS) * 3 / 4) { fputs("table full\n", stderr); return 2; }
        }
    }
    FILE *list = fopen(argv[1], "r");
    char name[4096];
    size_t bytes = 0, files = 0;
    while (list && fgets(name, sizeof name, list)) {
        name[strcspn(name, "\n")] = 0;
        size_t size;
        unsigned char *data = load(name, &size);
        bytes += size, files++;
        if (size >= W) {
            uint64_t h = hash(data);
            for (size_t at = 0;; at++) {
                for (size_t s = slot(h); table[s].at; s = (s + 1) & (((size_t)1 << BITS) - 1)) {
                    if (table[s].hash != h) continue;
                    if (memcmp(table[s].at, data + at, W)) break;
                    const unsigned char *g = table[s].at, *end = game[table[s].file].data + game[table[s].file].size;
                    size_t n = W;
                    while (at + n < size && g + n < end && g[n] == data[at + n]) n++;
                    printf("%s\t%zu\t%zu\t%s\t%zu\n", name, at, n, game[table[s].file].name, (size_t)(g - game[table[s].file].data));
                    found++;
                    at += n - W;
                    h = hash(data + at);
                    break;
                }
                if (at + W >= size) break;
                h = h * P + data[at + W] + 1 - (data[at] + (uint64_t)1) * out;
            }
        }
        if (data) munmap(data, size);
    }
    fprintf(stderr, "%zu files, %zu MB, against %zu pieces of %d files of the game\n", files, bytes >> 20, pieces, games);
    return found != 0;
}
