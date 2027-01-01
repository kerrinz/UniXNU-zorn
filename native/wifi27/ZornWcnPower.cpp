// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornWcnPower.h"
#include "BootResetCore.h"
#include "QcomRpmh.h"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <sys/errno.h>
#include <string.h>

namespace {
struct Window {
    IOMemoryMap *map;
    volatile uint32_t *va;
};

static bool mapWindow(Window &w, uint64_t base, uint64_t size) {
    IODeviceMemory *mem = IODeviceMemory::withRange(base, size);
    w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (mem) mem->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}

static void release(Window &w) {
    if (w.map) w.map->release();
    w = {};
}

constexpr uint64_t kSpmiCore    = 0x0c400000ull;
constexpr uint64_t kSpmiCnfg    = 0x0c42d000ull;
constexpr uint64_t kSpmiObs     = 0x0c440000ull;
constexpr uint64_t kSpmiChn     = 0x0c500000ull;
constexpr uint32_t kSleepClkPpid = 0x0bau;

constexpr uint64_t kRscDrv      = 0x17a20000ull;
constexpr uint32_t kRscTcs      = 0xd00u;
constexpr uint64_t kCmdDb       = 0x81c60000ull;
constexpr uint64_t kCmdDbSize   = 0x20000ull;

static void enableSleepClock() {
    Window core{}, cnfg{}, obs{}, chn{};
    if (!mapWindow(core, kSpmiCore, 0x3000) || !mapWindow(cnfg, kSpmiCnfg, 0x4000)) {
        release(core); release(cnfg); return;
    }
    br_arbiter arb{};
    arb.core = core.va; arb.cnfg = cnfg.va; arb.ee = 0;
    const uint32_t apids = core.va[BR_FEATURES / 4] & BR_FEATURES_APIDS_MASK;
    if (apids && apids <= 1024u &&
        mapWindow(obs, kSpmiObs, ((uint64_t)BR_OBS_APID_STRIDE * apids + 0xfffu) & ~0xfffull) &&
        mapWindow(chn, kSpmiChn, (uint64_t)BR_CHNL_APID_STRIDE * apids)) {
        int found = -1, owner = -1;
        for (uint32_t i = 0; i < apids; ++i) {
            const uint32_t m = core.va[(BR_APID_MAP + 4u * i) / 4];
            if (!m || ((m >> 8) & 0xfffu) != kSleepClkPpid) continue;
            const int o = (int)(cnfg.va[(BR_CNFG_OWNER + 4u * i) / 4] & 7u);
            if (found < 0 || o == 0) { found = (int)i; owner = o; }
        }
        if (found >= 0 && owner == 0) {
            uint8_t mode = 0, src = 0, en = 0;
            (void)br_read8(obs.va, &arb, found, 0x40, &mode);
            (void)br_read8(obs.va, &arb, found, 0x44, &src);
            (void)br_read8(obs.va, &arb, found, 0x46, &en);
            if (!((en & 0x80u) && (mode & 3u) == 1u && (src & 0xfu) == 2u)) {
                (void)br_write8(chn.va, found, 0x42, 5);
                (void)br_write8(chn.va, found, 0x41, 0);
                (void)br_write8(chn.va, found, 0x44, 2);
                (void)br_write8(chn.va, found, 0x40, 1);
                (void)br_write8(chn.va, found, 0x46, 0x80);
            }
            IOLog("[ZORN27] wcn: sleepclk apid=%d own=%d pre=%02x/%02x/%02x\n", found, owner, mode, src, en);
        } else {
            IOLog("[ZORN27] wcn: sleepclk skip apid=%d own=%d apids=%u\n", found, owner, apids);
        }
    }
    release(chn); release(obs); release(cnfg); release(core);
}

static bool powerRails() {
    uint8_t *db = static_cast<uint8_t *>(IOMallocData(kCmdDbSize));
    if (!db) return false;
    Window dbw{}, rsc{};
    if (!mapWindow(dbw, kCmdDb, kCmdDbSize)) { IOFreeData(db, kCmdDbSize); return false; }
    for (uint64_t i = 0; i < kCmdDbSize; i += 4) {
        const uint32_t w = dbw.va[i / 4];
        memcpy(db + i, &w, 4);
    }
    release(dbw);
    if (!mapWindow(rsc, kRscDrv, 0x10000)) { IOFreeData(db, kCmdDbSize); return false; }
    volatile uint32_t *r = rsc.va;
    const QcomRscLayout layout = qcom_rsc_layout(r[0]);
    const unsigned tcs = 0;
    r[kRscTcs / 4] = 7u;
    __asm__ volatile("dsb sy" ::: "memory");
    auto send = [&](uint32_t addr, uint32_t val) {
        QcomRpmhWrite writes[16];
        const unsigned n = qcom_rpmh_active_request(&layout, tcs, &addr, &val, 1, writes, 16);
        for (unsigned i = 0; i < n; ++i) r[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
        __asm__ volatile("dsb sy" ::: "memory");
        IOSleep(2);
        const unsigned m = qcom_rpmh_finish(&layout, tcs, writes, 16);
        for (unsigned i = 0; i < m; ++i) r[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
    };
    struct Rail { const char *name; uint32_t mv; };
    static constexpr Rail kRails[] = {
        { "ldob15", 1800u }, { "ldoc3", 1200u }, { "smpi4", 940u },
        { "smpc2", 976u }, { "smpc3", 916u }, { "smpc6", 1864u },
        { "smpc1", 1316u }, { "ldok6", 1800u },
        { "ldoe3", 912u }, { "ldoi3", 1200u }, { "ldoi1", 880u },
    };
    uint32_t voted = 0;
    for (unsigned i = 0; i < sizeof(kRails) / sizeof(kRails[0]); ++i) {
        QcomRpmhResource res{};
        if (qcom_cmd_db_find(db, kCmdDbSize, kRails[i].name, &res) == QcomRpmhOk && res.address) {
            voted |= (1u << i);
            send(res.address + 8u, 7u);
            send(res.address, kRails[i].mv);
            send(res.address + 4u, 1u);
        }
    }
    QcomRpmhResource rfclk{};
    if (qcom_cmd_db_find(db, kCmdDbSize, "clka1", &rfclk) == QcomRpmhOk && rfclk.address) {
        send(rfclk.address + 4u, 1u);
        voted |= (1u << 17);
    }
    QcomRpmhResource bcm{};
    if (qcom_cmd_db_find(db, kCmdDbSize, "SN4", &bcm) == QcomRpmhOk && bcm.address) {
        uint32_t vote = 0x400u;
        if (bcm.level_count >= 3u) {
            const uint64_t unit = (uint64_t)bcm.levels[0] | ((uint64_t)bcm.levels[1] << 16);
            if (unit && bcm.levels[2]) {
                const uint64_t scaled = (2000000ull * bcm.levels[2] + 15ull) / 16ull;
                const uint64_t x = (scaled * 1000ull + unit - 1ull) / unit;
                vote = x < 1u ? 1u : (x > 0x3fffu ? 0x3fffu : (uint32_t)x);
            }
        }
        send(bcm.address, (1u << 30) | (1u << 29) | (vote << 14) | vote);
        voted |= (1u << 16);
    }
    IOLog("[ZORN27] wcn: rails voted=0x%x\n", voted);
    release(rsc);
    IOFreeData(db, kCmdDbSize);
    return (voted & 0x7fu) != 0;
}


IOLock *powerLock;
uint32_t refs[2], owners;

IOLock *getLock() {
    IOLock *lock = __atomic_load_n(&powerLock, __ATOMIC_ACQUIRE);
    if (lock) return lock;
    IOLock *candidate = IOLockAlloc();
    if (!candidate) return nullptr;
    if (__atomic_compare_exchange_n(&powerLock, &lock, candidate, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return candidate;
    IOLockFree(candidate);
    return lock;
}

int change(uint32_t bit, bool acquire) {
    if (bit != ZORN_WCN_WIFI && bit != ZORN_WCN_BT) return EINVAL;
    IOLock *lock = getLock();
    if (!lock) return ENOMEM;
    IOLockLock(lock);
    uint32_t &count = refs[bit - 1];
    int error = 0;
    if (acquire) {
        if (!owners) {
            enableSleepClock();
            if (!powerRails()) error = EIO;
        }
        if (count == UINT32_MAX) error = EOVERFLOW;
        if (!error) { ++count; owners |= bit; }
    } else if (!count) {
        error = EINVAL;
    } else if (!--count) {
        // Keep the board's baseline votes. SN4 and PMIC supplies have other clients.
        owners &= ~bit;
    }
    IOLockUnlock(lock);
    return error;
}
}

int zorn_wcn_power_get(uint32_t bit) { return change(bit, true); }
int zorn_wcn_power_put(uint32_t bit) { return change(bit, false); }
uint32_t zorn_wcn_power_owners(void) {
    IOLock *lock = getLock();
    if (!lock) return 0;
    IOLockLock(lock);
    uint32_t result = owners;
    IOLockUnlock(lock);
    return result;
}
