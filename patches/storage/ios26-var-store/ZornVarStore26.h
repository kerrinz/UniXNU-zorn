// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornVarStore26 {
constexpr uint32_t BlockBytes = 4096;
constexpr uint32_t RootEnd = 14680320;
constexpr uint32_t PartitionBlocks = 16777216;
constexpr uint32_t First = 59u * 262144u;
constexpr uint32_t SlotBlocks = 2u * 262144u;
constexpr uint32_t Blocks = 2u * SlotBlocks;
static_assert(RootEnd < First);
static_assert(First + Blocks < PartitionBlocks);

constexpr bool contains(uint64_t relative, uint32_t count, uint32_t maxBlocks)
{
    return count && count <= maxBlocks && relative < Blocks && count <= Blocks - relative;
}

constexpr uint32_t be32(const uint8_t *bytes)
{
    return uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 | uint32_t(bytes[2]) << 8 | bytes[3];
}

// Matches only the board-owned synchronous FUA WRITE(10) operation.
inline bool permitsWrite(const uint8_t *command, unsigned size, unsigned direction,
                         uint32_t bytes, uint32_t first, uint32_t maxBlocks, bool issued)
{
    if (!issued || !command || size < 32 || direction != 1 ||
        command[0] != 1 || command[1] != 0x20 || command[2] || command[3] ||
        be32(command + 12) != bytes)
        return false;
    for (unsigned i = 4; i < 12; ++i) if (command[i]) return false;
    const auto *cdb = command + 16;
    if (cdb[0] != 0x2a || cdb[1] != 8 || cdb[6] || cdb[9]) return false;
    for (unsigned i = 10; i < 16; ++i) if (cdb[i]) return false;
    const uint32_t lba = be32(cdb + 2);
    const uint32_t blocks = uint32_t(cdb[7]) << 8 | cdb[8];
    return lba >= first && contains(lba - first, blocks, maxBlocks) && bytes == blocks * BlockBytes;
}
}
