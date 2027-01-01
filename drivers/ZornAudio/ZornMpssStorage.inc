// SPDX-License-Identifier: BSD-2-Clause-Patent
namespace ModemStorage {
using namespace ZornMpss;
static_assert(sharedRmtfs.length == Rmtfs::windowBytes, "RMTFS size");
constexpr uint32_t sizes[] = {8u<<20, 8u<<20, 1u<<20, 8u<<20};
uint8_t *snapshots[Rmtfs::fileCount];
Window shared;
Rmtfs fs;

#if ZORN_MPSS_HW_PATH
bool publish(void *, uint32_t offset, const uint8_t *data, uint32_t bytes) {
    return gStorageOwner == DsmOwner::Modem &&
        hjfw26_write(shared.va, sharedRmtfs.length, offset, data, bytes, false);
}
#endif

void discardSnapshots() {
    for (unsigned i = 0; i < Rmtfs::fileCount; ++i) {
        if (!snapshots[i]) continue;
        bzero(snapshots[i], sizes[i]);
        IOFree(snapshots[i], sizes[i]);
        snapshots[i] = nullptr;
    }
    fs = {};
}

void finish(bool stopped) {
    discardSnapshots();
#if ZORN_MPSS_HW_PATH
    if (stopped && gStorageOwner == DsmOwner::Modem && !scmPending) {
        int rc = mpssDsm(true, true, true);
        if (!rc && !hjfw26_write(shared.va, sharedRmtfs.length, 0, nullptr,
                                 sharedRmtfs.length, true)) rc = -5;
        mpssLog("K80 MPSS RMTFS reclaim=%d\n", rc);
    }
#endif
    unmap(shared);
}

int prepare() {
    int enabled = 0;
    if (!PE_parse_boot_argn("zmro", &enabled, sizeof(enabled))) return 0;
#if ZORN_MPSS_HW_PATH
    int low = 0, seconds = 0;
    const bool hasStop = PE_parse_boot_argn("zmstop", &seconds, sizeof(seconds));
    if ((enabled != 1 && enabled != 2) || !PE_parse_boot_argn("zm32", &low, sizeof(low)) || low != 1 ||
        (hasStop && seconds != 0 && (seconds < 30 || seconds > 3600)) ||
        gPhysBase < 0x100000000ULL || gStorageOwner != DsmOwner::Initial) return -22;
    for (unsigned i = 0; i < Rmtfs::fileCount; ++i) {
        snapshots[i] = static_cast<uint8_t *>(IOMalloc(sizes[i]));
        if (!snapshots[i]) return -12;
        fs.files[i] = {snapshots[i], sizes[i], 0, 0};
    }
    if (!zorn_rmtfs_snapshot(snapshots, sizes)) return -5;
    if (!mapWindow(shared, sharedRmtfs.start, sharedRmtfs.length)) return -12;
    if (!hjfw26_write(shared.va, sharedRmtfs.length, 0, nullptr, sharedRmtfs.length, true)) return -5;
    fs.physical = sharedRmtfs.start;
    fs.publish = publish;
    if (enabled == 2)
        fs.shadowSource = reinterpret_cast<const volatile uint32_t *>(shared.va);
    int rc = mpssDsm(true, false, true);
    mpssLog("K80 MPSS RMTFS readonly share=%d shadow=%u\n", rc,unsigned(fs.shadowSource!=nullptr));
    return rc;
#else
    return -22;
#endif
}
}
