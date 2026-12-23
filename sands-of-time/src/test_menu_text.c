// text_size.inc and menu_middle.inc on a made-up piece of the title's memory.
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint8_t mem[0x10000];
static uintptr_t g_xbox_mem_offset;
static int percent = 120;
int sands_text_percent(void) { return percent; }
#include "text_size.inc"
#include "menu_middle.inc"

enum { OBJECT = 0x100, STRINGS = 0x1000, LETTERS = 0x4000, SIZE = 0x80, TOP = 0x90, LINE = 0x8000 };
#define F(a) (*(float *)(mem + (a)))
#define U(a) (*(uint32_t *)(mem + (a)))
#define H(a) (*(uint16_t *)(mem + (a)))
static uint32_t string(int i) { return STRINGS + (uint32_t)i * 0x40; }

static void put(int i, uint32_t flags, float x, float y, int first, int n)
{
    U(string(i)) = flags; H(string(i) + 4) = (uint16_t)first; H(string(i) + 6) = (uint16_t)n;
    F(string(i) + 0xC) = x; F(string(i) + 0x10) = y;
}
/* What sub_0030B350 does: the letters get cell * size * k, once more while it is asked to. */
static float lay(int i, int cell_w, int cell_h, float size)
{
    const uint32_t first = LETTERS + H(string(i) + 4) * 0x10u, last = first + H(string(i) + 6) * 0x10u;
    float k;
    int rounds = 0;
    F(SIZE) = size;
    k = sands_text_start(string(i), SIZE);
    do {
        assert(rounds++ < 100);
        for (uint32_t a = first; a < last; a += 0x10) {
            H(a + 8) = (uint16_t)lroundf((float)cell_w * -size * k); H(a + 0xA) = (uint16_t)lroundf((float)cell_h * -size * k);
        }
    } while (sands_text_refit(string(i), OBJECT, first, last, &k));
    return k;
}
static int width(int i)
{
    int w = 0;
    for (int n = 0; n < H(string(i) + 6); n++) w += H(LETTERS + (uint32_t)(H(string(i) + 4) + n) * 0x10u + 8);
    return w;
}
static uint32_t line(uint32_t flags, float x, float y)
{
    static uint32_t next = LINE;
    next += 0x40;
    U(next + 0x10) = flags; F(next + 0x1C) = x; F(next + 0x20) = y;
    sands_page_line(next);
    return next;
}
static int near(float a, float b) { return fabsf(a - b) < 0.003f; }
static int placed(uint32_t l, float x, uint32_t middle) { return near(F(l + 0x1C), x) && (U(l + 0x10) & 3) == middle; }
#define PLACE(l, x, middle) assert(placed(l, x, middle))

int main(void)
{
    g_xbox_mem_offset = (uintptr_t)mem;
    H(OBJECT + 0x18) = 640; H(OBJECT + 0x1A) = 480; U(OBJECT + 0x20) = STRINGS; mem[OBJECT + 0xC] = 8;

    /* Room for it: the full size. Too long: what fits, never below the title's own size. */
    put(0, 5, 0.5f, 0.5f, 0, 20); assert(near(lay(0, 14, 20, -1), 1.2f));
    put(0, 5, 0.5f, 0.5f, 0, 40); { const float k = lay(0, 14, 20, -1); assert(k > 1 && k < 1.2f && width(0) <= 620 && width(0) > 560); }
    put(0, 4, 0.4f, 0.5f, 0, 40); assert(lay(0, 14, 20, -1) == 1);
    put(0, 6, 0.4f, 0.5f, 0, 16); { const float k = lay(0, 14, 20, -1); assert(k > 1 && k < 1.2f && width(0) <= 246); }
    /* At the lower edge of the screen, two lines high. */
    put(0, 1, 0.5f, 0.915f, 0, 2); U(LETTERS) = 0x400000; { const float k = lay(0, 10, 14, -1); assert(k >= 1 && k < 1.2f); } U(LETTERS) = 0;
    /* Placed by hand, drawn as a picture, made of large pictures, or no larger letters asked for. */
    put(0, 0x205, 0.5f, 0.5f, 0, 5); assert(lay(0, 14, 20, -1) == 1);
    put(0, 5, 0.5f, 0.5f, 0, 5); assert(lay(0, 14, 20, -2) == 1);
    assert(lay(0, 48, 20, -1) == 1);
    F(SIZE) = 1; assert(sands_text_start(string(0), SIZE) == 1);
    percent = 100; assert(lay(0, 14, 20, -1) == 1);

    /* Captions side by side: inside their frames, all of one size, whichever comes first. */
    for (int turn = 0; turn < 2; turn++) {
        percent = turn ? 140 : 120;
        put(0, 1, 0.275f, 0.62f, 100, 9); put(1, 1, 0.5f, 0.62f, 120, 11); put(2, turn ? 1 : 0x401, 0.725f, 0.62f, 140, turn ? 10 : 0); put(3, 5, 0.35f, 0.62f, 160, 9);
        put(4, 5, 0.5f, 0.72f, 180, 30);
        for (int frame = 0; frame < 3; frame++) for (int i = 0; i < 5; i++) lay(i, 11, 18, -1);
        put(2, 1, 0.725f, 0.62f, 140, 10); lay(2, 11, 18, -1);
        for (int i = 0; i < 3; i++) assert(width(i) <= 144 - TEXT_FRAME && width(i) > 90);
        assert(H(LETTERS + 100 * 16 + 8) == H(LETTERS + 120 * 16 + 8) && H(LETTERS + 100 * 16 + 8) == H(LETTERS + 140 * 16 + 8));
        assert(H(LETTERS + 180 * 16 + 8) == lroundf(11 * (float)percent * 0.01f));
    }

    /* A page of plain lines: all in the middle, the help lines stay in their corner. */
    assert(sands_page_open(0x001A323E, 0.4f, TOP) == 0.5f);
    PLACE(line(4, 0.5f, 0.38f), 0.5f, 1); PLACE(line(8, 0.075f, 0.87f), 0.075f, 0);
    PLACE(line(0x804, 0.5f, 0.48f), 0.5f, 1); PLACE(line(0x804, 0.5f - 0.065f, 0.5f), 0.435f, 0); PLACE(line(0x804, 0.5f - 0.065f + 0.065f, 0.55f), 0.5f, 1);
    sands_page_close();
    assert(sands_page_open(0, 0.4f, TOP) == 0.5f); PLACE(line(4, 0.5f, 0.06f), 0.5f, 1); sands_page_close();
    /* Labels with values: the block moves as one, its headline is in the middle. */
    {
        const float x = sands_page_open(0x001A36E8, 0.4f, TOP);
        uint32_t l;
        PLACE(line(4, x, 0.45f), 0.5f, 1); PLACE(line(8, 0.075f, 0.87f), 0.075f, 0);
        PLACE(line(0x804, x, 0.55f), x, 0); PLACE(line(0x805, 0.75f, 0.55f), 0.75f - 0.4f + x, 1);
        l = line(0x805, 0.85f, 0.55f);
        assert(fabsf((x + F(l + 0x1C) + 0.04f) / 2 - 0.5f) < 0.01f);
        sands_page_close();
    }
    /* Sound and Camera end too low: one line up. Display stays. */
    F(TOP) = 0.3833f; sands_page_open(0x001A3569, 0.4f, TOP); assert(near(F(TOP), 0.3167f)); sands_page_close();
    F(TOP) = 0.45f; sands_page_open(0x001A36E8, 0.4f, TOP); assert(near(F(TOP), 0.45f)); sands_page_close();
    F(TOP) = 0.3833f; sands_page_open(0x001A323E, 0.4f, TOP); assert(near(F(TOP), 0.3833f)); sands_page_close();
    /* The controller: only its headline moves. */
    assert(sands_page_open(0x001A43CD, 0.4f, TOP) == 0.4f);
    PLACE(line(4, 0.4f, 0.1f), 0.5f, 1); PLACE(line(0x804, 0.1f, 0.15f), 0.1f, 0); PLACE(line(0x804, 0.4f, 0.3f), 0.4f, 0); PLACE(line(0x805, 0.75f, 0.15f), 0.75f, 1);
    sands_page_close();
    /* The profiles, outside such pages. */
    PLACE(line(4, 0.08f, 0.105f), 0.5f, 1); PLACE(line(5, 0.6f, 0.4f), 0.5f, 1); PLACE(line(9, 0.6f, 0.35f), 0.5f, 1);
    PLACE(line(4, 0.6f, 0.4f), 0.6f, 0); PLACE(line(4, 0.08f, 0.5f), 0.08f, 0); PLACE(line(5, 0.5f, 0.3f), 0.5f, 1);
    /* Pages that are left alone. */
    assert(sands_page_open(0x00285102, 0.5f, TOP) == 0.5f); PLACE(line(4, 0.5f, 0.2f), 0.5f, 0); sands_page_close();
    assert(sands_page_open(0x001A4811, 0.1f, TOP) == 0.1f); PLACE(line(4, 0.1f, 0.2f), 0.1f, 0); sands_page_close();
    return 0;
}
