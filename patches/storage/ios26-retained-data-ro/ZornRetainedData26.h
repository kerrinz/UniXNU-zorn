// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>
#include <string.h>

namespace ZornRetainedData26 {
constexpr unsigned BlockBytes = 4096;
constexpr uint64_t RelativeFirst = 4194304;
constexpr uint64_t LogicalBlocks = 2097152;
constexpr uint64_t MetadataBlocks = 65;
constexpr uint64_t WindowBlocks = LogicalBlocks + MetadataBlocks;
constexpr uint8_t SeedIdentity[32] = {
    0xf0,0x5d,0x56,0x04,0x23,0x7e,0xf7,0x4d,0xa2,0x91,0x81,0xb5,0xc1,0xde,0x55,0x24,
    0xb7,0xad,0x0a,0xf9,0xe1,0x8b,0xad,0x9c,0x43,0x9d,0xf3,0x18,0xdd,0x5d,0x27,0x03
};

template <typename Crc>
bool validHeader(const uint8_t *header, Crc crc)
{
    constexpr uint8_t Format[] = {1,0,0,0,64,0,0,0,0,0,32,0,0,0,0,0};
    if (memcmp(header, "SHNGDATA", 8) || memcmp(header + 8, Format, sizeof(Format)) ||
        memcmp(header + 24, SeedIdentity, sizeof(SeedIdentity)))
        return false;
    uint32_t generation = 0, expected = 0;
    for (unsigned i = 0; i < 4; ++i) {
        generation |= uint32_t(header[56 + i]) << (8 * i);
        expected |= uint32_t(header[60 + i]) << (8 * i);
    }
    return generation && crc(header, 60) == expected;
}

constexpr bool contains(uint64_t offset, uint32_t blocks, uint32_t maxBlocks)
{
    return blocks && blocks <= maxBlocks && offset < WindowBlocks && blocks <= WindowBlocks - offset;
}
}
