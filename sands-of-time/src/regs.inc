/* The guest register file (regs.h), defined in place of rePOP's separate
 * thread-locals. Initial values are theirs: every new thread starts with the
 * main TIB, x87 control word 0x037F (all exceptions masked, round to nearest,
 * 64-bit precision until the CRT sets its own), condition codes "equal" and
 * EFLAGS 0x202. The old names stay as thread-local symbols at their members,
 * for the runtime's own extern declarations. */
#define SANDS_REGS_DEFINE
#include "regs.h"
#include <stddef.h>

__attribute__((aligned(64))) RECOMP_TLS SandsRegs g_regs = {
    .g_fs_base = XBOX_TIB_MAIN,
    .g_recomp_eflags = 0x00000202u,
    .g_fp_control_word = 0x037Fu,
    .g_fp_cc = 0x4000,
};

#define SANDS_REG(name, offset, size) \
    ".globl " #name "\n\t.type " #name ", %tls_object\n\t.size " #name ", " #size \
    "\n\t.set " #name ", g_regs + " #offset "\n\t"
__asm__(
    SANDS_REG(g_eax, 0, 4) SANDS_REG(g_ecx, 4, 4) SANDS_REG(g_edx, 8, 4) SANDS_REG(g_esp, 12, 4)
    SANDS_REG(g_ebx, 16, 4) SANDS_REG(g_esi, 20, 4) SANDS_REG(g_edi, 24, 4) SANDS_REG(g_ebp, 28, 4)
    SANDS_REG(g_seh_ebp, 32, 4) SANDS_REG(g_fs_base, 36, 4) SANDS_REG(g_recomp_eflags, 40, 4)
    SANDS_REG(g_fp_top, 44, 4) SANDS_REG(g_fp_cmp, 48, 4) SANDS_REG(g_df, 52, 4)
    SANDS_REG(g_fp_control_word, 56, 2) SANDS_REG(g_fp_cc, 58, 2) SANDS_REG(g_fp_stack, 64, 64)
    SANDS_REG(g_xmm0, 128, 16) SANDS_REG(g_xmm1, 144, 16) SANDS_REG(g_xmm2, 160, 16) SANDS_REG(g_xmm3, 176, 16)
    SANDS_REG(g_xmm4, 192, 16) SANDS_REG(g_xmm5, 208, 16) SANDS_REG(g_xmm6, 224, 16) SANDS_REG(g_xmm7, 240, 16)
    SANDS_REG(g_mm0, 256, 8) SANDS_REG(g_mm1, 264, 8) SANDS_REG(g_mm2, 272, 8) SANDS_REG(g_mm3, 280, 8)
    SANDS_REG(g_mm4, 288, 8) SANDS_REG(g_mm5, 296, 8) SANDS_REG(g_mm6, 304, 8) SANDS_REG(g_mm7, 312, 8));
#undef SANDS_REG

_Static_assert(offsetof(SandsRegs, g_eax) == 0 && offsetof(SandsRegs, g_ecx) == 4 &&
               offsetof(SandsRegs, g_edx) == 8 && offsetof(SandsRegs, g_esp) == 12 &&
               offsetof(SandsRegs, g_ebx) == 16 && offsetof(SandsRegs, g_esi) == 20 &&
               offsetof(SandsRegs, g_edi) == 24 && offsetof(SandsRegs, g_ebp) == 28 &&
               offsetof(SandsRegs, g_seh_ebp) == 32 && offsetof(SandsRegs, g_fs_base) == 36 &&
               offsetof(SandsRegs, g_recomp_eflags) == 40 && offsetof(SandsRegs, g_fp_top) == 44 &&
               offsetof(SandsRegs, g_fp_cmp) == 48 && offsetof(SandsRegs, g_df) == 52 &&
               offsetof(SandsRegs, g_fp_control_word) == 56 && offsetof(SandsRegs, g_fp_cc) == 58 &&
               offsetof(SandsRegs, g_fp_stack) == 64 && offsetof(SandsRegs, g_xmm) == 128 &&
               offsetof(SandsRegs, g_mm) == 256 && sizeof(SandsRegs) == 320,
               "regs.inc symbols must match SandsRegs");

/* The declarations this file replaces, for the code below in this file. */
extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
extern RECOMP_TLS uint32_t g_seh_ebp, g_fs_base, g_recomp_eflags;
extern RECOMP_TLS int g_fp_top, g_fp_cmp, g_df;
extern RECOMP_TLS uint16_t g_fp_control_word, g_fp_cc;
extern RECOMP_TLS double g_fp_stack[8];
extern RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3, g_mm4, g_mm5, g_mm6, g_mm7;
extern RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3, g_xmm4, g_xmm5, g_xmm6, g_xmm7;
