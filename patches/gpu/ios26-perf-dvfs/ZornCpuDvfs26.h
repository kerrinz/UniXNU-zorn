// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornEpssCap443.h"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

extern "C" uint64_t houji_cpu_idle_mach(int cpu);
extern "C" uint64_t houji_dvfs_touch_time(void);
extern "C" bool zorn26_ft3683_trace313(uint32_t (&out)[12]);
extern "C" volatile uint64_t zorn_direct_submit_cost[12];
extern "C" volatile uint32_t zorn_fb_coh_skips;
extern "C" volatile uint32_t zorn_touch_active_contacts;

namespace ZornCpuDvfs26 {

constexpr unsigned DomainCount = ZornEpssCap443::DomainCount;
constexpr unsigned CoreCount = 8;
constexpr unsigned CpuDomain[CoreCount] = {0, 0, 3, 3, 3, 1, 1, 2};
constexpr int ThermalTripDeciC = 840;
constexpr int ThermalCoolDeciC = 790;
constexpr int ThermalHardDeciC = 920;

struct ThermalState {
    unsigned cap;
    unsigned coolTicks;
    unsigned hotTicks;
    bool ready;
    bool limited;
};

struct DomainState {
    OSPtr<IOMemoryMap> map;
    uintptr_t vaddr;
    uint32_t khz[ZornEpssCap443::MaxRows];
    unsigned rows;
    unsigned votes;
    unsigned cur;
    unsigned lowCount;
    unsigned quietCount;
    unsigned loadPermille;
    unsigned stateMHz;
    unsigned reqMHz;
    unsigned changes;
    unsigned throttled;
    bool bad;
    ThermalState thermal;
};

static DomainState gDomains[DomainCount];
static int gTsensCpuDeciC = 0;
static int gTsensGpuDeciC = 0;
static int gFilteredCpuDeciC = 0;
static bool gFilteredCpuReady = false;
static uint32_t gTsensValid = 0;
static uint32_t gStatus = 0;
static bool gStarted = false;

static inline unsigned softThermalFloorCap(const uint32_t *khz, unsigned levels, unsigned domainIdx)
{
    if (!levels) return 1;
    const uint32_t minKhz = (domainIdx == 0) ? 1300000u : (domainIdx == 2 ? 1400000u : 1200000u);
    unsigned idx = 0;
    while (idx + 1 < levels && khz[idx] < minKhz) ++idx;
    return idx + 1u;
}

static inline unsigned chooseThermalCap(ThermalState &state, const uint32_t *khz, unsigned levels,
    unsigned domainIdx, bool valid, int rawDeciC, int filteredDeciC)
{
    if (!levels) return 1;
    if (!valid) {
        state.cap = 1;
        state.coolTicks = 0;
        state.hotTicks = 0;
        state.limited = true;
        return 1;
    }
    if (!state.ready) {
        state.ready = true;
        state.cap = (!state.limited && rawDeciC < ThermalHardDeciC) ? levels : 1;
    }
    if (!state.cap) state.cap = 1;
    if (state.cap > levels) state.cap = levels;
    const unsigned softMin = softThermalFloorCap(khz, levels, domainIdx);
    const bool isLittle = (domainIdx == 0);
    if (rawDeciC >= ThermalHardDeciC) {
        state.cap = 1;
        state.coolTicks = 0;
        state.hotTicks = 0;
    } else if (filteredDeciC >= ThermalTripDeciC + 40) {
        const unsigned step = isLittle ? 1u : 2u;
        const unsigned next = state.cap > step ? (state.cap - step) : softMin;
        state.cap = next < softMin ? softMin : next;
        state.coolTicks = 0;
        state.hotTicks = 0;
    } else if (filteredDeciC >= ThermalTripDeciC) {
        state.coolTicks = 0;
        if (!isLittle || (++state.hotTicks >= 2u)) {
            state.hotTicks = 0;
            if (state.cap > softMin) --state.cap;
        }
    } else if (filteredDeciC < ThermalCoolDeciC) {
        state.hotTicks = 0;
        if (state.cap < softMin) {
            state.cap = softMin;
            state.coolTicks = 0;
        } else if (++state.coolTicks >= 2u) {
            if (state.cap < levels) ++state.cap;
            state.coolTicks = 0;
        }
    } else {
        state.coolTicks = 0;
        state.hotTicks = 0;
        if (state.cap < softMin) state.cap = softMin;
    }
    return state.cap;
}

static inline unsigned interactiveFloor(const uint32_t *khz, unsigned count,
    unsigned busy, unsigned domainIdx, bool touch, bool framing, unsigned &quiet)
{
    if (!count) return 0;
    quiet = busy < 100 ? (quiet < 12 ? quiet + 1 : 12) : 0;
    const bool active = quiet < 12;
    const bool prime = (domainIdx == 2);
    const bool performance = (domainIdx != 0);
    unsigned pct = 0;
    if (framing && active) {
        pct = prime ? 85 : (performance ? 75 : 55);
    }
    if (performance && touch) {
        const unsigned touchPct = prime ? 85 : 75;
        if (touchPct > pct) pct = touchPct;
    }
    unsigned floorIdx = 0;
    while (floorIdx + 1 < count && uint64_t(khz[floorIdx]) * 100 < uint64_t(khz[count - 1]) * pct)
        ++floorIdx;
    return floorIdx;
}

static inline unsigned chooseIndex(const uint32_t *khz, unsigned count, unsigned cur,
    unsigned busy, unsigned floorIdx, unsigned &low)
{
    if (!count) return 0;
    if (cur >= count) cur = count - 1;
    if (floorIdx >= count) floorIdx = count - 1;
    if (busy > 1000) busy = 1000;
    unsigned want = count - 1;
    if (busy < 900) {
        const uint64_t need = uint64_t(khz[cur]) * busy * 125 / 100000;
        want = floorIdx;
        while (want + 1 < count && khz[want] < need) ++want;
    }
    if (want > cur) {
        low = 0;
        return want;
    }
    if (want == cur) {
        low = 0;
        return cur;
    }
    if (++low < 4) return cur;
    low = 0;
    return want;
}

static inline uint32_t readReg(const DomainState &dom, unsigned offset)
{
    return ml_io_read32(dom.vaddr + offset);
}

static bool writeVote(DomainState &dom, unsigned index)
{
    if (!dom.vaddr || index >= dom.rows || !(readReg(dom, ZornEpssCap443::Enabled) & 1u))
        return false;
    for (unsigned core = 0; core < dom.votes; ++core)
        ml_io_write32(dom.vaddr + ZornEpssCap443::VoteRegister(core), index);
    __asm__ volatile("dsb sy" ::: "memory");
    for (unsigned core = 0; core < dom.votes; ++core) {
        if (readReg(dom, ZornEpssCap443::VoteRegister(core)) != index)
            return false;
    }
    dom.cur = index;
    dom.reqMHz = dom.khz[index] / 1000u;
    ++dom.changes;
    return true;
}

static bool initDomains()
{
    for (unsigned idx = 0; idx < DomainCount; ++idx) {
        const auto &spec = ZornEpssCap443::Domains[idx];
        auto &dom = gDomains[idx];
        dom = {};
        auto device = IODeviceMemory::withRange(spec.base, ZornEpssCap443::WindowSize);
        if (!device) return false;
        dom.map = device->map(kIOMapAnywhere | kIOMapInhibitCache);
        if (!dom.map) return false;
        dom.vaddr = dom.map->getVirtualAddress();
        if (!dom.vaddr) return false;
        const uint32_t enabled = readReg(dom, ZornEpssCap443::Enabled);
        if (!(enabled & 1u)) return false;
        const uint32_t dcvsCtrl = readReg(dom, ZornEpssCap443::DcvsControl);
        dom.votes = (dcvsCtrl & 1u) ? spec.cores : 1u;
        if (spec.rows < 2 || spec.rows >= ZornEpssCap443::MaxRows) return false;
        for (unsigned row = 0; row <= spec.rows; ++row) {
            const uint32_t raw = readReg(dom, ZornEpssCap443::FrequencyLut + 4u * row);
            if (!(raw >> 30)) return false;
            const unsigned expected = spec.table[row < spec.rows ? row : row - 1];
            if (ZornEpssCap443::FrequencyL(raw) != expected) return false;
            if (row < spec.rows) dom.khz[row] = expected * 19200u;
        }
        dom.rows = spec.rows;
        uint32_t initial = readReg(dom, ZornEpssCap443::PerfRequest);
        if (initial >= dom.rows) initial = dom.rows - 1;
        dom.cur = initial;
        dom.reqMHz = dom.khz[dom.cur] / 1000u;
        const uint32_t st = readReg(dom, ZornEpssCap443::DomainState);
        dom.stateMHz = ZornEpssCap443::FrequencyL(st) * 19200u / 1000u;
        dom.thermal.cap = dom.rows;
    }
    return true;
}

static uint64_t packObserved()
{
    uint64_t packed = 0;
    for (unsigned idx = 0; idx < DomainCount; ++idx) {
        const auto &dom = gDomains[idx];
        if (!dom.vaddr || !dom.rows) continue;
        const uint32_t st = readReg(dom, ZornEpssCap443::DomainState);
        const unsigned reqIdx = dom.cur < dom.rows ? dom.cur : (dom.rows - 1);
        const unsigned reqL = ZornEpssCap443::Domains[idx].table[reqIdx];
        packed |= uint64_t(reqL | (ZornEpssCap443::FrequencyL(st) << 8)) << (16u * idx);
    }
    return packed;
}

static void worker(void *, wait_result_t)
{
    thread_set_thread_name(current_thread(), "zorn-cpu-dvfs");
    uint64_t lastTick = mach_absolute_time();
    uint64_t idlePrev[CoreCount]{};
    for (unsigned core = 0; core < CoreCount; ++core)
        idlePrev[core] = houji_cpu_idle_mach(int(core));
    uint64_t touchBoostTicks = 0;
    uint64_t frameBoostTicks = 0;
    nanoseconds_to_absolutetime(1000000000ULL, &touchBoostTicks);
    nanoseconds_to_absolutetime(300000000ULL, &frameBoostTicks);
    uint64_t frameUntil = 0;
    uint64_t ftTouchUntil = 0;
    uint32_t lastFtEvents = 0;
    bool haveFtBaseline = false;
    uint64_t lastSubmits = __atomic_load_n(&zorn_direct_submit_cost[0], __ATOMIC_RELAXED);
    uint32_t lastSwaps = __atomic_load_n(&zorn_fb_coh_skips, __ATOMIC_RELAXED);
    unsigned thermalDiv = 0;

    __atomic_store_n(&gStatus, 1u, __ATOMIC_RELEASE);
    for (;;) {
        IOSleep(20);
        const uint64_t now = mach_absolute_time();
        const uint64_t dt = now - lastTick;
        lastTick = now;
        if (!dt) continue;

        const uint64_t curSubmits = __atomic_load_n(&zorn_direct_submit_cost[0], __ATOMIC_RELAXED);
        const uint32_t curSwaps = __atomic_load_n(&zorn_fb_coh_skips, __ATOMIC_RELAXED);
        if (curSubmits != lastSubmits || curSwaps != lastSwaps)
            frameUntil = now + frameBoostTicks;
        lastSubmits = curSubmits;
        lastSwaps = curSwaps;
        const bool framing = now < frameUntil;

        unsigned busy[DomainCount]{};
        for (unsigned core = 0; core < CoreCount; ++core) {
            const uint64_t curIdle = houji_cpu_idle_mach(int(core));
            const uint64_t prevIdle = idlePrev[core];
            idlePrev[core] = curIdle;
            if (curIdle == UINT64_MAX || prevIdle == UINT64_MAX || curIdle < prevIdle) continue;
            const uint64_t deltaIdle = curIdle - prevIdle;
            const unsigned coreBusy = deltaIdle >= dt ? 0u : unsigned((dt - deltaIdle) * 1000ULL / dt);
            const unsigned domIdx = CpuDomain[core];
            if (coreBusy > busy[domIdx]) busy[domIdx] = coreBusy;
        }

        uint32_t ftTrace[12]{};
        if (zorn26_ft3683_trace313(ftTrace)) {
            const uint32_t ftEvents = ftTrace[5] + ftTrace[6] + ftTrace[7];
            if (haveFtBaseline && ftEvents != lastFtEvents)
                ftTouchUntil = now + touchBoostTicks;
            lastFtEvents = ftEvents;
            haveFtBaseline = true;
        }
        if (__atomic_load_n(&zorn_touch_active_contacts, __ATOMIC_RELAXED) > 0)
            ftTouchUntil = now + touchBoostTicks;
        const uint64_t touchTs = houji_dvfs_touch_time();
        const bool touched = (now < ftTouchUntil) ||
            (touchTs && now >= touchTs && (now - touchTs) < touchBoostTicks);

        const bool updateThermal = (++thermalDiv >= 13);
        if (updateThermal) thermalDiv = 0;
        const bool tsensOk = __atomic_load_n(&gTsensValid, __ATOMIC_ACQUIRE) != 0;
        const int cpuDeciC = __atomic_load_n(&gTsensCpuDeciC, __ATOMIC_RELAXED);
        if (updateThermal && tsensOk) {
            if (!gFilteredCpuReady) {
                gFilteredCpuDeciC = cpuDeciC;
                gFilteredCpuReady = true;
            } else {
                gFilteredCpuDeciC = (gFilteredCpuDeciC * 3 + cpuDeciC) / 4;
            }
        }
        const int filteredDeciC = gFilteredCpuReady ? gFilteredCpuDeciC : cpuDeciC;

        for (unsigned idx = 0; idx < DomainCount; ++idx) {
            auto &dom = gDomains[idx];
            if (dom.bad || !dom.vaddr || !dom.rows) continue;
            dom.loadPermille = busy[idx];
            const uint32_t stateRaw = readReg(dom, ZornEpssCap443::DomainState);
            const uint32_t stateKhz = ZornEpssCap443::FrequencyL(stateRaw) * 19200u;
            dom.stateMHz = stateKhz / 1000u;
            if (dom.loadPermille >= 500 && stateKhz && uint64_t(stateKhz) * 5 < uint64_t(dom.khz[dom.cur]) * 4)
                ++dom.throttled;

            unsigned capLevels = dom.thermal.cap ? dom.thermal.cap : dom.rows;
            if (updateThermal)
                capLevels = chooseThermalCap(dom.thermal, dom.khz, dom.rows, idx, tsensOk, cpuDeciC, filteredDeciC);

            const unsigned floorIdx = interactiveFloor(dom.khz, dom.rows, dom.loadPermille,
                idx, touched, framing, dom.quietCount);
            unsigned wantIdx = chooseIndex(dom.khz, dom.rows, dom.cur, dom.loadPermille, floorIdx, dom.lowCount);
            if (wantIdx >= capLevels) {
                wantIdx = capLevels - 1;
                dom.lowCount = 0;
            }
            if (wantIdx != dom.cur) {
                if (!writeVote(dom, wantIdx)) {
                    dom.bad = true;
                    __atomic_store_n(&gStatus, 3u, __ATOMIC_RELEASE);
                }
            }
        }
    }
}

static bool enabledByBootArg()
{
    uint32_t val = 1;
    PE_parse_boot_argn("zorn_cpu_dvfs", &val, sizeof(val));
    return val != 0;
}

static bool startIfEnabled(uint64_t &packedOut)
{
    if (!enabledByBootArg()) return false;
    if (gStarted) {
        packedOut = packObserved();
        return true;
    }
    if (!initDomains()) {
        __atomic_store_n(&gStatus, 3u, __ATOMIC_RELEASE);
        return false;
    }
    gStarted = true;
    packedOut = packObserved();
    thread_t thread = nullptr;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS && thread) {
        thread_deallocate(thread);
        return true;
    }
    __atomic_store_n(&gStatus, 3u, __ATOMIC_RELEASE);
    return false;
}

} // namespace ZornCpuDvfs26

extern "C" void zorn26_tsens_publish(int cpuDeciC, int gpuDeciC, unsigned valid)
{
    __atomic_store_n(&ZornCpuDvfs26::gTsensCpuDeciC, cpuDeciC, __ATOMIC_RELAXED);
    __atomic_store_n(&ZornCpuDvfs26::gTsensGpuDeciC, gpuDeciC, __ATOMIC_RELAXED);
    __atomic_store_n(&ZornCpuDvfs26::gTsensValid, valid ? 1u : 0u, __ATOMIC_RELEASE);
}

extern "C" int zorn26_tsens_cpu_deci_c(void)
{
    return __atomic_load_n(&ZornCpuDvfs26::gTsensCpuDeciC, __ATOMIC_RELAXED);
}

extern "C" int zorn26_tsens_gpu_deci_c(void)
{
    return __atomic_load_n(&ZornCpuDvfs26::gTsensGpuDeciC, __ATOMIC_RELAXED);
}

extern "C" unsigned zorn26_tsens_valid_flag(void)
{
    return __atomic_load_n(&ZornCpuDvfs26::gTsensValid, __ATOMIC_ACQUIRE);
}

extern "C" void zorn26_cpu_dvfs_snapshot(uint32_t out[16])
{
    if (!out) return;
    out[0] = __atomic_load_n(&ZornCpuDvfs26::gStatus, __ATOMIC_ACQUIRE);
    out[1] = ZornCpuDvfs26::gDomains[2].thermal.cap;
    uint32_t totalChanges = 0;
    uint32_t totalThrottled = 0;
    for (unsigned idx = 0; idx < ZornCpuDvfs26::DomainCount; ++idx) {
        const auto &dom = ZornCpuDvfs26::gDomains[idx];
        out[2 + idx] = dom.reqMHz;
        out[6 + idx] = dom.stateMHz;
        out[10 + idx] = dom.loadPermille;
        totalChanges += dom.changes;
        totalThrottled += dom.throttled;
    }
    out[14] = totalChanges;
    out[15] = totalThrottled;
}
