/* The menu in the middle of the screen, part of target_hooks.c.
 *
 * The title starts every line of a page at 0.4 of the screen: the first letter
 * is in the middle and the text runs to the right edge. On a small screen with
 * larger letters (text_size.inc) long lines do not fit there. uitext.py calls
 * these routines where the title opens and closes a page and where it makes
 * the object behind one line:
 *   - a page of plain lines gets each line in the middle;
 *   - a page with values or sliders beside or below its labels moves as a
 *     block, its headline alone stands in the middle;
 *   - the controller page and the list of profiles only get their headline,
 *     and the list its names, into the middle.
 * A page is known by the place in the title that opens it.
 *
 * The object of a line: +0x10 flags of the string (text_size.inc: 1 middle,
 * 4 middle of the height, 8 bottom), +0x1C and +0x20 its place, 0..1. */
enum { PAGE_OTHER, PAGE_LINES, PAGE_BLOCK, PAGE_HEADLINE };
#define PAGE_X      0.4f       /* where the title starts a line */
#define PAGE_SOUND  0.3f       /* labels with a slider below; uitext.py moves the sliders */
#define PAGE_VALUES 0.2525f    /* labels at the left, values up to 0.85 at the right */
#define PAGE_UP     0.066667f  /* one line: the last slider would stand beside "Confirm" */
#define PAGE_AT(a)  (*(float *)(g_xbox_mem_offset + (uint32_t)(a)))
static struct { int kind, headline; float x; } s_page;
/* The title moves its pen left and right again, which costs the last bit. */
static int sands_page_at(float x, float to) { return x > to - 0.002f && x < to + 0.002f; }

static int sands_page_kind(uint32_t from, float *x)
{
    switch (from) {
    case 0:                                           /* reSOT's own pages */
    case 0x00234B42u: case 0x0028546Eu: case 0x002852A2u: /* the main menu, Extra Features, Making of */
    case 0x001A323Eu: case 0x001A3470u:               /* Pause, Options */
    case 0x001A45E3u: case 0x001A468Cu:               /* Language, Game Over */
        *x = 0.5f; return PAGE_LINES;
    case 0x001A3569u:                                 /* Sound */
        *x = PAGE_SOUND; return PAGE_BLOCK;
    case 0x001A36E8u: case 0x001A3C62u:               /* Display, Camera */
        *x = PAGE_VALUES; return PAGE_BLOCK;
    case 0x001A43CDu:                                 /* Controller */
        *x = PAGE_X; return PAGE_HEADLINE;
    }
    return PAGE_OTHER;
}
/* The title opens a page whose lines start at x and whose headline stands at
 * *top. Returns where the lines start here. */
float sands_page_open(uint32_t from, float x, uint32_t top)
{
    s_page.kind = sands_page_at(x, PAGE_X) ? sands_page_kind(from, &x) : PAGE_OTHER;
    s_page.headline = s_page.kind != PAGE_OTHER;
    s_page.x = x;
    if (s_page.kind == PAGE_BLOCK && PAGE_AT(top) < 0.4f) PAGE_AT(top) -= PAGE_UP;
    return x;
}
void sands_page_close(void)
{
    s_page.kind = PAGE_OTHER;
    s_page.headline = 0;
}
/* The title has made the object of a line. */
void sands_page_line(uint32_t line)
{
    uint32_t *flags = (uint32_t *)(g_xbox_mem_offset + line + 0x10);
    const float x = PAGE_AT(line + 0x1C), y = PAGE_AT(line + 0x20);
    if (s_page.headline && sands_page_at(x, s_page.x)) { /* the first line of a page */
        s_page.headline = 0;
        PAGE_AT(line + 0x1C) = 0.5f; *flags |= 1;
    } else if (s_page.kind == PAGE_LINES) {
        if (sands_page_at(x, s_page.x) && !(*flags & 3)) { PAGE_AT(line + 0x1C) = 0.5f; *flags |= 1; }
    } else if (s_page.kind == PAGE_BLOCK) {
        if (x > s_page.x + 0.002f && !(*flags & 8)) PAGE_AT(line + 0x1C) = x - PAGE_X + s_page.x;
    } else if (sands_page_at(x, 0.6f) && (*flags & 3) == 1) { /* the names of the profiles, the arrows around them */
        PAGE_AT(line + 0x1C) = 0.5f;
        if (sands_page_at(y, 0.75f)) PAGE_AT(line + 0x20) = 0.71f; /* clear of "Create profile" */
    } else if (sands_page_at(x, 0.08f) && sands_page_at(y, 0.105f) && !(*flags & 3)) { /* the headline of that page */
        PAGE_AT(line + 0x1C) = 0.5f; *flags |= 1;
    }
}
