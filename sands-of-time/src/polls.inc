/* sub_003373CC is Sleep(ms), ret 4. The title's sound thread (sub_000A62A0)
 * mixes a block of 30 ms when the play cursor has left one free, then sleeps
 * 1 ms and looks again; nine tenths of its time went into looking. It has
 * several blocks ahead, so looking every 4 ms is as good. */
extern void sub_003373CC_gen(void);
void sub_003373CC(void)
{
    if (GMEM32(g_esp) == 0x000A6329u && GMEM32(g_esp + 4) == 1u) GMEM32(g_esp + 4) = 4;
    sub_003373CC_gen();
}
