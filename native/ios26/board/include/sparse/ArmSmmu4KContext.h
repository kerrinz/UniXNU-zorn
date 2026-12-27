/* SPDX-License-Identifier: MIT */
#ifndef ZORN_SMMU_SPARSE_4K_CONTEXT_H
#define ZORN_SMMU_SPARSE_4K_CONTEXT_H
#include "ArmSmmu4K.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    /* A config/result pair from Build, BuildUpper or LivePrepare; NULL pair disables it.
     * A live arena may have zero mapped leaves while retaining its table topology.
     * Both enabled regions need distinct physical pools and equal OAS/MAIR.
     * The trusted caller retains actual pool ownership and immutable results. */
    const ZornSmmuSparse4KConfig *lower, *upper;
    const ZornSmmuSparse4KResult *lower_tables, *upper_tables;
    uint32_t id0, id2;       /* Raw SMMUv2 identification register values. */
    unsigned asid;          /* 0..65535, ownership managed by the caller. */
    unsigned coherent_walk; /* Explicit: 1=inner WBWA, 0=outer NC. */
    unsigned stall_on_fault, continue_after_fault; /* Each 0 or 1. */
    /* 1: the bank's TTBR0 is switched among several lower-region tables, each with its own ASID (one table per GPU process, set by
     * ZornSmmuSparse4KWriteContextTtbr0 or by the device itself): a readback then holds whichever table is installed, so TTBR0 and, with no
     * upper region, TTBR1 (the ASID alone) are not compared; every other register still is. 0 keeps the exact comparison. */
    unsigned ttbr0_switched;
    /* Source client's bypass cache/shareability attributes, independently of
     * controller table-walk coherence. Explicit source NSH (0x00c00000) or
     * coherent WB/OSH/RA/WA (0x0a5f0000); zero/unknown is rejected. These
     * configure SCTLR.M=0 behavior and grant no bypass/security authority. */
    uint32_t bypass_attributes;
} ZornSmmuSparse4KContextConfig;
typedef struct {
    uint32_t cbar, cba2r, tcr, tcr2, mair0, mair1, sctlr, reserved_zero;
    uint64_t ttbr0, ttbr1;
} ZornSmmuSparse4KContextImage;

/* Encode AArch64 stage1, stage2-bypass native4K SMMUv2 context registers.
 * Capability/width/result/refusal checks precede publishing an image. Failure
 * zeros it. Both TG0/TG1 select 4K even for a disabled region. No MMIO, power,
 * stream/context assignment, cache barriers, TLB operations or activation.
 * ID inputs are not proof that the caller read actual hardware. Inputs,
 * their pointed-to configs/results, and output must be disjoint and immutable
 * throughout the call; this is a trusted kernel integration boundary. */
ZornSmmuSparse4KStatus ZornSmmuSparse4KEncodeContext(const ZornSmmuSparse4KContextConfig *,
    ZornSmmuSparse4KContextImage *);
/* Compare all supplied readback fields with the freshly encoded expected
 * image. Caller must read real hardware and independently walk its actual
 * TTBR tables, verify ownership/coherency and handle faults/TLB lifetime.
 * Matching caller-supplied values alone never qualify an active GPU mapping. */
ZornSmmuSparse4KStatus ZornSmmuSparse4KValidateContextReadback(const ZornSmmuSparse4KContextConfig *,
    const ZornSmmuSparse4KContextImage *);
#ifdef __cplusplus
}
#endif
#endif
