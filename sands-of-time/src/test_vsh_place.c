/* vsh_place.inc: the same position as the whole program, for programs of every kind. */
#include <assert.h>
#include "nv2a_vsh_interp.c"

static uint32_t r32(void) { return (uint32_t)rand() << 17 ^ (uint32_t)rand() << 5 ^ (uint32_t)rand() >> 3; }
static uint32_t put(uint32_t v, int at, int bits) { return (v & ((1u << bits) - 1)) << at; }
int main(void)
{
    uint64_t kept = 0, all = 0, runs = 0;
    for (int c = 0; c < NV2A_VSH_CONSTANTS; c++) for (int i = 0; i < 4; i++) s_const[c][i] = (float)(rand() % 2000 - 1000) / 250.0f;
    for (int n = 0; n < 60000; n++) {
        const uint32_t length = 1 + r32() % 40;
        s_start_slot = r32() % 8;
        for (uint32_t s = 0; s < length; s++) {
            uint32_t *w = s_program[s_start_slot + s];
            const uint32_t mac = r32() % 3 ? r32() % 14 : 0, ilu = r32() % 3 ? 0 : r32() % 8, last = s + 1 == length;
            const uint32_t reg = r32() % 5 ? r32() % 13 : 12;
            w[0] = 0;
            w[1] = put(r32(), 0, 8) | put(r32() % 4 == 0, 8, 1) | put(r32(), 9, 4) | put(r32() % 192, 13, 8) | put(mac, 21, 4) | put(ilu, 25, 3);
            w[2] = r32(); w[3] = r32();
            w[3] &= ~(put(15, 20, 4) | put(255, 3, 8) | 1u | 2u | put(1, 11, 1));
            w[3] |= put(reg, 20, 4) | put(r32() % 3 ? r32() % 13 : 0, 3, 8) | last | (r32() % 6 == 0) << 1 | put(r32() % 9 != 0, 11, 1);
        }
        s_cxt_write = n % 50 == 0;
        s_prog_gen++;
        for (int v = 0; v < 3; v++) {
            float in[NV2A_VSH_INPUTS][4], pos[4];
            static float keep[NV2A_VSH_CONSTANTS][4];
            Nv2aVshOutput whole;
            for (int i = 0; i < NV2A_VSH_INPUTS; i++) for (int k = 0; k < 4; k++) in[i][k] = (float)(rand() % 4000 - 2000) / 100.0f;
            memcpy(keep, s_const, sizeof keep);
            assert(nv2a_vsh_run((const float (*)[4])in, &whole));
            memcpy(s_const, keep, sizeof keep);
            for (int i = 0; i < NV2A_VSH_INPUTS; i++) if (!(nv2a_vsh_place_inputs() >> i & 1)) for (int k = 0; k < 4; k++) in[i][k] = (float)rand();      /* not asked for */
            assert(nv2a_vsh_place((const float (*)[4])in, pos));
            memcpy(s_const, keep, sizeof keep);
            for (int k = 0; k < 4; k++) assert(!memcmp(&pos[k], &whole.pos[k], 4) || (isnan(pos[k]) && isnan(whole.pos[k])));
            runs++;
        }
        if (nv2a_vsh_place_length()) { kept += nv2a_vsh_place_length(); all += length; }
    }
    printf("vsh place: %llu runs the same, %.0f%% of the instructions run\n", (unsigned long long)runs, 100.0 * (double)kept / (double)all);
    return 0;
}
