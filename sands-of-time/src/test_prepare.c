#include <assert.h>
#include <stdlib.h>
#include "prepare.h"

static uint32_t px[SANDS_PREPARE_W * SANDS_PREPARE_H + 1];
static unsigned bright(int x0, int y0, int x1, int y1)
{
    unsigned n = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) n += (px[y * SANDS_PREPARE_W + x] & 255) > 100;
    return n;
}

int main(int argc, char **argv)
{
    /* Every character of the screen has a glyph; the table stays inside its bits. */
    for (const char *s = "Preparing shaders 0123456789 / B: skip"; *s; s++) assert(sands_glyph(*s) >= 0);
    assert(sands_glyph('~') < 0 && sands_prepare_width("~") == 0);
    for (int i = 0; i < SANDS_FONT_GLYPHS; i++)
        assert((sands_font[i].at + sands_font[i].w * SANDS_FONT_H + 1u) / 2 <= sizeof sands_font_bits);
    px[SANDS_PREPARE_W * SANDS_PREPARE_H] = 0x12345678u;
    sands_prepare_picture(px, 0, 893);
    assert(bright(140, 250, 500, 256) == 0 && bright(100, 205, 540, 232) > 500 && bright(200, 420, 440, 447) > 100);
    sands_prepare_picture(px, 446, 892);
    assert(bright(140, 250, 500, 256) == 180 * 6);
    sands_prepare_picture(px, 900, 892);                     /* never past the end */
    assert(bright(140, 250, 500, 256) == 360 * 6);
    sands_prepare_picture(px, 0, 0);
    assert(bright(140, 250, 500, 256) == 360 * 6);
    sands_prepare_text(px, 630, 470, "BBBB", 255);            /* cut at the edges */
    sands_prepare_text(px, -9, -9, "BBBB", 255);
    assert(px[SANDS_PREPARE_W * SANDS_PREPARE_H] == 0x12345678u);
    if (argc > 1) {                                           /* a picture to look at */
        FILE *f = fopen(argv[1], "wb");
        sands_prepare_picture(px, 123, 893);
        fprintf(f, "P6 640 480 255\n");
        for (int i = 0; i < SANDS_PREPARE_W * SANDS_PREPARE_H; i++) for (int k = 16; k >= 0; k -= 8) fputc(px[i] >> k & 255, f);
        fclose(f);
    }
    return 0;
}
