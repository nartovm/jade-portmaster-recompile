/* Where a vertex lands, and nothing else of its program: at the end of
 * nv2a_vsh_interp.c, whose parts it uses.
 *
 * cull.inc runs transparent meshes through their program to learn where they
 * are, 600 vertices a view. Of the 30 to 60 instructions of a lit and textured
 * vertex some seven work out the position. Which ones is found from the end
 * backwards: an instruction counts when it writes what a later one that counts
 * reads. The rest changes nothing that is asked for. */
static uint8_t s_place_slot[NV2A_VSH_SLOTS];
static uint32_t s_place_count, s_place_known, s_place_gen, s_place_inputs;
static void place_find(void)
{
    uint32_t live[13] = {0}, last = s_start_slot, relative = 0, n = 0;
    uint8_t kept[NV2A_VSH_SLOTS];
    prepare_program();
    s_place_count = 0; s_place_known = 1; s_place_gen = s_prog_gen; s_place_inputs = ~0u;
    while (last < NV2A_VSH_SLOTS && !s_decoded[last].final) last++;
    if (last == NV2A_VSH_SLOTS) return;
    live[12] = 15;                                              /* a mask of components, x first */
    uint32_t inputs = 0;
    for (uint32_t s = last + 1; s-- > s_start_slot;) {
        const VshDecoded *i = &s_decoded[s];
        const uint32_t to = i->mac ? 1u : i->tdst;              /* of the second unit */
        const uint32_t first = i->mac && i->mac != 13 && i->tdst <= 12 ? i->mac_mask : 0, second = i->ilu && to <= 12 ? i->ilu_mask : 0;
        const uint32_t out = i->omask && i->out_reg && !i->oaddr ? i->omask : 0;
        if (i->omask && !i->out_reg && s_cxt_write) return;     /* it writes constants: not for this */
        if (!((first && live[i->tdst] & first) || (second && live[to] & second) || live[12] & out || (i->mac == 13 && relative))) continue;
        kept[n++] = (uint8_t)s;
        if (first) live[i->tdst] &= ~first;
        if (second) live[to] &= ~second;
        live[12] &= ~out;
        if (i->mac == 13) relative = 0;
        const int reads[3] = {i->mac != 0, i->mac >= 2 && i->mac <= 12 && i->mac != 3, i->ilu || i->mac == 3 || i->mac == 4};
        for (int k = 0; k < 3; k++) {
            if (!reads[k]) continue;
            if (i->src[k].mux == 1) live[i->src[k].reg <= 12 ? i->src[k].reg : 0] = 15;
            else if (i->src[k].mux == 2) inputs |= 1u << i->input;
            else relative |= i->relative;
        }
    }
    while (n) s_place_slot[s_place_count++] = kept[--n];
    s_place_inputs = inputs;
}
int nv2a_vsh_place(const float in[NV2A_VSH_INPUTS][4], float pos[4])
{
    vec4 temp[12], opos;
    int a0 = 0;
    if (!s_place_known || s_place_gen != s_prog_gen) place_find();
    if (!s_place_count) {
        Nv2aVshOutput all;
        if (!nv2a_vsh_run(in, &all)) return 0;
        memcpy(pos, all.pos, 16);
        return 1;
    }
    memset(temp, 0, sizeof temp);
    memset(&opos, 0, sizeof opos);
    for (uint32_t n = 0; n < s_place_count; n++) {              /* as nv2a_vsh_run, line for line */
        const VshDecoded *i = &s_decoded[s_place_slot[n]];
        vec4 a = {{0}}, b = {{0}}, c = {{0}}, mres = {{0}}, ires = {{0}};
        if (i->mac) a = read_src(i, 0, in, temp, &opos, a0);
        if (i->mac >= 2 && i->mac <= 12 && i->mac != 3) b = read_src(i, 1, in, temp, &opos, a0);
        if (i->ilu || i->mac == 3 || i->mac == 4) c = read_src(i, 2, in, temp, &opos, a0);
        if (i->mac) mres = run_mac(i->mac, a, b, c, &a0);
        if (i->ilu) ires = run_ilu(i->ilu, c);
        if (i->mac && i->mac != 13 && i->mac_mask && i->tdst <= 12) write_masked(i->tdst == 12 ? opos.v : temp[i->tdst].v, &mres, i->mac_mask);
        if (i->ilu && i->ilu_mask) {
            const uint32_t to = i->mac ? 1u : i->tdst;
            if (to <= 12) write_masked(to == 12 ? opos.v : temp[to].v, &ires, i->ilu_mask);
        }
        if (i->omask && i->out_reg && !i->oaddr) write_masked(opos.v, i->out_ilu ? &ires : &mres, i->omask);
    }
    memcpy(pos, opos.v, 16);
    return 1;
}
uint32_t nv2a_vsh_place_length(void) { return s_place_count; }
/* The inputs of a vertex that its position depends on, a bit for each. */
uint32_t nv2a_vsh_place_inputs(void)
{
    if (!s_place_known || s_place_gen != s_prog_gen) place_find();
    return s_place_inputs;
}
