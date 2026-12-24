"""The runtime's hand-written title routines (target_hooks.c) with what the
lifted code already tells the compiler (regs.h, guest.h).

rePOP's file reads the place of guest memory from its variable for every
access, because the store before it might have changed that variable, and it
reaches each guest register through an offset of its own, writing it back at
every push. The routines take 15 % of the title thread. Here the registers are
members of the one structure, a guest store is known to touch neither them nor
the base, and the base is a constant: xbox_MemoryLayoutInit sets it once,
before the title runs. The accesses to guest memory stay as they are, volatile
and in order."""

HEAD = '''extern RESOT_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_esi;
extern ptrdiff_t g_xbox_mem_offset;
#define GMEM32(va) (*(volatile uint32_t *)((uintptr_t)g_xbox_mem_offset + (uint32_t)(va)))
#define GMEMF(va)  (*(volatile float *)((uintptr_t)g_xbox_mem_offset + (uint32_t)(va)))
'''
NEW = '''/* Sands (hookregs.py): the registers are members of g_regs, the base a constant. */
#include "sands_regs.h"
extern const ptrdiff_t sands_mem_offset __asm__("g_xbox_mem_offset");
#define g_xbox_mem_offset sands_mem_offset
static inline __attribute__((always_inline)) void *sands_hook_ptr(uint32_t va)
{
    void *p = (void *)((uintptr_t)sands_mem_offset + va);
    __builtin_assume_separate_storage(p, &g_regs);
    return p;
}
#define GMEM32(va) (*(volatile uint32_t *)sands_hook_ptr((uint32_t)(va)))
#define GMEMF(va)  (*(volatile float *)sands_hook_ptr((uint32_t)(va)))
'''
XMM = 'typedef union { float f[4]; double d[2]; uint32_t u[4]; int32_t i[4]; uint64_t q[2]; } GuestXmm;\n'
GONE = ('extern RESOT_TLS double g_fp_stack[8];\n', 'extern RESOT_TLS int g_fp_top;\n',
        '    extern RESOT_TLS uint32_t g_ebp;\n', 'extern RESOT_TLS uint32_t g_ebx, g_edi, g_ebp, g_seh_ebp;\n',
        "extern RESOT_TLS GuestXmm g_xmm1;          /* the runtime's RecompXmm */\n",
        'extern RESOT_TLS uint16_t g_fp_control_word;\n', 'extern RESOT_TLS int g_fp_cmp;\n',
        'extern RESOT_TLS GuestXmm g_xmm0, g_xmm2, g_xmm3, g_xmm4;\n')


def hooks(text):
    """target_hooks.c, after every other edit."""
    for old, new in ((HEAD, NEW), (XMM, 'typedef RecompXmm GuestXmm;\n'), *((g, '') for g in GONE)):
        if text.count(old) != 1:
            raise ValueError(f'hookregs: unexpected {old.splitlines()[0]}')
        text = text.replace(old, new)
    if 'extern RESOT_TLS' in text:
        raise ValueError('hookregs: a register is still declared by itself')
    return text
