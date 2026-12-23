"""fast_entry.py <nm> <out.S> <object>...: what the fast entries of the lifted
code (FastEntries in guest_addr.cpp) need besides the compiler's work: the way
in from other code, and sub_X.r for each sub_X that is not lifted code."""
from pathlib import Path
import subprocess
import sys

# x16: the routine. This may be called from anywhere, so x27 and x28 are not
# assumed to hold anything and go back as they were.
ENTER = '''    .text
    .p2align 6
    .globl sands_enter
    .type sands_enter, %function
sands_enter:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x27, x28, [sp, #16]
    mrs x28, TPIDR_EL0
    add x28, x28, #:tprel_hi12:g_regs, lsl #12
    add x28, x28, #:tprel_lo12_nc:g_regs
    adrp x27, g_xbox_mem_offset
    ldr x27, [x27, #:lo12:g_xbox_mem_offset]
    blr x16
    ldp x27, x28, [sp, #16]
    ldp x29, x30, [sp], #32
    ret
    .size sands_enter, . - sands_enter
'''


def missing(nm, objects):
    defined, wanted = set(), set()
    for at in range(0, len(objects), 100):
        text = subprocess.check_output([nm, '--format=posix', '--extern-only', *map(str, objects[at:at + 100])], text=True)
        for line in text.splitlines():
            name, *kind = line.split() or ['']      # llvm-nm has an empty line before each file
            if kind and name.startswith('sub_') and name.endswith('.r'): (wanted if kind[0] == 'U' else defined).add(name)
    return sorted(wanted - defined), len(defined)


def text(names):
    out = ENTER
    for name in names:
        out += f'    .globl {name}\n    .type {name}, %function\n{name}: b {name[:-2]}\n    .size {name}, 4\n'
    return out + '    .section .note.GNU-stack,"",%progbits\n'


if __name__ == '__main__':
    names, count = missing(sys.argv[1], sys.argv[3:])
    out = Path(sys.argv[2])
    new = text(names)
    if not out.exists() or out.read_text() != new: out.write_text(new)
    print(f'fast entries: {count} lifted routines, {len(names)} others')
