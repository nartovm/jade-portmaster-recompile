"""The title's walks down its lists of actors read ahead (actors.h)."""
import localize

INCLUDE = '#include "../recomp_funcs.h"\n'
LOOPS = {
    'sub_000E8AD0': ('loc_000E8B00: ;\n', 'sands_actors_ahead(esi, edi);'),
    'sub_000E8950': ('loc_000E8985: ;\n', 'sands_actors_ahead(MEM32(ebp + 0xE4) + ebx * 8, MEM32(ebp + 0xE4) + (MEM32(ebp + 0xDC) + MEM32(ebp + 0xE0)) * 8 - 8);'),
    'sub_00022F40': ('loc_00022F60: ;\n', 'sands_actors_ahead(ebp, ebx);'),
}


def lift(text, name):
    """The file that holds one of the loops."""
    anchor, code = LOOPS[name]
    old = localize.extract(text, name)
    if old.count(anchor) != 1 or text.count(INCLUDE) != 1:
        raise ValueError(f'actors: unexpected {name}')
    text = text.replace(old, old.replace(anchor, anchor + '    ' + code + '\n'))
    return text if '#include "../actors.h"' in text else text.replace(INCLUDE, INCLUDE + '#include "../actors.h"\n')
