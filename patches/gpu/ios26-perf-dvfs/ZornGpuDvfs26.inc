// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <pexpert/pexpert.h>

extern "C" int zorn26_direct_dcvs_ready(void *hfi);
extern "C" bool zorn26_wait_persistent_start_gpu(unsigned timeoutMs);
extern "C" int zorn26_host_ring_ready(void *hfi);
extern "C" int zorn26_host_ring_query_ab(void *hfi, uint32_t *supportedOut);
extern "C" int zorn26_host_ring_init_xo(void *hfi, uint64_t *busyOut, uint32_t *xoModeOut);
extern "C" int zorn26_host_ring_sample(void *hfi, uint64_t *busyOut, uint32_t *xoValidOut,
    uint32_t *outstandingOut, uint32_t *appOobOut);
extern "C" int zorn26_host_ring_dcvs_vote(void *hfi, uint32_t gpuVote, uint32_t encodedBw, uint32_t diag[4]);
extern "C" int zorn26_tsens_cpu_deci_c(void);
extern "C" int zorn26_tsens_gpu_deci_c(void);
extern "C" unsigned zorn26_tsens_valid_flag(void);
extern "C" uint64_t houji_dvfs_touch_time(void);
extern "C" bool zorn26_ft3683_trace313(uint32_t (&out)[12]);
extern "C" volatile uint64_t zorn_direct_submit_cost[12];
extern "C" volatile uint32_t zorn_touch_active_contacts;

namespace ZornGpuDvfs26 {

constexpr int ThermalTripDeciC = 860;
constexpr int ThermalCoolDeciC = 820;
constexpr int ThermalHardDeciC = 960;

struct Config {
    uint32_t numLevels;
    uint32_t khz[16];
    uint32_t busFreq[16];
    uint32_t busMax;
    uint32_t ddrCount;
    uint32_t ddrKbps[16];
    uint32_t initLevel;
    uint32_t initBus;
    uint32_t initAb;
    bool abSupported;
    ZornGen7DirectHfi26 *transport;
};

struct GovernorState {
    uint32_t status;
    uint32_t numLevels;
    uint32_t khz[16];
    uint32_t curLevel;
    uint32_t capLevel;
    uint32_t curBus;
    uint32_t curAb;
    uint32_t busyPermille;
    uint32_t peakBusyPermille;
    uint32_t filtered;
    uint32_t lowCount;
    uint32_t quietCount;
    uint32_t reason;
    uint32_t changes;
    uint32_t failed;
    uint32_t busySkips;
    uint32_t xoMode;
    uint32_t lastErr;
    unsigned thermalCoolTicks;
    bool thermalReady;
    bool thermalLimited;
    bool filteredReady;
};

static Config gConfig{};
static GovernorState gState{};
static uint32_t gWorkerStarted = 0;
static uint64_t gLastDisplayWaitUs = 0;
static uint64_t gPendingDisplayWait = 0;
static uint32_t gGovernorArmed = 0;
static uint32_t gEarlyWakes = 0;

static bool waitForDemand(bool eligible, unsigned intervalMs, uint64_t previousAbs)
{
    if (!eligible) {
        IOSleep(intervalMs);
        return false;
    }
    uint64_t deadline = 0;
    clock_interval_to_deadline(intervalMs, kMillisecondScale, &deadline);
    if (assert_wait_deadline(event_t(&gGovernorArmed), THREAD_UNINT, deadline) != THREAD_WAITING)
        return false;
    __atomic_store_n(&gGovernorArmed, 1u, __ATOMIC_SEQ_CST);
    bool early = true;
    if (__atomic_load_n(&gPendingDisplayWait, __ATOMIC_SEQ_CST))
        clear_wait(current_thread(), THREAD_AWAKENED);
    else
        early = (thread_block(THREAD_CONTINUE_NULL) == THREAD_AWAKENED);
    __atomic_store_n(&gGovernorArmed, 0u, __ATOMIC_RELEASE);
    if (!early || mach_absolute_time() >= deadline) return false;
    uint64_t minimum = 0;
    nanoseconds_to_absolutetime(2000000ULL, &minimum);
    const uint64_t nowAbs = mach_absolute_time();
    if (nowAbs > previousAbs && (nowAbs - previousAbs) < minimum) {
        if (assert_wait_deadline(event_t(&gPendingDisplayWait), THREAD_UNINT, previousAbs + minimum) == THREAD_WAITING)
            thread_block(THREAD_CONTINUE_NULL);
    }
    __atomic_add_fetch(&gEarlyWakes, 1u, __ATOMIC_RELAXED);
    return true;
}

static inline uint32_t levelAtLeast(uint64_t needKhz, uint32_t cap)
{
    uint32_t lvl = 1;
    while (lvl < cap && gState.khz[lvl] < needKhz) ++lvl;
    return lvl;
}

static inline uint32_t chooseThermalCap(uint32_t levels, bool valid, int deciC)
{
    if (!levels) return 1;
    if (!valid) {
        gState.capLevel = 1;
        gState.thermalCoolTicks = 0;
        gState.thermalLimited = true;
        return 1;
    }
    if (!gState.thermalReady) {
        gState.thermalReady = true;
        gState.capLevel = (!gState.thermalLimited && deciC < ThermalTripDeciC) ? levels : 1;
    }
    if (!gState.capLevel) gState.capLevel = 1;
    if (gState.capLevel > levels) gState.capLevel = levels;
    if (deciC >= ThermalHardDeciC) {
        gState.capLevel = 1;
        gState.thermalCoolTicks = 0;
    } else if (deciC >= ThermalTripDeciC) {
        if (gState.capLevel > 1) --gState.capLevel;
        gState.thermalCoolTicks = 0;
    } else if (deciC < ThermalCoolDeciC) {
        if (++gState.thermalCoolTicks >= 5) {
            if (gState.capLevel < levels) ++gState.capLevel;
            gState.thermalCoolTicks = 0;
        }
    } else {
        gState.thermalCoolTicks = 0;
    }
    return gState.capLevel;
}

static inline uint32_t chooseLevel(uint32_t cur, uint32_t cap, uint32_t busy,
    bool active, bool touched, bool wake, bool touchWake, bool displayWait, uint32_t queued)
{
    if (busy > 1000) busy = 1000;
    if (!gState.filteredReady) {
        gState.filteredReady = true;
        gState.filtered = busy;
    } else {
        gState.filtered = (gState.filtered * 3u + busy) / 4u;
    }
    if (cur > cap) {
        gState.lowCount = 0;
        gState.reason = 6;
        return cap;
    }
    const uint32_t load = (busy > gState.filtered) ? busy : gState.filtered;
    uint64_t need = uint64_t(gState.khz[cur]) * load / 500u;
    if (busy >= 650u)
        need = 903000u;
    else if (busy >= 500u && need < 770000u)
        need = 770000u;
    if (queued >= 2u && busy >= 450u)
        need = 903000u;
    uint32_t want = levelAtLeast(need, cap);
    uint32_t floorLvl = 1;
    gState.reason = 1;
    if (touched && (active || queued > 0 || displayWait)) {
        const uint32_t tKhz = (busy >= 450u) ? 903000u : 770000u;
        floorLvl = levelAtLeast(tKhz, cap);
        gState.reason = 2;
    }
    if (displayWait && (active || queued > 0)) {
        const uint32_t dwKhz = (busy >= 450u) ? 903000u : 770000u;
        const uint32_t dwFloor = levelAtLeast(dwKhz, cap);
        if (dwFloor > floorLvl) {
            floorLvl = dwFloor;
            gState.reason = 8;
        }
    }
    if (touchWake) {
        const uint32_t twFloor = levelAtLeast(770000u, cap);
        if (twFloor > floorLvl) floorLvl = twFloor;
        gState.reason = 7;
    }
    if (wake) {
        const uint32_t wakeFloor = levelAtLeast(680000u, cap);
        if (wakeFloor > floorLvl) floorLvl = wakeFloor;
        gState.reason = 3;
    }
    if (active || queued > 0) {
        const uint32_t activeFloor = levelAtLeast(578000u, cap);
        if (activeFloor > floorLvl) floorLvl = activeFloor;
    }
    if (want < floorLvl) want = floorLvl;
    if (!active && queued == 0 && !wake && !touchWake) {
        if (++gState.quietCount >= 20) {
            want = 1;
            gState.reason = 4;
        }
    } else {
        gState.quietCount = 0;
    }
    if (want > cur) {
        gState.lowCount = 0;
        return want;
    }
    if (want == cur) {
        gState.lowCount = 0;
        return cur;
    }
    if (++gState.lowCount < 20) return cur;
    gState.lowCount = 0;
    return (want + 1u < cur) ? (cur - 1u) : want;
}

static uint64_t uptimeUs()
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000ULL;
}

static void worker(void *, wait_result_t)
{
    thread_set_thread_name(current_thread(), "zorn-gpu-dvfs");
    uint32_t enabled = 1;
    PE_parse_boot_argn("zorn_gpu_dvfs", &enabled, sizeof(enabled));
    if (!enabled) {
        __atomic_store_n(&gState.status, 0u, __ATOMIC_RELEASE);
        return;
    }

    const auto &cfg = gConfig;
    auto *hfi = cfg.transport;
    const uint32_t count = cfg.numLevels;
    if (!hfi || !count || count > 15 || !cfg.ddrCount || cfg.ddrCount > 16) {
        __atomic_store_n(&gState.status, 3u, __ATOMIC_RELEASE);
        return;
    }

    __atomic_store_n(&gState.status, 4u, __ATOMIC_RELEASE);
    while (!zorn26_direct_dcvs_ready(hfi) ||
           !zorn26_host_ring_ready(hfi) ||
           !zorn26_wait_persistent_start_gpu(0))
        IOSleep(25);

    gState.numLevels = count;
    for (uint32_t lvl = 1; lvl <= count; ++lvl)
        gState.khz[lvl] = cfg.khz[lvl];

    uint32_t maxLevel = count;
    PE_parse_boot_argn("zorn_gpu_max_lvl", &maxLevel, sizeof(maxLevel));
    if (maxLevel < 1u) maxLevel = 1u;
    if (maxLevel > count) maxLevel = count;
    gState.curLevel = (cfg.initLevel >= 1 && cfg.initLevel <= count) ? cfg.initLevel : 1u;
    gState.capLevel = maxLevel;
    gState.curBus = cfg.initBus;
    gState.curAb = cfg.initAb;

    bool abSupported = cfg.abSupported;
    for (unsigned tries = 0; tries < 10; ++tries) {
        uint32_t queried = 0;
        const int abRc = zorn26_host_ring_query_ab(hfi, &queried);
        if (abRc == 0) {
            abSupported = (queried == 1u);
            break;
        }
        if (abRc == -3) {
            gState.lastErr = 0xdead0001u;
            __atomic_store_n(&gState.status, 3u, __ATOMIC_RELEASE);
            return;
        }
        if (abRc != 1) break;
        IOSleep(20);
    }

    uint64_t lastBusy = 0;
    uint32_t xoMode = 0;
    for (unsigned tries = 0; tries < 10; ++tries) {
        const int xoRc = zorn26_host_ring_init_xo(hfi, &lastBusy, &xoMode);
        if (xoRc == 0) {
            gState.xoMode = xoMode;
            break;
        }
        if (xoRc == -3) {
            gState.lastErr = 0xdead0002u;
            __atomic_store_n(&gState.status, 3u, __ATOMIC_RELEASE);
            return;
        }
        IOSleep(20);
    }

    uint64_t lastAbs = mach_absolute_time();
    uint64_t lastUs = uptimeUs();
    uint64_t idleAtUs = lastUs;
    uint64_t wakeUntilUs = 0;
    uint64_t touchWakeUntilUs = 0;
    uint64_t ftTouchUntilUs = 0;
    uint32_t lastFtDowns = 0;
    bool haveFtBaseline = false;
    bool isIdle = true;
    uint64_t lastSubmits = __atomic_load_n(&zorn_direct_submit_cost[0], __ATOMIC_RELAXED);
    unsigned thermalDiv = 0;
    __atomic_store_n(&gState.status, 1u, __ATOMIC_RELEASE);

    for (;;) {
        const bool canRaise = gState.curLevel < (gState.capLevel ? gState.capLevel : maxLevel);
        const bool earlyWake = waitForDemand(canRaise, 20u, lastAbs);
        const uint64_t pendingDw = __atomic_exchange_n(&gPendingDisplayWait, 0ULL, __ATOMIC_ACQ_REL);
        const uint64_t nowAbs = mach_absolute_time();
        const uint64_t nowUs = uptimeUs();
        const uint64_t dtUs = nowUs > lastUs ? (nowUs - lastUs) : 0;
        if (earlyWake || pendingDw) {
            if (dtUs < 2000ULL) continue;
        } else if (dtUs < 16000ULL) {
            continue;
        }

        uint64_t curBusy = 0;
        uint32_t xoValid = 0;
        uint32_t queued = 0;
        uint32_t appOob = 0;
        const int sampleRc = zorn26_host_ring_sample(hfi, &curBusy, &xoValid, &queued, &appOob);
        if (sampleRc == -3) {
            gState.lastErr = 0xdead0003u;
            __atomic_store_n(&gState.status, 3u, __ATOMIC_RELEASE);
            return;
        }
        if (sampleRc == 1) {
            ++gState.busySkips;
            continue;
        }
        lastUs = nowUs;
        lastAbs = nowAbs;

        const uint64_t curSubmits = __atomic_load_n(&zorn_direct_submit_cost[0], __ATOMIC_RELAXED);
        const bool submitActive = (curSubmits != lastSubmits);
        lastSubmits = curSubmits;

        uint32_t busyPermille = 0;
        uint64_t busyNs = 0;
        if (gState.xoMode != 0 && xoValid) {
            const uint64_t delta = curBusy >= lastBusy ? (curBusy - lastBusy) : 0;
            lastBusy = curBusy;
            if (delta <= dtUs * 192ULL / 10ULL + 19200ULL) {
                const uint64_t dtNs = dtUs * 1000ULL;
                busyNs = delta * 625ULL / 12ULL;
                if (busyNs > dtNs) busyNs = dtNs;
                busyPermille = uint32_t(busyNs * 1000ULL / dtNs);
            }
        } else {
            busyPermille = (submitActive || queued > 0) ? 750u : 0u;
            busyNs = (submitActive || queued > 0) ? (dtUs * 750ULL) : 0ULL;
        }
        gState.busyPermille = busyPermille;
        const uint32_t prevPeak = __atomic_load_n(&gState.peakBusyPermille, __ATOMIC_RELAXED);
        if (busyPermille > prevPeak)
            __atomic_store_n(&gState.peakBusyPermille, busyPermille, __ATOMIC_RELAXED);

        const bool active = (busyNs > 0) || submitActive || (queued > 0);
        if (!active && (nowUs - idleAtUs) >= 250000ULL) isIdle = true;
        if (active && isIdle) {
            isIdle = false;
            wakeUntilUs = nowUs + 100000ULL;
        }
        if (active) idleAtUs = nowUs;

        uint32_t ftTrace[12]{};
        if (zorn26_ft3683_trace313(ftTrace)) {
            const uint32_t ftEvents = ftTrace[5] + ftTrace[6] + ftTrace[7];
            if (haveFtBaseline && ftEvents != lastFtDowns) {
                ftTouchUntilUs = nowUs + 1000000ULL;
                if (isIdle && appOob)
                    touchWakeUntilUs = nowUs + 80000ULL;
            }
            lastFtDowns = ftEvents;
            haveFtBaseline = true;
        }
        if (__atomic_load_n(&zorn_touch_active_contacts, __ATOMIC_RELAXED) > 0)
            ftTouchUntilUs = nowUs + 1000000ULL;
        bool touched = (nowUs < ftTouchUntilUs);
        if (!touched) {
            const uint64_t touchTs = houji_dvfs_touch_time();
            if (touchTs) {
                const uint64_t absNow = mach_absolute_time();
                if (absNow >= touchTs) {
                    uint64_t touchNs = 0;
                    absolutetime_to_nanoseconds(absNow - touchTs, &touchNs);
                    touched = (touchNs < 1000000000ULL);
                }
            }
        }

        uint32_t cap = gState.capLevel ? gState.capLevel : maxLevel;
        if (++thermalDiv >= 5) {
            thermalDiv = 0;
            const bool tsensOk = zorn26_tsens_valid_flag() != 0;
            const int gpuDeciC = zorn26_tsens_gpu_deci_c();
            const int cpuDeciC = zorn26_tsens_cpu_deci_c();
            const int dieDeciC = (cpuDeciC >= 900 && (cpuDeciC - 70) > gpuDeciC) ? (cpuDeciC - 70) : gpuDeciC;
            cap = chooseThermalCap(maxLevel, tsensOk, dieDeciC);
        }

        const uint64_t lastDwUs = __atomic_load_n(&gLastDisplayWaitUs, __ATOMIC_RELAXED);
        const bool displayWait = (pendingDw != 0ULL) ||
            (lastDwUs != 0ULL && nowUs >= lastDwUs && (nowUs - lastDwUs) < 150000ULL);
        const uint32_t want = chooseLevel(gState.curLevel, cap, busyPermille,
            active, touched, nowUs < wakeUntilUs, nowUs < touchWakeUntilUs, displayWait, queued);
        if (want == gState.curLevel || want < 1 || want > count) continue;

        const uint32_t rawBus = cfg.busFreq[want];
        uint32_t bus = rawBus < cfg.busMax ? rawBus : cfg.busMax;
        if (want >= 7u || displayWait || (touched && active)) {
            if (cfg.busMax > bus) bus = cfg.busMax;
        }
        if (bus < 1) bus = 1;
        if (bus >= cfg.ddrCount) bus = cfg.ddrCount - 1u;
        const uint32_t average = abSupported ? ZornGen7HostBandwidth26::freshAverageMbps(cfg.ddrKbps[bus]) : 0u;
        const uint32_t busRequest = (bus == gState.curBus) ? 0xffu : bus;
        const uint32_t abRequest = (!abSupported || average == gState.curAb || !average) ? 0xffffu : average;
        uint32_t encodedAb = 0xffff0000u;
        if (abSupported && abRequest != 0xffffu) {
            if (!ZornGen7HostBandwidth26::encodeAb(true, abRequest,
                    cfg.ddrKbps[cfg.ddrCount - 1u], encodedAb))
                encodedAb = 0xffff0000u;
        }
        const uint32_t encodedBw = busRequest | encodedAb;

        uint32_t diag[4]{};
        const int rc = zorn26_host_ring_dcvs_vote(hfi, want, encodedBw, diag);
        if (rc == 0) {
            gState.curLevel = want;
            gState.curBus = bus;
            if (abRequest != 0xffffu) gState.curAb = abRequest;
            ++gState.changes;
            gState.lowCount = 0;
        } else if (rc == 1) {
            ++gState.busySkips;
        } else if (rc == -3) {
            gState.lastErr = 0xdead0004u;
            __atomic_store_n(&gState.status, 3u, __ATOMIC_RELEASE);
            return;
        } else {
            ++gState.failed;
            gState.lastErr = (uint32_t(diag[0] & 0xffu) << 24) |
                (uint32_t(diag[1] & 0xfu) << 20) |
                (uint32_t(diag[2] & 0xfffu) << 8) |
                uint32_t(diag[3] & 0xffu);
            if (gState.failed >= 3) {
                __atomic_store_n(&gState.status, 3u, __ATOMIC_RELEASE);
                return;
            }
        }
    }
}

static void bindAndStart(const Config &cfg)
{
    uint32_t expected = 0;
    if (!cfg.transport || !cfg.numLevels ||
        !__atomic_compare_exchange_n(&gWorkerStarted, &expected, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    gConfig = cfg;
    thread_t thread = nullptr;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS && thread)
        thread_deallocate(thread);
}

} // namespace ZornGpuDvfs26

extern "C" void zorn26_gpu_dvfs_snapshot(uint32_t out[12])
{
    if (!out) return;
    const auto &st = ZornGpuDvfs26::gState;
    out[0] = __atomic_load_n(&st.status, __ATOMIC_ACQUIRE);
    out[1] = (st.curLevel >= 1 && st.curLevel <= st.numLevels) ? (st.khz[st.curLevel] / 1000u) : 0u;
    out[2] = (st.capLevel >= 1 && st.capLevel <= st.numLevels) ? (st.khz[st.capLevel] / 1000u) : 0u;
    out[3] = (st.numLevels >= 1) ? (st.khz[st.numLevels] / 1000u) : 0u;
    out[4] = st.curBus;
    out[5] = __atomic_exchange_n(&ZornGpuDvfs26::gState.peakBusyPermille, st.busyPermille, __ATOMIC_RELAXED);
    out[6] = st.changes;
    out[7] = st.failed;
    out[8] = st.busySkips;
    out[9] = st.xoMode;
    out[10] = st.reason;
    out[11] = st.lastErr;
}

extern "C" void zorn26_gpu_signal_display_wait(void)
{
    const uint64_t nowUs = ZornGpuDvfs26::uptimeUs();
    __atomic_store_n(&ZornGpuDvfs26::gLastDisplayWaitUs, nowUs, __ATOMIC_RELAXED);
    uint64_t empty = 0;
    if (__atomic_compare_exchange_n(&ZornGpuDvfs26::gPendingDisplayWait, &empty, nowUs ? nowUs : 1ULL,
            false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) &&
        __atomic_load_n(&ZornGpuDvfs26::gGovernorArmed, __ATOMIC_SEQ_CST)) {
        thread_wakeup(event_t(&ZornGpuDvfs26::gGovernorArmed));
    }
}
