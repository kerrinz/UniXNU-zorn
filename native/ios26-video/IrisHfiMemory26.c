// SPDX-License-Identifier: GPL-2.0-only
#include "../video/IrisHfiQueue.h"

#if !defined(__aarch64__)
#error The iOS 26 Iris memory port requires arm64/arm64e
#endif

/* Match Linux arm64 mb() used by Iris. The owner must provide coherent DMA
 * memory; this does not make an arbitrary cached allocation coherent. */
void iris_hfi_memory_barrier(void)
{
    __asm__ volatile("dsb sy" ::: "memory");
}
