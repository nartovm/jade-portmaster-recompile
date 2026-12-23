"""Restore conditional jumps whose compare the lift left in the block before.

The title's compiler pads some branch targets to 16 bytes between a compare
and its jump: `cmp eax, 8 / jmp $+5 / lea ecx, [ecx] / jl loop`. The lift ends
the block at that jmp and emits the condition as `if (_flags ...)`, a variable
nothing sets, so the jump is never taken. At 0x002919E0 this made the fixed
camera look at the first of its eight pending zones only: past the magic
fountain's teleport it stayed in the tunnel until the view was changed.

The operands of the compare are function locals (_fa, _fb, ...) and are still
there, so the condition is written from them. Only a label with one way in is
touched, with nothing between the compare and the jump that writes a flag."""
import re

CMP = {'je': 'CMP_EQ(_fa, _fb)', 'jne': 'CMP_NE(_fa, _fb)', 'jl': 'CMP_L(_fas, _fbs)', 'jle': 'CMP_LE(_fas, _fbs)',
       'jg': 'CMP_G(_fas, _fbs)', 'jge': 'CMP_GE(_fas, _fbs)', 'jb': 'CMP_B(_fa, _fb)', 'jae': 'CMP_AE(_fa, _fb)'}
# comiss: CF is also set for unordered operands.
COMISS = {'jae': '(_fca >= _fcb)', 'jb': '(_fca < _fcb || (_fca != _fca || _fcb != _fcb))'}

# What the retail lift needs, by the address of the jump's label.
RETAIL = {'0001B578': 'jg', '0001B61F': 'jg', '0003B18B': 'jg', '0003B2AF': 'jg', '0003B3CA': 'jg', '000E8787': 'jg',
          '00169320': 'jl', '00180020': 'jl', '001B2950': 'je', '001BB760': 'jl', '002218E0': 'jne', '0022F8F0': 'jb',
          '00258870': 'jne', '002919E0': 'jl', '0029BE90': 'jae', '0029F300': 'jle', '002D0600': 'jne', '00358A2B': 'jg'}

# A statement that neither branches nor touches a flag. _cf may be set on the
# way (the lift computes it from the same compare) as no jump here reads it.
PLAIN = r'(?:    (?!if|goto|\{|\}|\w+ = \w+ \? )(?:(?!_fa|_fb|_fc|_flags|return|RECOMP_)[^\n])*\n|    _cf = [^\n]*\n)*'
PADDED = re.compile(
    r'(?P<head>(?:    _fas = [^\n]*; _fbs = [^\n]*; /\* (?P<kind>cmp) [^\n]*\(32-bit\) \*/\n'
    r'|    _fca = [^\n]*; _fcb = [^\n]*; /\* (?P<sse>comiss) \*/\n)' + PLAIN +
    r')    goto loc_(?P<label>[0-9A-F]{8});\n\n    /\* nop \*/\n\nloc_(?P=label): ;\n'
    r'(?P<tail>' + PLAIN + r')    if \(_flags /\* (?P<jcc>j\w+): (?P<note>[^\n]*?) \*/\)')
# A 64-bit difference tested in halves: sbb / js / jg. Past the js the sign is
# clear, and jg is left with "the high half is not zero".
HALVES = re.compile(
    r'(?P<head>    _fa = [^\n]*; _fas = [^\n]*; /\* sbb result \*/\n' + PLAIN +
    r'    if \(\(_fas < 0\)\) goto [^\n]*/\* js: [^\n]*\n\nloc_(?P<label>[0-9A-F]{8}): ;\n)'
    r'    if \(_flags /\* (?P<jcc>jg): (?P<note>[^\n]*?) \*/\)')
FUNCTION = re.compile(r'^void sub_[0-9A-F]{8}\(void\)\n\{.*?^\}', re.M | re.S)


def repair(text):
    """The text with those jumps restored, and [(label, jump), ...]."""
    if 'if (_flags /*' not in text:
        return text, []
    done = []

    def function(f):
        body = f.group()
        if 'if (_flags /*' not in body:
            return body

        def ways_in(label):
            return len(re.findall(r'goto loc_%s;' % label, body))

        def padded(m):
            condition = (CMP if m['kind'] else COMISS).get(m['jcc'])
            if not condition or ways_in(m['label']) != 1:
                return m.group()
            done.append((m['label'], m['jcc']))
            return (f"{m['head']}    goto loc_{m['label']};\n\n    /* nop */\n\nloc_{m['label']}: ;\n{m['tail']}"
                    f"    if ({condition} /* {m['jcc']}: {m['note']}, across padding */)")

        def halves(m):
            if ways_in(m['label']):
                return m.group()
            done.append((m['label'], m['jcc']))
            return f"{m['head']}    if ((_fas > 0) /* {m['jcc']}: {m['note']}, after js */)"

        return HALVES.sub(halves, PADDED.sub(padded, body))

    return FUNCTION.sub(function, text), done


def check_retail(done):
    if dict(done) != RETAIL:
        raise ValueError(f'Jumps across padding changed: {sorted(set(done) ^ set(RETAIL.items()))}')
