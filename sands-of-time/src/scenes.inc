/* A cut-scene of the engine ends early with A and X held together, whether it
 * has been watched before or not. The game has this for its makers, behind the
 * switch of its built-in cheats; a player may leave, with A alone, only a scene
 * of one kind that has been watched to its end. Here the switch (+0xD8 of the
 * universe's variables, read through 0x0076C040) is lent for the one call that
 * finds both buttons down, so no other cheat is ever on. The second of grace
 * after the beginning of a scene is the game's own.
 *
 * sub_00256830 runs one scene. Of its variables +0x2D8 says that it plays,
 * +0x324 that A alone may end it, +0x270 what kind it is. Films (Bink) end
 * with A in sub_0001E970. */
extern void sub_00256830_gen(void);
void sub_00256830(void)
{
    enum { PLAYS = 0x2D8, SEEN = 0x324, KIND = 0x270, A_AND_X = 5 };
    uint32_t vars = GMEM32(GMEM32(0x00758D64u) + 0x44), pad = GMEM32(0x0043B14Cu), lent = 0, was = 0;
    uint32_t played = GMEM32(vars + PLAYS);

    if (played && pad < 4 && (GMEM32(0x00758CACu + pad * 4) & A_AND_X) == A_AND_X) {
        lent = GMEM32(0x0076C040u);
        was = GMEM32(lent);
        GMEM32(lent) = 1;
    }
    sub_00256830_gen();
    if (lent) GMEM32(lent) = was;
    if (GMEM32(vars + PLAYS) != played)
        fprintf(stderr, "[SCENE] %08X %s: kind %u, %swatched before\n", vars,
                !played ? "begins" : lent ? "left with A and X" : "ends", GMEM32(vars + KIND),
                GMEM32(vars + SEEN) ? "" : "not ");
}
