/* SPDX-License-Identifier: GPL-2.0-only */
/* Current candidate: runtime iOS26/minos26.0, actual compiler SDK27.0.
 * Apple integrated assembler otherwise emits SDK0 for this header-free leaf.
 * Keep the original SMCCC instructions byte-for-byte in the included source.
 */
.build_version ios, 26, 0 sdk_version 27, 0
#include "ZornGen7Smccc.S"
