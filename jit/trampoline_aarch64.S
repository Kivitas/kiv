/* SPDX-License-Identifier: GPL-3.0-or-later                              */
/* Copyright (C) 2026 kivitas                                             */
/* Licensed under the GNU GPL v3 or later; see the LICENSE file.           */
/*                                                                        */
/* kiv_jit_call(entry, locals, out) -> int64_t                            */
/*                                                                        */
/* AArch64 counterpart of trampoline_x86_64.S. It saves x19-x30, which    */
/* the AAPCS64 makes callee-saved, and keeps sp 16-byte aligned. The      */
/* region receives locals in x0 and out in x1, and returns the bytecode   */
/* offset where the interpreter resumes, in x0.                           */

        .text
        .globl  kiv_jit_call
        .type   kiv_jit_call, %function

kiv_jit_call:
        stp     x29, x30, [sp, #-96]!
        mov     x29, sp
        stp     x19, x20, [sp, #16]
        stp     x21, x22, [sp, #32]
        stp     x23, x24, [sp, #48]
        stp     x25, x26, [sp, #64]
        stp     x27, x28, [sp, #80]
        mov     x9, x0              /* x9 = entry point   */
        mov     x0, x1              /* argument 1: locals */
        mov     x1, x2              /* argument 2: out    */
        blr     x9
        ldp     x27, x28, [sp, #80]
        ldp     x25, x26, [sp, #64]
        ldp     x23, x24, [sp, #48]
        ldp     x21, x22, [sp, #32]
        ldp     x19, x20, [sp, #16]
        ldp     x29, x30, [sp], #96
        ret
        .size   kiv_jit_call, .-kiv_jit_call

        /* Mark the stack non-executable. */
        .section .note.GNU-stack,"",@progbits
