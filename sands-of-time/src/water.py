"""Ripples on water, sub_00051C00: its two loops over a row of the grid go to water.inc, four places at a time.

What the loops leave in the registers and on the stack is what the code after them reads; the rest of the routine is the lift."""
import localize

ROW = '''loc_00051E7C: ;
    /* nop */
'''
NEW_ROW = '''loc_00051E7C: ;
    {   /* water.inc: the row's slopes at once */
        extern void sands_water_slopes(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
        const uint32_t n = ZX8(MEM8(esi + 0x130)) - 1, to = n * 4;
        sands_water_slopes(edx, eax, MEM32(esp + 0xC), ebp, ecx, MEM32(esp + 0x10), n, esi + 0x128);
        edi = MEM32(esp + 0xC) + to; MEM32(esp + 0xC) = edi; MEM32(esp + 0x10) = MEM32(esp + 0x10) + to;
        edx += to; eax += to; ebp += to; ecx += to; ebx = n; MEM32(esp + 0x20) = n;
        goto loc_00051F6D;
    }
'''
MOVE = '''loc_0005246A: ;
    /* nop */
'''
NEW_MOVE = '''loc_0005246A: ;
    {   /* water.inc: the row's heights at once */
        extern void sands_water_moves(uint32_t, uint32_t, uint32_t, uint32_t, float, float, float, int);
        const uint32_t n = ZX8(MEM8(esi + 0x130)) - 2, to = n * 4;
        sands_water_moves(ebx, ecx, edx, n, xmm2.f[0], xmm4.f[0], xmm1.f[0], MEM32(esp + 0x20) != 0);
        ebx += to; ecx += to; edx += to; eax = n + 1; ebp = n + 1;
        goto loc_000524C0;
    }
'''


def loops(text):
    """The lifted file with sub_00051C00."""
    whole = body = localize.extract(text, 'sub_00051C00')
    for old, new in ((ROW, NEW_ROW), (MOVE, NEW_MOVE)):
        if body.count(old) != 1:
            raise ValueError(f'water: {body.count(old)} of {old.splitlines()[0]}')
        body = body.replace(old, new)
    return text.replace(whole, body, 1)
