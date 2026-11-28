// SPDX-License-Identifier: BSD-2-Clause-Patent
// Boot-owned block device backed by the original immutable seed and SHNGDATA.
#include "ZornRetainedDataView26.h"
#include "SeedDisk.h"
#include "ZornSha256.h"
#include <sys/errno.h>
#include <sys/memdev_ops.h>

extern "C" IOReturn zorn26_open_retained_data();
extern "C" IOReturn zorn26_read_retained_data(uint64_t, uint32_t, void *);

namespace {
using namespace ZornRetainedData26;
constexpr uint64_t DiskBytes = LogicalBlocks * BlockBytes;
constexpr uint64_t BitmapBytes = (MetadataBlocks - 1) * BlockBytes;

struct ReadOnlyStore {
    bool read(uint64_t offset, uint32_t count, void *out)
    {
        return zorn26_read_retained_data(offset, count, out) == kIOReturnSuccess;
    }
    bool write(uint64_t, uint32_t, const void *) { return false; }
    bool sync() { return false; }
};

struct RetainedDataDevice {
    IOLock *lock;
    SeedDisk seed;
    persist::Overlay overlay;
    uint8_t *bitmap;
    uint8_t scratch[BlockBytes];

    uint8_t *allocate() { return static_cast<uint8_t *>(IOMallocZero(BlockBytes)); }
};

static int retainedTransfer(void *context, uint64_t offset, void *buffer, size_t bytes, int write)
{
    if (write) return EROFS;
    if (!context || bytes > UINT32_MAX || offset > DiskBytes || bytes > DiskBytes - offset)
        return EINVAL;
    auto &device = *static_cast<RetainedDataDevice *>(context);
    const View<SeedDisk> view{device.overlay, device.seed};
    ReadOnlyStore store;
    IOLockLock(device.lock);
    const bool success = view.read(offset, buffer, static_cast<unsigned>(bytes), store, device.scratch);
    IOLockUnlock(device.lock);
    return success ? 0 : EIO;
}

static int retainedSynchronize(void *) { return 0; }

static bool matchesSeed(const SeedDisk &seed)
{
    ZornSha256 sha;
    uint8_t digest[32];
    seedIdentity(seed, sha, [](auto &c) { zornShaInit(&c); },
        [](auto &c, const void *p, size_t n) { zornShaUpdate(&c, p, n); },
        [](auto &c, uint8_t *out) { zornShaFinal(&c, out); }, digest);
    return memcmp(digest, SeedIdentity, sizeof(digest)) == 0;
}

static void releaseUnpublished(RetainedDataDevice *device)
{
    for (uint64_t i = 0; i != device->seed.count; ++i)
        IOFree(device->seed.page[i], BlockBytes);
    if (device->seed.page) IOFree(device->seed.page, device->seed.capacity * sizeof(uint8_t *));
    if (device->seed.index) IOFree(device->seed.index, device->seed.capacity * sizeof(uint64_t));
    if (device->bitmap) IOFree(device->bitmap, BitmapBytes);
    if (device->lock) IOLockFree(device->lock);
    IOFree(device, sizeof(*device));
}
}

// Single boot caller, after root registration and devfs publication. The
// caller must supply the pinned seed from trusted boot memory.
extern "C" dev_t zorn26_publish_retained_data(const uint8_t *packed, size_t bytes)
{
    static unsigned attempted;
    if (__atomic_exchange_n(&attempted, 1, __ATOMIC_ACQ_REL) ||
        zorn26_open_retained_data() != kIOReturnSuccess)
        return static_cast<dev_t>(-1);
    uint64_t pages = 0;
    if (!seedCountNonzero(packed, bytes, &pages) || !pages)
        return static_cast<dev_t>(-1);

    auto *device = static_cast<RetainedDataDevice *>(IOMallocZero(sizeof(RetainedDataDevice)));
    if (!device) return static_cast<dev_t>(-1);
    device->seed.bytes = DiskBytes;
    device->seed.capacity = pages;
    device->lock = IOLockAlloc();
    device->seed.index = static_cast<uint64_t *>(IOMallocZero(pages * sizeof(uint64_t)));
    device->seed.page = static_cast<uint8_t **>(IOMallocZero(pages * sizeof(uint8_t *)));
    device->bitmap = static_cast<uint8_t *>(IOMallocZero(BitmapBytes));
    ReadOnlyStore store;
    if (!device->lock || !device->seed.index || !device->seed.page || !device->bitmap ||
        !seedImportSparse(device->seed, packed, bytes, *device) || !matchesSeed(device->seed) ||
        device->overlay.open(store, LogicalBlocks, SeedIdentity, true, device->bitmap) != persist::Open::Resumed) {
        releaseUnpublished(device);
        return static_cast<dev_t>(-1);
    }
    // Use the first free memory-device index. The published device owns its
    // callbacks and backing for the remainder of this boot.
    static const mdev_ops ops{retainedTransfer, retainedSynchronize};
    const auto dev = mdevadd_ops(-1, DiskBytes, &ops, device);
    if (dev == static_cast<dev_t>(-1))
        releaseUnpublished(device);
    return dev;
}
