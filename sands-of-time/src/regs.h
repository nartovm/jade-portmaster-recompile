/* The guest register file as one thread-local structure.
 *
 * rePOP keeps every guest register in its own thread-local variable. AArch64
 * code reaches a thread-local through the thread pointer plus that variable's
 * offset, and the compiler keeps each offset in a register of its own: a hot
 * lifted routine spent up to eight callee-saved registers on them, and they
 * sat above 64 KB into the block, so none fitted an immediate. In one
 * structure all of them share one base register and are reached with
 * immediate offsets, neighbours even in one ldp/stp.
 *
 * The lifted code uses the structure through the macros below (prepare.py
 * puts this header in place of the separate declarations in recomp_types.h).
 * The runtime keeps its own extern declarations of the old names: regs.inc
 * defines those names as symbols inside g_regs, so both reach the same bytes. */
#ifndef SANDS_REGS_H
#define SANDS_REGS_H
#include <stdint.h>

#ifndef RECOMP_XMM_DEFINED
#define RECOMP_XMM_DEFINED
typedef union RecompXmm {
    float    f[4];
    double   d[2];
    uint32_t u[4];
    int32_t  i[4];
    uint64_t q[2];
} RecompXmm;
#endif
#ifndef RECOMP_MMX_DEFINED
#define RECOMP_MMX_DEFINED
typedef union RecompMmx {
    int8_t   b[8];
    uint8_t  ub[8];
    int16_t  w[4];
    uint16_t uw[4];
    int32_t  d[2];
    uint32_t ud[2];
    uint64_t q;
} RecompMmx;
#endif

/* Offsets are part of the contract with regs.inc's symbols. Members carry
 * the variables' own names: the generated code's "#define esp g_esp" must
 * not reach a member. */
typedef struct SandsRegs {
    uint32_t g_eax, g_ecx, g_edx, g_esp;            /*   0 */
    uint32_t g_ebx, g_esi, g_edi, g_ebp;            /*  16 */
    uint32_t g_seh_ebp, g_fs_base, g_recomp_eflags; /*  32 */
    int g_fp_top, g_fp_cmp, g_df;                   /*  44 */
    uint16_t g_fp_control_word, g_fp_cc;            /*  56 */
    uint32_t reserved;                              /*  60 */
    double g_fp_stack[8];                           /*  64 */
    RecompXmm g_xmm[8];                             /* 128 */
    RecompMmx g_mm[8];                              /* 256 */
} SandsRegs;

#ifndef SANDS_REGS_DEFINE
extern __thread SandsRegs g_regs;
#define g_eax (g_regs.g_eax)
#define g_ecx (g_regs.g_ecx)
#define g_edx (g_regs.g_edx)
#define g_esp (g_regs.g_esp)
#define g_ebx (g_regs.g_ebx)
#define g_esi (g_regs.g_esi)
#define g_edi (g_regs.g_edi)
#define g_ebp (g_regs.g_ebp)
#define g_seh_ebp (g_regs.g_seh_ebp)
#define g_fs_base (g_regs.g_fs_base)
#define g_recomp_eflags (g_regs.g_recomp_eflags)
#define g_fp_top (g_regs.g_fp_top)
#define g_fp_cmp (g_regs.g_fp_cmp)
#define g_df (g_regs.g_df)
#define g_fp_control_word (g_regs.g_fp_control_word)
#define g_fp_cc (g_regs.g_fp_cc)
#define g_fp_stack (g_regs.g_fp_stack)
#define g_xmm0 (g_regs.g_xmm[0])
#define g_xmm1 (g_regs.g_xmm[1])
#define g_xmm2 (g_regs.g_xmm[2])
#define g_xmm3 (g_regs.g_xmm[3])
#define g_xmm4 (g_regs.g_xmm[4])
#define g_xmm5 (g_regs.g_xmm[5])
#define g_xmm6 (g_regs.g_xmm[6])
#define g_xmm7 (g_regs.g_xmm[7])
#define g_mm0 (g_regs.g_mm[0])
#define g_mm1 (g_regs.g_mm[1])
#define g_mm2 (g_regs.g_mm[2])
#define g_mm3 (g_regs.g_mm[3])
#define g_mm4 (g_regs.g_mm[4])
#define g_mm5 (g_regs.g_mm[5])
#define g_mm6 (g_regs.g_mm[6])
#define g_mm7 (g_regs.g_mm[7])
#endif
#endif
