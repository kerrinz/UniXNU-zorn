/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>
namespace ZornGen7OwnedRam26 {
enum class Assessment : uint32_t { Unavailable, OverlapsOwned, OutsideOwned };
// Scalar extent relation only. Caller obtains the actual immutable initialized
// kernel-owned RAM globals. This function creates no region, allocation,
// mapping/alias, firmware-content stability, security or CPU-access permission.
constexpr Assessment assess(uint64_t at,uint64_t bytes,uint64_t ownedAt,uint64_t ownedBytes)
{
    if(!bytes || !ownedBytes || bytes-1>UINT64_MAX-at || ownedBytes-1>UINT64_MAX-ownedAt)
        return Assessment::Unavailable;
    const bool outside=at<ownedAt?ownedAt-at>=bytes:at-ownedAt>=ownedBytes;
    return outside?Assessment::OutsideOwned:Assessment::OverlapsOwned;
}
}
