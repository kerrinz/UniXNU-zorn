/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ZornVerifiedRootRead26 {
constexpr size_t BlockBytes = 4096;
constexpr size_t GroupBytes = 64 * 1024;
constexpr size_t DigestBytes = 32;

class Groups {
public:
    template<class Hash>
    bool open(const uint8_t *table, size_t tableBytes, uint64_t volumeBytes,
              const uint8_t (&expected)[DigestBytes], uint8_t *scratch, Hash hash)
    {
        if (hashes_ || !table || !scratch || !volumeBytes || volumeBytes % GroupBytes ||
            volumeBytes / GroupBytes != tableBytes / DigestBytes || tableBytes % DigestBytes ||
            !matches(table, tableBytes, expected, hash)) return false;
        hashes_ = table;
        count_ = volumeBytes / GroupBytes;
        scratch_ = scratch;
        return true;
    }

    // The root owner holds its I/O gate for the entire read and copy.
    template<class Read, class Overlay, class Hash>
    const uint8_t *page(uint64_t block, Read read, Overlay overlay, Hash hash)
    {
        constexpr auto blocksPerGroup = GroupBytes / BlockBytes;
        const auto group = block / blocksPerGroup;
        if (!hashes_ || group >= count_) return nullptr;
        if (cached_ != group) {
            cached_ = UINT64_MAX;
            const auto first = group * blocksPerGroup;
            if (!read(first, blocksPerGroup, scratch_)) return nullptr;
            for (size_t i = 0; i < blocksPerGroup; ++i) {
                auto *original = scratch_ + i * BlockBytes;
                const auto *effective = overlay(first + i, original);
                if (!effective) return nullptr;
                if (effective != original) __builtin_memcpy(original, effective, BlockBytes);
            }
            if (!matches(scratch_, GroupBytes, hashes_ + group * DigestBytes, hash)) return nullptr;
            cached_ = group;
        }
        return scratch_ + (block % blocksPerGroup) * BlockBytes;
    }

private:
    template<class Hash>
    static bool matches(const void *bytes, size_t length, const uint8_t *expected, Hash hash)
    {
        uint8_t digest[DigestBytes];
        hash(bytes, length, digest);
        return __builtin_memcmp(digest, expected, sizeof(digest)) == 0;
    }

    const uint8_t *hashes_ = nullptr;
    uint8_t *scratch_ = nullptr;
    uint64_t count_ = 0;
    uint64_t cached_ = UINT64_MAX;
};
}
