// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compile inside ZornUfsCore26. The admission and I/O use the existing UFS host lock.

namespace {
constexpr uint64_t retainedDataFirst = kZornUnixnuFirst + ZornRetainedData26::RelativeFirst;
static_assert(retainedDataFirst + ZornRetainedData26::WindowBlocks <= kZornUnixnuFirst + 6291712);
static_assert(retainedDataFirst > ZornPlatformGpt26::LogLba);
bool retainedDataAdmitted;
uint8_t retainedDataHeader[4096];
uint8_t retainedDataGptEntries[8192];

bool validateRetainedGptLocked()
{
    return read4kLocked(0, 1, 1, retainedDataHeader) == kIOReturnSuccess &&
        read4kLocked(0, 2, 2, retainedDataGptEntries) == kIOReturnSuccess &&
        ZornPlatformGpt26::primary(retainedDataHeader, retainedDataGptEntries) &&
        read4kLocked(0, ZornPlatformGpt26::BackupHeaderLba, 1, retainedDataHeader) == kIOReturnSuccess &&
        read4kLocked(0, ZornPlatformGpt26::BackupEntriesLba, 2, retainedDataGptEntries) == kIOReturnSuccess &&
        ZornPlatformGpt26::backup(retainedDataHeader, retainedDataGptEntries);
}

bool validateRetainedDataLocked()
{
    return validateRetainedGptLocked() &&
        read4kLocked(0, retainedDataFirst, 1, retainedDataHeader) == kIOReturnSuccess &&
        ZornRetainedData26::validHeader(retainedDataHeader,
            [](const uint8_t *bytes, unsigned length) { return crc32(0, bytes, length); });
}
}

extern "C" IOReturn zorn26_open_retained_data()
{
    if (!gHost.ready || !gHost.lock) return kIOReturnNotReady;
    IOLockLock(gHost.lock);
    if (!retainedDataAdmitted)
        retainedDataAdmitted = gHost.ready && !gHost.poisoned && validateRetainedDataLocked();
    const bool admitted = retainedDataAdmitted && gHost.ready && !gHost.poisoned;
    IOLockUnlock(gHost.lock);
    return admitted ? kIOReturnSuccess : kIOReturnNotPermitted;
}

extern "C" IOReturn zorn26_read_retained_data(uint64_t offset, uint32_t blocks, void *buffer)
{
    if (!buffer || !ZornRetainedData26::contains(offset, blocks, kDataMax / 4096))
        return kIOReturnBadArgument;
    if (!gHost.ready || !gHost.lock) return kIOReturnNotReady;
    IOLockLock(gHost.lock);
    IOReturn result = kIOReturnNotPermitted;
    if (retainedDataAdmitted && gHost.ready && !gHost.poisoned) {
        result = read4kLocked(0, retainedDataFirst + offset, blocks, buffer);
        if (result != kIOReturnSuccess) retainedDataAdmitted = false;
    }
    IOLockUnlock(gHost.lock);
    return result;
}

// The boot observer consumes scalars only. The page is never exported.
extern "C" void zorn26_probe_retained_data(uint32_t (&result)[4])
{
    result[0] = zorn26_open_retained_data();
    if (result[0] != kIOReturnSuccess) return;

    uint8_t page[4096];
    result[1] = zorn26_read_retained_data(1, 1, page);
    if (result[1] != kIOReturnSuccess || !(page[0] & 1)) return;

    result[2] = zorn26_read_retained_data(ZornRetainedData26::MetadataBlocks, 1, page);
    if (result[2] == kIOReturnSuccess && !memcmp(page + 32, "NXSB", 4))
        result[3] = crc32(0, page, sizeof(page));
}
