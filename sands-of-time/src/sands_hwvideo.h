/* Native movie playback for the Linux port. Define SANDS_HWVIDEO_IMPLEMENTATION
 * in one C11 translation unit (include first, or enable POSIX.1-2008). Link
 * with -ldl and, for playback with sound, define SANDS_HWVIDEO_SDL3 and link SDL3.
 * Call the public API from one thread. The RGB pointer is borrowed until the
 * next new frame or close. Always close after EOF or a skip. */
#ifndef SANDS_HWVIDEO_H
#define SANDS_HWVIDEO_H

#if defined(SANDS_HWVIDEO_IMPLEMENTATION) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include <stddef.h>
#include <stdint.h>

int sands_hwvideo_find_path(const char *game_dir, const char *movie,
                            char *path, size_t capacity);
int sands_hwvideo_open(const char *host_path, int lang_index, int loop);
int sands_hwvideo_is_active(void);
int sands_hwvideo_take_ran(void);
int sands_hwvideo_step(int paused, int loop, uint32_t **out_rgb, uint32_t *out_w,
                       uint32_t *out_h, int *out_new_frame);
void sands_hwvideo_get_rect(uint32_t disp_w, uint32_t disp_h, uint32_t rect[4]);
void sands_hwvideo_close(void);

#ifdef SANDS_HWVIDEO_IMPLEMENTATION
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <threads.h>
#include <time.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#ifdef SANDS_HWVIDEO_SDL3
#include <SDL3/SDL.h>
#endif

static double hwv_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* Resolve both directory and basename with the case on disk. */
static int hwv_child(const char *parent, const char *name, char *out, size_t size)
{
    DIR *dir = opendir(parent);
    if (!dir) return 0;
    int found = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strcasecmp(name, entry->d_name)) continue;
        int n = snprintf(out, size, "%s/%s", parent, entry->d_name);
        found = n >= 0 && (size_t)n < size;
        break;
    }
    closedir(dir);
    return found;
}

int sands_hwvideo_find_path(const char *game_dir, const char *movie,
                            char *path, size_t capacity)
{
    if (!path || !capacity) return 0;
    path[0] = 0;
    if (!movie) return 0;
    if (!game_dir || !*game_dir) game_dir = getenv("RECOMP_GAME_DIR");
    if (!game_dir || !*game_dir) game_dir = "game";
    for (const char *p = movie; *p; ++p)
        if (*p == '/' || *p == '\\' || *p == ':') movie = p + 1;
    if (!*movie || !strcmp(movie, ".") || !strcmp(movie, "..")) return 0;

    char dir[4096], mp4[256];
    const char *dot = strrchr(movie, '.');
    size_t stem = dot ? (size_t)(dot - movie) : strlen(movie);
    if (stem && stem <= sizeof mp4 - sizeof ".mp4") {
        memcpy(mp4, movie, stem);
        memcpy(mp4 + stem, ".mp4", sizeof ".mp4");
        if (hwv_child(game_dir, "VIDEO_H264", dir, sizeof dir) &&
            hwv_child(dir, mp4, path, capacity)) return 1;
    }
    if (hwv_child(game_dir, "VIDEO", dir, sizeof dir) &&
        hwv_child(dir, movie, path, capacity)) return 1;
    path[0] = 0;
    return 0;
}

/* BT.601 in units of 1/256. Studio range matches fb_present.c exactly. */
typedef struct {
    int16_t offset, y, rv, gu, gv, bu;
} HwvMatrix;

static inline uint32_t hwv_channel(int c)
{
    c = (c + 128) >> 8;
    return (uint32_t)(c < 0 ? 0 : c > 255 ? 255 : c);
}

static inline uint32_t hwv_pixel(HwvMatrix m, int y, int u, int v)
{
    int c = m.y * (y - m.offset), d = u - 128, e = v - 128;
    return (hwv_channel(c + m.rv * e) << 16) |
           (hwv_channel(c + m.gu * d + m.gv * e) << 8) |
            hwv_channel(c + m.bu * d);
}

#if defined(__aarch64__)
/* Split even/odd luma so the same eight chroma products serve all four
 * pixels in each 2x2 block. Keep products wide even for out-of-range YUV. */
typedef struct { int32x4_t lo, hi; } HwvWide;

static inline HwvWide hwv_mul(int16x8_t x, int16_t k)
{
    return (HwvWide){vmull_n_s16(vget_low_s16(x), k), vmull_high_n_s16(x, k)};
}

static inline int16x8_t hwv_sub(uint8x8_t x, int16_t offset)
{
    return vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(x)), vdupq_n_s16(offset));
}

static inline uint8x8_t hwv_add(HwvWide a, HwvWide b)
{
    int16x4_t lo = vrshrn_n_s32(vaddq_s32(a.lo, b.lo), 8);
    return vqmovun_s16(vrshrn_high_n_s32(lo, vaddq_s32(a.hi, b.hi), 8));
}

static inline uint8x16_t hwv_zip(HwvWide even, HwvWide odd, HwvWide uv)
{
    uint8x8x2_t z = vzip_u8(hwv_add(even, uv), hwv_add(odd, uv));
    return vcombine_u8(z.val[0], z.val[1]);
}

static inline void hwv_row16(uint32_t *dst, const uint8_t *y, HwvMatrix m,
                             HwvWide r, HwvWide g, HwvWide b)
{
    uint8x8x2_t yy = vld2_u8(y);
    HwvWide even = hwv_mul(hwv_sub(yy.val[0], m.offset), m.y);
    HwvWide odd  = hwv_mul(hwv_sub(yy.val[1], m.offset), m.y);
    uint8x16x4_t bgra = {{hwv_zip(even, odd, b), hwv_zip(even, odd, g),
                          hwv_zip(even, odd, r), vdupq_n_u8(0)}};
    vst4q_u8((uint8_t *)dst, bgra);
}
#endif

static void hwv_convert(uint32_t *dst, int w, int h, const uint8_t *y,
                        const uint8_t *u, const uint8_t *v, int ys, int us,
                        int vs, int full)
{
    HwvMatrix m = full ? (HwvMatrix){0, 256, 359, -88, -183, 454}
                       : (HwvMatrix){16, 298, 409, -100, -208, 516};
    for (int j = 0; j < h; j += 2) {
        const uint8_t *yy = y + (ptrdiff_t)j * ys;
        const uint8_t *uu = u + (ptrdiff_t)(j / 2) * us;
        const uint8_t *vv = v + (ptrdiff_t)(j / 2) * vs;
        uint32_t *row = dst + (size_t)w * j;
        int x = 0;
#if defined(__aarch64__)
        for (; x <= w - 16; x += 16) {
            int16x8_t d = hwv_sub(vld1_u8(uu + x / 2), 128);
            int16x8_t e = hwv_sub(vld1_u8(vv + x / 2), 128);
            HwvWide r = hwv_mul(e, m.rv), b = hwv_mul(d, m.bu);
            HwvWide g = hwv_mul(d, m.gu);
            g.lo = vmlal_n_s16(g.lo, vget_low_s16(e), m.gv);
            g.hi = vmlal_high_n_s16(g.hi, e, m.gv);
            hwv_row16(row + x, yy + x, m, r, g, b);
            if (j + 1 < h) hwv_row16(row + w + x, yy + ys + x, m, r, g, b);
        }
#endif
        for (; x < w; ++x) {
            int d = uu[x / 2], e = vv[x / 2];
            row[x] = hwv_pixel(m, yy[x], d, e);
            if (j + 1 < h) row[w + x] = hwv_pixel(m, (yy + ys)[x], d, e);
        }
    }
}

/* FFmpeg 6 (Arch R) and 9 (ROCKNIX), LP64 only. Keep the opaque ABI and field
 * offsets together: here what is the same in both, in hwv_abis what is not.
 * memcpy avoids aliasing and alignment assumptions about library objects. */
enum {
    HWV_FMT_COUNT = 44, HWV_FMT_STREAMS = 48,
    HWV_ST_PARAMS = 16, HWV_ST_FPS_NUM = 88, HWV_ST_FPS_DEN = 92,
    HWV_PAR_TYPE = 0, HWV_PAR_CODEC = 4,
    HWV_PKT_STREAM = 36,
    HWV_F_DATA = 0, HWV_F_STRIDE = 64, HWV_F_EXTENDED = 96,
    HWV_F_WIDTH = 104, HWV_F_HEIGHT = 108, HWV_F_SAMPLES = 112, HWV_F_FORMAT = 116,
    HWV_AVERROR_EOF = -541478725
};

typedef struct {
    int codec, util;                    /* major versions; libavformat has libavcodec's */
    uint8_t par_width, par_height, par_channels, par_rate;
    uint16_t frame_rate, frame_channels;
} HwvAbi;

static const HwvAbi hwv_abis[] = {
    {63, 61, 72, 76, 132, 152, 180, 388},
    {60, 58, 56, 60, 148, 116, 208, 452},
};

static int32_t hwv_int(const void *p, size_t off)
{
    int32_t value;
    memcpy(&value, (const uint8_t *)p + off, sizeof value);
    return value;
}

static void *hwv_ptr(const void *p, size_t off)
{
    void *value;
    memcpy(&value, (const uint8_t *)p + off, sizeof value);
    return value;
}

typedef struct {
    const HwvAbi *abi;
    void *format, *codec, *util;
    unsigned (*avformat_version)(void);
    int (*avformat_open_input)(void **, const char *, const void *, void **);
    int (*avformat_find_stream_info)(void *, void **);
    int (*av_read_frame)(void *, void *);
    void (*avformat_close_input)(void **);
    int (*av_seek_frame)(void *, int, int64_t, int);
    unsigned (*avcodec_version)(void);
    const void *(*avcodec_find_decoder)(int);
    void *(*avcodec_alloc_context3)(const void *);
    int (*avcodec_parameters_to_context)(void *, const void *);
    int (*avcodec_open2)(void *, const void *, void **);
    void (*avcodec_free_context)(void **);
    int (*avcodec_send_packet)(void *, const void *);
    int (*avcodec_receive_frame)(void *, void *);
    void (*avcodec_flush_buffers)(void *);
    void *(*av_packet_alloc)(void);
    void (*av_packet_free)(void **);
    void (*av_packet_unref)(void *);
    unsigned (*avutil_version)(void);
    void *(*av_frame_alloc)(void);
    void (*av_frame_free)(void **);
    void (*av_frame_unref)(void *);
    void (*av_log_set_level)(int);
    int (*av_log_get_level)(void);
    int old_level;
} HwvAV;

static HwvAV hwv_av;

static void *hwv_library(const char *name, int major)
{
    char file[32];
    snprintf(file, sizeof file, "%s%d", name, major);
    return dlopen(file, RTLD_NOW | RTLD_LOCAL);
}

static int hwv_load(void)
{
    HwvAV *a = &hwv_av;
    if (sizeof(void *) != 8 || sizeof(long) != 8) return 0;
    for (size_t i = 0; i < sizeof hwv_abis / sizeof *hwv_abis && !a->abi; ++i) {
        const HwvAbi *v = &hwv_abis[i];
        a->util = hwv_library("libavutil.so.", v->util);
        a->codec = hwv_library("libavcodec.so.", v->codec);
        a->format = hwv_library("libavformat.so.", v->codec);
        if (a->util && a->codec && a->format) { a->abi = v; break; }
        if (a->format) dlclose(a->format);
        if (a->codec) dlclose(a->codec);
        if (a->util) dlclose(a->util);
        a->format = a->codec = a->util = NULL;
    }
    if (!a->abi) return 0;
#define HWV_SYM(lib, name) if (!(a->name = dlsym(a->lib, #name))) return 0
    HWV_SYM(format, avformat_version);
    HWV_SYM(codec, avcodec_version);
    HWV_SYM(util, avutil_version);
    if ((int)(a->avformat_version() >> 16) != a->abi->codec ||
        (int)(a->avcodec_version() >> 16) != a->abi->codec ||
        (int)(a->avutil_version() >> 16) != a->abi->util) return 0;
    HWV_SYM(format, avformat_open_input);
    HWV_SYM(format, avformat_find_stream_info);
    HWV_SYM(format, av_read_frame);
    HWV_SYM(format, avformat_close_input);
    HWV_SYM(format, av_seek_frame);
    HWV_SYM(codec, avcodec_find_decoder);
    HWV_SYM(codec, avcodec_alloc_context3);
    HWV_SYM(codec, avcodec_parameters_to_context);
    HWV_SYM(codec, avcodec_open2);
    HWV_SYM(codec, avcodec_free_context);
    HWV_SYM(codec, avcodec_send_packet);
    HWV_SYM(codec, avcodec_receive_frame);
    HWV_SYM(codec, avcodec_flush_buffers);
    HWV_SYM(codec, av_packet_alloc);
    HWV_SYM(codec, av_packet_free);
    HWV_SYM(codec, av_packet_unref);
    HWV_SYM(util, av_frame_alloc);
    HWV_SYM(util, av_frame_free);
    HWV_SYM(util, av_frame_unref);
    HWV_SYM(util, av_log_set_level);
#undef HWV_SYM
    a->av_log_get_level = dlsym(a->util, "av_log_get_level");
    if (a->av_log_get_level) a->old_level = a->av_log_get_level();
    a->av_log_set_level(16);
    return 1;
}

enum {
    HWV_RATE = 48000, HWV_TRACKS = 4, HWV_AUDIO_CAP = 65536,
    HWV_SLOTS = 5, HWV_PACKETS = 64
};

typedef struct { float l, r; } HwvStereo;

typedef struct {
    void *decoder;
    int stream, channels, rate;
    uint64_t written;
    int phase;
    HwvStereo previous;
} HwvTrack;

typedef struct {
    uint32_t *rgb;
    double decode_ms;
} HwvSlot;

typedef struct {
    void *fmt, *video, *frame;
    void *packets[HWV_PACKETS];
    int video_stream, head, pending, input_eof;
    uint64_t decoded;
    uint32_t w, h;
    double fps;
    HwvTrack tracks[HWV_TRACKS];
    int ntracks;
    HwvStereo *mix;
    uint64_t mixed;
#ifdef SANDS_HWVIDEO_SDL3
    SDL_AudioStream *audio;
    int sdl_init;
#endif

    /* Only the producer accesses FFmpeg and the mixer after startup.
     * The queue includes the displayed slot, which stays pinned until step
     * advances. No decoder, I/O or SDL operation runs under this lock. */
    HwvSlot slots[HWV_SLOTS];
    int front, count, eof, restart, stop, paused;
    thrd_t worker;
    mtx_t lock;
    cnd_t changed;
    int running, sync_ready;

    /* Presentation thread only. */
    int active, first, loop;
    double start, paused_at;
    uint64_t shown;
} HwvPlayer;

static HwvPlayer hwv;
static int s_hwvideo_ran;

static int hwv_select(int total, int lang, int *base)
{
    *base = 0;
    if (total < 4) return total > 0;
    if (lang > 0 && lang <= (total - 4) / 4) *base = lang * 4;
    return 4;
}

static void *hwv_decoder(const void *par)
{
    const void *codec = hwv_av.avcodec_find_decoder(hwv_int(par, HWV_PAR_CODEC));
    if (!codec) return NULL;
    void *ctx = hwv_av.avcodec_alloc_context3(codec);
    if (ctx && (hwv_av.avcodec_parameters_to_context(ctx, par) < 0 ||
                hwv_av.avcodec_open2(ctx, codec, NULL) < 0))
        hwv_av.avcodec_free_context(&ctx);
    return ctx;
}

static int hwv_streams(HwvPlayer *p, int lang)
{
    int n = hwv_int(p->fmt, HWV_FMT_COUNT);
    void *streams = hwv_ptr(p->fmt, HWV_FMT_STREAMS);
    int total = 0;
    if (!streams || n <= 0) return 0;
    for (int i = 0; i < n; ++i) {
        void *st = hwv_ptr(streams, i * sizeof(void *));
        void *par = hwv_ptr(st, HWV_ST_PARAMS);
        int type = hwv_int(par, HWV_PAR_TYPE);
        if (type == 1) ++total;
        if (type != 0 || p->video) continue;
        p->video_stream = i;
        int w = hwv_int(par, hwv_av.abi->par_width), h = hwv_int(par, hwv_av.abi->par_height);
        int num = hwv_int(st, HWV_ST_FPS_NUM), den = hwv_int(st, HWV_ST_FPS_DEN);
        p->fps = num > 0 && den > 0 ? (double)num / den : 29.97;
        if (w <= 0 || h <= 0 || !(p->video = hwv_decoder(par))) return 0;
        p->w = (uint32_t)w;
        p->h = (uint32_t)h;
    }
    if (!p->video) return 0;

    int base, index = 0;
    p->ntracks = hwv_select(total, lang, &base);
    for (int i = 0; i < n && index < base + p->ntracks; ++i) {
        void *st = hwv_ptr(streams, i * sizeof(void *));
        void *par = hwv_ptr(st, HWV_ST_PARAMS);
        if (hwv_int(par, HWV_PAR_TYPE) != 1) continue;
        int track = index++ - base;
        if (track < 0) continue;
        HwvTrack *t = &p->tracks[track];
        t->stream = i;
        t->channels = hwv_int(par, hwv_av.abi->par_channels);
        t->rate = hwv_int(par, hwv_av.abi->par_rate);
        if (!(t->decoder = hwv_decoder(par))) return 0;
    }
    return 1;
}

/* Accumulate each track at its own sample position. A Bink packet can
 * contain many frames (19 in the opening packet of cine_110), and tracks
 * need not have identical packet boundaries. Limit only the completed sum. */
static inline HwvStereo hwv_contribution(int track, float l, float r)
{
    switch (track) {
    case 1: return (HwvStereo){0.707f * l, 0.707f * l};  /* center */
    case 2: return (HwvStereo){0.5f * l, 0.5f * l};      /* LFE */
    case 3: return (HwvStereo){0.707f * l, 0.707f * r};  /* surround */
    default: return (HwvStereo){l, r};
    }
}

/* Unity gain up to 0.9, with a continuous slope into the soft knee. */
static inline float hwv_limit(float x)
{
    if (x > 0.9f) return 1.0f - 0.01f / (x - 0.8f);
    if (x < -0.9f) return -1.0f - 0.01f / (x + 0.8f);
    return x;
}

static int hwv_emit(HwvPlayer *p, int flush)
{
    if (!p->ntracks) return 1;
    uint64_t end = p->tracks[0].written;
    for (int k = 1; k < p->ntracks; ++k) {
        uint64_t pos = p->tracks[k].written;
        if (flush ? pos > end : pos < end) end = pos;
    }
    while (p->mixed < end) {
        size_t off = p->mixed % HWV_AUDIO_CAP;
        size_t n = HWV_AUDIO_CAP - off;
        if (n > end - p->mixed) n = (size_t)(end - p->mixed);
        HwvStereo *s = p->mix + off;
        for (size_t i = 0; i < n; ++i) {
            s[i].l = hwv_limit(s[i].l);
            s[i].r = hwv_limit(s[i].r);
        }
#ifdef SANDS_HWVIDEO_SDL3
        if (!SDL_PutAudioStreamData(p->audio, s, (int)(n * sizeof *s))) return 0;
#endif
        memset(s, 0, n * sizeof *s);
        p->mixed += n;
    }
    return 1;
}

static inline float hwv_sample(const void *data, int fmt, int channels, int i, int ch)
{
    int planar = fmt == 6 || fmt == 8;
    const void *plane = hwv_ptr(data, planar ? sizeof(void *) * ch : 0);
    size_t index = planar ? (size_t)i : (size_t)i * channels + ch;
    if (fmt == 1 || fmt == 6) return ((const int16_t *)plane)[index] / 32768.0f;
    return ((const float *)plane)[index];
}

static inline int hwv_accumulate(HwvPlayer *p, HwvTrack *t, HwvStereo x)
{
    if (t->written - p->mixed >= HWV_AUDIO_CAP) return 0;
    HwvStereo *s = &p->mix[t->written++ % HWV_AUDIO_CAP];
    s->l += x.l;
    s->r += x.r;
    return 1;
}

static int hwv_audio_frame(HwvPlayer *p, int k)
{
    HwvTrack *t = &p->tracks[k];
    const void *f = p->frame;
    const void *data = hwv_ptr(f, HWV_F_EXTENDED);
    if (!data) data = f;
    int ns = hwv_int(f, HWV_F_SAMPLES), fmt = hwv_int(f, HWV_F_FORMAT);
    int ch = hwv_int(f, hwv_av.abi->frame_channels), rate = hwv_int(f, hwv_av.abi->frame_rate);
    if (ch <= 0) ch = t->channels;
    if (rate <= 0) rate = t->rate;
    if (ch < 1 || rate < 1 || rate > 384000 ||
        (fmt != 1 && fmt != 3 && fmt != 6 && fmt != 8)) return 0;
    for (int i = 0; i < ns; ++i) {
        float l = hwv_sample(data, fmt, ch, i, 0);
        float r = ch == 1 ? l : hwv_sample(data, fmt, ch, i, 1);
        HwvStereo x = hwv_contribution(k, l, r);
        if (ch == 6 && p->ntracks == 1) { /* Interleaved or planar MP4 5.1 */
            float mid = 0.707f * hwv_sample(data, fmt, ch, i, 2)
                      + 0.5f * hwv_sample(data, fmt, ch, i, 3);
            x.l += mid + 0.707f * hwv_sample(data, fmt, ch, i, 4);
            x.r += mid + 0.707f * hwv_sample(data, fmt, ch, i, 5);
        }
        if (rate == HWV_RATE) {
            if (!hwv_accumulate(p, t, x)) return 0;
        } else {
            /* VIS_622 is 44.1 kHz. Carry fractional phase across packets. */
            if (!t->written) t->previous = x;
            while (t->phase < HWV_RATE) {
                float a = (float)t->phase / HWV_RATE;
                HwvStereo y = {t->previous.l + a * (x.l - t->previous.l),
                               t->previous.r + a * (x.r - t->previous.r)};
                if (!hwv_accumulate(p, t, y)) return 0;
                t->phase += rate;
            }
            t->phase -= HWV_RATE;
            t->previous = x;
        }
    }
    return hwv_emit(p, 0);
}

static int hwv_audio_packet(HwvPlayer *p, int k, const void *packet)
{
    void *ctx = p->tracks[k].decoder;
    if (hwv_av.avcodec_send_packet(ctx, packet) < 0) return 0;
    for (;;) {
        int rc = hwv_av.avcodec_receive_frame(ctx, p->frame);
        if (rc < 0) return rc == -EAGAIN || rc == HWV_AVERROR_EOF;
        int ok = hwv_audio_frame(p, k);
        hwv_av.av_frame_unref(p->frame);
        if (!ok) return 0;
    }
}

/* Bink front-loads ~760 ms of audio. Some MP4 muxers instead group several
 * pictures before the first audio packet. Read through those groups, holding
 * compressed video only, so SDL starts primed and stays ahead of presentation. */
static int hwv_feed_video(HwvPlayer *p)
{
    double target = (p->decoded / p->fps + 0.15) * HWV_RATE;
    while (!p->input_eof && p->pending < HWV_PACKETS &&
           (!p->pending || (p->ntracks && p->mixed < target))) {
        int tail = (p->head + p->pending) % HWV_PACKETS;
        if (!p->packets[tail]) p->packets[tail] = hwv_av.av_packet_alloc();
        void *packet = p->packets[tail];
        if (!packet) return 0;
        int rc = hwv_av.av_read_frame(p->fmt, packet);
        if (rc == HWV_AVERROR_EOF) {
            p->input_eof = 1;
            for (int k = 0; k < p->ntracks; ++k)
                if (!hwv_audio_packet(p, k, NULL)) return 0;
            if (!hwv_emit(p, 1)) return 0;
            break;
        }
        if (rc < 0) return 0;
        int stream = hwv_int(packet, HWV_PKT_STREAM);
        if (stream == p->video_stream) {
            ++p->pending;
            continue;
        }
        for (int k = 0; k < p->ntracks; ++k)
            if (stream == p->tracks[k].stream && !hwv_audio_packet(p, k, packet))
                return 0;
        hwv_av.av_packet_unref(packet);
    }
    if (!p->pending) return hwv_av.avcodec_send_packet(p->video, NULL) >= 0;
    void *packet = p->packets[p->head];
    int rc = hwv_av.avcodec_send_packet(p->video, packet);
    hwv_av.av_packet_unref(packet);
    p->head = (p->head + 1) % HWV_PACKETS;
    --p->pending;
    return rc >= 0;
}

static int hwv_picture(HwvPlayer *p, uint32_t *dst)
{
    void *f = p->frame;
    int fmt = hwv_int(f, HWV_F_FORMAT);
    if ((fmt != 0 && fmt != 12) || hwv_int(f, HWV_F_WIDTH) != (int)p->w ||
        hwv_int(f, HWV_F_HEIGHT) != (int)p->h) return 0;
    const uint8_t *y = hwv_ptr(f, HWV_F_DATA);
    const uint8_t *u = hwv_ptr(f, HWV_F_DATA + 8);
    const uint8_t *v = hwv_ptr(f, HWV_F_DATA + 16);
    if (!y || !u || !v) return 0;
    hwv_convert(dst, (int)p->w, (int)p->h, y, u, v, hwv_int(f, HWV_F_STRIDE),
                hwv_int(f, HWV_F_STRIDE + 4), hwv_int(f, HWV_F_STRIDE + 8), fmt == 12);
    return 1;
}

/* Return one frame, zero at drained EOF, or -1 on failure. Receive before
 * sending another packet so delayed and multi-frame output is never lost. */
static int hwv_decode(HwvPlayer *p, HwvSlot *dst)
{
    double begin = hwv_now();
    for (;;) {
        int rc = hwv_av.avcodec_receive_frame(p->video, p->frame);
        if (rc >= 0) {
            int ok = hwv_picture(p, dst->rgb);
            hwv_av.av_frame_unref(p->frame);
            ++p->decoded;
            dst->decode_ms = (hwv_now() - begin) * 1000;
            return ok ? 1 : -1;
        }
        if (rc == HWV_AVERROR_EOF) return 0;
        if (rc != -EAGAIN || !hwv_feed_video(p)) return -1;
    }
}

static int hwv_rewind(HwvPlayer *p)
{
#ifdef SANDS_HWVIDEO_SDL3
    if (p->audio && (!SDL_PauseAudioStreamDevice(p->audio) ||
                     !SDL_ClearAudioStream(p->audio))) return 0;
#endif
    if (hwv_av.av_seek_frame(p->fmt, -1, 0, 1 /* AVSEEK_FLAG_BACKWARD */) < 0)
        return 0;
    hwv_av.avcodec_flush_buffers(p->video);
    p->input_eof = 0;
    p->decoded = 0;
    for (int i = 0; i < p->ntracks; ++i) {
        HwvTrack *t = &p->tracks[i];
        hwv_av.avcodec_flush_buffers(t->decoder);
        t->written = 0;
        t->phase = 0;
    }
    if (p->mix) memset(p->mix, 0, HWV_AUDIO_CAP * sizeof *p->mix);
    p->mixed = 0;
    return 1;
}

static int hwv_worker(void *arg)
{
    HwvPlayer *p = arg;
#ifdef SANDS_HWVIDEO_SDL3
    int device_paused = 0;
#endif
    mtx_lock(&p->lock);
    while (!p->stop) {
#ifdef SANDS_HWVIDEO_SDL3
        if (p->audio && device_paused != p->paused) {
            device_paused = p->paused;
            mtx_unlock(&p->lock);
            if (device_paused) SDL_PauseAudioStreamDevice(p->audio);
            else SDL_ResumeAudioStreamDevice(p->audio);
            mtx_lock(&p->lock);
            continue;
        }
#endif
        int seek = p->restart && p->eof > 0 && p->count == 1;
        if (p->paused || p->count == HWV_SLOTS || (p->eof && !seek)) {
            cnd_wait(&p->changed, &p->lock);
            continue;
        }
        HwvSlot *slot = &p->slots[(p->front + p->count) % HWV_SLOTS];
        mtx_unlock(&p->lock);
        int rc = seek && !hwv_rewind(p) ? -1 : hwv_decode(p, slot);
#ifdef SANDS_HWVIDEO_SDL3
        if (seek && p->audio && rc > 0) device_paused = 1;
#endif
        mtx_lock(&p->lock);
        if (rc > 0) {
            ++p->count;
            p->eof = 0;
        } else {
            p->eof = rc < 0 || seek ? -1 : 1;
        }
    }
    mtx_unlock(&p->lock);
    return 0;
}

void sands_hwvideo_close(void)
{
    HwvPlayer *p = &hwv;
    HwvAV *a = &hwv_av;
    if (p->running) {
        mtx_lock(&p->lock);
        p->stop = 1;
        cnd_signal(&p->changed);
        mtx_unlock(&p->lock);
        thrd_join(p->worker, NULL);
    }
    if (p->sync_ready) {
        cnd_destroy(&p->changed);
        mtx_destroy(&p->lock);
    }
#ifdef SANDS_HWVIDEO_SDL3
    if (p->audio) SDL_DestroyAudioStream(p->audio);
    if (p->sdl_init) SDL_QuitSubSystem(SDL_INIT_AUDIO);
#endif
    free(p->mix);
    for (int i = 0; i < HWV_SLOTS; ++i) free(p->slots[i].rgb);
    if (p->frame) a->av_frame_free(&p->frame);
    for (int i = 0; i < HWV_PACKETS; ++i)
        if (p->packets[i]) a->av_packet_free(&p->packets[i]);
    for (int k = 0; k < p->ntracks; ++k)
        if (p->tracks[k].decoder) a->avcodec_free_context(&p->tracks[k].decoder);
    if (p->video) a->avcodec_free_context(&p->video);
    if (p->fmt) a->avformat_close_input(&p->fmt);
    if (a->av_log_get_level) a->av_log_set_level(a->old_level);
    if (a->format) dlclose(a->format);
    if (a->codec) dlclose(a->codec);
    if (a->util) dlclose(a->util);
    memset(a, 0, sizeof *a);
    memset(p, 0, sizeof *p);
}

int sands_hwvideo_open(const char *host_path, int lang_index, int loop)
{
    HwvPlayer *p = &hwv;
    sands_hwvideo_close();
    const char *enabled = getenv("SANDS_HWVIDEO");
    if (!host_path || !*host_path || (enabled && !strcmp(enabled, "0"))) return 0;

    if (!hwv_load() || hwv_av.avformat_open_input(&p->fmt, host_path, NULL, NULL) < 0 ||
        hwv_av.avformat_find_stream_info(p->fmt, NULL) < 0 ||
        !hwv_streams(p, lang_index)) goto fail;
    p->frame = hwv_av.av_frame_alloc();
    if (!p->frame) goto fail;
    for (int i = 0; i < HWV_SLOTS; ++i) {
        p->slots[i].rgb = malloc((size_t)p->w * p->h * sizeof(uint32_t));
        if (!p->slots[i].rgb) goto fail;
    }
    if (p->ntracks) {
        p->mix = calloc(HWV_AUDIO_CAP, sizeof *p->mix);
        if (!p->mix) goto fail;
#ifdef SANDS_HWVIDEO_SDL3
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) goto fail;
        p->sdl_init = 1;
        SDL_AudioSpec spec = {SDL_AUDIO_F32, 2, HWV_RATE};
        p->audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                             &spec, NULL, NULL);
        if (!p->audio) goto fail;
#endif
    }
    if (hwv_decode(p, &p->slots[0]) != 1) goto fail;
    p->count = 1;

    if (mtx_init(&p->lock, mtx_plain) != thrd_success) goto fail;
    if (cnd_init(&p->changed) != thrd_success) {
        mtx_destroy(&p->lock);
        goto fail;
    }
    p->sync_ready = 1;
    if (thrd_create(&p->worker, hwv_worker, p) != thrd_success) goto fail;
    p->running = 1;
#ifdef SANDS_HWVIDEO_SDL3
    if (p->audio && !SDL_ResumeAudioStreamDevice(p->audio)) goto fail;
#endif
    p->loop = loop;
    p->first = p->active = 1;
    p->start = hwv_now();
    __atomic_store_n(&s_hwvideo_ran, 1, __ATOMIC_RELAXED);
    return 1;
fail:
    sands_hwvideo_close();
    return 0;
}

int sands_hwvideo_is_active(void)
{
    return hwv.active;
}

int sands_hwvideo_take_ran(void)
{
    return __atomic_exchange_n(&s_hwvideo_ran, 0, __ATOMIC_RELAXED);
}

int sands_hwvideo_step(int paused, int loop, uint32_t **out_rgb, uint32_t *out_w,
                       uint32_t *out_h, int *out_new_frame)
{
    HwvPlayer *p = &hwv;
    int fresh = p->first;
    if (out_new_frame) *out_new_frame = 0;
    if (!p->active) return 0;
    /* Never wait for decoding, seeking, audio or even the queue lock.
     * Each deadline is relative to frame zero, avoiding accumulated jitter. */
    if (mtx_trylock(&p->lock) == thrd_success) {
        double now = hwv_now();
        p->loop = loop;
        if (!!paused != p->paused) {
            p->paused = !!paused;
            if (paused) p->paused_at = now;
            else p->start += now - p->paused_at;
            cnd_signal(&p->changed);
        }
        if (!paused && !fresh) {
            double due = (now - p->start) * p->fps;
            while (p->count > 1 && (p->restart || due >= p->shown + 1)) {
                p->front = (p->front + 1) % HWV_SLOTS;
                --p->count;
                fresh = 1;
                cnd_signal(&p->changed);
                if (p->restart) {
                    p->restart = 0;
                    p->start = now;
                    p->shown = 0;
                    break;
                }
                ++p->shown;
            }
            if (!fresh && p->count == 1 && p->eof && due >= p->shown + 1) {
                if (p->loop && p->eof > 0) {
                    p->restart = 1;
                    cnd_signal(&p->changed);
                } else {
                    p->active = 0;
                }
            }
        }
        mtx_unlock(&p->lock);
    }
    p->first = 0;
    if (!p->active) return 0;
    if (out_rgb) *out_rgb = p->slots[p->front].rgb;
    if (out_w) *out_w = p->w;
    if (out_h) *out_h = p->h;
    if (out_new_frame) *out_new_frame = fresh;
    return 1;
}

void sands_hwvideo_get_rect(uint32_t disp_w, uint32_t disp_h, uint32_t rect[4])
{
    uint32_t w = hwv.w, h = hwv.h;
    if (!rect) return;
    if (!w || !h || !disp_w || !disp_h) {
        memset(rect, 0, 4 * sizeof *rect);
        return;
    }
    if ((uint64_t)disp_w * h <= (uint64_t)disp_h * w) {
        h = (uint32_t)(((uint64_t)disp_w * h + w / 2) / w);
        w = disp_w;
    } else {
        w = (uint32_t)(((uint64_t)disp_h * w + h / 2) / h);
        h = disp_h;
    }
    rect[0] = (disp_w - w) / 2;
    rect[1] = (disp_h - h) / 2;
    rect[2] = w;
    rect[3] = h;
}
#endif /* SANDS_HWVIDEO_IMPLEMENTATION */
#endif /* SANDS_HWVIDEO_H */
