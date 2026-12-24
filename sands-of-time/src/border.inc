#include <dlfcn.h>
/* The renderer's side of border.h. SANDS_HW_BORDER=0 keeps the shader. */
static int sands_border_on(void)
{
    static int on = -1;
    if (on < 0) {
        /* Without the port's SDL the property is ignored and the border lost. */
        bool (SDLCALL *has)(void) = (bool (SDLCALL *)(void))dlsym(RTLD_DEFAULT, "RESOT_SamplerBorders");
        on = s_ng.active == 100 && sands_env_on("SANDS_HW_BORDER") && has && has();
        fprintf(stderr, "[SANDS] light map borders: %s\n", on ? "sampler" : "fragment program");
    }
    return on;
}

/* One-stage draws only, after hw_border_constants and misc[2]. The sampler
 * fades to the border over one texel of the host image, the shader over one of
 * the guest's: the same, except in a map that the texture limit has halved
 * (512x512 light maps at Tex=256), where the fade is as coarse as the rest of
 * the map. Render targets keep the shader, but for the picture of a shadow's
 * caster: it is empty along its edges, and alpha counts as 1 inside it. */
static uint32_t sands_border_simple(HwPsConst *pc, const Texture *t, int bound)
{
    uint32_t kind;
    if (!bound || !pc->ctl[1] || (pc->border_info[0][2] == 0 && pc->border_info[0][3] == 0)) return 0;
    if (s_ng_last_tex_ui || t->cube || !tex_size_from_format(t->color) || !sands_border_on()) return 0;
    kind = sands_border_kind(t->border_color, pc->misc[2] & 1 && !(pc->misc[1] & 1));
    if (kind) pc->border_info[0][2] = pc->border_info[0][3] = 0;
    return kind;
}
