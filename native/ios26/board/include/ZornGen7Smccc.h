/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_SMCCC_RAW_H
#define ZORN_GEN7_SMCCC_RAW_H
#include <stdint.h>

/* Unselected, unexecuted Darwin ABI bridge to ONE raw SMCCC instruction.
 * Reference: MiCode d9e81e6, arch/arm64/kernel/smccc-call.S and
 * include/linux/arm-smccc.h; QCOM x6 is retained for its interrupted-call ABI.
 * This is NOT __scm_smc_call or a security/ownership/permission provider.
 * It chooses no function ID, calling convention, command, service or address.
 *
 * A future real caller must establish applicable SMCCC/SVE semantics, actual
 * access/security authority, a valid kernel thread/exclusive lifetime and
 * stable typed disjoint CPU buffers before entering. No UEFI pointer transfer.
 * Inputs are exactly the intended live register arguments; any address passed
 * in a register must already satisfy the real secure-buffer ownership and
 * visibility contract. This bridge establishes none of those conditions.
 *
 * If the instruction returns, output contains actual x0..x3 and x6. No integer
 * zero status, callback result, success/availability flag or errno is invented.
 * Interrupted/BUSY/WAITQ results require the full real transport contract;
 * this primitive performs no continuation, wake acknowledgement or retry.
 * No bound on a nonreturning call and no failure cleanup is claimed.
 */
struct ZornGen7SmcccArgs { uint64_t x[8]; };
struct ZornGen7SmcccResult { uint64_t x0, x1, x2, x3, x6; };
#ifdef __cplusplus
extern "C" {
#endif
void ZornGen7SmcccRawCall(const struct ZornGen7SmcccArgs *,
    struct ZornGen7SmcccResult *);
#ifdef __cplusplus
}
#endif
#endif
