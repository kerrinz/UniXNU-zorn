// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compile in ZornUfsCore26, after its GPT and locked SCSI helpers.
extern "C" unsigned native_ufs_store_mode();

namespace {
#ifndef ZORN_DATA_SIZE_GIB
#define ZORN_DATA_SIZE_GIB 4
#endif
static_assert(ZORN_DATA_SIZE_GIB >= 1 && ZORN_DATA_SIZE_GIB <= 4);
constexpr uint64_t writablePages = ZORN_DATA_SIZE_GIB * 262144ULL;
constexpr uint64_t writableFirst = kZornUnixnuFirst + 59ULL * 262144;
constexpr uint64_t writableBlocks = writablePages + 1 + (writablePages + 32767) / 32768;
static_assert(writableFirst > kZornUnixnuFirst + 14680320);
static_assert(writableFirst + writableBlocks <= kZornUnixnuLast + 1);
static_assert(kZornUnixnuLast < UINT32_MAX);
bool writableAdmitted;
bool writableIssued;
bool writableClosed;

bool writableCommandAllowed(const uint8_t *packet, uint32_t direction, uint32_t bytes)
{
#ifdef ZORN_POPULATED_MIGRATION_CONTROL
    return false;
#else
    // Permit bounded WRITE(10) and SYNCHRONIZE CACHE(10) after the immutable SHNGDATA header.
    return direction <= 1 && zornDataCommandAllowedForWindow(packet, 32, direction, bytes,
        2, writableAdmitted && writableIssued && !writableClosed, writableFirst + 1, writableBlocks - 1);
#endif
}

bool writableReadyLocked()
{
    return writableAdmitted && !writableClosed && gHost.ready && !gHost.poisoned;
}

bool writableReady()
{
    if (!gHost.ready || !gHost.lock) return false;
    IOLockLock(gHost.lock);
    const bool ready = writableReadyLocked();
    IOLockUnlock(gHost.lock);
    return ready;
}
}

extern "C" bool zorn26_admit_writable_ramblock(uint64_t pages, const uint8_t *seed)
{
    if (native_ufs_store_mode() != 2 || pages != writablePages || !seed || !gHost.ready || !gHost.lock)
        return false;
    IOLockLock(gHost.lock);
    if (!writableAdmitted && !writableClosed && gHost.ready && !gHost.poisoned) {
        uint64_t generation = 0;
        // Header bytes may only be prepared by the separately reviewed installer.
        writableAdmitted = validateRetainedGptLocked() &&
            read4kLocked(0, writableFirst, 1, retainedDataHeader) == kIOReturnSuccess &&
            persist::checkHeader(retainedDataHeader, pages, seed, &generation) == 0 && generation;
        writableClosed = !writableAdmitted;
    }
    const bool success = writableReadyLocked();
    IOLockUnlock(gHost.lock);
    return success;
}

static bool transferWritableStore(uint64_t offset, uint32_t blocks, void *buffer, bool write)
{
    if (!buffer || (!offset && write) || !zornDataRangeWithin(offset, blocks, writableBlocks) ||
        blocks > kDataMax / 4096 || !gHost.ready || !gHost.lock)
        return false;
    IOLockLock(gHost.lock);
    IOReturn result = kIOReturnNotPermitted;
    if (writableReadyLocked()) {
        const uint32_t lba = static_cast<uint32_t>(writableFirst + offset);
        if (write) {
            const uint32_t bytes = blocks * 4096;
            memcpy(gHost.virt + kDataOffset, buffer, bytes);
            const uint8_t cdb[] = {0x2a, 0, uint8_t(lba >> 24), uint8_t(lba >> 16),
                                  uint8_t(lba >> 8), uint8_t(lba), 0,
                                  uint8_t(blocks >> 8), uint8_t(blocks), 0};
            uint32_t scsi;
            writableIssued = true;
            result = hostScsiDir(0, cdb, sizeof(cdb), 1, bytes, 2000000, &scsi);
            writableIssued = false;
        } else {
            result = read4kLocked(0, lba, blocks, buffer);
        }
    }
    if (result != kIOReturnSuccess) writableClosed = true;
    IOLockUnlock(gHost.lock);
    return result == kIOReturnSuccess;
}

extern "C" unsigned native_ufs_store_mode()
{
    unsigned ro = 0, rw = 0;
    const bool readOnly = PE_parse_boot_argn("zorn26_retained_data_ro", &ro, sizeof(ro)) && ro == 1;
    const bool writeThrough = PE_parse_boot_argn("zorn26_data_write", &rw, sizeof(rw)) && rw == 1;
    if (readOnly == writeThrough) return 0;
    return writeThrough ? 2 : 1;
}

extern "C" unsigned native_ufs_store_gpt_check()
{
    if (native_ufs_store_mode() == 1)
        return zorn26_open_retained_data() != kIOReturnSuccess;
    if (native_ufs_store_mode() != 2 || !gHost.ready || !gHost.lock)
        return 1;
    IOLockLock(gHost.lock);
    const bool success = writableReadyLocked() && validateRetainedGptLocked();
    if (!success) writableClosed = true;
    IOLockUnlock(gHost.lock);
    return !success;
}

extern "C" int native_ufs_store_open(uint64_t blocks, uint64_t *first, const char **why)
{
    if (first) *first = 0;
    if (why) *why = "K80 refused Data geometry, seed or GPT";
    const auto mode = native_ufs_store_mode();
    if ((mode == 1 && blocks != ZornRetainedData26::WindowBlocks) ||
        (mode == 2 && blocks != writableBlocks) || native_ufs_store_gpt_check())
        return 0;
    if (first) *first = mode == 2 ? writableFirst : retainedDataFirst;
    if (why) *why = mode == 2 ? "K80 admitted dedicated iOS26 overlay" : "K80 admitted historical read-only overlay";
    return 1;
}

extern "C" int native_ufs_store_read(uint64_t offset, uint32_t blocks, void *buffer)
{
    const auto mode = native_ufs_store_mode();
    return mode == 2 ? transferWritableStore(offset, blocks, buffer, false) :
        mode == 1 && zorn26_read_retained_data(offset, blocks, buffer) == kIOReturnSuccess;
}

extern "C" int native_ufs_store_write(uint64_t offset, uint32_t blocks, const void *buffer)
{
#ifdef ZORN_POPULATED_MIGRATION_CONTROL
    return false;
#else
    return native_ufs_store_mode() == 2 && transferWritableStore(offset, blocks,
        const_cast<void *>(buffer), true);
#endif
}

extern "C" int native_ufs_store_sync()
{
    if (native_ufs_store_mode() != 2 || !gHost.ready || !gHost.lock)
        return 0;
    IOLockLock(gHost.lock);
    IOReturn result = kIOReturnNotPermitted;
    if (writableReadyLocked()) {
        const uint8_t cdb[10] = {0x35};
        uint32_t scsi = 0;
        writableIssued = true;
        result = hostScsiDir(0, cdb, sizeof(cdb), 0, 0, 2000000, &scsi);
        writableIssued = false;
    }
    if (result != kIOReturnSuccess) writableClosed = true;
    IOLockUnlock(gHost.lock);
    return result == kIOReturnSuccess;
}
