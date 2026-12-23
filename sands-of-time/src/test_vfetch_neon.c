/* Standalone differential tests and throughput benchmark for ng_draw_program_batch. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "sands_vfetch_neon.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed: %s\n", __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

static float sands_u8_unit[256];

/* nv2a_pb_exec.c reference, with just the typed short and DWORD loads
 * expressed as memcpy so the reference itself is valid at odd addresses. */
static int16_t reference_short(const uint8_t *s)
{
    int16_t v;
    memcpy(&v, s, sizeof v);
    return v;
}

static inline void fetch_planned(const FetchPlan *p, uint32_t index, float out[4])
{
    const uint8_t *s;
    size_t at;
    uint32_t i;
    if (p->kind == FETCH_VALUE) {
        memcpy(out, p->value, 4 * sizeof(float));
        return;
    }
    at = p->offset + (size_t)index * p->stride;
    unsigned bytes = p->kind == FETCH_FLOAT ? 4 * p->size : p->kind == FETCH_UBYTE ? p->size :
                     (p->kind == FETCH_SHORT || p->kind == FETCH_SHORTN) ? 2 * p->size : 4;
    if (p->limit && at + bytes > p->limit) {
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        return;
    }
    s = p->base + at;
    switch (p->kind) {
    case FETCH_COLOR:
        out[0] = (float)s[2] / 255.0f;
        out[1] = (float)s[1] / 255.0f;
        out[2] = (float)s[0] / 255.0f;
        out[3] = (float)s[3] / 255.0f;
        return;
    case FETCH_FLOAT:
        out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        switch (p->size) {
            case 4: memcpy(out, s, 16); break;
            case 3: memcpy(out, s, 12); break;
            case 2: memcpy(out, s, 8); break;
            case 1: memcpy(out, s, 4); break;
        }
        return;
    default:
        break;
    }
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    switch (p->kind) {
    case FETCH_UBYTE:
        for (i = 0; i < p->size; i++)
            out[i] = (float)s[i] / 255.0f;
        return;
    case FETCH_SHORTN:
        for (i = 0; i < p->size; i++)
            out[i] = (float)reference_short(s + 2 * i) / 32767.0f;
        return;
    case FETCH_SHORT:
        for (i = 0; i < p->size; i++)
            out[i] = (float)reference_short(s + 2 * i);
        return;
    case FETCH_PACKED: {
        uint32_t v;
        memcpy(&v, s, sizeof v);
        out[0] = (float)((int32_t)(v << 21) >> 21) / 1023.0f;
        out[1] = (float)((int32_t)(v << 10) >> 21) / 1023.0f;
        out[2] = (float)((int32_t)v >> 22) / 511.0f;
        return;
    }
    default:
        return;
    }
}

static void reference_bulk(uint8_t *vout, const uint16_t *uniq, uint32_t nv,
                           uint32_t slots, uint32_t ninputs, const FetchPlan *plan)
{
    for (uint32_t i = 0; i < nv; ++i) {
        float (*slot)[4] = (float (*)[4])(vout + (size_t)i * slots * 16);
        uint32_t ix = uniq ? uniq[i] : i;
        uint32_t a;
        for (a = 0; a < ninputs; ++a)
            fetch_planned(&plan[a], ix, slot[a]);
        for (; a < slots; ++a)
            slot[a][0] = slot[a][1] = slot[a][2] = slot[a][3] = 0.0f;
    }
}

static uint32_t seed = 0x3b0a32c1u;
static uint32_t cases;
static uint64_t vertices;

static uint32_t random_word(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void *allocate(size_t bytes)
{
    void *p = malloc(bytes);
    CHECK(p);
    return p;
}

static void random_bytes(uint8_t *p, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
        p[i] = (uint8_t)random_word();
}

static const struct { uint32_t kind, size; } formats[] = {
    {FETCH_VALUE, 0}, {FETCH_COLOR, 4}, {FETCH_PACKED, 1},
    {FETCH_FLOAT, 1}, {FETCH_FLOAT, 2}, {FETCH_FLOAT, 3}, {FETCH_FLOAT, 4},
    {FETCH_UBYTE, 1}, {FETCH_UBYTE, 2}, {FETCH_UBYTE, 3}, {FETCH_UBYTE, 4},
    {FETCH_SHORTN, 1}, {FETCH_SHORTN, 2}, {FETCH_SHORTN, 3}, {FETCH_SHORTN, 4},
    {FETCH_SHORT, 1}, {FETCH_SHORT, 2}, {FETCH_SHORT, 3}, {FETCH_SHORT, 4}
};

static const uint32_t edges[] = {
    0, UINT32_MAX, 0x80000000, 0x7f800000, 0xff800000, 0x7fc01234, 0x7fa0abcd,
    1, 0x807fffff, 0x00800000, 0x7f7fffff, 0x80007fff, 0x7fff8000,
    0x80200400, 0x7fdffbff, 0x0102feff
};

static void verify(uint8_t *ref, uint8_t *buffer, const uint16_t *uniq, uint32_t nv,
                   uint32_t max_ix, uint32_t slots, uint32_t ninputs, const FetchPlan *plan)
{
    size_t bytes = (size_t)nv * slots * 16;
    uint8_t guard[16];
    uint8_t *out = buffer + 16 + (cases % 16);
    memset(guard, 0xa5, sizeof guard);
    memset(out - 16, 0xa5, bytes + 32);
    memset(ref, 0x5a, bytes);
    reference_bulk(ref, uniq, nv, slots, ninputs, plan);
    if (uniq)
        sands_vfetch_indexed_bulk(out, uniq, nv, max_ix, slots, ninputs, plan, sands_u8_unit);
    else
        sands_vfetch_inline_bulk(out, nv, slots, ninputs, plan, sands_u8_unit);

    CHECK(memcmp(out - 16, guard, 16) == 0);
    CHECK(memcmp(out + bytes, guard, 16) == 0);
    if (memcmp(out, ref, bytes) != 0) {
        size_t b = 0;
        while (out[b] == ref[b]) ++b;
        size_t i = b / (slots * 16), a = (b / 16) % slots;
        fprintf(stderr, "%s case %u nv=%u slots=%u inputs=%u at vertex %zu (ix=%zu), "
                "slot %zu byte %zu: got %02x expected %02x\n",
                uniq ? "indexed" : "inline", cases, nv, slots, ninputs,
                i, uniq ? (size_t)uniq[i] : i, a, b % 16, out[b], ref[b]);
        if (a < ninputs)
            fprintf(stderr, "kind=%u size=%u offset=%zu stride=%u limit=%zu\n",
                    plan[a].kind, plan[a].size, plan[a].offset, plan[a].stride, plan[a].limit);
        exit(EXIT_FAILURE);
    }
    ++cases;
    vertices += nv;
}

/* Rotate every format through every input position in each valid layout.
 * The allocation covers the whole final field even when only its first
 * DWORD is inside the logical payload, as required by fetch_planned. */
static void test_layouts(uint8_t *ref, uint8_t *out)
{
    static const uint32_t counts[] = {0, 1, 3, 17, 31, 32, 33, 63, 64, 65, 257, 4096};
    enum { STRIDE = 39, N = 4096 };
    uint8_t *data = allocate(65536 * STRIDE);
    uint16_t uniq[N];
    random_bytes(data, 65536 * STRIDE);
    /* Odd multiplier permutes 16-bit indices. Put the maximum first. */
    for (uint32_t i = 0; i < N; ++i)
        uniq[i] = (uint16_t)(UINT16_MAX - 40503u * i);

    for (uint32_t slots = 1; slots <= 8; slots *= 2)
    for (uint32_t inputs = 0; inputs <= slots; ++inputs)
    for (size_t c = 0; c < COUNT(counts); ++c)
    for (size_t f = 0; f < (inputs ? COUNT(formats) : 1); ++f)
    for (unsigned mode = 0; mode < 2; ++mode) {
        uint32_t nv = counts[c];
        uint32_t last = mode ? UINT16_MAX : (nv ? nv - 1 : 0);
        FetchPlan plan[8] = {0};
        for (uint32_t a = 0; a < inputs; ++a) {
            size_t k = (f + 7 * a) % COUNT(formats);
            FetchPlan *p = &plan[a];
            p->kind = formats[k].kind;
            p->size = formats[k].size;
            random_bytes((uint8_t *)p->value, 16);
            if (p->kind == FETCH_VALUE) continue;
            p->offset = 1 + (random_word() % 16);
            p->stride = STRIDE - random_word() % 8;
            p->base = data;
        }
        for (unsigned bounds = 0; bounds < 5; ++bounds) {
            for (uint32_t a = 0; a < inputs; ++a) {
                FetchPlan *p = &plan[a];
                size_t at = p->offset + (size_t)last * p->stride;
                switch (bounds) {
                case 0: p->limit = 0; break;                         /* unbounded */
                case 1: p->limit = at + 4; break;                    /* one DWORD left */
                case 2: p->limit = at + 3; break;                    /* three bytes left */
                case 3: p->limit = a % 2 ? 0 : at / 2 + 1; break;    /* mixed */
                case 4: p->limit = 1; break;                         /* all rejected */
                }
            }
            verify(ref, out, mode ? uniq : NULL, nv, last, slots, inputs, plan);
        }
    }
    free(data);
}

/* Each lane sees every signed short, byte and packed component code.
 * The plain floats cycle through special IEEE representations. */
static void test_components(uint8_t *ref, uint8_t *out)
{
    enum { N = 65536, STRIDE = 33 };
    uint8_t *data = allocate(N * STRIDE);
    uint16_t *uniq = allocate(N * sizeof *uniq);
    for (uint32_t i = 0; i < N; ++i) {
        uint8_t *s = data + i * STRIDE + 1;
        uint32_t v = (i & 2047) | (((i * 3) & 2047) << 11) | ((i * 5) << 22);
        memcpy(s, &v, 4);
        for (unsigned j = 0; j < 4; ++j) {
            uint16_t h = (uint16_t)(i + 12345 * j);
            memcpy(s + 4 + 2 * j, &h, 2);
            memcpy(s + 12 + 4 * j, &edges[(i + j) % COUNT(edges)], 4);
            s[28 + j] = (uint8_t)(i + 37 * j);
        }
        uniq[i] = (uint16_t)(N - 1 - i);
    }
    FetchPlan plan[] = {
        {data,  1, 0, STRIDE, FETCH_PACKED, 1, {0}},
        {data,  5, 0, STRIDE, FETCH_SHORTN, 4, {0}},
        {data,  5, 0, STRIDE, FETCH_SHORT,  4, {0}},
        {data, 13, 0, STRIDE, FETCH_FLOAT,  4, {0}},
        {data, 29, 0, STRIDE, FETCH_UBYTE,  4, {0}},
        {data, 29, 0, STRIDE, FETCH_COLOR,  4, {0}},
        {.kind = FETCH_VALUE}
    };
    memcpy(plan[6].value, edges + 2, 16);
    for (uint32_t n = 1; n <= 4; ++n) {
        for (uint32_t a = 1; a <= 4; ++a) plan[a].size = n;
        verify(ref, out, NULL, N, N - 1, 8, COUNT(plan), plan);
        verify(ref, out, uniq, N, N - 1, 8, COUNT(plan), plan);
    }
    free(uniq);
    free(data);
}

/* Exact-size allocations make even a one-byte over-read visible to ASan. */
static void test_ends(uint8_t *ref, uint8_t *out)
{
    const uint16_t zero = 0;
    for (size_t f = 0; f < COUNT(formats); ++f) {
        uint32_t kind = formats[f].kind, n = formats[f].size;
        size_t bytes = kind == FETCH_FLOAT ? 4 * n : kind == FETCH_UBYTE ? n :
                       (kind == FETCH_SHORT || kind == FETCH_SHORTN) ? 2 * n : 4;
        uint8_t *data = allocate(1 + bytes);
        FetchPlan p = {data, 1, 0, 37, kind, n, {0}};
        for (size_t j = 0; j < COUNT(edges); ++j) {
            for (size_t b = 0; b < bytes; ++b)
                data[1 + b] = (uint8_t)(edges[j] >> (8 * (b % 4)));
            memcpy(p.value, &edges[j], 4);
            verify(ref, out, NULL, 1, 0, 1, 1, &p);
            verify(ref, out, &zero, 1, 0, 1, 1, &p);
        }
        /* An overestimate of max_ix selects the checked path. Only index
         * zero can be read, and only if the entire attribute fits. */
        p.limit = 1 + bytes;
        verify(ref, out, &zero, 1, UINT16_MAX, 1, 1, &p);
        --p.limit;
        verify(ref, out, NULL, 1, 0, 1, 1, &p);
        verify(ref, out, &zero, 1, 0, 1, 1, &p);
        p.offset = UINT32_MAX;
        p.base = NULL;
        verify(ref, out, NULL, 1, 0, 1, 1, &p);
        verify(ref, out, &zero, 1, 0, 1, 1, &p);
        free(data);
    }
}

static double median(double *sample, unsigned n)
{
    for (unsigned i = 1; i < n; ++i) {
        double x = sample[i];
        unsigned j = i;
        while (j && sample[j - 1] > x) {
            sample[j] = sample[j - 1];
            --j;
        }
        sample[j] = x;
    }
    return sample[n / 2];
}

/* Five inputs round up to eight slots in ng_draw_program_batch. Time only
 * unpacking, using two batches for indexed mode to stay within uint16_t.
 * Alternate order, skip the warmup and compare every timed output in full. */
static void benchmark(int indexed)
{
    enum { N = 100000, STRIDE = 28, SLOTS = 8, INPUTS = 5, REPS = 11 };
    const size_t bytes = N * SLOTS * 16;
    const uint32_t batches = indexed ? 2 : 1, nv = N / batches;
    uint8_t *data = allocate(N * STRIDE);
    uint8_t *dest[2] = {allocate(bytes), allocate(bytes)};
    uint16_t *uniq = indexed ? allocate(nv * sizeof *uniq) : NULL;
    double samples[2][REPS];
    random_bytes(data, N * STRIDE);
    if (indexed) {
        /* Shuffle within small groups to retain locality between indices. */
        for (uint32_t i = 0; i < nv; ++i) {
            uint32_t j = i - random_word() % (i % 64 + 1);
            if (j != i) uniq[i] = uniq[j];
            uniq[j] = (uint16_t)i;
        }
    }
    FetchPlan plan[2][INPUTS];
    for (uint32_t b = 0; b < batches; ++b) {
        const uint8_t *src = data + b * nv * STRIDE;
        size_t limit = indexed ? 0 : nv * STRIDE;
        plan[b][0] = (FetchPlan){src,  0, limit, STRIDE, FETCH_FLOAT,  3, {0}};
        plan[b][1] = (FetchPlan){src, 12, limit, STRIDE, FETCH_PACKED, 1, {0}};
        plan[b][2] = (FetchPlan){src, 16, limit, STRIDE, FETCH_COLOR,  4, {0}};
        plan[b][3] = (FetchPlan){src, 20, limit, STRIDE, FETCH_FLOAT,  2, {0}};
        plan[b][4] = (FetchPlan){.kind = FETCH_VALUE, .value = {1, 0, 0, 1}};
    }
    for (unsigned rep = 0; rep <= REPS; ++rep) {
        for (unsigned pass = 0; pass < 2; ++pass) {
            unsigned bulk = (rep + pass) % 2;
            clock_t start = clock();
            for (uint32_t b = 0; b < batches; ++b) {
                uint8_t *d = dest[bulk] + b * nv * SLOTS * 16;
                if (!bulk)
                    reference_bulk(d, uniq, nv, SLOTS, INPUTS, plan[b]);
                else if (indexed)
                    sands_vfetch_indexed_bulk(d, uniq, nv, nv - 1, SLOTS, INPUTS, plan[b], sands_u8_unit);
                else
                    sands_vfetch_inline_bulk(d, nv, SLOTS, INPUTS, plan[b], sands_u8_unit);
            }
            clock_t end = clock();
            CHECK(start != (clock_t)-1 && end > start);
            if (rep) samples[bulk][rep - 1] = 1000.0 * (end - start) / CLOCKS_PER_SEC;
        }
        CHECK(memcmp(dest[0], dest[1], bytes) == 0);
    }
    double ref_ms = median(samples[0], REPS);
    double bulk_ms = median(samples[1], REPS);
    printf("%s %u x %u vertices, median of %d: reference %.3f ms, bulk %.3f ms, %.2fx\n",
           indexed ? "indexed" : "inline", batches, nv, REPS, ref_ms, bulk_ms, ref_ms / bulk_ms);
    free(uniq);
    free(dest[1]);
    free(dest[0]);
    free(data);
}

int main(void)
{
    CHECK(sands_attr_bytes(0, 4) == 4 && sands_attr_bytes(6, 3) == 4);
    for (unsigned n = 1; n <= 4; ++n) {
        CHECK(sands_attr_bytes(1, n) == 2 * n && sands_attr_bytes(5, n) == 2 * n);
        CHECK(sands_attr_bytes(2, n) == 4 * n && sands_attr_bytes(4, n) == n);
    }
    for (uint32_t i = 0; i < 256; ++i) sands_u8_unit[i] = (float)i / 255.0f;
    const size_t capacity = 65536 * 8 * 16;
    uint8_t *ref = allocate(capacity), *out = allocate(capacity + 48);
    test_layouts(ref, out);
    test_components(ref, out);
    test_ends(ref, out);
    free(out);
    free(ref);
    printf("%u cases, %" PRIu64 " vertices, 0 byte mismatches\n", cases, vertices);
    benchmark(0);
    benchmark(1);
    return 0;
}
