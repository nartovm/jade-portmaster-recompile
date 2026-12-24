/* The settings page (page.h): a short press of both sticks does nothing here,
 * a long one opens it, the title then sees an untouched pad, lines and steps
 * follow the pad, B closes it and is not passed on. With a file name the
 * painted page is written there as a picture. */
#include <stdlib.h>
#include "page.h"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("test_page.c:%d: %s\n", __LINE__, #x); failures++; } } while (0)
static SandsPage page;
static uint32_t now = 1000;
static int steps;

static int poll(uint8_t digital, int b, int x, int y)
{
    uint8_t rep[20] = {0, 20};
    int16_t lx = (int16_t)x, ly = (int16_t)y;
    rep[2] = digital; rep[5] = b ? 255 : 0;
    memcpy(rep + 12, &lx, 2); memcpy(rep + 14, &ly, 2);
    steps += sands_page_pad(&page, rep, now, 10);
    now += 16;
    for (int i = 2; i < 20; i++) if (rep[i]) return 1;
    return 0;
}
static int hold(int ms, uint8_t digital, int b, int x, int y)
{
    int seen = 0;
    for (int t = 0; t < ms; t += 16) seen |= poll(digital, b, x, y);
    return seen;
}
static void label(int row, char *out, size_t size)
{
    static const char *const names[] = {"FPS limit: 60", "Resolution: 480p (100%)", "Graphics preset: Medium", "Bloom: Fast", "Bloom quality: 50%",
                                        "Shadows: Auto", "Texture size: Native", "Texture filter: Trilinear", "Detail distance: Medium", "FPS counter: On"};
    snprintf(out, size, "%s", names[row % 10]);
}

int main(int argc, char **argv)
{
    static uint32_t px[PAGE_W * PAGE_H];
    CHECK(hold(300, 0xC0, 0, 0, 0) && !page.open);          /* short: the title sees the sticks */
    CHECK(!hold(60, 0, 0, 0, 0));
    CHECK(hold(900, 0xC0, 0, 0, 0) && page.open);           /* long: open, once */
    CHECK(!hold(500, 0xC0, 0, 0, 0) && page.open);
    CHECK(!hold(60, 0, 0, 0, 0));
    CHECK(!hold(48, PAGE_DOWN, 0, 0, 0) && page.row == 1);  /* one line a press */
    CHECK(!hold(48, 0, 0, 0, 0));
    CHECK(!hold(420 + 140 * 2 + 40, PAGE_DOWN, 0, 0, 0) && page.row == 5);   /* held: goes on */
    hold(48, 0, 0, 0, 0);
    hold(48, 0, 0, 0, 30000); CHECK(page.row == 4);         /* the stick as well */
    hold(48, 0, 0, 0, 0);
    for (int i = 0; i < 5; i++) { hold(48, PAGE_UP, 0, 0, 0); hold(48, 0, 0, 0, 0); }
    CHECK(page.row == 9);                                   /* round the top */
    steps = 0; hold(48, PAGE_RIGHT, 0, 0, 0); hold(48, 0, 0, 0, 0); CHECK(steps == 1);
    hold(48, 0, 0, -30000, 0); hold(48, 0, 0, 0, 0); hold(48, PAGE_LEFT, 0, 0, 0); CHECK(steps == -1);
    hold(48, 0, 0, 0, 0);
    CHECK(!hold(200, 0, 1, 0, 0) && !page.open);            /* B: closed, and not a B of the title's */
    CHECK(!hold(48, 0, 0, 0, 0));
    CHECK(hold(48, PAGE_DOWN, 0, 0, 0));                    /* the pad is the title's again */
    CHECK(hold(48, 0, 1, 0, 0));
    for (int i = 0; i < 10; i++) {
        char line[96];
        label(i, line, sizeof line);
        CHECK(sands_page_width(line) + sands_page_width("< >") < PAGE_W - 32 + 14);
    }
    sands_page_paint(px, 2, 10, label);
    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");
        if (!f) return 1;
        fprintf(f, "P6 %d %d 255\n", PAGE_W, sands_page_height(10));
        for (int i = 0; i < PAGE_W * sands_page_height(10); i++) { putc(px[i] >> 16 & 255, f); putc(px[i] >> 8 & 255, f); putc(px[i] & 255, f); }
        fclose(f);
    }
    puts(failures ? "page: failed" : "page: ok");
    return failures != 0;
}
