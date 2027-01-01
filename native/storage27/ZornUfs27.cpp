// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only SM8650 UFS root storage driver for Redmi K80 (zorn) on arm64e iOS 27 (24A446).
// Reuses K80-verified UFS controller / apps-SMMU takeover and unixnu64 GPT pinning,
// authenticates SHNGROOT v1/v2 windows and .vroot hash tables via VerifiedRoot,
// and publishes read-only IOBlockStorageDevice instances to original IOStorageFamily/APFS.
#define IOKIT_ENABLE_SHARED_PTR
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/storage/IOBlockStorageDevice.h>
#include <IOKit/storage/IOStorageDeviceCharacteristics.h>
#include <kern/clock.h>
#include <kern/task.h>
#include <libkern/crypto/sha2.h>
#include <libkern/libkern.h>
#include <mach/mach_vm.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include <sys/errno.h>
#include <sys/types.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <vm/vm_map.h>

#include "verified_root.h"
#include "VerifiedBlockPolicy.h"
#include "GccUfs.h"
#include "RootDiagnostics.h"
#include "TransferPoll.h"
#include "GiuliaSmmuTakeover.h"
#include "ZornUnixnu64.h"

extern "C" {
extern const uint8_t verified_root_key[];
extern const struct vr_crypto vr_xnu_crypto;
volatile uint32_t native_ufs_blocks_published = 0;
volatile uint64_t native_ufs_block_reads = 0;
volatile uint64_t native_ufs_block_failures = 0;
volatile uint64_t native_ufs_verified_blocks = 0;
volatile uint32_t native_ufs_integrity_failures = 0;
}

namespace {

#include "RootTransportLayout.h"

struct Host {
    uintptr_t hc = 0;
    uintptr_t smmu = 0;
    uintptr_t cb = 0;
    OSSharedPtr<IOMemoryMap> hcMap;
    OSSharedPtr<IOMemoryMap> smmuMap;
    OSSharedPtr<IOBufferMemoryDescriptor> dma;
    uint8_t *virt = nullptr;
    uint64_t phys = 0;
    IOLock *lock = nullptr;
    bool ready = false;
    bool poisoned = false;
};

Host gHost;
UfsRootDiagnostics gRootDiagnostic;

// Log/misc write gates stay permanently disabled; persistent Data writes are
// strictly confined to unixnu64 16..24 GiB (rel LBA 4,194,304..6,291,520).
static constexpr uint64_t kZornData27RelFirst = 4194304ULL;      // 16 GiB in unixnu
static constexpr uint64_t kZornData27Pages = 2097152ULL;         // 8 GiB logical Data
static constexpr uint64_t kZornData27WindowBlocks = 2097217ULL;  // 1 hdr + 64 bitmap + 8 GiB pages
static_assert(kZornData27WindowBlocks == 1ULL + ((kZornData27Pages + 32767ULL) / 32768ULL) + kZornData27Pages,
              "SHNGDATA window size mismatch");
static constexpr uint64_t kZornData27First = kZornUnixnuFirst + kZornData27RelFirst;
static_assert(kZornData27RelFirst + kZornData27WindowBlocks <= 6291712ULL,
              "iOS 27 Data window overlaps iOS 26 HFSX root at 24 GiB + 1 MiB");
static_assert(kZornData27First + kZornData27WindowBlocks <= kZornUnixnuLast + 1ULL,
              "iOS 27 Data window exceeds unixnu partition");

bool gLogEnabled = false;
bool gLogArmed = false;
bool gRecoveryArmed = false;
uint32_t gLogLba = 0;
uint32_t gMiscLba = 0;
uint32_t gLogBlocks = 0;
unsigned gZornDataMode = 0;
bool gZornDataOpened = false;
bool gZornDataGeometryReady = false;
uint32_t gZornGptHeaderCrc = 0;
uint32_t gZornGptEntriesCrc = 0;
uint32_t gZornGptEntryBytes = 0;
uint64_t gZornGptBackupLba = 0;
uint8_t gZornGptDiskGuid[16] = {};
uint8_t gZornGptBuf[4096 + 32768] = {};
int gZornGptBusy = 0;

static inline bool zornDataRange27(uint64_t offset, uint32_t blocks)
{
    return blocks && blocks <= 32 && offset < kZornData27WindowBlocks &&
           blocks <= kZornData27WindowBlocks - offset;
}

static inline bool zornDataCommandAllowed(const uint8_t *u, unsigned n, unsigned direction,
    uint32_t bytes, unsigned mode, bool opened)
{
    if (!opened || mode != 2 || !u || n < 32 || u[0] != 1 || u[2] || u[3] ||
        u[8] || u[10] || u[11]) {
        return false;
    }
    for (unsigned i = 4; i < 12; ++i) {
        if (u[i]) {
            return false;
        }
    }
    const uint8_t *c = u + 16;
    for (unsigned i = 10; i < 16; ++i) {
        if (c[i]) {
            return false;
        }
    }
    const uint32_t length = (uint32_t(u[12]) << 24) | (uint32_t(u[13]) << 16) |
                            (uint32_t(u[14]) << 8) | u[15];
    if (length != bytes) {
        return false;
    }
    if (c[0] == 0x35) { // SYNCHRONIZE CACHE(10)
        if (direction || bytes || u[1]) {
            return false;
        }
        for (unsigned i = 1; i < 10; ++i) {
            if (c[i]) {
                return false;
            }
        }
        return true;
    }
    if (direction != 1 || u[1] != 0x20 || c[0] != 0x2a || (c[1] != 0 && c[1] != 8) || c[6] || c[9]) {
        return false;
    }
    const uint64_t lba = (uint32_t(c[2]) << 24) | (uint32_t(c[3]) << 16) |
                         (uint32_t(c[4]) << 8) | c[5];
    const uint32_t blocks = (uint32_t(c[7]) << 8) | c[8];
    return lba >= kZornData27First && zornDataRange27(lba - kZornData27First, blocks) &&
           bytes == blocks * 4096U;
}

static uint32_t read32(uintptr_t base, unsigned offset)
{
    return *reinterpret_cast<volatile uint32_t *>(base + offset);
}

static void write32(uintptr_t base, unsigned offset, uint32_t value)
{
    *reinterpret_cast<volatile uint32_t *>(base + offset) = value;
}

static uintptr_t mapPhys(uint64_t phys, uint64_t length, OSSharedPtr<IOMemoryMap> &keep)
{
    OSSharedPtr<IODeviceMemory> memory = IODeviceMemory::withRange(phys, length);
    if (!memory) {
        return 0;
    }
    keep = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
    return keep ? static_cast<uintptr_t>(keep->getVirtualAddress()) : 0;
}

static IOReturn recordTransport(IOReturn result, uint32_t ocs)
{
    gRootDiagnostic.result = static_cast<uint32_t>(result);
    gRootDiagnostic.ocs = ocs;
    if (result != kIOReturnSuccess && gHost.hc) {
        gRootDiagnostic.hcs = read32(gHost.hc, 0x30);
        gRootDiagnostic.hce = read32(gHost.hc, 0x34);
        gRootDiagnostic.doorbell = read32(gHost.hc, 0x58);
        gRootDiagnostic.interrupt = read32(gHost.hc, 0x20);
        gRootDiagnostic.runStop = read32(gHost.hc, 0x60);
    }
    return result;
}

static void cacheCivac(const void *start, size_t length)
{
    uintptr_t address = reinterpret_cast<uintptr_t>(start) & ~uintptr_t(63);
    uintptr_t end = reinterpret_cast<uintptr_t>(start) + length;
    for (; address < end; address += 64) {
        __asm__ volatile("dc civac, %0" :: "r"(address) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void cacheInvalidate(const void *start, size_t length)
{
    __asm__ volatile("dsb sy" ::: "memory");
    uintptr_t address = reinterpret_cast<uintptr_t>(start) & ~uintptr_t(63);
    uintptr_t end = reinterpret_cast<uintptr_t>(start) + length;
    for (; address < end; address += 64) {
        __asm__ volatile("dc ivac, %0" :: "r"(address) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void hostWrite(unsigned offset, uint32_t value)
{
    __asm__ volatile("dsb sy" ::: "memory");
    write32(gHost.hc, offset, value);
    __asm__ volatile("dsb sy" ::: "memory");
}

#define ZORN_UFS_MODEM_READ 1
namespace {
bool modemReadCommandAllowed(const uint8_t *u, uint32_t dir, uint32_t bytes);
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "RootQueue.h"
#include "RootCommands.h"
#pragma clang diagnostic pop
#include "../../patches/storage/ios26-unixnu-ramblock/ZornModemRead26.inc"

static const char *smmuBypassStream(uint16_t stream, OSSharedPtr<IOMemoryMap> &keep, uint32_t *report,
    uint64_t dma, uint64_t bytes, uintptr_t host)
{
    if ((read32(host, 0x60) & 1) || read32(host, 0x58) || read32(host, 0x78)) {
        return "UFS queue busy before SMMU takeover";
    }
    uintptr_t smmu = mapPhys(0x15000000ULL, 0xd0000, keep);
    if (!smmu) {
        return "SMMU MMIO map failed";
    }
    GiuliaSmmuPlan selection = planGiuliaSmmu(stream, dma, bytes, [smmu](unsigned offset) {
        return read32(smmu, offset);
    });
    const UfsSmmuPlan &plan = selection.target;
    if (plan.error) {
        return plan.error;
    }
    unsigned bank = plan.bank, index = plan.slot;
    const char *failure = configureGiuliaSmmu(selection, stream, true,
        [smmu](unsigned offset) { return read32(smmu, offset); },
        [smmu](unsigned offset, uint32_t value) {
            write32(smmu, offset, value);
            __asm__ volatile("dsb sy" ::: "memory");
        });
    if (failure) {
        return failure;
    }
    report[0] = index | (bank << 16);
    report[1] = read32(smmu, 0x1000 + 4 * bank);
    report[2] = read32(smmu, (plan.pages + bank) * 4096);
    return nullptr;
}

static bool hostBringUp(const char **why)
{
    gHost.hc = mapPhys(UFS_HC_BASE, UFS_HC_SIZE, gHost.hcMap);
    if (!gHost.hc) {
        *why = "UFS MMIO map failed";
        return false;
    }
    gRootDiagnostic.cap = read32(gHost.hc, 0x00);
    gRootDiagnostic.version = read32(gHost.hc, 0x08);
    gRootDiagnostic.hcs = read32(gHost.hc, 0x30);
    gRootDiagnostic.hce = read32(gHost.hc, 0x34);

    gHost.dma = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) |
            static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) |
            static_cast<IOOptionBits>(kIOMemoryMapperNone),
        kDmaBytes, 4096);
    gHost.lock = IOLockAlloc();
    if (!gHost.dma || !gHost.lock) {
        *why = "UFS DMA allocation failed";
        return false;
    }
    gHost.virt = static_cast<uint8_t *>(gHost.dma->getBytesNoCopy());
    IOByteCount contiguous = 0;
    gHost.phys = gHost.dma->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
    if (!gHost.virt || !gHost.phys || (gHost.phys & 4095) || contiguous < kDmaBytes) {
        *why = "UFS DMA physical segment invalid";
        return false;
    }
    bzero(gHost.virt, kDmaBytes);
    cacheCivac(gHost.virt, kDmaBytes);

    if (!hostStopQueue(why)) {
        return false;
    }
    uint32_t report[3] = {0, 0, 0};
    const char *smmuErr = smmuBypassStream(0x60, gHost.smmuMap, report, gHost.phys, kDmaBytes, gHost.hc);
    if (smmuErr) {
        *why = smmuErr;
        return false;
    }
    gHost.smmu = gHost.smmuMap->getVirtualAddress();
    if (!hostStartQueue(why)) {
        return false;
    }
    if (hostNop() != kIOReturnSuccess) {
        *why = "UFS NOP failed";
        return false;
    }
    uint32_t power = 0;
    if (hostQueryRead(0x03, 0x02, &power) != kIOReturnSuccess) {
        *why = "UFS power mode query failed";
        return false;
    }
    if ((power & 0xff) != 0x11) {
        uint8_t ssu[6] = {0x1b, 0, 0, 0, 0x10, 0};
        uint32_t scsi = 0;
        if (hostScsi(0xd0, ssu, 6, false, 0, 500000, &scsi) != kIOReturnSuccess) {
            *why = "UFS SSU wake failed";
            return false;
        }
        IODelay(50000);
    }
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        uint8_t tur[6] = {0, 0, 0, 0, 0, 0};
        uint32_t scsi = 0;
        if (hostScsi(0, tur, 6, false, 0, 200000, &scsi) == kIOReturnSuccess) {
            gHost.ready = true;
            return true;
        }
        if (gHost.poisoned) {
            break;
        }
        IODelay(10000);
    }
    *why = "UFS LUN 0 TUR timeout";
    return false;
}

static uint32_t le32(const uint8_t *p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

static uint64_t le64(const uint8_t *p)
{
    return uint64_t(le32(p)) | (uint64_t(le32(p + 4)) << 32);
}

static uint32_t crc32Ieee(const uint8_t *data, size_t bytes, bool isGptHeader = false)
{
    uint32_t crc = 0xffffffffU;
    for (size_t i = 0; i < bytes; ++i) {
        crc ^= (isGptHeader && i >= 16 && i < 20) ? 0 : data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1)));
        }
    }
    return ~crc;
}

struct RootItem {
    char name[32];
    uint64_t offset;
    uint64_t size;
    uint32_t blockSize;
    uint32_t flags;
    uint8_t sha256[32];
};

struct RootLayout27 {
    uint64_t partFirst;
    uint64_t partLast;
    uint64_t imageBytes;
    uint32_t windowCount;
    uint32_t objectCount;
    RootItem windows[4];
    RootItem objects[4];
};

// Keep iOS 27 SHNGROOT strictly within the first 24 GiB of unixnu64,
// leaving 24..63 GiB (iOS 26 root & Data) untouched.
static constexpr uint64_t kMaxIos27RootBytes = 24ULL * 1024 * 1024 * 1024;

static bool parseGptAndManifest(RootLayout27 *layout, const char **why)
{
    bzero(layout, sizeof(*layout));
    uint8_t *scratch = static_cast<uint8_t *>(IOMalloc(kDataMax));
    if (!scratch) {
        *why = "scratch alloc failed";
        return false;
    }
    bool ok = false;
    do {
        if (hostRead4k(0, 1, 1, scratch) != kIOReturnSuccess) {
            *why = "GPT header read failed";
            break;
        }
        if (le32(scratch) != 0x20494645U || le32(scratch + 4) != 0x54524150U ||
            le32(scratch + 8) != 0x00010000U || le32(scratch + 84) != 128) {
            *why = "GPT header signature invalid";
            break;
        }
        uint32_t hdrBytes = le32(scratch + 12);
        if (hdrBytes < 92 || hdrBytes > 4096 || le64(scratch + 24) != 1 ||
            crc32Ieee(scratch, hdrBytes, true) != le32(scratch + 16)) {
            *why = "GPT header CRC invalid";
            break;
        }
        uint32_t hdrCrc = le32(scratch + 16);
        uint64_t backupLba = le64(scratch + 32);
        uint8_t diskGuid[16];
        memcpy(diskGuid, scratch + 56, 16);
        uint64_t entriesLba = le64(scratch + 72);
        uint32_t count = le32(scratch + 80);
        uint32_t entriesCrc = le32(scratch + 88);
        if (entriesLba != 2 || !count || count > 256 || backupLba <= entriesLba) {
            *why = "GPT geometry invalid";
            break;
        }
        uint32_t entryBytes = count * 128U;
        uint32_t entryBlocks = (entryBytes + 4095U) / 4096U;
        if (entryBytes > 32768U || (entryBytes & 4095U) || entryBlocks > kDataMax / 4096) {
            *why = "GPT entries too large";
            break;
        }
        if (hostRead4k(0, entriesLba, entryBlocks, scratch) != kIOReturnSuccess) {
            *why = "GPT entries read failed";
            break;
        }
        if (crc32Ieee(scratch, entryBytes) != entriesCrc) {
            *why = "GPT entries CRC mismatch";
            break;
        }
        const uint8_t *entry = zornUnixnu64Entry(scratch, count, 128);
        if (!entry) {
            *why = "unixnu64 GPT entry not found or mismatched";
            break;
        }
        layout->partFirst = kZornUnixnuFirst;
        layout->partLast = kZornUnixnuLast;

        // Pin and cross-check backup GPT header and entries before enabling Data persistence.
        bool backupOk = false;
        if (hostRead4k(0, backupLba, 1, scratch) == kIOReturnSuccess &&
            le64(scratch + 24) == backupLba && le64(scratch + 32) == 1 &&
            memcmp(scratch + 56, diskGuid, 16) == 0 && le32(scratch + 84) == 128 &&
            le32(scratch + 80) * 128ULL == entryBytes &&
            crc32Ieee(scratch, le32(scratch + 12), true) == le32(scratch + 16) &&
            le32(scratch + 88) == entriesCrc) {
            uint64_t bAt = le64(scratch + 72);
            if (bAt >= 2 && bAt < backupLba && entryBlocks <= backupLba - bAt &&
                hostRead4k(0, bAt, entryBlocks, scratch) == kIOReturnSuccess &&
                crc32Ieee(scratch, entryBytes) == entriesCrc) {
                backupOk = true;
            }
        }
        if (backupOk) {
            gZornGptHeaderCrc = hdrCrc;
            gZornGptEntriesCrc = entriesCrc;
            gZornGptEntryBytes = entryBytes;
            gZornGptBackupLba = backupLba;
            memcpy(gZornGptDiskGuid, diskGuid, 16);
        }

        if (hostRead4k(0, layout->partFirst, 1, scratch) != kIOReturnSuccess) {
            *why = "SHNGROOT header read failed";
            break;
        }
        if (memcmp(scratch, "SHNGROOT", 8) != 0) {
            *why = "SHNGROOT magic missing";
            break;
        }
        uint32_t version = le32(scratch + 8);
        uint32_t n = le32(scratch + 12);
        uint64_t imageBytes = le64(scratch + 16);
        if ((version != 1 && version != 2) || !n || n > 8) {
            *why = "SHNGROOT version or count invalid";
            break;
        }
        uint8_t digest[32];
        SHA256_CTX ctx;
        SHA256_Init(&ctx);
        SHA256_Update(&ctx, scratch, 4064);
        SHA256_Final(digest, &ctx);
        if (memcmp(digest, scratch + 4064, 32) != 0) {
            *why = "SHNGROOT header SHA-256 mismatch";
            break;
        }
        uint64_t partBytes = (layout->partLast - layout->partFirst + 1) * 4096ULL;
        if (imageBytes < 4096 || (imageBytes & 4095) || imageBytes > partBytes || imageBytes > kMaxIos27RootBytes) {
            *why = "SHNGROOT imageBytes outside 24 GiB safe window";
            break;
        }
        bool entriesOk = true;
        RootItem all[8];
        for (uint32_t i = 0; i < n; ++i) {
            const uint8_t *e = scratch + 24 + 128 * i;
            uint64_t off = le64(e + 32);
            uint64_t sz = le64(e + 40);
            uint32_t blk = le32(e + 48);
            uint32_t flg = le32(e + 52);
            unsigned len = 0;
            while (len < 32 && e[len] >= 0x20 && e[len] <= 0x7e) {
                ++len;
            }
            if (!len || len == 32 || e[len] != 0 || (off & 4095) || off < 4096 || !sz ||
                off >= imageBytes || sz > imageBytes - off ||
                ((sz + 4095) & ~4095ULL) > imageBytes - off) {
                *why = "SHNGROOT entry bounds invalid";
                entriesOk = false;
                break;
            }
            for (uint32_t p = 0; p < i; ++p) {
                if (strcmp(reinterpret_cast<const char *>(e), all[p].name) == 0) {
                    *why = "SHNGROOT duplicate entry name";
                    entriesOk = false;
                    break;
                }
                uint64_t pEnd = all[p].offset + ((all[p].size + 4095) & ~4095ULL);
                uint64_t iEnd = off + ((sz + 4095) & ~4095ULL);
                if (off < pEnd && all[p].offset < iEnd) {
                    *why = "SHNGROOT overlapping entries";
                    entriesOk = false;
                    break;
                }
            }
            if (!entriesOk) {
                break;
            }
            RootItem item = {};
            memcpy(item.name, e, 32);
            item.name[31] = 0;
            item.offset = off;
            item.size = sz;
            item.blockSize = blk;
            item.flags = flg;
            memcpy(item.sha256, e + 56, 32);
            all[i] = item;

            if (blk == 512 && flg == 1) {
                if ((sz & 511) || layout->windowCount >= 4) {
                    *why = "SHNGROOT window invalid";
                    entriesOk = false;
                    break;
                }
                layout->windows[layout->windowCount++] = item;
            } else if (version == 2 && blk == 4096 && flg == 3) {
                if (layout->objectCount >= 4) {
                    *why = "SHNGROOT object count overflow";
                    entriesOk = false;
                    break;
                }
                layout->objects[layout->objectCount++] = item;
            } else {
                *why = "SHNGROOT unknown entry flags";
                entriesOk = false;
                break;
            }
        }
        if (!entriesOk || layout->windowCount == 0) {
            if (entriesOk) {
                *why = "SHNGROOT has no windows";
            }
            break;
        }
        layout->imageBytes = imageBytes;
        if (gZornGptBackupLba != 0 &&
            imageBytes <= (kZornData27RelFirst - 1024ULL) * 4096ULL) {
            gZornDataGeometryReady = true;
        }
        ok = true;
    } while (false);
    IOFree(scratch, kDataMax);
    return ok;
}

} // namespace

class ZornUfsBlock27 : public IOBlockStorageDevice {
    OSDeclareDefaultStructors(ZornUfsBlock27)
    char windowName[32] = {};
    uint64_t absoluteLba = 0;
    uint64_t bytes = 0;
    IOLock *windowLock = nullptr;
    uint8_t *bounce = nullptr;
    vm_offset_t verifiedStorage = 0;
    vm_size_t verifiedStorageBytes = 0;
    struct vr_view verified = {};
    bool online = false;

public:
    bool configure(const RootItem &win, const RootLayout27 &layout);
    bool authenticatesVolume(const char *uuid, uint8_t *manifestDigest) const;
    bool start(IOService *provider) override;
    void free() override;
    IOReturn doEjectMedia() override { return kIOReturnUnsupported; }
    IOReturn doFormatMedia(UInt64) override { return kIOReturnNotWritable; }
    UInt32 doGetFormatCapacities(UInt64 *, UInt32) const override { return 0; }
    char *getVendorString() override { return const_cast<char *>("Zorn"); }
    char *getProductString() override { return windowName; }
    char *getRevisionString() override { return const_cast<char *>("27.0"); }
    char *getAdditionalDeviceInfoString() override {
        return const_cast<char *>("Verified read-only unixnu64 window on SM8650 UFS");
    }
    IOReturn reportBlockSize(UInt64 *value) override { *value = 512; return kIOReturnSuccess; }
    IOReturn reportEjectability(bool *value) override { *value = false; return kIOReturnSuccess; }
    IOReturn reportMaxValidBlock(UInt64 *value) override { *value = bytes / 512 - 1; return kIOReturnSuccess; }
    IOReturn reportMediaState(bool *present, bool *changed) override {
        *present = online;
        if (changed) {
            *changed = false;
        }
        return kIOReturnSuccess;
    }
    IOReturn reportRemovability(bool *value) override { *value = false; return kIOReturnSuccess; }
    IOReturn reportWriteProtection(bool *value) override { *value = true; return kIOReturnSuccess; }
    IOReturn doSynchronizeCache() override { return online ? kIOReturnSuccess : kIOReturnNotReady; }
    IOReturn doSynchronize(UInt64, UInt64, IOOptionBits) override { return doSynchronizeCache(); }
    IOReturn getWriteCacheState(bool *value) override { *value = false; return kIOReturnSuccess; }
    IOReturn setWriteCacheState(bool) override { return kIOReturnUnsupported; }
    IOReturn doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 block, UInt64 count,
                              IOStorageAttributes *attributes, IOStorageCompletion *completion) override;
};

OSDefineMetaClassAndStructors(ZornUfsBlock27, IOBlockStorageDevice)

bool ZornUfsBlock27::configure(const RootItem &win, const RootLayout27 &layout)
{
    strlcpy(windowName, win.name, sizeof(windowName));
    absoluteLba = layout.partFirst + win.offset / 4096ULL;
    bytes = win.size;
    windowLock = IOLockAlloc();
    bounce = static_cast<uint8_t *>(IOMalloc(kDataMax));
    if (!windowLock || !bounce) {
        return false;
    }

    // Match the unique signed policy whose declared image_bytes equals this window.
    const uint8_t *manifest = nullptr;
    uint64_t manifestBytes = 0;
    for (uint64_t i = 0; i < verified_root_policy_count; ++i) {
        const NativeVerifiedBlockPolicy &p = verified_root_policies[i];
        if (!p.manifest || p.manifestBytes < VR_HEADER_BYTES + VR_SIGNATURE_BYTES) {
            continue;
        }
        uint64_t declared = le64(p.manifest + 24);
        if (declared != bytes) {
            continue;
        }
        if (manifest) {
            printf("[ZORN27] ufs: duplicate policy for %s\n", windowName);
            return false;
        }
        manifest = p.manifest;
        manifestBytes = p.manifestBytes;
    }
    if (!manifest) {
        printf("[ZORN27] ufs: no policy matching %s (%llu B)\n", windowName, (unsigned long long)bytes);
        return false;
    }

    const uint64_t blockCount = (bytes + 4095ULL) / 4096ULL;
    const uint64_t hashTableBytes = blockCount * 32ULL;
    const uint64_t fullEnvelopeBytes = VR_HEADER_BYTES + VR_SIGNATURE_BYTES + hashTableBytes;
    const bool headerOnly = (manifestBytes == VR_HEADER_BYTES + VR_SIGNATURE_BYTES);

    const RootItem *vrootObj = nullptr;
    if (headerOnly) {
        char objName[40];
        snprintf(objName, sizeof(objName), "%s.vroot", windowName);
        for (uint32_t i = 0; i < layout.objectCount; ++i) {
            if (strcmp(layout.objects[i].name, objName) == 0) {
                vrootObj = &layout.objects[i];
                break;
            }
        }
        if (!vrootObj || vrootObj->size != hashTableBytes) {
            printf("[ZORN27] ufs: missing or mismatched %s (got=%llu want=%llu)\n",
                   objName, vrootObj ? (unsigned long long)vrootObj->size : 0ULL,
                   (unsigned long long)hashTableBytes);
            return false;
        }
    } else if (manifestBytes != fullEnvelopeBytes) {
        printf("[ZORN27] ufs: unexpected full manifest size %llu != %llu\n",
               (unsigned long long)manifestBytes, (unsigned long long)fullEnvelopeBytes);
        return false;
    }

    const vm_size_t tableAlloc = round_page(static_cast<vm_size_t>(fullEnvelopeBytes));
    verifiedStorageBytes = tableAlloc + PAGE_SIZE;
    if (kmem_alloc(kernel_map, &verifiedStorage, verifiedStorageBytes,
                   static_cast<kma_flags_t>(KMA_KOBJECT | KMA_DATA),
                   VM_KERN_MEMORY_SECURITY) != KERN_SUCCESS) {
        printf("[ZORN27] ufs: kmem_alloc %llu B failed for %s\n",
               (unsigned long long)verifiedStorageBytes, windowName);
        return false;
    }

    uint8_t *dest = reinterpret_cast<uint8_t *>(verifiedStorage);
    if (headerOnly) {
        memcpy(dest, manifest, VR_HEADER_BYTES + VR_SIGNATURE_BYTES);
        uint64_t objLba = layout.partFirst + vrootObj->offset / 4096ULL;
        uint64_t remaining = hashTableBytes;
        uint64_t written = 0;
        while (remaining > 0) {
            uint32_t chunkBlocks = static_cast<uint32_t>((remaining + 4095ULL) / 4096ULL);
            if (chunkBlocks > kDataMax / 4096U) {
                chunkBlocks = kDataMax / 4096U;
            }
            if (hostRead4k(0, objLba, chunkBlocks, bounce) != kIOReturnSuccess) {
                printf("[ZORN27] ufs: failed reading %s.vroot at lba %llu\n",
                       windowName, (unsigned long long)objLba);
                return false;
            }
            uint64_t copyLen = static_cast<uint64_t>(chunkBlocks) * 4096ULL;
            if (copyLen > remaining) {
                copyLen = remaining;
            }
            memcpy(dest + VR_HEADER_BYTES + VR_SIGNATURE_BYTES + written, bounce, copyLen);
            objLba += chunkBlocks;
            written += copyLen;
            remaining -= copyLen;
        }
    } else {
        memcpy(dest, manifest, fullEnvelopeBytes);
    }

    uint8_t *keyCopy = reinterpret_cast<uint8_t *>(verifiedStorage + tableAlloc);
    memcpy(keyCopy, verified_root_key, VR_KEY_BYTES);

    if (mach_vm_protect(kernel_map, verifiedStorage, verifiedStorageBytes, TRUE, VM_PROT_READ) != KERN_SUCCESS) {
        return false;
    }
    int rc = vr_open(reinterpret_cast<const uint8_t *>(verifiedStorage), fullEnvelopeBytes,
                     keyCopy, 1, &vr_xnu_crypto, &verified);
    if (rc != VR_OK || verified.image_bytes != bytes) {
        printf("[ZORN27] ufs: vr_open failed for %s rc=%d\n", windowName, rc);
        return false;
    }
    printf("[ZORN27] ufs: verified window %s bytes=%llu blocks=%llu lba=%llu\n",
           windowName, (unsigned long long)bytes, (unsigned long long)blockCount,
           (unsigned long long)absoluteLba);
    return true;
}

bool ZornUfsBlock27::authenticatesVolume(const char *uuid, uint8_t *manifestDigest) const
{
    if (!uuid || !online || !verifiedStorage || !verified.hashes) {
        return false;
    }
    static const char hex[] = "0123456789ABCDEF";
    char expected[37];
    unsigned at = 0;
    for (unsigned i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            expected[at++] = '-';
        }
        expected[at++] = hex[verified.volume_uuid[i] >> 4];
        expected[at++] = hex[verified.volume_uuid[i] & 15];
    }
    expected[at] = 0;
    if (strcmp(uuid, expected) != 0) {
        return false;
    }
    if (manifestDigest) {
        const uint64_t envelope = VR_HEADER_BYTES + VR_SIGNATURE_BYTES + verified.block_count * 32ULL;
        SHA384_CTX context;
        SHA384_Init(&context);
        SHA384_Update(&context, reinterpret_cast<const void *>(verifiedStorage), envelope);
        SHA384_Final(manifestDigest, &context);
    }
    return true;
}

bool ZornUfsBlock27::start(IOService *provider)
{
    if (!bounce || !windowLock || !verifiedStorage || !IOBlockStorageDevice::start(provider)) {
        return false;
    }
    if (OSSharedPtr<OSDictionary> proto = OSDictionary::withCapacity(1)) {
        if (OSSharedPtr<OSString> loc = OSString::withCString(kIOPropertyInternalKey)) {
            proto->setObject(kIOPropertyPhysicalInterconnectLocationKey, loc.get());
        }
        setProperty(kIOPropertyProtocolCharacteristicsKey, proto.get());
    }
    if (OSSharedPtr<OSDictionary> chars = OSDictionary::withCapacity(1)) {
        if (OSSharedPtr<OSString> med = OSString::withCString(kIOPropertyMediumTypeSolidStateKey)) {
            chars->setObject(kIOPropertyMediumTypeKey, med.get());
        }
        setProperty(kIOPropertyDeviceCharacteristicsKey, chars.get());
    }
    online = true;
    registerService();
    return true;
}

void ZornUfsBlock27::free()
{
    if (verifiedStorage) {
        kmem_free(kernel_map, verifiedStorage, verifiedStorageBytes);
        verifiedStorage = 0;
        verifiedStorageBytes = 0;
    }
    if (bounce) {
        IOFree(bounce, kDataMax);
        bounce = nullptr;
    }
    if (windowLock) {
        IOLockFree(windowLock);
        windowLock = nullptr;
    }
    IOBlockStorageDevice::free();
}

IOReturn ZornUfsBlock27::doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 block, UInt64 count,
                                          IOStorageAttributes *, IOStorageCompletion *completion)
{
    if (!buffer || !completion || !completion->action || !count ||
        block >= bytes / 512ULL || count > bytes / 512ULL - block ||
        buffer->getLength() < count * 512ULL) {
        return kIOReturnBadArgument;
    }
    if (buffer->getDirection() != kIODirectionIn) {
        return kIOReturnNotWritable;
    }
    if (!online) {
        return kIOReturnNotReady;
    }

    const uint64_t reqStart = block * 512ULL;
    const uint64_t reqLen = count * 512ULL;
    const uint64_t reqEnd = reqStart + reqLen;
    const uint64_t firstBlk = reqStart / 4096ULL;
    const uint64_t endBlk = (reqEnd + 4095ULL) / 4096ULL;

    IOReturn status = kIOReturnSuccess;
    uint64_t copiedTotal = 0;

    IOLockLock(windowLock);
    for (uint64_t cur = firstBlk; cur < endBlk;) {
        uint32_t batch = static_cast<uint32_t>(endBlk - cur);
        if (batch > kDataMax / 4096U) {
            batch = kDataMax / 4096U;
        }
        status = hostRead4k(0, absoluteLba + cur, batch, bounce);
        if (status != kIOReturnSuccess) {
            __atomic_fetch_add(&native_ufs_block_failures, 1, __ATOMIC_RELAXED);
            break;
        }
        for (uint32_t i = 0; i < batch; ++i) {
            const uint64_t blkIdx = cur + i;
            const uint64_t blkOff = blkIdx * 4096ULL;
            const size_t validLen = (bytes - blkOff < 4096ULL) ? static_cast<size_t>(bytes - blkOff) : 4096U;
            const uint8_t *blkPtr = bounce + static_cast<size_t>(i) * 4096U;
            if (vr_verify_block(&verified, blkIdx, blkPtr, validLen, &vr_xnu_crypto) != VR_OK) {
                __atomic_fetch_add(&native_ufs_integrity_failures, 1, __ATOMIC_RELAXED);
                status = kIOReturnNotPrivileged;
                break;
            }
            __atomic_fetch_add(&native_ufs_verified_blocks, 1, __ATOMIC_RELAXED);

            const uint64_t copyBegin = (blkOff < reqStart) ? reqStart : blkOff;
            const uint64_t copyEnd = (blkOff + 4096ULL > reqEnd) ? reqEnd : (blkOff + 4096ULL);
            if (copyEnd > copyBegin) {
                const uint64_t outOff = copyBegin - reqStart;
                const uint64_t inOff = copyBegin - blkOff;
                const uint64_t len = copyEnd - copyBegin;
                if (buffer->writeBytes(outOff, blkPtr + inOff, len) != len) {
                    status = kIOReturnIOError;
                    break;
                }
                copiedTotal += len;
            }
        }
        if (status != kIOReturnSuccess) {
            break;
        }
        cur += batch;
    }
    IOLockUnlock(windowLock);

    if (status == kIOReturnSuccess) {
        __atomic_fetch_add(&native_ufs_block_reads, 1, __ATOMIC_RELAXED);
    }
    completion->action(completion->target, completion->parameter, status, copiedTotal);
    return kIOReturnSuccess;
}

extern "C" int native_ufs_block_authenticates(IOService *provider, const char *uuid, uint8_t *digest)
{
    ZornUfsBlock27 *block = OSDynamicCast(ZornUfsBlock27, provider);
    if (!block) {
        return -1;
    }
    return block->authenticatesVolume(uuid, digest) ? 1 : 0;
}

static IOReturn zornDataWrite27(uint64_t rel, uint32_t blocks, const void *src, bool fua)
{
    if (!gZornDataOpened || gZornDataMode != 2 || !gHost.ready || gHost.poisoned ||
        !src || !zornDataRange27(rel, blocks)) {
        return kIOReturnNotPermitted;
    }
    const uint32_t lba = static_cast<uint32_t>(kZornData27First + rel);
    IOLockLock(gHost.lock);
    IOReturn result = kIOReturnNotReady;
    if (gHost.ready && !gHost.poisoned) {
        memcpy(gHost.virt + kDataOffset, src, blocks * 4096U);
        uint8_t cdb[10] = {
            0x2a, static_cast<uint8_t>(fua ? 0x08 : 0x00),
            static_cast<uint8_t>(lba >> 24), static_cast<uint8_t>(lba >> 16),
            static_cast<uint8_t>(lba >> 8), static_cast<uint8_t>(lba),
            0, static_cast<uint8_t>(blocks >> 8), static_cast<uint8_t>(blocks), 0
        };
        uint32_t scsi = 0;
        result = hostScsiDir(0, cdb, 10, 1, blocks * 4096U, 2000000, &scsi);
    }
    IOLockUnlock(gHost.lock);
    return result;
}

static unsigned zornGptCheckInner(void)
{
    if (!gZornDataGeometryReady || !gHost.ready || gHost.poisoned) {
        return 1;
    }
    uint8_t *header = gZornGptBuf;
    uint8_t *entries = gZornGptBuf + 4096;
    if (hostRead4k(0, 1, 1, header) != kIOReturnSuccess ||
        le32(header + 16) != gZornGptHeaderCrc ||
        crc32Ieee(header, 92, true) != gZornGptHeaderCrc ||
        memcmp(header + 56, gZornGptDiskGuid, 16) != 0 ||
        le64(header + 32) != gZornGptBackupLba ||
        le64(header + 72) != 2 || le32(header + 84) != 128 ||
        le32(header + 80) * 128ULL != gZornGptEntryBytes) {
        return 2;
    }
    const uint32_t blocks = gZornGptEntryBytes / 4096U;
    if (!blocks || blocks > 8 || hostRead4k(0, 2, blocks, entries) != kIOReturnSuccess ||
        crc32Ieee(entries, gZornGptEntryBytes) != gZornGptEntriesCrc) {
        return 3;
    }
    if (hostRead4k(0, gZornGptBackupLba, 1, header) != kIOReturnSuccess ||
        le64(header + 24) != gZornGptBackupLba || le64(header + 32) != 1 ||
        memcmp(header + 56, gZornGptDiskGuid, 16) != 0 ||
        le32(header + 84) != 128 || le32(header + 80) * 128ULL != gZornGptEntryBytes ||
        crc32Ieee(header, 92, true) != le32(header + 16) ||
        le32(header + 88) != gZornGptEntriesCrc) {
        return 4;
    }
    const uint64_t at = le64(header + 72);
    if (at < 2 || at >= gZornGptBackupLba || blocks > gZornGptBackupLba - at ||
        hostRead4k(0, at, blocks, entries) != kIOReturnSuccess ||
        crc32Ieee(entries, gZornGptEntryBytes) != gZornGptEntriesCrc) {
        return 5;
    }
    return 0;
}

extern "C" unsigned native_ufs_store_mode(void)
{
    return gZornDataGeometryReady ? gZornDataMode : 0;
}

extern "C" unsigned native_ufs_store_gpt_check(void)
{
    if (!__sync_bool_compare_and_swap(&gZornGptBusy, 0, 1)) {
        return 6;
    }
    unsigned rc = zornGptCheckInner();
    __sync_lock_release(&gZornGptBusy);
    return rc;
}

extern "C" int native_ufs_store_open(uint64_t blocks, uint64_t *first, const char **why)
{
    if (first) {
        *first = 0;
    }
    if (!gZornDataMode || !gZornDataGeometryReady || gZornDataOpened) {
        if (why) *why = "disabled or unverified geometry";
        return 0;
    }
    if (blocks != kZornData27WindowBlocks) {
        if (why) *why = "window block count mismatch (expected 8 GiB SHNGDATA)";
        return 0;
    }
    if (native_ufs_store_gpt_check() != 0) {
        if (why) *why = "GPT consistency check failed";
        return 0;
    }
    gZornDataOpened = true;
    if (first) {
        *first = kZornData27First;
    }
    if (why) {
        *why = "ok";
    }
    printf("[ZORN27] store: opened unixnu64 Data mode=%u first_lba=%llu blocks=%llu\n",
           gZornDataMode, (unsigned long long)kZornData27First,
           (unsigned long long)kZornData27WindowBlocks);
    return 1;
}

extern "C" int native_ufs_store_read(uint64_t rel, uint32_t blocks, void *dst)
{
    if (!gZornDataOpened || !dst || !blocks || rel >= kZornData27WindowBlocks ||
        blocks > kZornData27WindowBlocks - rel) {
        return 0;
    }
    uint8_t *out = static_cast<uint8_t *>(dst);
    while (blocks) {
        uint32_t n = blocks > 32 ? 32 : blocks;
        if (hostRead4k(0, kZornData27First + rel, n, out) != kIOReturnSuccess) {
            return 0;
        }
        rel += n;
        blocks -= n;
        out += static_cast<size_t>(n) * 4096U;
    }
    return 1;
}

struct NativeUfsStoreRun27 { uint64_t rel; uint32_t blocks; void *dst; };
extern "C" int native_ufs_store_readv(const NativeUfsStoreRun27 *runs, uint32_t count)
{
    if (!runs) {
        return 0;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (!native_ufs_store_read(runs[i].rel, runs[i].blocks, runs[i].dst)) {
            return 0;
        }
    }
    return 1;
}

extern "C" int native_ufs_store_write(uint64_t rel, uint32_t blocks, const void *src)
{
    if (!gZornDataOpened || gZornDataMode != 2 || !src || !blocks ||
        rel >= kZornData27WindowBlocks || blocks > kZornData27WindowBlocks - rel) {
        return 0;
    }
    const uint8_t *in = static_cast<const uint8_t *>(src);
    while (blocks) {
        uint32_t n = blocks > 32 ? 32 : blocks;
        if (zornDataWrite27(rel, n, in, true) != kIOReturnSuccess) {
            return 0;
        }
        rel += n;
        blocks -= n;
        in += static_cast<size_t>(n) * 4096U;
    }
    return 1;
}

extern "C" int native_ufs_store_write_cached(uint64_t rel, uint32_t blocks, const void *src)
{
    if (!gZornDataOpened || gZornDataMode != 2 || !src || !blocks ||
        rel >= kZornData27WindowBlocks || blocks > kZornData27WindowBlocks - rel) {
        return 0;
    }
    const uint8_t *in = static_cast<const uint8_t *>(src);
    while (blocks) {
        uint32_t n = blocks > 32 ? 32 : blocks;
        if (zornDataWrite27(rel, n, in, false) != kIOReturnSuccess) {
            return 0;
        }
        rel += n;
        blocks -= n;
        in += static_cast<size_t>(n) * 4096U;
    }
    return 1;
}

extern "C" int native_ufs_store_sync(void)
{
    if (!gZornDataOpened || gZornDataMode != 2 || !gHost.ready || gHost.poisoned) {
        return 0;
    }
    IOLockLock(gHost.lock);
    uint8_t cdb[10] = {0x35};
    uint32_t scsi = 0;
    IOReturn result = hostScsiDir(0, cdb, 10, 0, 0, 2000000, &scsi);
    IOLockUnlock(gHost.lock);
    return result == kIOReturnSuccess ? 1 : 0;
}

extern "C" bool zorn_ufs27_start(IOService *provider)
{
    unsigned persistMode = 0;
    if (PE_parse_boot_argn("data-persist", &persistMode, sizeof(persistMode)) &&
        (persistMode == 1 || persistMode == 2)) {
        gZornDataMode = persistMode;
    } else {
        gZornDataMode = 0;
    }
    const char *why = "unknown";
    if (!hostBringUp(&why)) {
        printf("[ZORN27] ufs: bring-up failed: %s (hcs=0x%x hce=0x%x ocs=0x%x scsi=0x%x)\n",
               why, gRootDiagnostic.hcs, gRootDiagnostic.hce, gRootDiagnostic.ocs, gRootDiagnostic.scsi);
        return false;
    }
    printf("[ZORN27] ufs: SM8650 host ready (cap=0x%x ver=0x%x dma=0x%llx)\n",
           gRootDiagnostic.cap, gRootDiagnostic.version, (unsigned long long)gHost.phys);

    RootLayout27 layout = {};
    if (!parseGptAndManifest(&layout, &why)) {
        printf("[ZORN27] ufs: GPT/SHNGROOT parse failed: %s\n", why);
        return false;
    }
    printf("[ZORN27] ufs: SHNGROOT ok image=%llu B windows=%u objects=%u data_mode=%u geom=%d\n",
           (unsigned long long)layout.imageBytes, layout.windowCount, layout.objectCount,
           gZornDataMode, gZornDataGeometryReady ? 1 : 0);

    for (uint32_t i = 0; i < layout.windowCount; ++i) {
        ZornUfsBlock27 *dev = new ZornUfsBlock27;
        if (!dev) {
            return false;
        }
        if (!dev->init(nullptr) || !dev->configure(layout.windows[i], layout)) {
            dev->release();
            return false;
        }
        dev->setName(layout.windows[i].name);
        if (!dev->attach(provider)) {
            dev->release();
            return false;
        }
        if (!dev->start(provider)) {
            dev->detach(provider);
            dev->release();
            return false;
        }
        __atomic_fetch_add(&native_ufs_blocks_published, 1, __ATOMIC_RELAXED);
    }
    return native_ufs_blocks_published > 0;
}
