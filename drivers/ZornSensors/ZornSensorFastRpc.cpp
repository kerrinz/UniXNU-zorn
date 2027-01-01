// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from UniXNU-caihong/package/PadFastRpc.cpp (SM8650).
// Only the generated, device-local registry and a volatile overlay are visible.
#include "HoujiAdsp.h"
#include "ZornSensors.h"
#ifndef ZORN_RPC_HOST
#include "ZornSensorRegistry.h"
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <kern/clock.h>
#endif
#include <string.h>

namespace {
HoujiAdspChannel *channel;
unsigned online;
constexpr uint32_t kFastrpcAlign = 128u;
constexpr uint32_t kFastrpcPageSize = 4096u; // DSP uses 4 KiB pages even on 16 KiB host XNU
constexpr uint32_t kMaxFdList = 16u;
constexpr uint32_t kMaxCrcList = 64u;
constexpr uint32_t kSensorsPd = 2u; // ROOT_PD=0, USER_PD=1, SENSORS_PD=2
constexpr uint32_t kInitHandle = 1u;
constexpr uint32_t kAdspListenerHandle = 3u;
constexpr uint32_t kAdspListener1Handle = 7u;
constexpr uint32_t kRemotectl1Handle = 8u;
constexpr uint64_t kPdNotifyCtx = 0xABCDABCDULL;
constexpr size_t kDmaSlotBytes = 0x20000u; // 128 KiB per concurrent invoke slot (2 slots = 256 KiB)

constexpr int32_t kAeeEBadsiz = 6;
constexpr int32_t kAeeEBadParm = 2;
constexpr int32_t kAeeEUnsupported = 5;
constexpr int32_t kAeeENoSuch = 39;
constexpr int32_t kErrnoEnoent = 2;
constexpr int32_t kErrnoEbadf = 9;

constexpr uint32_t kListenerBufBytes = 32768u;
constexpr uint32_t kMaxOpenFiles = 32u;
constexpr uint32_t kMaxOpenDirs = 8u;
constexpr uint32_t kMaxRwFiles = 64u;
constexpr uint32_t kRwFileMaxBytes = 16384u;

inline uint32_t fastrpcScalars(uint32_t method, uint32_t inbufs, uint32_t outbufs)
{
    return ((method & 0x1fu) << 24) | ((inbufs & 0xffu) << 16) | ((outbufs & 0xffu) << 8);
}
inline uint32_t scMethod(uint32_t sc) { return (sc >> 24) & 0x1fu; }
inline uint32_t scInBufs(uint32_t sc) { return (sc >> 16) & 0xffu; }
inline uint32_t scOutBufs(uint32_t sc) { return (sc >> 8) & 0xffu; }
inline uint32_t scInHandles(uint32_t sc) { return (sc >> 4) & 0xfu; }
inline uint32_t scOutHandles(uint32_t sc) { return sc & 0xfu; }
inline size_t alignUp(size_t v, size_t a) { return (v + a - 1u) & ~(a - 1u); }

struct __attribute__((packed)) FastrpcMsg {
    int32_t client_id;
    int32_t tid;
    uint64_t ctx;
    uint32_t handle;
    uint32_t sc;
    uint64_t addr;
    uint64_t size;
};

struct __attribute__((packed)) FastrpcRsp {
    uint64_t ctx;
    int32_t retval;
    uint32_t pad;
};

struct FastrpcRemoteBuf {
    uint64_t pv;
    uint64_t len;
};

struct FastrpcInvokeBuf {
    uint32_t num;
    uint32_t pgidx;
};

struct FastrpcPhyPage {
    uint64_t addr;
    uint64_t size;
};

struct RpcArg {
    void *ptr;
    uint32_t len;
};

struct RwFile {
    bool used;
    char name[64];
    uint32_t size;
    uint8_t *data;
};

struct OpenFile {
    bool used;
    bool isRw;
    const uint8_t *roData;
    uint32_t roSize;
    int32_t rwIdx;
    uint32_t pos;
    bool eof;
};

struct OpenDir {
    bool used;
    uint8_t kind; // 1 = persist registry, 2 = sensor config
    uint32_t index;
};

#ifndef ZORN_RPC_HOST
void cacheClean(const void *p, size_t n)
{
    const uintptr_t a = reinterpret_cast<uintptr_t>(p) & ~63ULL;
    const uintptr_t e = (reinterpret_cast<uintptr_t>(p) + n + 63ULL) & ~63ULL;
    for (uintptr_t cur = a; cur < e; cur += 64u)
        __asm__ volatile("dc cvac, %0" :: "r"(cur) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

#endif
struct PendingCall {
    bool active;
    bool done;
    uint64_t ctx;
    int32_t retval;
};

struct FastRpcState {

    uint8_t *dmaVa = nullptr;
    uint64_t dmaDsp = 0;

#ifndef ZORN_RPC_HOST
    IOLock *lock = nullptr;
    IOSimpleLock *rxLock = nullptr;
#endif
    PendingCall pending[2]{};
    uint32_t rxMsgs = 0;
    uint32_t rxPdNotify = 0;
    uint32_t rxUnmatched = 0;
    uint32_t txMsgs = 0;
    uint32_t txFails = 0;
    uint32_t seq = 1;

    int32_t attachRc = 0;
    int32_t init2Rc = 0;
    int32_t defOpenRc = 0;
    int32_t defRegRc = 0;
    int32_t next2Rc = 0;
    uint32_t listenerHandle = 0;
    uint32_t defHandle = 0;
    uint32_t next2Mid = 6u;

    uint32_t revCalls = 0;
    uint32_t modOpens = 0;
    uint32_t fileOpens = 0;
    uint32_t fileHits = 0;
    uint32_t fileMisses = 0;
    uint32_t missLogs = 0;
    uint32_t fileReads = 0;
    uint32_t fileWrites = 0;
    uint32_t dirOpens = 0;
    uint32_t dirReads = 0;
    uint32_t statCalls = 0;
    uint32_t lastRevHandle = 0;
    uint32_t lastRevMethod = 0;
    char lastMod[32]{};
    char lastPath[64]{};
    char lastMiss[64]{};

    RwFile *rwFiles = nullptr;
    uint8_t *rwPool = nullptr;
    OpenFile files[kMaxOpenFiles]{};
    OpenDir dirs[kMaxOpenDirs]{};

    uint8_t *inBuf = nullptr;
    uint8_t *outBuf = nullptr;

};

FastRpcState gRpc;


#ifndef ZORN_RPC_HOST
void onState(void *, int up)
{
    __atomic_store_n(&online, unsigned(up), __ATOMIC_RELEASE);
    printf("[ZORN27] fastrpc: channel %s\n", up ? "open" : "closed");
    if (gRpc.lock) IOLockWakeup(gRpc.lock, &gRpc.pending, false);
}

void onRx(void *, const uint8_t *data, uint32_t len)
{
    if (!data || len < 12u || !gRpc.rxLock) return;
    FastrpcRsp rsp{};
    memcpy(&rsp, data, len >= sizeof(rsp) ? sizeof(rsp) : 12u);
    if (rsp.ctx == kPdNotifyCtx) {
        gRpc.rxPdNotify++;
        return;
    }
    IOSimpleLockLock(gRpc.rxLock);
    gRpc.rxMsgs++;
    bool matched = false;
    for (unsigned s = 0; s < 2u; ++s) {
        if (gRpc.pending[s].active && gRpc.pending[s].ctx == rsp.ctx) {
            gRpc.pending[s].retval = rsp.retval;
            gRpc.pending[s].done = true;
            matched = true;
            break;
        }
    }
    if (!matched) gRpc.rxUnmatched++;
    IOSimpleLockUnlock(gRpc.rxLock);
    if (gRpc.lock) IOLockWakeup(gRpc.lock, &gRpc.pending, false);
}

int32_t fastrpcInvoke(unsigned slot, int32_t clientId, uint32_t pd, uint32_t handle, uint32_t sc,
                      RpcArg *args, uint32_t timeoutMs)
{
    if (slot >= 2u || !channel || !gRpc.dmaVa) return -1;
    const uint32_t inbufs = scInBufs(sc);
    const uint32_t outbufs = scOutBufs(sc);
    const uint32_t nscalars = inbufs + outbufs;
    if (nscalars > 16u) return -2;

    uint8_t *slotVa = gRpc.dmaVa + slot * kDmaSlotBytes;
    const uint64_t slotDsp = gRpc.dmaDsp + slot * kDmaSlotBytes;

    const size_t metaSize = (sizeof(FastrpcRemoteBuf) + sizeof(FastrpcInvokeBuf) + sizeof(FastrpcPhyPage)) * nscalars +
                            sizeof(uint64_t) * kMaxFdList + sizeof(uint32_t) * kMaxCrcList + sizeof(uint32_t);
    size_t off = alignUp(metaSize, kFastrpcAlign);
    size_t argOffs[16]{};
    for (uint32_t i = 0; i < nscalars; ++i) {
        if (!args[i].len) continue;
        off = alignUp(off, kFastrpcAlign);
        argOffs[i] = off;
        off += args[i].len;
    }
    const size_t pktSize = alignUp(off, kFastrpcPageSize);
    if (pktSize > kDmaSlotBytes) return -3;

    memset(slotVa, 0, pktSize);
    auto *rpra = reinterpret_cast<FastrpcRemoteBuf *>(slotVa);
    auto *list = reinterpret_cast<FastrpcInvokeBuf *>(rpra + nscalars);
    auto *pages = reinterpret_cast<FastrpcPhyPage *>(list + nscalars);

    for (uint32_t i = 0; i < nscalars; ++i) {
        const uint32_t len = args[i].len;
        rpra[i].len = len;
        if (!len) {
            rpra[i].pv = 0;
            list[i].num = 0;
            list[i].pgidx = i;
            continue;
        }
        const size_t aoff = argOffs[i];
        rpra[i].pv = slotDsp + aoff;
        list[i].num = 1u;
        list[i].pgidx = i;
        const uint64_t startPg = (slotDsp + aoff) & ~static_cast<uint64_t>(kFastrpcPageSize - 1u);
        const uint64_t endPg = (slotDsp + aoff + len - 1u) & ~static_cast<uint64_t>(kFastrpcPageSize - 1u);
        pages[i].addr = startPg;
        pages[i].size = (endPg - startPg) + kFastrpcPageSize;
        if (i < inbufs && args[i].ptr) {
            memcpy(slotVa + aoff, args[i].ptr, len);
        }
    }

    cacheClean(slotVa, pktSize);

    const uint32_t seqNum = __atomic_add_fetch(&gRpc.seq, 1u, __ATOMIC_RELAXED);
    const uint64_t ctxVal = (static_cast<uint64_t>(seqNum) << 16) | (static_cast<uint64_t>(slot + 1u) << 8) | static_cast<uint64_t>(pd);
    FastrpcMsg msg{};
    msg.client_id = clientId;
    msg.tid = static_cast<int32_t>(slot + 1u);
    msg.ctx = ctxVal;
    msg.handle = handle;
    msg.sc = sc;
    msg.addr = slotDsp;
    msg.size = pktSize;

    IOSimpleLockLock(gRpc.rxLock);
    gRpc.pending[slot].ctx = ctxVal;
    gRpc.pending[slot].done = false;
    gRpc.pending[slot].retval = 0;
    gRpc.pending[slot].active = true;
    IOSimpleLockUnlock(gRpc.rxLock);

    // Retry a full transport queue. The ADSP worker handles remote intent requests.
    int sendRc = -1;
    for (unsigned attempt = 0; attempt < 200; ++attempt) {
        sendRc = houji_adsp_send(channel, &msg, sizeof(msg));
        if (sendRc == 0) break;
        if (sendRc != -1) break;
        IOSleep(5);
    }
    if (sendRc != 0) {
        IOSimpleLockLock(gRpc.rxLock);
        gRpc.pending[slot].active = false;
        IOSimpleLockUnlock(gRpc.rxLock);
        __atomic_add_fetch(&gRpc.txFails, 1u, __ATOMIC_RELAXED);
        return sendRc < 0 ? (sendRc - 10) : -4;
    }
    __atomic_add_fetch(&gRpc.txMsgs, 1u, __ATOMIC_RELAXED);

    // Bound missed wakeups, with a longer sleep for idle next2 calls.
    uint64_t deadline = 0;
    uint64_t relaxDeadline = 0;
    bool relaxed = false;
    const bool hasDeadline = (timeoutMs != 0u);
    if (hasDeadline) clock_interval_to_deadline(timeoutMs, kMillisecondScale, &deadline);
    else clock_interval_to_deadline(3000, kMillisecondScale, &relaxDeadline);

    for (;;) {
        bool got = false;
        int32_t rval = 0;
        IOSimpleLockLock(gRpc.rxLock);
        if (gRpc.pending[slot].done) {
            got = true;
            rval = gRpc.pending[slot].retval;
            gRpc.pending[slot].active = false;
            gRpc.pending[slot].done = false;
        }
        IOSimpleLockUnlock(gRpc.rxLock);
        if (got) {
            for (size_t line = 0; line < pktSize; line += 64)
                __asm__ volatile("dc ivac, %0" :: "r"(slotVa + line) : "memory");
            __asm__ volatile("dsb sy" ::: "memory");
            for (uint32_t i = inbufs; i < nscalars; ++i) {
                if (args[i].len && args[i].ptr) {
                    memcpy(args[i].ptr, slotVa + argOffs[i], args[i].len);
                }
            }
            return rval;
        }
        if (!__atomic_load_n(&online, __ATOMIC_ACQUIRE) || (hasDeadline && mach_absolute_time() >= deadline)) {
            IOSimpleLockLock(gRpc.rxLock);
            gRpc.pending[slot].active = false;
            IOSimpleLockUnlock(gRpc.rxLock);
            return -110;
        }
        if (!hasDeadline && !relaxed && mach_absolute_time() >= relaxDeadline) {
            relaxed = true;
        }
        uint64_t stepDeadline = 0;
        clock_interval_to_deadline(relaxed ? 200 : 50, kMillisecondScale, &stepDeadline);
        if (hasDeadline && stepDeadline > deadline) stepDeadline = deadline;
        IOLockLock(gRpc.lock);
        IOSimpleLockLock(gRpc.rxLock);
        const bool waiting = !gRpc.pending[slot].done;
        IOSimpleLockUnlock(gRpc.rxLock);
        if (waiting) {
            IOLockSleepDeadline(gRpc.lock, &gRpc.pending, stepDeadline, THREAD_UNINT);
        }
        IOLockUnlock(gRpc.lock);
    }
}

#endif
// ---- Virtual filesystem for sensor_pd apps_std ----
const char *pathBasename(const char *path)
{
    const char *p = path;
    for (const char *s = path; *s; ++s) {
        if (*s == '/') p = s + 1;
    }
    return p;
}

bool strContains(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return false;
    const size_t nl = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        if (strncmp(p, needle, nl) == 0) return true;
    }
    return false;
}

static const char kSocIdStr[] = "577\n";
static const char kHwPlatformStr[] = "MTP\n";
static const char kSubtypeStr[] = "0\n";
static const char kSubtypeNameStr[] = "Unknown\n";
static const char kPlatVerStr[] = "65536\n";
static const char kRevStr[] = "2.0\n";
static const char kVendorSnsRegCfg[] =
    ZORN_REG_VERSION "\n"
    "file=hw_platform=/sys/devices/soc0/hw_platform\n"
    "file=platform_subtype=/sys/devices/soc0/platform_subtype\n"
    "file=platform_subtype_id=/sys/devices/soc0/platform_subtype_id\n"
    "file=platform_version=/sys/devices/soc0/platform_version\n"
    "file=soc_id=/sys/devices/soc0/soc_id\n"
    "file=input=json.lst\n"
    "file=revision=/sys/devices/soc0/revision\n"
    "file=config=/odm/etc/sensors/config\n"
    "file=output=/mnt/vendor/persist/sensors/registry/registry\n"
    "property=persist.vendor.sensors.enable.property=/mnt/vendor/persist/sensors/registry/file1\n"
    "property=persist.vendor.sensors.enable.property1=/mnt/vendor/persist/sensors/registry/file2\n";

bool lookupTable(const SensorEntry *tbl, uint32_t count, const char *base,
                 const uint8_t *&roData, uint32_t &roSize, int64_t &mtime)
{
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        const int cmp = strcmp(tbl[mid].name, base);
        if (cmp == 0) {
            roData = kRegBlob + tbl[mid].offset;
            roSize = tbl[mid].size;
            mtime = tbl[mid].mtime;
            return true;
        }
        if (cmp < 0) lo = mid + 1u;
        else hi = mid;
    }
    return false;
}

// K80 probes the ODM path first. Both views describe the same parsed cache.
bool configPath(const char *path, bool directory)
{
    static const char *const roots[] = {
        "/odm/etc/sensors/config", "/vendor/etc/sensors/config", "/odm/etc/sensor/config"
    };
    for (const char *root : roots) {
        const size_t n = strlen(root);
        if (strncmp(path, root, n) != 0) continue;
        if (directory) return !path[n] || strcmp(path + n, "/") == 0;
        return path[n] == '/' && !strchr(path + n + 1, '/');
    }
    return false;
}

bool lookupVirtualFile(const char *path, const uint8_t *&roData, uint32_t &roSize, int32_t &rwIdx, int64_t &mtime)
{
    roData = nullptr;
    roSize = 0;
    rwIdx = -1;
    mtime = kRegEntries[0].mtime;
    if (!path || !path[0]) return false;

    if (strcmp(path, "/sys/devices/soc0/soc_id") == 0) {
        roData = reinterpret_cast<const uint8_t *>(kSocIdStr);
        roSize = sizeof(kSocIdStr) - 1u;
        return true;
    }
    if (strcmp(path, "/sys/devices/soc0/hw_platform") == 0) {
        roData = reinterpret_cast<const uint8_t *>(kHwPlatformStr);
        roSize = sizeof(kHwPlatformStr) - 1u;
        return true;
    }
    if (strcmp(path, "/sys/devices/soc0/platform_subtype_id") == 0) {
        roData = reinterpret_cast<const uint8_t *>(kSubtypeStr);
        roSize = sizeof(kSubtypeStr) - 1u;
        return true;
    }
    if (strcmp(path, "/sys/devices/soc0/platform_subtype") == 0) {
        roData = reinterpret_cast<const uint8_t *>(kSubtypeNameStr);
        roSize = sizeof(kSubtypeNameStr) - 1u;
        return true;
    }
    if (strcmp(path, "/sys/devices/soc0/platform_version") == 0) {
        roData = reinterpret_cast<const uint8_t *>(kPlatVerStr);
        roSize = sizeof(kPlatVerStr) - 1u;
        return true;
    }
    if (strcmp(path, "/sys/devices/soc0/revision") == 0) {
        roData = reinterpret_cast<const uint8_t *>(kRevStr);
        roSize = sizeof(kRevStr) - 1u;
        return true;
    }
    // Distinguish /vendor/etc/sensors/sns_reg_config from /mnt/vendor/persist/sensors/registry/registry/sns_reg_config
    if (strcmp(pathBasename(path), "sns_reg_config") == 0 && !strContains(path, "persist") && !strContains(path, "registry/registry")) {
        roData = reinterpret_cast<const uint8_t *>(kVendorSnsRegCfg);
        roSize = sizeof(kVendorSnsRegCfg) - 1u;
        return true;
    }

    const char *base = pathBasename(path);
    if (!base || !base[0]) return false;
    if (configPath(path, false) || strcmp(path, "json.lst") == 0)
        return lookupTable(kConfigEntries, kConfigCount, base, roData, roSize, mtime);

    // Check RAM overlay first
    if (gRpc.rwFiles) {
        for (uint32_t i = 0; i < kMaxRwFiles; ++i) {
            if (gRpc.rwFiles[i].used && strcmp(gRpc.rwFiles[i].name, base) == 0) {
                rwIdx = static_cast<int32_t>(i);
                return true;
            }
        }
    }

    if (lookupTable(kExtraEntries, kExtraCount, base, roData, roSize, mtime)) return true;
    return lookupTable(kRegEntries, kRegCount, base, roData, roSize, mtime);
}

int32_t openVirtualFile(const char *path, const char *mode, int32_t &fdOut)
{
    // CDC is synchronous. Keep bring-up diagnostics to one summary per 64 opens.
    if (!(gRpc.fileOpens++ % 64))
        printf("[ZORN27] fastrpc: opens=%u hits=%u reads=%u dirents=%u\n",
               gRpc.fileOpens, gRpc.fileHits, gRpc.fileReads, gRpc.dirReads);
    strlcpy(gRpc.lastPath, path ? path : "", sizeof(gRpc.lastPath));
    const bool wantWrite = (mode && (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+')));

    const uint8_t *roData = nullptr;
    uint32_t roSize = 0;
    int32_t rwIdx = -1;
    int64_t mtime = 0;
    const bool found = lookupVirtualFile(path, roData, roSize, rwIdx, mtime);

    if (!found && !wantWrite) {
        gRpc.fileMisses++;
        strlcpy(gRpc.lastMiss, path ? path : "", sizeof(gRpc.lastMiss));
        if (gRpc.missLogs < 8u) {
            printf("[ZORN27] fastrpc: miss open path=%s\n", path ? path : "(null)");
            gRpc.missLogs++;
        }
        return kErrnoEnoent;
    }
    if (found) gRpc.fileHits++;

    int32_t slot = -1;
    for (uint32_t i = 0; i < kMaxOpenFiles; ++i) {
        if (!gRpc.files[i].used) { slot = static_cast<int32_t>(i); break; }
    }
    if (slot < 0) return kAeeEBadsiz;

    auto &f = gRpc.files[slot];
    memset(&f, 0, sizeof(f));
    if (wantWrite) {
        if (rwIdx < 0 && gRpc.rwFiles) {
            const char *base = pathBasename(path);
            for (uint32_t i = 0; i < kMaxRwFiles; ++i) {
                if (!gRpc.rwFiles[i].used) {
                    rwIdx = static_cast<int32_t>(i);
                    gRpc.rwFiles[i].used = true;
                    strlcpy(gRpc.rwFiles[i].name, base, sizeof(gRpc.rwFiles[i].name));
                    gRpc.rwFiles[i].size = 0;
                    if (roData && roSize && mode && strchr(mode, 'w') == nullptr) {
                        const uint32_t cp = roSize < kRwFileMaxBytes ? roSize : kRwFileMaxBytes;
                        memcpy(gRpc.rwFiles[i].data, roData, cp);
                        gRpc.rwFiles[i].size = cp;
                    }
                    break;
                }
            }
        } else if (rwIdx >= 0 && mode && strchr(mode, 'w')) {
            gRpc.rwFiles[rwIdx].size = 0;
        }
        if (rwIdx < 0) return kAeeEBadsiz;
        f.used = true;
        f.isRw = true;
        f.rwIdx = rwIdx;
        f.pos = (f.isRw && mode && strchr(mode, 'a')) ? gRpc.rwFiles[rwIdx].size : 0u;
    } else {
        f.used = true;
        f.isRw = (rwIdx >= 0);
        f.rwIdx = rwIdx;
        f.roData = roData;
        f.roSize = roSize;
        f.pos = 0;
    }
    fdOut = slot + 1;
    return 0;
}

// ---- Listener buffer unpack/pack (exact listener_buf.h layout) ----
struct SBuf {
    uint8_t *base;
    uint8_t *cur;
    uint8_t *end;
};

void sbufAlign(SBuf &b, uintptr_t align)
{
    const uintptr_t off = static_cast<uintptr_t>(b.cur - b.base);
    const uintptr_t aligned = (off + align - 1u) & ~(align - 1u);
    b.cur = b.base + (aligned > size_t(b.end - b.base) ? size_t(b.end - b.base) : aligned);
}

bool sbufReadU32(SBuf &b, uint32_t &v)
{
    if (b.end - b.cur < 4) return false;
    memcpy(&v, b.cur, 4);
    b.cur += 4;
    return true;
}

bool sbufWriteU32(SBuf &b, uint32_t v, bool writeMem)
{
    if (writeMem) {
        if (b.end - b.cur < 4) return false;
        memcpy(b.cur, &v, 4);
    }
    b.cur += 4;
    return true;
}

struct RevArg {
    uint8_t *pv;
    uint32_t len;
};

bool terminated(const RevArg &arg)
{
    return arg.len && arg.pv && !arg.pv[arg.len - 1];
}

int32_t dispatchRemotectl(uint32_t sc, RevArg *a)
{
    const uint32_t mid = scMethod(sc);
    if (mid == 0u) { // apps_remotectl_open(name, &handle, dlErrStr, dlErrLen, &dlErr)
        if (scInBufs(sc) != 2u || scOutBufs(sc) != 2u || a[0].len < 8u || a[2].len < 8u) return kAeeEBadParm;
        if (!terminated(a[1])) return kAeeEBadParm;
        const char *name = reinterpret_cast<const char *>(a[1].pv);
        gRpc.modOpens++;
        strlcpy(gRpc.lastMod, name ? name : "", sizeof(gRpc.lastMod));
        uint32_t h = 0, dlErr = 0;
        if (name && strcmp(name, "apps_std") == 0) h = 1u;
        else if (name && strcmp(name, "apps_mem") == 0) h = 2u;
        else if (name && strcmp(name, "adspmsgd_apps") == 0) h = 3u;
        else if (name && strcmp(name, "adsp_default_listener") == 0) h = 4u;
        else { dlErr = kAeeENoSuch; }
        memcpy(a[2].pv + 0, &h, 4);
        memcpy(a[2].pv + 4, &dlErr, 4);
        if (a[3].pv && a[3].len) a[3].pv[0] = 0;
        return h ? 0 : kAeeENoSuch;
    }
    if (mid == 1u) { // apps_remotectl_close
        if (scOutBufs(sc) >= 1u && a[scInBufs(sc)].len >= 4u) {
            uint32_t z = 0;
            memcpy(a[scInBufs(sc)].pv, &z, 4);
        }
        return 0;
    }
    return kAeeEUnsupported;
}

int32_t dispatchAppsStd(uint32_t sc, RevArg *a)
{
    uint32_t mid = scMethod(sc);
    const uint32_t inB = scInBufs(sc);
    const uint32_t outB = scOutBufs(sc);
    if (mid == 31u) {
        if (inB < 1u || a[0].len < 4u) return kAeeEBadParm;
        memcpy(&mid, a[0].pv, 4);
    }
    gRpc.lastRevMethod = mid;
    if ((mid == 0 || mid == 33) && (inB < 3 || !terminated(a[1]) || !terminated(a[2]))) return kAeeEBadParm;
    if (mid == 19 && (inB < 5 || !terminated(a[3]) || !terminated(a[4]))) return kAeeEBadParm;
    if ((mid == 22 || mid == 26 || mid == 31) && (inB < 2 || !terminated(a[1]))) return kAeeEBadParm;

    switch (mid) {
    case 0u: { // fopen(name, mode, &fd)
        if (inB != 3u || outB != 1u || a[3].len < 4u) return kAeeEBadParm;
        int32_t fd = 0;
        const int32_t rc = openVirtualFile(reinterpret_cast<const char *>(a[1].pv),
                                           reinterpret_cast<const char *>(a[2].pv), fd);
        if (rc == 0) memcpy(a[3].pv, &fd, 4);
        return rc;
    }
    case 19u: { // fopen_with_env(env, delim, name, mode, &fd)
        if (inB != 5u || outB != 1u || a[5].len < 4u) return kAeeEBadParm;
        int32_t fd = 0;
        const int32_t rc = openVirtualFile(reinterpret_cast<const char *>(a[3].pv),
                                           reinterpret_cast<const char *>(a[4].pv), fd);
        if (rc == 0) memcpy(a[5].pv, &fd, 4);
        return rc;
    }
    case 2u:  // fflush
    case 3u:  // fclose
    case 11u: // rewind
    case 14u: // clearerr
    case 23u: { // fsync
        if (inB != 1u || a[0].len < 4u) return kAeeEBadParm;
        int32_t fd = 0;
        memcpy(&fd, a[0].pv, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        if (mid == 3u) gRpc.files[fd - 1].used = false;
        else if (mid == 11u) { gRpc.files[fd - 1].pos = 0; gRpc.files[fd - 1].eof = false; }
        else if (mid == 14u) gRpc.files[fd - 1].eof = false;
        return 0;
    }
    case 4u: { // fread(fd, buf, bufLen, &bytesRead, &bEOF)
        if (inB != 1u || outB != 2u || a[0].len < 8u || a[1].len < 8u) return kAeeEBadParm;
        int32_t fd = 0;
        uint32_t reqLen = 0;
        memcpy(&fd, a[0].pv, 4);
        memcpy(&reqLen, a[0].pv + 4, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        auto &f = gRpc.files[fd - 1];
        const uint8_t *src = f.isRw ? gRpc.rwFiles[f.rwIdx].data : f.roData;
        const uint32_t sz = f.isRw ? gRpc.rwFiles[f.rwIdx].size : f.roSize;
        if (reqLen > a[2].len) reqLen = a[2].len;
        uint32_t avail = (f.pos < sz) ? (sz - f.pos) : 0u;
        uint32_t n = reqLen < avail ? reqLen : avail;
        if (n && src && a[2].pv) memcpy(a[2].pv, src + f.pos, n);
        f.pos += n;
        int32_t eof = (n < reqLen) ? 1 : 0;
        if (eof) f.eof = true;
        int32_t nread = static_cast<int32_t>(n);
        memcpy(a[1].pv + 0, &nread, 4);
        memcpy(a[1].pv + 4, &eof, 4);
        gRpc.fileReads++;
        return 0;
    }
    case 5u: { // fwrite(fd, buf, bufLen, &bytesWritten, &bEOF)
        if (inB != 2u || outB != 1u || a[0].len < 8u || a[2].len < 8u) return kAeeEBadParm;
        int32_t fd = 0;
        uint32_t wlen = 0;
        memcpy(&fd, a[0].pv, 4);
        memcpy(&wlen, a[0].pv + 4, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        auto &f = gRpc.files[fd - 1];
        if (wlen > a[1].len) wlen = a[1].len;
        if (f.isRw && f.rwIdx >= 0 && gRpc.rwFiles) {
            auto &rw = gRpc.rwFiles[f.rwIdx];
            if (f.pos < kRwFileMaxBytes) {
                uint32_t cp = (f.pos + wlen <= kRwFileMaxBytes) ? wlen : (kRwFileMaxBytes - f.pos);
                if (cp && a[1].pv) memcpy(rw.data + f.pos, a[1].pv, cp);
                f.pos += cp;
                if (f.pos > rw.size) rw.size = f.pos;
            }
        }
        int32_t written = static_cast<int32_t>(wlen);
        int32_t eof = 0;
        memcpy(a[2].pv + 0, &written, 4);
        memcpy(a[2].pv + 4, &eof, 4);
        gRpc.fileWrites++;
        return 0;
    }
    case 8u:  // ftell(fd, &pos)
    case 12u: // feof(fd, &bEOF)
    case 13u: { // ferror(fd, &err)
        if (inB != 1u || outB != 1u || a[0].len < 4u || a[1].len < 4u) return kAeeEBadParm;
        int32_t fd = 0;
        memcpy(&fd, a[0].pv, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        int32_t val = (mid == 8u) ? static_cast<int32_t>(gRpc.files[fd - 1].pos)
                    : (mid == 12u ? (gRpc.files[fd - 1].eof ? 1 : 0) : 0);
        memcpy(a[1].pv, &val, 4);
        return 0;
    }
    case 9u: { // fseek(fd, offset, whence)
        if (inB != 1u || a[0].len < 12u) return kAeeEBadParm;
        int32_t fd = 0, off = 0, whence = 0;
        memcpy(&fd, a[0].pv + 0, 4);
        memcpy(&off, a[0].pv + 4, 4);
        memcpy(&whence, a[0].pv + 8, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        auto &f = gRpc.files[fd - 1];
        const int64_t sz = f.isRw ? gRpc.rwFiles[f.rwIdx].size : f.roSize;
        int64_t np = (whence == 0) ? off : ((whence == 1) ? (static_cast<int64_t>(f.pos) + off) : (sz + off));
        if (np < 0) np = 0;
        if (np > sz) np = sz;
        f.pos = static_cast<uint32_t>(np);
        f.eof = false;
        return 0;
    }
    case 10u: { // flen(fd, &len64)
        if (inB != 1u || outB != 1u || a[0].len < 4u || a[1].len < 8u) return kAeeEBadParm;
        int32_t fd = 0;
        memcpy(&fd, a[0].pv, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        const auto &f = gRpc.files[fd - 1];
        uint64_t sz = f.isRw ? gRpc.rwFiles[f.rwIdx].size : f.roSize;
        memcpy(a[1].pv, &sz, 8);
        return 0;
    }
    case 15u: // print_string
    case 24u: // fremove
    case 29u: // mkdir
    case 30u: // rmdir
        return 0;
    case 16u: { // getenv(name, val, valLen, &valLenReq)
        if (inB != 2u || outB != 2u || a[2].len < 4u) return kAeeEBadParm;
        uint32_t z = 0;
        memcpy(a[2].pv, &z, 4);
        return kErrnoEnoent;
    }
    case 20u: { // fgets(fd, buf, bufLen, &bEOF)
        if (inB != 1u || outB != 2u || a[0].len < 8u || a[1].len < 4u) return kAeeEBadParm;
        int32_t fd = 0;
        uint32_t reqLen = 0;
        memcpy(&fd, a[0].pv, 4);
        memcpy(&reqLen, a[0].pv + 4, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        auto &f = gRpc.files[fd - 1];
        const uint8_t *src = f.isRw ? gRpc.rwFiles[f.rwIdx].data : f.roData;
        const uint32_t sz = f.isRw ? gRpc.rwFiles[f.rwIdx].size : f.roSize;
        if (reqLen > a[2].len) reqLen = a[2].len;
        uint32_t n = 0;
        while (reqLen > 1u && n + 1u < reqLen && f.pos < sz) {
            uint8_t c = src[f.pos++];
            a[2].pv[n++] = c;
            if (c == '\n') break;
        }
        if (reqLen > 0u && a[2].pv) a[2].pv[n] = 0;
        int32_t eof = (n == 0u && f.pos >= sz) ? 1 : 0;
        if (eof) f.eof = true;
        memcpy(a[1].pv, &eof, 4);
        return 0;
    }
    case 22u: { // fileExists(path, &exists)
        if (inB != 2u || outB != 1u || a[2].len < 1u) return kAeeEBadParm;
        const char *path = reinterpret_cast<const char *>(a[1].pv);
        const uint8_t *ro = nullptr;
        uint32_t roSz = 0;
        int32_t rwIdx = -1;
        int64_t mt = 0;
        uint8_t ex = lookupVirtualFile(path, ro, roSz, rwIdx, mt) ? 1u : 0u;
        a[2].pv[0] = ex;
        return 0;
    }
    case 26u: { // opendir(name, &dir)
        if (inB != 2u || outB != 1u || a[2].len < 8u) return kAeeEBadParm;
        const char *path = reinterpret_cast<const char *>(a[1].pv);
        gRpc.dirOpens++;
        strlcpy(gRpc.lastPath, path ? path : "", sizeof(gRpc.lastPath));
        int32_t slot = -1;
        for (uint32_t i = 0; i < kMaxOpenDirs; ++i) {
            if (!gRpc.dirs[i].used) { slot = static_cast<int32_t>(i); break; }
        }
        if (slot < 0) return kAeeEBadsiz;
        gRpc.dirs[slot].used = true;
        if (path && strContains(path, "registry") && !strContains(path, "config")) gRpc.dirs[slot].kind = 1u;
        else if (path && configPath(path, true)) gRpc.dirs[slot].kind = 2u;
        else gRpc.dirs[slot].kind = 0u;
        gRpc.dirs[slot].index = 0;
        uint64_t h = static_cast<uint64_t>(slot + 1);
        memcpy(a[2].pv, &h, 8);
        return 0;
    }
    case 27u: { // closedir(&dir)
        if (inB != 1u || a[0].len < 8u) return kAeeEBadParm;
        uint64_t h = 0;
        memcpy(&h, a[0].pv, 8);
        if (h >= 1u && h <= kMaxOpenDirs) gRpc.dirs[h - 1u].used = false;
        return 0;
    }
    case 28u: { // readdir(&dir, &dirent(260), &bEOF(4))
        if (inB != 1u || outB != 1u || a[0].len < 8u || a[1].len < 264u) return kAeeEBadParm;
        uint64_t h = 0;
        memcpy(&h, a[0].pv, 8);
        if (h < 1u || h > kMaxOpenDirs || !gRpc.dirs[h - 1u].used) return kErrnoEbadf;
        auto &d = gRpc.dirs[h - 1u];
        memset(a[1].pv, 0, 264u);
        int32_t eof = 1;
        if (d.kind == 1u && d.index < kRegCount) {
            int32_t ino = static_cast<int32_t>(d.index + 10u);
            memcpy(a[1].pv, &ino, 4);
            strlcpy(reinterpret_cast<char *>(a[1].pv + 4), kRegEntries[d.index].name, 255u);
            d.index++;
            eof = 0;
            gRpc.dirReads++;
        } else if (d.kind == 2u && d.index < kConfigCount) {
            const int32_t ino = static_cast<int32_t>(d.index + 500u);
            memcpy(a[1].pv, &ino, 4);
            strlcpy(reinterpret_cast<char *>(a[1].pv + 4), kConfigEntries[d.index++].name, 255u);
            eof = 0;
            gRpc.dirReads++;
        }
        memcpy(a[1].pv + 260, &eof, 4);
        return 0;
    }
    case 31u: { // stat(name, &apps_std_STAT(96))
        if (inB != 2u || outB != 1u || a[2].len < 96u) return kAeeEBadParm;
        const char *path = reinterpret_cast<const char *>(a[1].pv);
        gRpc.statCalls++;
        strlcpy(gRpc.lastPath, path ? path : "", sizeof(gRpc.lastPath));
        const uint8_t *ro = nullptr;
        uint32_t roSz = 0;
        int32_t rwIdx = -1;
        int64_t mt = kRegEntries[0].mtime;
        const char *bn = path ? pathBasename(path) : "";
        const bool isDir = (path && ((strContains(path, "/registry") && strcmp(bn, "registry") == 0) ||
                                     configPath(path, true)));
        if (!isDir && !lookupVirtualFile(path, ro, roSz, rwIdx, mt)) {
            strlcpy(gRpc.lastMiss, path ? path : "", sizeof(gRpc.lastMiss));
            if (gRpc.missLogs < 8u) {
                printf("[ZORN27] fastrpc: miss stat path=%s\n", path ? path : "(null)");
                gRpc.missLogs++;
            }
            return kErrnoEnoent;
        }
        struct {
            uint64_t tsz, dev, ino;
            uint32_t mode, nlink;
            uint64_t rdev, size;
            int64_t atime, atimensec, mtime, mtimensec, ctime, ctimensec;
        } st{};
        static_assert(sizeof(st) == 96u, "apps_std_STAT ABI");
        st.tsz = sizeof(st);
        st.ino = 1u;
        st.mode = isDir ? 0040755u : 0100644u;
        st.nlink = 1u;
        st.size = isDir ? 4096u : (rwIdx >= 0 ? gRpc.rwFiles[rwIdx].size : roSz);
        st.atime = st.mtime = st.ctime = mt;
        if (strcmp(bn, "json.lst") == 0)
            printf("[ZORN27] fastrpc: manifest stat bytes=%u dirs=%u dirents=%u\n",
                   roSz, gRpc.dirOpens, gRpc.dirReads);
        memcpy(a[2].pv, &st, 96u);
        return 0;
    }
    case 32u: { // ftrunc(fd, pos) — extended method: a[0] = { mid(32), fd, pos }
        if (inB != 1u || a[0].len < 12u) return kAeeEBadParm;
        int32_t fd = 0;
        uint32_t newLen = 0;
        memcpy(&fd, a[0].pv + 4, 4);
        memcpy(&newLen, a[0].pv + 8, 4);
        if (fd < 1 || fd > static_cast<int32_t>(kMaxOpenFiles) || !gRpc.files[fd - 1].used) return kErrnoEbadf;
        auto &f = gRpc.files[fd - 1];
        if (f.isRw && f.rwIdx >= 0 && gRpc.rwFiles) {
            if (newLen > kRwFileMaxBytes) newLen = kRwFileMaxBytes;
            gRpc.rwFiles[f.rwIdx].size = newLen;
            if (f.pos > newLen) f.pos = newLen;
        }
        return 0;
    }
    case 33u: { // frename(oldname, newname)
        if (inB != 3u) return kAeeEBadParm;
        const char *oldBase = pathBasename(reinterpret_cast<const char *>(a[1].pv));
        const char *newBase = pathBasename(reinterpret_cast<const char *>(a[2].pv));
        if (gRpc.rwFiles && oldBase && newBase && oldBase[0] && newBase[0]) {
            // Remove any existing RAM file with newBase
            for (uint32_t i = 0; i < kMaxRwFiles; ++i) {
                if (gRpc.rwFiles[i].used && strcmp(gRpc.rwFiles[i].name, newBase) == 0 &&
                    strcmp(oldBase, newBase) != 0) {
                    gRpc.rwFiles[i].used = false;
                }
            }
            for (uint32_t i = 0; i < kMaxRwFiles; ++i) {
                if (gRpc.rwFiles[i].used && strcmp(gRpc.rwFiles[i].name, oldBase) == 0) {
                    strlcpy(gRpc.rwFiles[i].name, newBase, sizeof(gRpc.rwFiles[i].name));
                    break;
                }
            }
        }
        return 0;
    }
    default:
        return kAeeEUnsupported;
    }
}
#ifndef ZORN_RPC_HOST

// Helper thread running on DMA slot 1 while listener thread serves next2() on slot 0:
// opens "adsp_default_listener" and calls register() so sensorspd routes all apps_std
// reverse-RPC requests to our in-kernel sscrpcd session.
void defaultListenerRegThread(void *, wait_result_t)
{
    thread_set_thread_name(current_thread(), "zorn-fastrpc-reg");
    IOSleep(100); // let slot 0 enter next2() first

    static const char kDefName[] = "adsp_default_listener";
    uint32_t openIn0[2] = { static_cast<uint32_t>(sizeof(kDefName)), 64u };
    uint32_t openOut0[2]{};
    char dlErrStr[64]{};
    RpcArg openArgs[4] = {
        { openIn0, sizeof(openIn0) },
        { const_cast<char *>(kDefName), static_cast<uint32_t>(sizeof(kDefName)) },
        { openOut0, sizeof(openOut0) },
        { dlErrStr, sizeof(dlErrStr) },
    };
    // Try remotectl1_open1 (static handle 8, method 2) first, fallback to remotectl_open (handle 0, method 0)
    int32_t rc = fastrpcInvoke(1u, 1, kSensorsPd, kRemotectl1Handle, fastrpcScalars(2u, 2u, 2u), openArgs, 5000u);
    if (rc != -110 && (rc != 0 || openOut0[1] != 0u)) {
        memset(openOut0, 0, sizeof(openOut0));
        rc = fastrpcInvoke(1u, 1, kSensorsPd, 0u, fastrpcScalars(0u, 2u, 2u), openArgs, 5000u);
    }
    gRpc.defOpenRc = (rc == 0 && openOut0[1] != 0u) ? static_cast<int32_t>(openOut0[1]) : rc;
    if (rc == 0 && openOut0[1] == 0u && openOut0[0] != 0u) {
        gRpc.defHandle = openOut0[0];
        // adsp_default_listener_register() = method 0, 0 in, 0 out
        gRpc.defRegRc = fastrpcInvoke(1u, 1, kSensorsPd, gRpc.defHandle, fastrpcScalars(0u, 0u, 0u), nullptr, 5000u);
    }
    if (gRpc.defHandle && !gRpc.defRegRc)
        printf("[ZORN27] fastrpc: listener registered pd=2 files=%u\n", kRegCount);
    else printf("[ZORN27] fastrpc: listener error open=%d register=%d\n", gRpc.defOpenRc, gRpc.defRegRc);
    thread_terminate(current_thread());
}

void runListener()
{
    thread_set_thread_name(current_thread(), "zorn-fastrpc");
    // Wait up to 30s for GLINK "fastrpcglink-apps-dsp" channel to come up
    for (unsigned i = 0; i < 600 && !__atomic_load_n(&online, __ATOMIC_ACQUIRE); ++i) {
        IOSleep(50);
    }
    if (!__atomic_load_n(&online, __ATOMIC_ACQUIRE)) {
        printf("[ZORN27] fastrpc: error stage=-3 attach=%d init=%d next=%d\n", gRpc.attachRc, gRpc.init2Rc, gRpc.next2Rc);
        return;
    }

    // 1. FASTRPC_INIT_ATTACH_SNS (pd = SENSORS_PD = 2, kernel client_id = 0, arg0 = client_id 1)
    int32_t attachCid = 1;
    RpcArg attachArgs[1] = { { &attachCid, sizeof(attachCid) } };
    gRpc.attachRc = fastrpcInvoke(0u, 0, kSensorsPd, kInitHandle, fastrpcScalars(0u, 1u, 0u), attachArgs, 5000u);
    if (gRpc.attachRc != 0) {
        printf("[ZORN27] fastrpc: error stage=-4 attach=%d init=%d next=%d\n", gRpc.attachRc, gRpc.init2Rc, gRpc.next2Rc);
        return;
    }

    // 2. Call static adsp_listener1_init2() (handle=7, mid=5) directly; fallback to adsp_listener_init2() (handle=3, mid=3).
    // Note: adsp_listener / adsp_listener1 are built-in static handles on DSP — never remotectl_open them!
    gRpc.init2Rc = fastrpcInvoke(0u, 1, kSensorsPd, kAdspListener1Handle, fastrpcScalars(5u, 0u, 0u), nullptr, 5000u);
    if (gRpc.init2Rc == 0) {
        gRpc.listenerHandle = kAdspListener1Handle;
        gRpc.next2Mid = 6u;
    } else if (gRpc.init2Rc == -110) {
        printf("[ZORN27] fastrpc: init transport error=%d\n", gRpc.init2Rc); return;
    } else {
        gRpc.init2Rc = fastrpcInvoke(0u, 1, kSensorsPd, kAdspListenerHandle, fastrpcScalars(3u, 0u, 0u), nullptr, 5000u);
        if (gRpc.init2Rc != 0) {
            printf("[ZORN27] fastrpc: error stage=-6 attach=%d init=%d next=%d\n", gRpc.attachRc, gRpc.init2Rc, gRpc.next2Rc);
            return;
        }
        gRpc.listenerHandle = kAdspListenerHandle;
        gRpc.next2Mid = 4u;
    }

    // 3. Spawn default-listener registration on slot 1 concurrently with our next2() reverse-RPC loop on slot 0
    thread_t regTh = THREAD_NULL;
    if (kernel_thread_start(defaultListenerRegThread, nullptr, &regTh) == KERN_SUCCESS)
        thread_deallocate(regTh);
    else { printf("[ZORN27] fastrpc: registration thread failed\n"); return; }

    // 4. Reverse-RPC listener loop: adsp_listener1_next2 (mid 6) or adsp_listener_next2 (mid 4), 2 in, 2 out
    unsigned errors = 0;
    uint32_t ctx = 0;
    int32_t result = 0;
    uint32_t outBufsLen = 0;
    for (;;) {
        uint32_t primIn[4] = { ctx, static_cast<uint32_t>(result), outBufsLen, kListenerBufBytes };
        uint32_t primOut[4]{};
        RpcArg nextArgs[4] = {
            { primIn, sizeof(primIn) },
            { gRpc.outBuf, outBufsLen },
            { primOut, sizeof(primOut) },
            { gRpc.inBuf, kListenerBufBytes },
        };
        const int32_t rc = fastrpcInvoke(0u, 1, kSensorsPd, gRpc.listenerHandle,
                                         fastrpcScalars(gRpc.next2Mid, 2u, 2u), nextArgs, 0u);
        gRpc.next2Rc = rc;
        if (rc != 0) {
            printf("[ZORN27] fastrpc: error stage=-7 attach=%d init=%d next=%d\n", gRpc.attachRc, gRpc.init2Rc, gRpc.next2Rc);
            return;
        }
        gRpc.revCalls++;
        ctx = primOut[0];
        const uint32_t revHandle = primOut[1];
        const uint32_t revSc = primOut[2];
        const uint32_t inBufsLenReq = primOut[3];
        gRpc.lastRevHandle = revHandle;

        if (inBufsLenReq > kListenerBufBytes || scInHandles(revSc) + scOutHandles(revSc) > 0u) {
            result = kAeeEBadParm;
            outBufsLen = 0;
            continue;
        }
        const uint32_t nIn = scInBufs(revSc);
        const uint32_t nOut = scOutBufs(revSc);
        if (nIn + nOut > 16u) {
            result = kAeeEBadParm;
            outBufsLen = 0;
            continue;
        }

        RevArg rargs[16]{};
        SBuf ib{ gRpc.inBuf, gRpc.inBuf, gRpc.inBuf + inBufsLenReq };
        bool ok = true;
        for (uint32_t i = 0; i < nIn; ++i) {
            uint32_t l = 0;
            if (!sbufReadU32(ib, l)) { ok = false; break; }
            rargs[i].len = l;
            if (l) {
                sbufAlign(ib, 8u);
                if (l > size_t(ib.end - ib.cur)) { ok = false; break; }
                rargs[i].pv = ib.cur;
                ib.cur += l;
            }
        }
        for (uint32_t i = 0; ok && i < nOut; ++i) {
            uint32_t l = 0;
            if (!sbufReadU32(ib, l)) { ok = false; break; }
            rargs[nIn + i].len = l;
        }
        if (!ok) {
            result = kAeeEBadParm;
            outBufsLen = 0;
            continue;
        }

        // Pack output buffer headers & reserve output pointers inside gRpc.outBuf
        SBuf ob{ gRpc.outBuf, gRpc.outBuf, gRpc.outBuf + kListenerBufBytes };
        for (uint32_t i = 0; i < nOut; ++i) {
            const uint32_t l = rargs[nIn + i].len;
            if (!sbufWriteU32(ob, l, true)) { ok = false; break; }
            if (l) {
                sbufAlign(ob, 8u);
                if (l > size_t(ob.end - ob.cur)) { ok = false; break; }
                rargs[nIn + i].pv = ob.cur;
                memset(ob.cur, 0, l);
                ob.cur += l;
            }
        }
        if (!ok) {
            result = kAeeEBadsiz;
            outBufsLen = 0;
            continue;
        }
        outBufsLen = static_cast<uint32_t>(ob.cur - ob.base);

        if (revHandle == 0u) {
            result = dispatchRemotectl(revSc, rargs);
        } else if (revHandle == 1u) {
            result = dispatchAppsStd(revSc, rargs);
        } else if (revHandle == 3u) {
            result = 0; // adspmsgd_apps no-op log sink
        } else {
            result = kAeeEUnsupported;
        }

        if (result && errors++ < 16)
            printf("[ZORN27] fastrpc: reverse handle=%u method=%u error=%d\n",
                   revHandle, gRpc.lastRevMethod, result);
        if (result != 0) outBufsLen = 0;
    }
}

void fastrpcThread(void *, wait_result_t)
{
    runListener();
    thread_terminate(current_thread());
}
#endif
} // namespace

#ifndef ZORN_RPC_HOST
void zorn_rpc_register(void)
{
    gRpc.lock = IOLockAlloc();
    gRpc.rxLock = IOSimpleLockAlloc();
    gRpc.rwFiles = IONewZero(RwFile, kMaxRwFiles);
    gRpc.rwPool = IONewZero(uint8_t, kMaxRwFiles * kRwFileMaxBytes);
    if (gRpc.rwFiles && gRpc.rwPool) {
        for (uint32_t i = 0; i < kMaxRwFiles; ++i) {
            gRpc.rwFiles[i].data = gRpc.rwPool + i * kRwFileMaxBytes;
        }
    } else {
        gRpc.rwFiles = nullptr;
    }
    gRpc.inBuf = IONewZero(uint8_t, kListenerBufBytes);
    gRpc.outBuf = IONewZero(uint8_t, kListenerBufBytes);
    if (!gRpc.lock || !gRpc.rxLock || !gRpc.inBuf || !gRpc.outBuf) {
        printf("[ZORN27] fastrpc: allocation failed\n");
        return;
    }
    const HoujiAdspClient client = {onState, onRx};
    channel = houji_adsp_channel("fastrpcglink-apps-dsp", 128, 16, 0, &client, nullptr);
    if (!channel) printf("[ZORN27] fastrpc: channel registration failed\n");
}

void zorn_rpc_start(uint8_t *dma, uint64_t dsp)
{
    if (!channel) return;
    gRpc.dmaVa = dma;
    gRpc.dmaDsp = dsp;
    thread_t th = THREAD_NULL;
    if (kernel_thread_start(fastrpcThread, nullptr, &th) == KERN_SUCCESS)
        thread_deallocate(th);
    else printf("[ZORN27] fastrpc: worker start failed\n");
}
#endif
