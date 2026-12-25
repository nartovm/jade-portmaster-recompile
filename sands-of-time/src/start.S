/* The first instructions of the program, in place of the start files of the C
 * library and of GCC (-nostartfiles): theirs are under the LGPL and the GPL, and
 * this one goes into the archive for Windows with the rest of the engine.
 *
 * The kernel and the dynamic linker leave: x0, what to call at exit; on the stack
 * the count of arguments, the arguments, an empty word, the environment. The C
 * library's __libc_start_main takes main, count, arguments, two routines that
 * nobody has used since version 2.34, what to call at exit, the end of the stack.
 * It also runs .init_array, so no other start-up code is needed. */
    .text
    .p2align 2
    .globl _start
    .type _start, %function
_start:
    .cfi_startproc
    .cfi_undefined x30              /* nothing called this: a walk up the stack ends here */
    mov x5, x0
    ldr x1, [sp]
    add x2, sp, #8
    mov x6, sp
    adrp x0, main
    add x0, x0, #:lo12:main
    mov x3, xzr
    mov x4, xzr
    mov x29, xzr
    mov x30, xzr
    bl __libc_start_main
    brk #0
    .cfi_endproc
    .size _start, . - _start

/* The C library has this one in a small library of its own, not in the shared one. */
    .section .text.atexit, "ax", %progbits
    .p2align 2
    .hidden atexit
    .globl atexit
    .type atexit, %function
atexit:
    .cfi_startproc
    mov x1, xzr
    adrp x2, __dso_handle
    add x2, x2, #:lo12:__dso_handle
    b __cxa_atexit
    .cfi_endproc
    .size atexit, . - atexit

/* What C++ calls this program when it asks for a destructor to run at exit. */
    .section .data.rel.ro, "aw"
    .p2align 3
    .hidden __dso_handle
    .globl __dso_handle
    .type __dso_handle, %object
__dso_handle:
    .xword __dso_handle
    .size __dso_handle, . - __dso_handle

    .section .note.GNU-stack, "", %progbits
