// SPDX-License-Identifier: GPL-2.0-only
// MiCode d9e81e6: OF_DMA_DEFAULT_COHERENT is a hidden bool, default n;
// ARM64 does not select it. This offline K80 profile adopts that source
// default; it is not an attestation of an installed Android kernel config.
// of_dma_is_coherent checks dma-coherent before dma-noncoherent at each
// DMA ancestor. A dma-mem redirect must be resolved, never guessed.
namespace ZornGen7SmmuDmaSource26 {
constexpr bool profile_default_coherent=false;
constexpr uint32_t noncoherent_attributes=UINT32_C(3)<<22;
constexpr uint32_t coherent_attributes=(UINT32_C(2)<<26)|(UINT32_C(2)<<24)|
    (UINT32_C(1)<<22)|(UINT32_C(1)<<20)|(UINT32_C(15)<<16);
}
