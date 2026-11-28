// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "SparseDisk.h"

namespace ZornMigrationData {
constexpr size_t pageSize = 4096;
constexpr size_t recordSize = 4 + 32 + pageSize;
enum class Error { None, Invalid, BaseRead, NoMemory, ShortCopy };

// Call before exposing the disk. On failure the owner discards the unpublished
// sparse disk, including pages imported before a later invalid record.
template<class Base, class Alloc, class Verify>
bool import(RamSparseDisk &disk, const uint8_t *records, size_t length, uint8_t *scratch,
            Base readBase, Alloc allocate, Verify verify)
{
    if (!disk.pages || disk.resident || disk.bytes % pageSize || !records ||
        !length || length % recordSize || !scratch) return false;
    uint32_t previous = 0;
    for (size_t offset = 0; offset < length; offset += recordSize) {
        const uint8_t *row = records + offset;
        uint32_t index = ramU32(row);
        if ((offset && index <= previous) || index >= disk.bytes / pageSize ||
            !readBase(index, scratch) || !verify(scratch, row + 4)) return false;
        uint8_t *page = allocate();
        if (!page) return false;
        memcpy(page, row + 36, pageSize);
        disk.pages[index] = page;
        disk.resident += pageSize;
        previous = index;
    }
    return true;
}

// The owner serializes requests, bounds allocation, and supplies a read-only
// backing page reader. All changes are private until that owner releases them.
template<class Base, class Ops>
uint64_t transfer(RamSparseDisk &disk, bool write, uint64_t offset, uint64_t length,
                  uint8_t *scratch, Base readBase, Ops &ops, Error &error)
{
    error = Error::None;
    if (!disk.pages || !scratch || disk.bytes % pageSize || offset > disk.bytes || length > disk.bytes - offset) {
        error = Error::Invalid;
        return 0;
    }
    uint64_t done = 0;
    while (done < length) {
        uint64_t at = offset + done, index = at / pageSize;
        size_t skip = at % pageSize, n = pageSize - skip;
        if (n > length - done) n = length - done;
        uint8_t *page = disk.pages[index];
        if (!page) {
            if (!readBase(index, scratch)) { error = Error::BaseRead; break; }
            page = scratch;
            if (write) {
                page = ops.allocate();
                if (!page) { error = Error::NoMemory; break; }
                memcpy(page, scratch, pageSize);
                disk.pages[index] = page;
                disk.resident += pageSize;
            }
        }
        uint64_t count = write ? ops.read(done, page + skip, n) : ops.copy(done, page + skip, n);
        if (count <= n) done += count;
        if (count != n) { error = Error::ShortCopy; break; }
    }
    return done;
}
}
