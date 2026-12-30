/* clang-21 -std=c11 -O3 -Wall -Wextra -Werror -I src \
 *   src/test_hwvideo.c -ldl -lm -o /tmp/test_hwvideo
 * Run with no arguments for self-tests, or --play <movie> for a 30-frame
 * playback probe. The default build needs neither SDL nor FFmpeg headers. */
#define SANDS_HWVIDEO_IMPLEMENTATION
#include "sands_hwvideo.h"
#include <math.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed: %s\n", __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static unsigned rng = 0x81d0af13;
static uint64_t checked;
static int max_error;

static uint8_t random_byte(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (uint8_t)rng;
}

static uint8_t clamp8(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* Studio-range reference from xboxrecomp/src/video/fb_present.c. */
static uint32_t yuv_to_rgb(int y, int u, int v)
{
    int c = 298 * (y - 16), d = u - 128, e = v - 128;
    return ((uint32_t)clamp8((c + 409 * e + 128) >> 8) << 16)
         | ((uint32_t)clamp8((c - 100 * d - 208 * e + 128) >> 8) << 8)
         |  (uint32_t)clamp8((c + 516 * d + 128) >> 8);
}

static uint32_t jpeg_rgb(int y, int u, int v)
{
    int d = u - 128, e = v - 128;
    return ((uint32_t)clamp8(y + ((359 * e + 128) >> 8)) << 16)
         | ((uint32_t)clamp8(y + ((-88 * d - 183 * e + 128) >> 8)) << 8)
         |  (uint32_t)clamp8(y + ((454 * d + 128) >> 8));
}

static void compare_frame(int w, int h, const uint8_t *y, const uint8_t *u,
                          const uint8_t *v, int ys, int us, int vs, uint32_t *dst)
{
    for (int full = 0; full < 2; ++full) {
        hwv_convert(dst, w, h, y, u, v, ys, us, vs, full);
        for (int j = 0; j < h; ++j) {
            for (int i = 0; i < w; ++i) {
                int a = y[j * ys + i];
                int b = u[j / 2 * us + i / 2];
                int c = v[j / 2 * vs + i / 2];
                uint32_t ref = full ? jpeg_rgb(a, b, c) : yuv_to_rgb(a, b, c);
                uint32_t got = dst[j * w + i];
                if (got == ref) continue;
                CHECK(!(got >> 24));
                for (int shift = 0; shift < 24; shift += 8) {
                    int diff = abs((int)((got >> shift) & 255) -
                                   (int)((ref >> shift) & 255));
                    if (diff > max_error) max_error = diff;
                }
                if (max_error > 1) {
                    fprintf(stderr, "%dx%d (%d,%d) full=%d YUV=%d,%d,%d "
                            "got %08x expected %08x\n", w, h, i, j, full, a, b, c,
                            got, ref);
                    exit(EXIT_FAILURE);
                }
            }
        }
        checked += (size_t)w * h;
    }
}

static void exhaustive(void)
{
    /* Every 2x2 block has four successive Y values. Each chroma column
     * covers a different U, and sweeping V visits all 2^24 combinations. */
    enum { W = 512, H = 128 };
    static uint8_t y[H][W], u[H / 2][W / 2], v[H / 2][W / 2];
    static uint32_t dst[W * H];
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            y[j][i] = (uint8_t)(2 * j + (i & 1));
            u[j / 2][i / 2] = (uint8_t)(i / 2);
        }
    for (int k = 0; k < 256; ++k) {
        memset(v, k, sizeof v);
        compare_frame(W, H, y[0], u[0], v[0], W, W / 2, W / 2, dst);
    }
}

static void test_frames(void)
{
    static const int sizes[][2] = {
        {1,1}, {2,3}, {7,8}, {15,17}, {16,16}, {17,15}, {31,29}, {32,1},
        {319,241}, {640,448}, {640,346}, {638,346}, {641,347}
    };
    static const uint8_t edges[] = {0, 1, 15, 16, 17, 127, 128, 129, 234,
                                    235, 236, 239, 240, 241, 254, 255};
    for (size_t s = 0; s < COUNT(sizes); ++s) {
        int w = sizes[s][0], h = sizes[s][1], ch = (h + 1) / 2;
        for (int mode = 0; mode < 4; ++mode) {
            int ys = w + mode * 3, us = (w + 1) / 2 + mode, vs = us + 2 * mode;
            int bytes = ys * h + (us + vs) * ch;
            uint8_t *y = malloc(bytes);
            uint32_t *dst = malloc((w * h + 2) * sizeof *dst);
            CHECK(y && dst);
            uint8_t *u = y + ys * h, *v = u + us * ch;
            for (int i = 0; i < bytes; ++i)
                y[i] = mode == 1 ? edges[random_byte() % COUNT(edges)] : random_byte();
            dst[0] = dst[1 + w * h] = 0xa5a5a5a5;
            if (mode == 3)
                compare_frame(w, h, y + ys * (h - 1), u + us * (ch - 1),
                              v + vs * (ch - 1), -ys, -us, -vs, dst + 1);
            else
                compare_frame(w, h, y, u, v, ys, us, vs, dst + 1);
            CHECK(dst[0] == 0xa5a5a5a5 && dst[1 + w * h] == 0xa5a5a5a5);
            free(y);
            free(dst);
        }
    }
}

static void test_rect(void)
{
    static const uint32_t cases[][8] = {
        {640,448, 640,480, 0,16,640,448},
        {640,346, 640,480, 0,67,640,346},
        {640,480, 640,480, 0,0,640,480},
        {640,432, 640,480, 0,24,640,432},
        {320,240, 640,480, 0,0,640,480},
        {320,240, 1280,720, 160,0,960,720},
        {640,448, 320,240, 0,8,320,224},
        {0,0, 640,480, 0,0,0,0}
    };
    for (size_t i = 0; i < COUNT(cases); ++i) {
        const uint32_t *c = cases[i];
        uint32_t r[4];
        hwv.w = c[0];
        hwv.h = c[1];
        sands_hwvideo_get_rect(c[2], c[3], r);
        CHECK(!memcmp(r, c + 4, sizeof r));
    }
}

static void test_audio(void)
{
    int base;
    CHECK(hwv_select(0, 0, &base) == 0);
    for (int i = 1; i <= 3; ++i)
        CHECK(hwv_select(i, 2, &base) == 1 && base == 0);
    CHECK(hwv_select(4, 1, &base) == 4 && base == 0);
    CHECK(hwv_select(20, 4, &base) == 4 && base == 16);
    CHECK(hwv_select(20, -1, &base) == 4 && base == 0);
    CHECK(hwv_select(20, INT32_MAX, &base) == 4 && base == 0);
    CHECK(hwv_select(6, 1, &base) == 4 && base == 0);

    const float expected[][2] = {
        {1,0}, {0,1}, {0.707f,0.707f}, {0.5f,0.5f}, {0.707f,0}, {0,0.707f}
    };
    for (int i = 0; i < 6; ++i) {
        float a[6] = {0};
        a[i] = 0.5f;
        HwvStereo front = hwv_contribution(0, a[0], a[1]);
        HwvStereo center = hwv_contribution(1, a[2], a[2]);
        HwvStereo lfe = hwv_contribution(2, a[3], a[3]);
        HwvStereo rear = hwv_contribution(3, a[4], a[5]);
        CHECK(hwv_limit(front.l + center.l + lfe.l + rear.l) == expected[i][0] / 2);
        CHECK(hwv_limit(front.r + center.r + lfe.r + rear.r) == expected[i][1] / 2);
    }
    float prev = -1;
    for (int i = -5000; i <= 5000; ++i) {
        float x = i / 1000.0f, y = hwv_limit(x);
        CHECK(y >= prev && y >= -1 && y <= 1 && y == -hwv_limit(-x));
        if (fabsf(x) <= 0.9f) CHECK(y == x);
        prev = y;
    }
    CHECK(hwv_limit(2.914f) > 0.99f && hwv_limit(-2.914f) < -0.99f);

    int16_t s[] = {-32768, 0, 8192, 16384};
    float f[] = {-1, 0, 0.25f, 0.5f};
    const void *packed[] = {s}, *planar[] = {s, s + 2};
    CHECK(hwv_sample(packed, 1, 2, 1, 0) == 0.25f);
    CHECK(hwv_sample(planar, 6, 2, 0, 0) == -1);
    CHECK(hwv_sample(planar, 6, 2, 0, 1) == 0.25f);
    packed[0] = planar[0] = f;
    planar[1] = f + 2;
    CHECK(hwv_sample(packed, 3, 2, 0, 1) == 0);
    CHECK(hwv_sample(planar, 8, 2, 1, 1) == 0.5f);
}

#ifndef SANDS_HWVIDEO_SDL3
/* Drive the real frame reader with an offset-based FLTP frame. Keep the
 * last track behind to check the partial sum before it is sent and cleared. */
static void test_mixer(const HwvAbi *abi)
{
    uint8_t frame[512] = {0};
    hwv_av.abi = abi;
    float l[] = {0.25f, -0.5f}, r[] = {-0.25f, 0.5f};
    float *planes[] = {l, r};
    float **data = planes;
    memcpy(frame + HWV_F_EXTENDED, &data, sizeof data);
    int32_t fmt = 8, one = 1, two = 2;
    memcpy(frame + HWV_F_FORMAT, &fmt, sizeof fmt);
    memcpy(frame + HWV_F_SAMPLES, &two, sizeof two);
    HwvPlayer p = {.ntracks = 4, .frame = frame};
    p.mix = calloc(HWV_AUDIO_CAP, sizeof *p.mix);
    CHECK(p.mix);
    /* Put the first sample at the ring boundary. */
    p.mixed = HWV_AUDIO_CAP - 1;
    for (int k = 0; k < 4; ++k) {
        p.tracks[k].channels = k == 0 || k == 3 ? 2 : 1;
        p.tracks[k].rate = 48000;
        p.tracks[k].written = p.mixed;
    }
    CHECK(hwv_audio_frame(&p, 0) && hwv_audio_frame(&p, 1) && hwv_audio_frame(&p, 2));
    CHECK(p.mixed == HWV_AUDIO_CAP - 1);
    CHECK(fabsf(p.mix[p.mixed].l - 0.55175f) < 1e-6f);
    CHECK(fabsf(p.mix[p.mixed].r - 0.05175f) < 1e-6f);
    memcpy(frame + HWV_F_SAMPLES, &one, sizeof one);
    CHECK(hwv_audio_frame(&p, 3) && p.mixed == HWV_AUDIO_CAP);
    CHECK(p.mix[HWV_AUDIO_CAP - 1].l == 0 && p.mix[HWV_AUDIO_CAP - 1].r == 0);
    CHECK(fabsf(p.mix[0].l + 1.1035f) < 1e-6f);
    CHECK(hwv_audio_frame(&p, 3) && p.mixed == HWV_AUDIO_CAP + 1);
    CHECK(p.mix[0].l == 0 && p.mix[0].r == 0);

    p.ntracks = 1;
    p.tracks[0].rate = 44100;
    uint64_t before = p.mixed;
    for (int i = 0; i < 441; ++i) CHECK(hwv_audio_frame(&p, 0));
    CHECK(p.mixed == before + 480 && p.tracks[0].phase == 0);
    /* What the frame itself says wins over the track. */
    int32_t mono = 1, rate = 24000;
    memcpy(frame + abi->frame_channels, &mono, sizeof mono);
    memcpy(frame + abi->frame_rate, &rate, sizeof rate);
    p.tracks[0].phase = 0;
    before = p.mixed;
    for (int i = 0; i < 100; ++i) CHECK(hwv_audio_frame(&p, 0));
    CHECK(p.mixed == before + 200);
    free(p.mix);
}
#endif

static void benchmark(void)
{
    enum { W = 640, H = 448, N = W * H, RUNS = 150 };
    static uint8_t y[N], u[N / 4], v[N / 4];
    static uint32_t dst[N];
    for (int i = 0; i < N; ++i) y[i] = random_byte();
    for (int i = 0; i < N / 4; ++i) {
        u[i] = random_byte();
        v[i] = random_byte();
    }
    uint32_t checksum = 0;
    double start = hwv_now();
    for (int i = 0; i < RUNS; ++i) {
        y[i] ^= (uint8_t)i;
        hwv_convert(dst, W, H, y, u, v, W, W / 2, W / 2, 0);
        checksum += dst[i];
    }
    double elapsed = hwv_now() - start;
    printf("640x448: %.3f ms/frame, %.1f fps, %.1f MPix/s (sum %08x)\n",
           elapsed * 1000 / RUNS, RUNS / elapsed, (N * RUNS / 1e6) / elapsed, checksum);
}

static int play(const char *path)
{
    double begin = hwv_now();
    if (!sands_hwvideo_open(path, 0, 0)) {
        fprintf(stderr, "Cannot open %s (need FFmpeg 6 or 9 and a supported movie)\n",
                path);
        CHECK(!sands_hwvideo_is_active());
        return EXIT_FAILURE;
    }
    double opened = hwv_now(), decode_ms = 0, peak = 0;
    uint32_t *rgb = NULL, w = 0, h = 0;
    int frames = 0;
    uint64_t seen = 0;
    while (frames < 30) {
        int fresh;
        double t = hwv_now();
        int playing = sands_hwvideo_step(0, 0, &rgb, &w, &h, &fresh);
        double ms = (hwv_now() - t) * 1000;
        if (ms > peak) peak = ms;
        if (!playing) break;
        if (fresh) {
            CHECK(rgb && w && h && !(rgb[(size_t)w * h / 2] >> 24));
            decode_ms += hwv.slots[hwv.front].decode_ms;
            for (size_t i = 0; i < (size_t)w * h; ++i) seen = seen * 31 + rgb[i];
            ++frames;
        } else {
            thrd_sleep(&(struct timespec){0, 1000000}, NULL);
        }
    }
    printf("libavcodec %d, pictures %016llx\n", hwv_av.abi->codec, (unsigned long long)seen);
    printf("%s: %ux%u %.4f fps, %d audio track%s, %d frames\n"
           "open %.2f ms, decode + convert %.2f ms (%.3f ms/frame), "
           "paced %.2f ms, max step %.3f ms\n",
           path, w, h, hwv.fps, hwv.ntracks, hwv.ntracks == 1 ? "" : "s",
           frames, (opened - begin) * 1000,
           decode_ms, frames ? decode_ms / frames : 0, (hwv_now() - opened) * 1000, peak);
    for (int k = 0; k < hwv.ntracks; ++k)
        printf("track %d: %d channels, %d Hz, %llu samples\n", k, hwv.tracks[k].channels, hwv.tracks[k].rate, (unsigned long long)hwv.tracks[k].written);
    sands_hwvideo_close();
    CHECK(!sands_hwvideo_is_active());
    return frames ? EXIT_SUCCESS : EXIT_FAILURE;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--play")) return play(argv[2]);
    if (argc != 1) {
        fprintf(stderr, "usage: %s [--play <movie.int|movie.mp4>]\n", argv[0]);
        return EXIT_FAILURE;
    }
    exhaustive();
    test_frames();
#if defined(__aarch64__)
    const char *path = "NEON + scalar tails";
#else
    const char *path = "scalar";
#endif
    printf("%s: %llu pixels, max channel error %d LSB\n",
           path, (unsigned long long)checked, max_error);
    test_rect();
    test_audio();
#ifndef SANDS_HWVIDEO_SDL3
    for (size_t i = 0; i < sizeof hwv_abis / sizeof *hwv_abis; ++i) test_mixer(&hwv_abis[i]);
    hwv_av.abi = NULL;
#endif
    CHECK(!sands_hwvideo_open(NULL, 0, 0));
    CHECK(!sands_hwvideo_is_active());
    CHECK(!sands_hwvideo_step(0, 0, NULL, NULL, NULL, NULL));
    sands_hwvideo_close();
    puts("Aspect fit, language selection, downmix, sample formats and inactive API passed.");
    benchmark();
    return EXIT_SUCCESS;
}
