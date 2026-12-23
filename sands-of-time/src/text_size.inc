/* Larger letters for a small screen, part of target_hooks.c.
 *
 * The title gives the letters of a string their size in one routine,
 * sub_0030B350: a multiple of the letter's cell on the sheet (-0.8, -0.93 or
 * -1), and from the cells follow the width of a line, its middle, the button
 * pictures inside it and the next line. uitext.py multiplies the size there.
 * A string that would leave the screen or the frame around its picture gets as
 * much as fits, never less than the title's own size; pictures drawn as
 * letters (the controller, the large arrows) keep theirs.
 *
 * A string is 64 bytes: +0 flags (1 middle, 2 right, 4 middle, 8 bottom, 0x200
 * placed by hand, 0x400 hidden), +6 the number of its letters, +0xC and +0x10
 * its place on the screen, 0..1. A letter is 16 bytes: +0 code and flags
 * (0x400000 ends a line, 0x30000000 stands beside it), +8 and +0xA the size of
 * its cell in pixels. The object with the strings: +0xC their number, +0x18
 * and +0x1A the screen, +0x20 the strings. */
extern int sands_text_percent(void);
#define TEXT_F(a) (*(const float *)(g_xbox_mem_offset + (uint32_t)(a)))
#define TEXT_U(a) (*(const uint32_t *)(g_xbox_mem_offset + (uint32_t)(a)))
#define TEXT_H(a) (*(const uint16_t *)(g_xbox_mem_offset + (uint32_t)(a)))
enum { TEXT_EDGE = 10, TEXT_PICTURE = 40, TEXT_FRAME = 22, TEXT_ROWS = 8 };

/* The captions of saved games stand side by side, each below its picture and
 * inside one frame with it. One that is made smaller to fit takes the others
 * of its row along: s_text_rows keeps the size for the next one. Only such
 * captions hang from their place, in the middle of it (flags & 15 is 1). The
 * others of the row may be hidden or empty at this moment: the title fills
 * them one by one. */
static struct { uint32_t object, y; int percent; float k; } s_text_rows[TEXT_ROWS];
static unsigned s_text_row;

static float sands_text_frame(uint32_t string, uint32_t object, float W)
{
    const uint32_t first = TEXT_U(object + 0x20), n = TEXT_U(object + 0xC) & 0xFF;
    const float x = TEXT_F(string + 0xC), y = TEXT_F(string + 0x10);
    float room = 0;
    if ((TEXT_U(string) & 15) != 1) return 0;
    for (uint32_t s = first; s < first + n * 0x40; s += 0x40) {
        const float dx = (TEXT_F(s + 0xC) - x) * W, dy = TEXT_F(s + 0x10) - y, d = dx < 0 ? -dx : dx;
        if (s == string || (TEXT_U(s) & 15) != 1 || dy > 0.01f || dy < -0.01f || d < 100 || d > 200) continue;
        if (!(room > 0) || d - TEXT_FRAME < room) room = d - TEXT_FRAME;
    }
    return room;
}

float sands_text_start(uint32_t string, uint32_t size)
{
    const float x = TEXT_F(size), k = (float)sands_text_percent() * 0.01f;
    return (TEXT_U(string) & 0x200) || !(x < 0) || x < -1.3f || !(k > 1) ? 1 : k;
}
/* The letters first..last have the size times k. 1: `k` has become smaller,
 * once more. */
int sands_text_refit(uint32_t string, uint32_t object, uint32_t first, uint32_t last, float *k)
{
    const float W = TEXT_H(object + 0x18), H = TEXT_H(object + 0x1A), x = TEXT_F(string + 0xC), y = TEXT_F(string + 0x10);
    const uint32_t flags = TEXT_U(string);
    uint32_t line = 0, wide = 0, cell = 0, rows = 1;
    float room, tall, best;
    if (!(*k > 1) || first >= last) return 0;
    best = *k;
    for (uint32_t a = first; a < last; a += 0x10) {
        const uint32_t w = TEXT_H(a + 8), h = TEXT_H(a + 0xA), code = TEXT_U(a);
        if (w > TEXT_PICTURE * *k || h > TEXT_PICTURE * *k) { *k = 1; return 1; }
        if (h > cell) cell = h;
        if (!(code & 0x30000000u)) line += w;
        if (line > wide) wide = line;
        if (code & 0x400000u) { line = 0; rows += a + 0x10 < last; }
    }
    if (wide && (room = sands_text_frame(string, object, W)) > 0) {
        unsigned r = 0;
        while (r < TEXT_ROWS && !(s_text_rows[r].object == object && s_text_rows[r].y == TEXT_U(string + 0x10))) r++;
        if (r == TEXT_ROWS) { r = s_text_row++ % TEXT_ROWS; s_text_rows[r].percent = 0; }
        if (s_text_rows[r].percent != sands_text_percent()) {
            s_text_rows[r].object = object; s_text_rows[r].y = TEXT_U(string + 0x10);
            s_text_rows[r].percent = sands_text_percent(); s_text_rows[r].k = *k;
        }
        if (wide > room && *k * room / wide < s_text_rows[r].k) s_text_rows[r].k = *k * room / wide;
        if (s_text_rows[r].k < best) best = s_text_rows[r].k;
    }
    if (x > 0 && x < 1 && wide) {
        const float left = x * W - TEXT_EDGE, right = W - x * W - TEXT_EDGE;
        room = (flags & 3) == 1 ? 2 * (left < right ? left : right) : (flags & 3) == 2 ? left : right;
        if (wide > room && *k * room / wide < best) best = *k * room / wide;
    }
    if (y > 0 && y < 1 && cell) {
        const float above = y * H - TEXT_EDGE, below = H - y * H - TEXT_EDGE;
        room = (flags & 12) == 4 ? 2 * (above < below ? above : below) : (flags & 12) == 8 ? above : below;
        tall = (float)(rows * cell);
        if (tall > room && *k * room / tall < best) best = *k * room / tall;
    }
    if (best >= *k) return 0;
    if (best > *k - 0.02f) best = *k - 0.02f;             /* cells are whole pixels: it has to end */
    *k = best > 1 ? best : 1;
    return 1;
}
