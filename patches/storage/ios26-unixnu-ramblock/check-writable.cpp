// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host replay of the actual K80 store callbacks with an in-memory UFS endpoint.
#define ZORN_UNIXNU64 1
#define ZORN_DATA_8G 1
#include "ZornDataStorePolicy.h"
#include "ZornRetainedData26.h"
#include "PersistOverlay.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>

using IOReturn = int;
constexpr int kIOReturnSuccess = 0, kIOReturnNotPermitted = -1;
constexpr uint32_t kDataOffset = 128, kDataMax = 128 * 1024;
static unsigned lockDepth;
static uint8_t dma[kDataOffset + kDataMax];
static struct {
    bool ready = true, poisoned = false;
    void *lock = &lockDepth;
    uint8_t *virt = dma;
} gHost;
static bool gptOK = true, writeMode = true, readMode = false, failWrite = false;
static uint8_t retainedDataHeader[4096];
static constexpr uint64_t retainedDataFirst = kZornDataFirst;
using Page = std::array<uint8_t, 4096>;
static std::map<uint64_t, Page> media;
static std::vector<uint64_t> writes;

static void IOLockLock(void *) { assert(lockDepth++ == 0); }
static void IOLockUnlock(void *) { assert(lockDepth-- == 1); }
static bool validateRetainedGptLocked() { assert(lockDepth); return gptOK; }
static IOReturn zorn26_open_retained_data() { return kIOReturnNotPermitted; }
static IOReturn zorn26_read_retained_data(uint64_t, uint32_t, void *) { return kIOReturnNotPermitted; }
static bool PE_parse_boot_argn(const char *name, unsigned *value, size_t size)
{
    assert(size == sizeof(*value));
    if (!strcmp(name, "zorn26_data_write")) *value = writeMode;
    else if (!strcmp(name, "zorn26_retained_data_ro")) *value = readMode;
    else return false;
    return *value != 0;
}
static IOReturn read4kLocked(uint8_t lun, uint64_t lba, uint32_t count, void *buffer)
{
    assert(!lun && lockDepth && count <= 32);
    auto *out = static_cast<uint8_t *>(buffer);
    for (uint32_t i = 0; i < count; ++i) {
        auto it = media.find(lba + i);
        if (it == media.end()) memset(out + i * 4096, 0, 4096);
        else memcpy(out + i * 4096, it->second.data(), 4096);
    }
    return kIOReturnSuccess;
}
namespace {
bool writableCommandAllowed(const uint8_t *, uint32_t, uint32_t);
}
static IOReturn hostScsiDir(uint8_t lun, const uint8_t *cdb, unsigned len, unsigned direction,
                           uint32_t bytes, uint32_t, uint32_t *scsi)
{
    assert(!lun && lockDepth && len == 10);
    uint8_t packet[32]{1, uint8_t(direction ? 0x20 : 0)};
    packet[12] = uint8_t(bytes >> 24);
    packet[13] = uint8_t(bytes >> 16);
    packet[14] = uint8_t(bytes >> 8);
    packet[15] = uint8_t(bytes);
    memcpy(packet + 16, cdb, len);
    assert(writableCommandAllowed(packet, direction, bytes));
    if (!direction) {
        assert(cdb[0] == 0x35 && !bytes);
        *scsi = 0;
        return kIOReturnSuccess;
    }
    packet[17] = 1; // Reserved flag, unlike either allowed FUA setting.
    assert(!writableCommandAllowed(packet, direction, bytes));
    if (failWrite) return kIOReturnNotPermitted;
    const uint32_t lba = uint32_t(cdb[2]) << 24 | uint32_t(cdb[3]) << 16 | uint32_t(cdb[4]) << 8 | cdb[5];
    for (uint32_t i = 0; i < bytes / 4096; ++i) {
        writes.push_back(lba + i);
        memcpy(media[lba + i].data(), dma + kDataOffset + i * 4096, 4096);
    }
    *scsi = 0;
    return kIOReturnSuccess;
}

#include "ZornPersistentRamBlockStore26.inc"

struct Store {
    bool read(uint64_t p, uint32_t n, void *b) { return native_ufs_store_read(p, n, b); }
    bool write(uint64_t p, uint32_t n, const void *b) { return native_ufs_store_write(p, n, b); }
    bool sync() { return native_ufs_store_sync(); }
};

static void restart()
{
    assert(!lockDepth && !writableIssued);
    writableAdmitted = writableClosed = false;
}

int main()
{
    static_assert(writableFirst == 62738176 && writableBlocks == 1 + 262152 * ZORN_DATA_SIZE_GIB);
    static_assert(writableFirst > kZornDataFirst + kZornDataWindowBlocks);
    Page page{};
    page[21] = 0xd7;
    uint8_t seed[32]{0x99};
    assert(!native_ufs_store_write(1, 1, page.data()));
    assert(!zorn26_admit_writable_ramblock(writablePages, seed)); // No on-device formatting.
    assert(writes.empty());
    restart();
    persist::encodeHeader(media[writableFirst].data(), writablePages, seed, 1);
    const auto header = media[writableFirst];
    auto wrongSeed = seed[0];
    seed[0] ^= 1;
    assert(!zorn26_admit_writable_ramblock(writablePages, seed));
    seed[0] = wrongSeed;
    restart();
    gptOK = false;
    assert(!zorn26_admit_writable_ramblock(writablePages, seed));
    gptOK = true;
    restart();
    assert(zorn26_admit_writable_ramblock(writablePages, seed));
    uint64_t first;
    assert(native_ufs_store_open(writableBlocks, &first, nullptr) && first == writableFirst);
    assert(!native_ufs_store_write(0, 1, page.data()));
    assert(!native_ufs_store_write(writableBlocks - 1, 2, page.data()));
    assert(!native_ufs_store_write(UINT64_MAX, 1, page.data()));
    assert(writes.empty());
    std::vector<uint8_t> bitmap(persist::bitmapBlocks(writablePages) * 4096);
    Store store;
    {
        persist::Overlay overlay;
        assert(overlay.open(store, writablePages, seed, true, bitmap.data()) == persist::Open::Resumed);
        overlay.readOnly = false;
        assert(overlay.writePage(store, writablePages - 1, page.data()));
        assert(native_ufs_store_sync());
    }
    assert(writes.size() == 2);
    assert(writes[0] == writableFirst + writableBlocks - 1);
    assert(writes[1] == writableFirst + persist::bitmapBlocks(writablePages));
    assert(media[writableFirst] == header);
    restart();
    assert(zorn26_admit_writable_ramblock(writablePages, seed));
    persist::Overlay reopened;
    assert(reopened.open(store, writablePages, seed, true, bitmap.data()) == persist::Open::Resumed);
    assert(reopened.has(writablePages - 1));
    Page recovered{};
    assert(store.read(persist::pageBlock(writablePages, writablePages - 1), 1, recovered.data()));
    assert(recovered == page);
    readMode = true;
    assert(!native_ufs_store_write(1, 1, page.data()));
    readMode = false;
    failWrite = true;
    assert(!native_ufs_store_write(1, 1, page.data()));
    failWrite = false;
    assert(!native_ufs_store_write(1, 1, page.data()));
    assert(!native_ufs_store_sync());
    assert(writes.size() == 2 && media[writableFirst] == header);
    printf("PASS: K80 %d GiB write/sync window, immutable header, reopen and failure closure\n", ZORN_DATA_SIZE_GIB);
}
