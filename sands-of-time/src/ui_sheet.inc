/* The game's sheets of letters and buttons at twice the size (ui_sheet.h),
 * part of nv2a_hw_native.inc. The first draw of a sheet gives it to a thread
 * and shows the disc's own picture; the first draw after the thread is done
 * takes the new one. The result is kept in ui-<key>.bin beside the shader
 * cache, so the work is done once, and later starts read all such files before
 * the first letter is drawn. SANDS_SHARP_UI=0 leaves the sheets alone. */
#include "ui_sheet.h"
#include <dirent.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { SANDS_SHEETS = 16, SANDS_SHEETS_KEPT = 12, SANDS_SHEET_FREE = 0, SANDS_SHEET_ASKED, SANDS_SHEET_READY, SANDS_SHEET_NONE };
typedef struct {
    uint64_t key;
    uint32_t w, h, *in, *out;
    _Atomic int state;
} SandsSheet;
typedef struct { char magic[8]; uint64_t key; uint32_t w, h; uint64_t sum; } SandsSheetFile;
#define SANDS_SHEET_MAGIC "SVSHEET1"
static SandsSheet s_sheets[SANDS_SHEETS];
static pthread_mutex_t s_sheet_one = PTHREAD_MUTEX_INITIALIZER;   /* one after another */

static uint64_t sands_sheet_key(const uint32_t *px, size_t n)
{
    uint64_t h = 14695981039346656037ull;
    while (n--) h = (h ^ *px++) * 1099511628211ull;
    return h;
}
static int sands_sheet_file(SandsSheet *s, int save)
{
    char name[48], part[56];
    SandsSheetFile f = {SANDS_SHEET_MAGIC, s->key, s->w, s->h, 0}, g;
    const size_t n = (size_t)s->w * s->h * 4;
    FILE *file;
    int ok;
    snprintf(name, sizeof name, "ui-%016llx.bin", (unsigned long long)s->key);
    if (save) {
        snprintf(part, sizeof part, "%s.part", name);
        f.sum = sands_sheet_key(s->out, n);
        if (!(file = fopen(part, "wb"))) return 0;
        ok = fwrite(&f, sizeof f, 1, file) == 1 && fwrite(s->out, 4, n, file) == n;
        ok = (fclose(file) == 0) & ok;
        if (!ok || rename(part, name)) { remove(part); return 0; }
        return 1;
    }
    if (!(file = fopen(name, "rb"))) return 0;
    ok = fread(&g, sizeof g, 1, file) == 1 && !memcmp(&g, &f, offsetof(SandsSheetFile, sum)) &&
         (s->out = (uint32_t *)malloc(n * 4)) && fread(s->out, 4, n, file) == n && sands_sheet_key(s->out, n) == g.sum;
    fclose(file);
    if (!ok) { free(s->out); s->out = NULL; }
    return ok;
}
static int sands_sheets_on(void)
{
    static _Atomic int on = -1;
    int v = atomic_load_explicit(&on, memory_order_relaxed);
    if (v < 0) { const char *e = getenv("SANDS_SHARP_UI"); atomic_store_explicit(&on, v = !(e && *e == '0'), memory_order_relaxed); }
    return v;
}
/* The sheets that earlier starts have kept. Runs before the first draw asks. */
static void sands_sheets_kept(void)
{
    DIR *dir = sands_sheets_on() ? opendir(".") : NULL;
    const struct dirent *e;
    const uint64_t start = sands_mono_ns();
    int n = 0;
    while (dir && n < SANDS_SHEETS_KEPT && (e = readdir(dir))) {
        SandsSheet *s = &s_sheets[n];
        SandsSheetFile f;
        unsigned long long key;
        FILE *file;
        int end = 0, ok;
        if (sscanf(e->d_name, "ui-%16llx.bin%n", &key, &end) != 1 || !end || e->d_name[end] || !(file = fopen(e->d_name, "rb"))) continue;
        ok = fread(&f, sizeof f, 1, file) == 1 && f.key == key && f.w && f.w <= 512 && f.h && f.h <= 256;
        fclose(file);
        if (!ok) continue;
        s->key = key; s->w = f.w; s->h = f.h;
        if (!sands_sheet_file(s, 0)) continue;
        atomic_store_explicit(&s->state, SANDS_SHEET_READY, memory_order_release);
        n++;
    }
    if (dir) closedir(dir);
    if (n) fprintf(stderr, "[SANDS] sharp sheets: %d from the card, %.0f ms\n", n, (double)(sands_mono_ns() - start) / 1e6);
}
static void *sands_sheet_work(void *arg)
{
    SandsSheet *s = (SandsSheet *)arg;
    uint64_t start;
    int kept;
    pthread_setname_np(pthread_self(), "sands-sheets");
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    pthread_mutex_lock(&s_sheet_one);
    start = sands_mono_ns();
    kept = sands_sheet_file(s, 0);
    if (!kept) s->out = sands_sheet_double(s->in, s->w, s->h);
    fprintf(stderr, "[SANDS] sharp sheet %ux%u: %s, %.0f ms\n", s->w, s->h,
            kept ? "from the card" : s->out ? "made" : "no memory", (double)(sands_mono_ns() - start) / 1e6);
    free(s->in); s->in = NULL;
    atomic_store_explicit(&s->state, s->out ? SANDS_SHEET_READY : SANDS_SHEET_NONE, memory_order_release);
    if (s->out && !kept) sands_sheet_file(s, 1);
    pthread_mutex_unlock(&s_sheet_one);
    return NULL;
}
/* A cut-out sheet of the interface: 32-bit colour, clear and solid texels. */
static int sands_sheet_fits(const Texture *t, const uint32_t *px, uint32_t w, uint32_t h)
{
    size_t clear = 0, solid = 0;
    const size_t n = (size_t)w * h;
    if (!sands_sheets_on() || t->color != 0x06 || w < 256 || w > 512 || h < 64 || h > 256) return 0;
    for (size_t i = 0; i < n; i++) { clear += (px[i] >> 24) == 0; solid += (px[i] >> 24) == 255; }
    return clear * 8 > n && solid * 64 > n;
}
/* px: the sheet as the disc has it, w*h. Returns what to upload. `wait` gets
 * the place to ask about later (sands_sheet_late), or 0. */
static uint32_t *sands_sheet_use(const Texture *t, uint32_t *px, uint32_t *w, uint32_t *h, int *hd, int *wait)
{
    SandsSheet *s = NULL;
    uint64_t key;
    uint32_t *out;
    int state;
    *wait = 0;
    if (!sands_sheet_fits(t, px, *w, *h)) return px;
    key = sands_sheet_key(px, (size_t)*w * *h);
    for (int i = 0; i < SANDS_SHEETS; i++) {
        SandsSheet *k = &s_sheets[i];
        if (atomic_load_explicit(&k->state, memory_order_acquire) == SANDS_SHEET_FREE) { if (!s) s = k; }
        else if (k->key == key && k->w == *w && k->h == *h) { s = k; break; }
    }
    if (!s) return px;
    state = atomic_load_explicit(&s->state, memory_order_acquire);
    if (state == SANDS_SHEET_FREE) {
        pthread_t thread;
        const size_t bytes = (size_t)*w * *h * 4;
        s->key = key; s->w = *w; s->h = *h; s->out = NULL;
        if (!(s->in = (uint32_t *)malloc(bytes))) return px;
        memcpy(s->in, px, bytes);
        atomic_store_explicit(&s->state, SANDS_SHEET_ASKED, memory_order_release);
        if (pthread_create(&thread, NULL, sands_sheet_work, s)) {
            free(s->in); s->in = NULL;
            atomic_store_explicit(&s->state, SANDS_SHEET_NONE, memory_order_release);
            return px;
        }
        pthread_detach(thread);
        state = SANDS_SHEET_ASKED;
    }
    if (state == SANDS_SHEET_ASKED) *wait = (int)(s - s_sheets) + 1;
    if (state != SANDS_SHEET_READY || !(out = (uint32_t *)malloc((size_t)*w * *h * 16))) return px;
    memcpy(out, s->out, (size_t)*w * *h * 16);
    free(px);
    *w *= 2; *h *= 2; *hd = 1;
    return out;
}
static int sands_sheet_late(int wait)
{
    return wait && atomic_load_explicit(&s_sheets[wait - 1].state, memory_order_acquire) >= SANDS_SHEET_READY;
}
/* The NV2A cuts vertex positions to 1/16 pixel. Direct3D 8 on the Xbox adds
 * 0.53125 to them, so a sprite's edge at 3.53125 becomes 3.5: the middle of a
 * pixel. Uncut, each sprite starts and ends a pixel late, and a letter shows
 * a line of its neighbour on the sheet. Cut sprites the same way. */
static float sands_sprite_cut(const NgSurface *s)
{
    const Texture *t = &s_gpu.texs[0];
    return s->w >= 640 && !s_gpu.depth_test && (!s_gpu.depth_mask || s_gpu.blend_enable) &&
           t->valid && !t->cube && tex_size_from_format(t->color) ? -1.0f / 32 : 0;
}
