// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornVarStore26.h"
#include <sys/errno.h>
#include <sys/memdev_ops.h>
#include <sys/proc.h>
#include <sys/sysctl.h>

extern "C" IOReturn zorn26_open_var_store();
extern "C" IOReturn zorn26_transfer_var_store(uint64_t, uint32_t, void *, bool);

namespace {
using namespace ZornVarStore26;
constexpr uint64_t kStoreBytes = uint64_t(Blocks) * BlockBytes;
constexpr uint32_t kTransferBlocks = 16;
IOLock *varStoreLock;
int varStoreDevice;
int varWriter;
int varWatcher;
int varSave;

SYSCTL_INT(_kern, OID_AUTO, zorn_var_device, CTLFLAG_RD | CTLFLAG_LOCKED,
           &varStoreDevice, 0, "K80 var store memory device minor plus one");

int storeState SYSCTL_HANDLER_ARGS
{
    if (!__atomic_load_n(&varStoreDevice, __ATOMIC_ACQUIRE))
        return ENXIO;
    const int pid = proc_selfpid();
    IOLockLock(varStoreLock);
    int value = arg2 ? varSave : varWriter;
    IOLockUnlock(varStoreLock);
    int error = sysctl_io_number(req, value, sizeof(value), &value, nullptr);
    if (error || !req->newptr) return error;

    IOLockLock(varStoreLock);
    if (!arg2) {
        if (value == 1 && varWriter != 0 && varWriter != pid) {
            if (auto *previous = proc_find(varWriter)) {
                proc_rele(previous);
                error = EBUSY;
            }
        }
        if (!error) {
            if (value == 1) varWriter = pid;
            else if (value == 0 && (varWriter == pid || !varWriter)) varWriter = 0;
            else error = EPERM;
        }
    } else if (value == 1 && varSave == 0) {
        varWatcher = pid;
        varSave = 1;
    } else if ((value == 3 || value == 4) && varWatcher == pid && varSave == 2) {
        varSave = value;
    } else {
        error = EPERM;
    }
    IOLockUnlock(varStoreLock);
    return error;
}

SYSCTL_PROC(_kern, OID_AUTO, zorn_var_busy, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED,
            nullptr, 0, storeState, "I", "K80 var store writer claim");
SYSCTL_PROC(_kern, OID_AUTO, zorn_var_save, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED,
            nullptr, 1, storeState, "I", "K80 var store saver state");

int storeTransfer(void *, uint64_t offset, void *buffer, size_t bytes, int write)
{
    if ((offset | bytes) & (BlockBytes - 1) || offset > kStoreBytes ||
        bytes > kStoreBytes - offset || (bytes && !buffer))
        return EINVAL;
    IOLockLock(varStoreLock);
    if (write && (!varWriter || varWriter != proc_selfpid())) {
        IOLockUnlock(varStoreLock);
        return EPERM;
    }
    auto *cursor = static_cast<uint8_t *>(buffer);
    while (bytes) {
        uint32_t blocks = bytes / BlockBytes > kTransferBlocks ? kTransferBlocks :
            static_cast<uint32_t>(bytes / BlockBytes);
        const auto status = zorn26_transfer_var_store(offset / BlockBytes, blocks, cursor, write != 0);
        if (status != kIOReturnSuccess) {
            IOLockUnlock(varStoreLock);
            return EIO;
        }
        const size_t step = blocks * BlockBytes;
        offset += step;
        cursor += step;
        bytes -= step;
    }
    IOLockUnlock(varStoreLock);
    return 0;
}

// Each completed write already used FUA, which is required by the UFS gate.
int storeSynchronize(void *) { return 0; }
}

// Called once from the qualified startup path after devfs has been mounted.
extern "C" dev_t zorn26_publish_var_store()
{
    static unsigned attempted;
    if (__atomic_exchange_n(&attempted, 1, __ATOMIC_ACQ_REL) ||
        zorn26_open_var_store() != kIOReturnSuccess)
        return static_cast<dev_t>(-1);
    varStoreLock = IOLockAlloc();
    if (!varStoreLock) return static_cast<dev_t>(-1);
    static const mdev_ops ops{storeTransfer, storeSynchronize};
    const dev_t dev = mdevadd_ops(-1, kStoreBytes, &ops, nullptr);
    if (dev != static_cast<dev_t>(-1))
        __atomic_store_n(&varStoreDevice, minor(dev) + 1, __ATOMIC_RELEASE);
    return dev;
}

// The caller guarantees a separate watchdog provides the rollback deadline.
extern "C" int zorn26_request_var_save()
{
    if (!__atomic_load_n(&varStoreDevice, __ATOMIC_ACQUIRE)) return 0;
    IOLockLock(varStoreLock);
    const bool available = varSave == 1;
    if (available) varSave = 2;
    IOLockUnlock(varStoreLock);
    if (!available) return 0;

    uint64_t deadline;
    clock_interval_to_deadline(15, NSEC_PER_SEC, &deadline);
    do {
        IOLockLock(varStoreLock);
        const int value = varSave;
        IOLockUnlock(varStoreLock);
        if (value >= 3) return value;
        IOSleep(20);
    } while (mach_absolute_time() < deadline);
    return 2;
}
