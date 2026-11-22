// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <libkern/crc.h>
#include <stdint.h>
#include <string.h>
#include "ZornUnixnu64.h"

namespace ZornPlatformGpt26 {
static constexpr uint32_t LogLba = uint32_t(kZornUnixnuFirst + 2291712);
static constexpr uint32_t BackupHeaderLba = 64049151;
static constexpr uint32_t BackupEntriesLba = 64049147;
static_assert(LogLba > kZornUnixnuFirst && LogLba < kZornUnixnuFirst + 4194304 &&
              LogLba <= kZornUnixnuLast, "Original log block must remain outside Data");

static inline uint32_t little32(const uint8_t *value)
{
    return uint32_t(value[0]) | uint32_t(value[1]) << 8 |
           uint32_t(value[2]) << 16 | uint32_t(value[3]) << 24;
}

static inline bool validLogPartition(const uint8_t *header, const uint8_t *entries,
                                     uint64_t selfLba, uint64_t peerLba, uint64_t entriesLba)
{
    constexpr unsigned Count = 64, EntryBytes = 128, HeaderBytes = 92;
    if (!header || !entries || memcmp(header, "EFI PART", 8) ||
        little32(header + 8) != 0x10000 || little32(header + 12) != HeaderBytes ||
        little32(header + 20) || zornUnixnuLe64(header + 24) != selfLba ||
        zornUnixnuLe64(header + 32) != peerLba || zornUnixnuLe64(header + 72) != entriesLba ||
        little32(header + 80) != Count || little32(header + 84) != EntryBytes)
        return false;
    const uint64_t first = zornUnixnuLe64(header + 40), last = zornUnixnuLe64(header + 48);
    if (first < 6 || first > kZornUnixnuFirst || last < kZornUnixnuLast || last >= BackupEntriesLba)
        return false;

    const uint32_t zero = 0;
    uint32_t checksum = crc32(0, header, 16);
    checksum = crc32(checksum, &zero, sizeof(zero));
    checksum = crc32(checksum, header + 20, HeaderBytes - 20);
    if (checksum != little32(header + 16) ||
        crc32(0, entries, Count * EntryBytes) != little32(header + 88))
        return false;

    const uint8_t *unixnu = zornUnixnu64Entry(entries, Count, EntryBytes);
    if (!unixnu)
        return false;
    constexpr uint8_t EmptyType[16] = {};
    for (unsigned i = 0; i != Count; ++i) {
        const uint8_t *entry = entries + i * EntryBytes;
        if (entry == unixnu || !memcmp(entry, EmptyType, sizeof(EmptyType)))
            continue;
        const uint64_t begin = zornUnixnuLe64(entry + 32), end = zornUnixnuLe64(entry + 40);
        if (begin < first || end > last || begin > end ||
            (begin <= kZornUnixnuLast && end >= kZornUnixnuFirst) ||
            !memcmp(entry + 16, unixnu + 16, 16))
            return false;
    }
    return true;
}

// The writer validates each copy independently before arming its single LBA.
// Changes to other partition entries do not retarget the native log write.
static inline bool primary(const uint8_t *header, const uint8_t *entries)
{
    return validLogPartition(header, entries, 1, BackupHeaderLba, 2);
}

static inline bool backup(const uint8_t *header, const uint8_t *entries)
{
    return validLogPartition(header, entries, BackupHeaderLba, 1, BackupEntriesLba);
}
}
