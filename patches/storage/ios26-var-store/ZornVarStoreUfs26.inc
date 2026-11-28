// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in ZornUfsCore26 after the existing locked SCSI and GPT helpers.
// The eventual block-device publisher is the sole owner of admission.
namespace {
bool varStoreAdmitted;
bool varStoreClosed;

bool validateVarStoreGptLocked()
{
    uint8_t *header = retainedDataHeader;
    uint8_t *entries = retainedDataGptEntries;
    return read4kLocked(0, 1, 1, header) == kIOReturnSuccess &&
        read4kLocked(0, 2, 2, entries) == kIOReturnSuccess &&
        ZornPlatformGpt26::primary(header, entries) &&
        read4kLocked(0, ZornPlatformGpt26::BackupHeaderLba, 1, header) == kIOReturnSuccess &&
        read4kLocked(0, ZornPlatformGpt26::BackupEntriesLba, 2, entries) == kIOReturnSuccess &&
        ZornPlatformGpt26::backup(header, entries);
}
}

extern "C" IOReturn zorn26_open_var_store()
{
    if (!gHost.ready || !gHost.lock) return kIOReturnNotReady;
    IOLockLock(gHost.lock);
    if (!varStoreAdmitted && !varStoreClosed) {
        varStoreAdmitted = gHost.ready && !gHost.poisoned && validateVarStoreGptLocked();
        varStoreClosed = !varStoreAdmitted;
    }
    const bool ok = varStoreAdmitted && !varStoreClosed && gHost.ready && !gHost.poisoned;
    IOLockUnlock(gHost.lock);
    return ok ? kIOReturnSuccess : kIOReturnNotPermitted;
}

extern "C" IOReturn zorn26_transfer_var_store(uint64_t offset, uint32_t blocks, void *buffer, bool write)
{
    using namespace ZornVarStore26;
    if (!buffer || !contains(offset, blocks, kDataMax / BlockBytes))
        return kIOReturnBadArgument;
    if (!gHost.ready || !gHost.lock) return kIOReturnNotReady;
    IOLockLock(gHost.lock);
    IOReturn result = kIOReturnNotPermitted;
    if (varStoreAdmitted && !varStoreClosed && gHost.ready && !gHost.poisoned) {
        const uint32_t lba = varStoreFirst + static_cast<uint32_t>(offset);
        if (write) {
            const uint32_t bytes = blocks * BlockBytes;
            memcpy(gHost.virt + kDataOffset, buffer, bytes);
            const uint8_t cdb[] = {0x2a, 8, uint8_t(lba >> 24), uint8_t(lba >> 16),
                                  uint8_t(lba >> 8), uint8_t(lba), 0, uint8_t(blocks >> 8),
                                  uint8_t(blocks), 0};
            uint32_t status;
            varStoreWriteIssued = true;
            result = hostScsiDir(0, cdb, sizeof(cdb), 1, bytes, 2000000, &status);
            varStoreWriteIssued = false;
        } else {
            result = read4kLocked(0, lba, blocks, buffer);
        }
        if (result != kIOReturnSuccess) varStoreClosed = true;
    }
    IOLockUnlock(gHost.lock);
    return result;
}
