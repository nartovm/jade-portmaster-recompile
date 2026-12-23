// glow_dce.h: the Texture glow producers retire from the end of their chain
// once nothing reads them, bloom in the same images stays, and a consumer
// that appears brings a producer back. The frame is the PostFX=4 one of
// submission 3506: bloom into A (160x120) and on, then glow 640 -> A ->
// B (80x60) -> C (40x30) -> B, with the glow composite skipped.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "glow_dce.h"

static char A, B, C, bloom80, bloom40, sum;

enum { BLOOM_A, BLOOM_80, BLOOM_40, GLOW_A, GLOW_B, GLOW_C, GLOW_B2, PASSES };
static unsigned drawn[PASSES];

/* A producer and, when it is drawn, the image it samples. */
static void pass(int id, void *target, const void *source, uint32_t frame)
{
    if (sands_dead_write(target, (uint64_t)id + 1, frame, 7)) return;
    drawn[id]++;
    sands_dead_read(source);
}

static void frame(uint32_t f, int composite)
{
    static char back;
    pass(BLOOM_A, &A, &back, f);
    pass(BLOOM_80, &bloom80, &A, f);
    pass(BLOOM_40, &bloom40, &bloom80, f);
    sands_dead_read(&bloom40);      /* the bloom composite into sum */
    sands_dead_read(&sum);
    pass(GLOW_A, &A, &back, f);
    pass(GLOW_B, &B, &A, f);
    pass(GLOW_C, &C, &B, f);
    pass(GLOW_B2, &B, &C, f);
    if (composite) sands_dead_read(&B);
}

static void run(uint32_t *f, unsigned frames, int composite)
{
    memset(drawn, 0, sizeof drawn);
    for (unsigned i = 0; i < frames; ++i) frame((*f)++, composite);
}

int main(void)
{
    uint32_t f = 1;
    assert(sands_dead_enabled());

    /* Glow consumed: nothing is ever skipped. */
    run(&f, 200, 1);
    for (int i = 0; i < PASSES; ++i) assert(drawn[i] == 200);

    /* The composite goes away. One link per streak, from the end. */
    sands_dead_reset();
    run(&f, SANDS_DEAD_STREAK, 0);
    for (int i = 0; i < PASSES; ++i) assert(drawn[i] == SANDS_DEAD_STREAK);
    run(&f, 4 * (SANDS_DEAD_STREAK + 1), 0);
    run(&f, 100, 0);
    assert(drawn[BLOOM_A] == 100 && drawn[BLOOM_80] == 100 && drawn[BLOOM_40] == 100);
    assert(!drawn[GLOW_A] && !drawn[GLOW_B] && !drawn[GLOW_C] && !drawn[GLOW_B2]);
    assert(s_dead.violations == 0 && s_dead.skips);

    /* A consumer the history did not predict: one violation, the producer
     * it read is drawn again, and its sources follow as they are read. */
    run(&f, 1, 1);
    assert(s_dead.violations == 1);
    run(&f, 10, 1);
    assert(drawn[GLOW_B2] == 10);
    assert(s_dead.violations <= SANDS_DEAD_VIOLATIONS);
    run(&f, 1000, 1);
    assert(drawn[GLOW_B2] == 1000 && drawn[GLOW_A] == 1000 && drawn[GLOW_B] == 1000 && drawn[GLOW_C] == 1000);

    /* After SANDS_DEAD_VIOLATIONS the feature stays off. */
    s_dead.violations = SANDS_DEAD_VIOLATIONS;
    assert(!sands_dead_enabled());
    s_dead.violations = 0;

    /* A released image is forgotten; reads of it no longer count. */
    sands_dead_forget(&A);
    sands_dead_forget(&B);
    sands_dead_forget(&C);
    sands_dead_forget(&bloom80);
    sands_dead_forget(&bloom40);
    assert(!s_dead.tracked);

    /* A version read only every other frame is never skipped. */
    sands_dead_reset();
    for (unsigned i = 0; i < 4 * SANDS_DEAD_STREAK; ++i) {
        assert(!sands_dead_write(&C, 1234, f++, 15));
        if (i & 1) sands_dead_read(&C);
    }

    /* A new image at a released image's address does not inherit its streak. */
    sands_dead_reset();
    for (unsigned i = 0; i <= SANDS_DEAD_STREAK; ++i)
        assert(sands_dead_write(&C, 77, f++, 7) == (i == SANDS_DEAD_STREAK));
    sands_dead_forget(&C);
    for (unsigned i = 0; i <= SANDS_DEAD_STREAK; ++i)
        assert(sands_dead_write(&C, 77, f++, 7) == (i == SANDS_DEAD_STREAK));

    /* Channels the next producer leaves alone are read: an RGBA version
     * under an RGB one never retires, the RGB one does. */
    sands_dead_reset();
    memset(drawn, 0, sizeof drawn);
    for (unsigned i = 0; i < 4 * SANDS_DEAD_STREAK; ++i, ++f) {
        drawn[0] += !sands_dead_write(&A, 88, f, 15);
        drawn[1] += !sands_dead_write(&A, 89, f, 7);
    }
    assert(drawn[0] == 4 * SANDS_DEAD_STREAK && drawn[1] == SANDS_DEAD_STREAK);

    /* The filter never hides a tracked image. */
    for (unsigned i = 0; i < SANDS_DEAD_IMAGES; ++i)
        assert(!s_dead.images[i].image || (s_dead.filter & sands_dead_bit(s_dead.images[i].image)));

    /* More images and producers than slots: replacement keeps working and a
     * skipped version is never pushed out unchecked. */
    sands_dead_reset();
    static char many[SANDS_DEAD_IMAGES * 3];
    for (unsigned i = 0; i < sizeof many; ++i) assert(!sands_dead_write(&many[i], i, f, 15));
    assert(s_dead.tracked == SANDS_DEAD_IMAGES);
    for (unsigned i = 0; i < 3 * SANDS_DEAD_KEYS; ++i) sands_dead_write(&sum, 1000 + i, ++f, 15);
    puts("glow dce: chain retirement, bloom kept, consumer check and replacement OK");
    return 0;
}
