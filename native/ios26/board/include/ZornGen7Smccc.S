/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Derived from MiCode d9e81e6 arch/arm64/kernel/smccc-call.S.
 * Original Copyright (c) 2015, Linaro Limited.
 * Darwin two-pointer front end; exact caller register values are unchanged.
 * No Linux SVE hint is asserted without a Darwin capability/lifetime contract.
 * Compile-only source artifact; not selected or called by any runtime.
 */
.text
.p2align 2
.globl _ZornGen7SmcccRawCall
.private_extern _ZornGen7SmcccRawCall
_ZornGen7SmcccRawCall:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x19, x1, [sp, #16]
    mov x19, x0
    ldp x0, x1, [x19, #0]
    ldp x2, x3, [x19, #16]
    ldp x4, x5, [x19, #32]
    ldp x6, x7, [x19, #48]
    smc #0
    ldr x19, [sp, #24]
    stp x0, x1, [x19, #0]
    stp x2, x3, [x19, #16]
    str x6, [x19, #32]
    ldr x19, [sp, #16]
    ldp x29, x30, [sp], #32
    ret
