"""Sharp letters and buttons (ui_sheet.h, ui_sheet.inc) of a larger size
(text_size.inc), menu pages in the middle of the screen (menu_middle.inc):
prepare.py's edits of the renderer, the title's hooks and a few lifted
routines."""
import re
from followup import edit
import localize


def native(text):
    """nv2a_hw_native.inc, after the graphics settings."""
    text = edit(text, 'static SDL_GPUTexture *ng_texture(int stage, NgSurface *target)\n{\n',
                '#include "ui_sheet.inc"\nstatic SDL_GPUTexture *ng_texture(int stage, NgSurface *target)\n{\n')
    text = edit(text, 'gen, up_w, up_h, up_levels;\n    int hd, ui;', 'gen, up_w, up_h, up_levels;\n    int sheet;                              /* ui_sheet.inc: the place to ask */\n    int hd, ui;')
    text = edit(text, 'c->gen == cur_gen && (!is_ui || c->ui)', 'c->gen == cur_gen && (!is_ui || c->ui) && !sands_sheet_late(c->sheet)', 3)
    text = edit(text, '        px = resot_ui_texture_pixels(px, &w, &h, t->cube, &hd);\n',
                '        px = resot_ui_texture_pixels(px, &w, &h, t->cube, &hd);\n'
                '        c->sheet = 0;\n        if (is_ui && !hd) px = sands_sheet_use(t, px, &w, &h, &hd, &c->sheet);\n')
    text = edit(text, '(sands_gfx_mipmaps_enabled() || c->ui)) {\n', '(sands_gfx_mipmaps_enabled() || c->ui) && !c->hd) {\n')
    text = edit(text, 'static int ng_init(const char *backend)\n{\n',
                'static void sands_sheets_kept(void);\nstatic int ng_init(const char *backend)\n{\n')
    text = edit(text, '    sands_warm_start();\n', '    sands_warm_start();\n    sands_sheets_kept();\n')
    return edit(text, '    vp.x = vp.y = 0; vp.w = (float)ng_px(s->w,s->sc);',
                '    vp.x = vp.y = sands_sprite_cut(s); vp.w = (float)ng_px(s->w,s->sc);')


def hooks(text):
    """target_hooks.c."""
    return text + '\n#include "text_size.inc"\n#include "menu_middle.inc"\n'


def letters(text):
    """unsorted_0014.c: sub_0030B350, the size of a string's letters."""
    old = new = localize.extract(text, 'sub_0030B350')
    new = edit(new, 'loc_0030B350: ;\n',
               '    extern float sands_text_start(uint32_t, uint32_t);\n'
               '    extern int sands_text_refit(uint32_t, uint32_t, uint32_t, uint32_t, float *);\n'
               '    float text_k = 1;\n    uint32_t text_first = 0;\n\nloc_0030B350: ;\n')
    new = edit(new, '    _fca = xmm0.f[0]; _fcb = MEMF(ebx); /* comiss */\n    if ((_fca > _fcb)) goto loc_0030B448;',
               '    text_first = edi;\n    text_k = sands_text_start(MEM32(esp + 0x10), ebx);\ntext_again: ;\n    xmm0 = XMM_ZERO();\n'
               '    _fca = xmm0.f[0]; _fcb = MEMF(ebx); /* comiss */\n    if ((_fca > _fcb)) goto loc_0030B448;')
    new, n = re.subn(r'(\* MEMF\(ebx(?: \+ 4)?\)); /\* mulss \*/', r'\1 * text_k; /* mulss */', new)
    if n != 6:
        raise ValueError(f'uitext: {n} sizes in sub_0030B350')
    new = edit(new, 'loc_0030B5D3: ;\n',
               'loc_0030B5D3: ;\n    if (sands_text_refit(MEM32(esp + 0x10), ebp, text_first, esi, &text_k)) { edi = text_first; goto text_again; }\n')
    return text.replace(old, new)


def pages(text):
    """scripts_0010.c: sub_002A2B20 opens a page of the menu, sub_002A2670 closes it."""
    text = edit(text, '    sub_002A2B20_enter();\n', '    sub_002A2B20_enter();\n'
                '    { extern float sands_page_open(uint32_t, float, uint32_t); xmm1.f[0] = sands_page_open(MEM32(esp), xmm1.f[0], esp + 12); }\n')
    return edit(text, '    sub_002A2670_enter();\n', '    sub_002A2670_enter();\n'
                '    { extern void sands_page_close(void); sands_page_close(); }\n')


def lines(text):
    """unsorted_0001.c: sub_00038090 makes the object of a line."""
    old = localize.extract(text, 'sub_00038090')
    return text.replace(old, edit(old, '    esp += 28; return; /* ret 24 */\n',
                                  '    { extern void sands_page_line(uint32_t); sands_page_line(eax); }\n    esp += 28; return; /* ret 24 */\n'))


def sliders(text):
    """scripts_0004.c: the three sliders of the Sound page, 0.4 to PAGE_SOUND and up by PAGE_UP."""
    text = edit(text, '    xmm0.f[0] = xmm0.f[0] * MEMF(0x42959C); /* mulss */\n    xmm0.f[0] = xmm0.f[0] + MEMF(0x429880); /* addss */\n    xmm0.f[0] = xmm0.f[0] - MEMF(0x429B78); /* subss */\n',
                '    xmm0.f[0] = xmm0.f[0] * MEMF(0x42959C); /* mulss */\n    xmm0.f[0] = xmm0.f[0] + (MEMF(0x429880) - 0.066667f); /* addss */\n    xmm0.f[0] = xmm0.f[0] - MEMF(0x429B78); /* subss */\n')
    return edit(text, '    PUSH32(esp, 0x3ECCCCCD);\n    esi = 0x59D8;\n', '    PUSH32(esp, 0x3E99999A);\n    esi = 0x59D8;\n')
