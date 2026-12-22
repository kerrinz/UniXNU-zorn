// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornEpssCap443.h"
#include "ZornCpuRender26.h"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include "ZornTouchBoost26.h"
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

extern "C" uint64_t houji_cpu_idle_mach(int cpu);
extern "C" uint64_t houji_dvfs_touch_time(void);
extern "C" bool zorn26_ft3683_trace313(uint32_t (&out)[12]);
extern "C" volatile uint64_t zorn_direct_submit_cost[12];
extern "C" void houji_framebuffer_counts(uint64_t *, uint64_t *);
extern "C" volatile uint32_t zorn_touch_active_contacts;
#ifdef ZORN_SWIPE_BENCH
extern "C" uint32_t zorn_bench_epoch;
#endif
extern "C" volatile uint32_t zorn_gpu_busy_permille;
extern "C" volatile uint64_t zorn_gpu_load_diag[4];
extern "C" bool zorn26_wait_persistent_start_gpu(unsigned timeoutMs);
extern "C" { uint32_t zorn_ui_prefer_big = 0; }

namespace ZornCpuDvfs26 {

constexpr unsigned DomainCount = ZornEpssCap443::DomainCount;
constexpr unsigned CoreCount = 8;
constexpr unsigned CpuDomain[CoreCount] = {0, 0, 3, 3, 3, 1, 1, 2};
constexpr int ThermalTripDeciC = 850;
constexpr int ThermalCoolDeciC = 810;
constexpr int ThermalHardDeciC = 1020;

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

constexpr uint64_t L3Base = 0x17d90000ULL;
constexpr unsigned L3VoteOffset = 0x90u;
constexpr unsigned L3LutOffset = 0x100u;
constexpr unsigned L3MaxEntries = 40u;

constexpr uint64_t CmdDbBase = 0x81c60000ULL;
constexpr uint32_t CmdDbSize = 0x20000u;
constexpr uint32_t CmdDbMagic = 0x0c0330dbu;
constexpr uint64_t RscBase = 0x17a20000ULL;
constexpr uint64_t RscSize = 0x10000ULL;
constexpr uint32_t RscTcsOffset = 0xd00u;
constexpr unsigned OwnedTcs = 2u;
constexpr unsigned DdrLevels = 10u;
constexpr uint32_t CpuDdrKbps[DdrLevels] = {
    0u, 2136718u, 3000000u, 6074218u, 6671875u,
    8171875u, 10687500u, 12449218u, 14398437u, 16500000u
};

struct L3State {
    OSPtr<IOMemoryMap> map;
    uintptr_t vaddr;
    uint32_t khz[L3MaxEntries];
    uint8_t index[L3MaxEntries];
    unsigned count;
    unsigned cur;
    unsigned downCount;
    unsigned reqMHz;
    unsigned stateMHz;
    unsigned changes;
    bool ready;
};

struct BcmInfo {
    uint32_t addr;
    uint32_t unit;
    uint16_t width;
    uint8_t vcd;
    bool valid;
};

struct RscLayout {
    uint32_t tcs_stride, cmd_stride, irq_status, irq_clear;
    uint32_t wait_for_cmpl, control, status, cmd_enable;
    uint32_t cmd_msgid, cmd_addr, cmd_data;
};

struct DdrVoter {
    OSPtr<IOMemoryMap> rscMap;
    uintptr_t rscVa;
    BcmInfo sh0;
    BcmInfo mc0;
    BcmInfo acv;
    uint32_t addrs[3];
    uint32_t words[DdrLevels][3];
    unsigned count;
    unsigned curLevel;
    unsigned downCount;
    uint32_t votesOk;
    uint32_t votesFail;
    bool tried;
    bool ready;
};

static DomainState gDomains[DomainCount];
static L3State gL3{};
static DdrVoter gDdr{};
static int gTsensCpuDeciC = 0;
static int gPeakCpuDeciC = 0;
static int gTsensGpuDeciC = 0;
static int gFilteredCpuDeciC = 0;
static bool gFilteredCpuReady = false;
static uint32_t gTsensValid = 0;
static uint32_t gStatus = 0;
static uint32_t gRenderClips = 0, gStartupClips = 0;
static bool gStarted = false;

static inline unsigned softThermalFloorCap(const uint32_t *khz, unsigned levels, unsigned domainIdx)
{
    if (!levels) return 1;
    const uint32_t minKhz = (domainIdx == 0) ? 1600000u : (domainIdx == 2 ? 2000000u : 1800000u);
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
        } else if (state.cap < levels) {
            if (filteredDeciC < 780) {
                const unsigned next = state.cap + 2u;
                state.cap = (next > levels) ? levels : next;
                state.coolTicks = 0;
            } else {
                ++state.cap;
                state.coolTicks = 0;
            }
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
    uint32_t floorKhz = 0;
    if (framing && active) {
        static constexpr uint32_t kFrameFloorKhz[DomainCount] = {
            1056000u, 1555200u, 1843200u, 1785600u
        };
        floorKhz = kFrameFloorKhz[domainIdx < DomainCount ? domainIdx : 0];
    }
    if (performance && touch) {
        const uint32_t touchKhz = prime ? (busy >= 350u ? 2035200u : 1651200u)
                                        : (busy >= 350u ? 1958400u : 1555200u);
        if (touchKhz > floorKhz) floorKhz = touchKhz;
    }
    unsigned floorIdx = 0;
    while (floorIdx + 1 < count && khz[floorIdx] < floorKhz)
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
    if (busy < 820) {
        const uint64_t need = uint64_t(khz[cur]) * busy * 140 / 100000;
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
    if (++low < 6) return cur;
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

static inline uint16_t le16p(const uint8_t *p)
{
    return uint16_t(p[0] | (uint16_t(p[1]) << 8));
}

static inline uint32_t le32p(const uint8_t *p)
{
    return uint32_t(le16p(p)) | (uint32_t(le16p(p + 2)) << 16);
}

static void initL3()
{
    uint32_t en = 1;
    PE_parse_boot_argn("zorn_l3_dvfs", &en, sizeof(en));
    if (!en) return;
    gL3 = {};
    auto dev = IODeviceMemory::withRange(L3Base, ZornEpssCap443::WindowSize);
    if (!dev) return;
    gL3.map = dev->map(kIOMapAnywhere | kIOMapInhibitCache);
    if (!gL3.map) return;
    gL3.vaddr = gL3.map->getVirtualAddress();
    if (!gL3.vaddr || !(ml_io_read32(gL3.vaddr + ZornEpssCap443::Enabled) & 1u)) return;
    uint32_t prev = 0;
    for (unsigned i = 0; i < L3MaxEntries; ++i) {
        const uint32_t row = ml_io_read32(gL3.vaddr + L3LutOffset + i * 4u);
        const uint32_t khz = (row >> 30) ? (19200u * (row & 0xffu)) : 300000u;
        if (!khz || (i > 0 && khz == prev)) break;
        prev = khz;
        unsigned at = gL3.count;
        while (at > 0 && gL3.khz[at - 1] > khz) {
            gL3.khz[at] = gL3.khz[at - 1];
            gL3.index[at] = gL3.index[at - 1];
            --at;
        }
        gL3.khz[at] = khz;
        gL3.index[at] = uint8_t(i);
        ++gL3.count;
    }
    if (!gL3.count) return;
    gL3.cur = gL3.count - 1u;
    ml_io_write32(gL3.vaddr + L3VoteOffset, gL3.index[gL3.cur]);
    __asm__ volatile("dsb sy" ::: "memory");
    gL3.reqMHz = gL3.khz[gL3.cur] / 1000u;
    const uint32_t st = ml_io_read32(gL3.vaddr + ZornEpssCap443::DomainState);
    gL3.stateMHz = ((st & 0xffu) * 19200u) / 1000u;
    gL3.ready = true;
}

static void writeL3Vote(unsigned at)
{
    if (!gL3.ready || !gL3.vaddr || at >= gL3.count || at == gL3.cur) return;
    ml_io_write32(gL3.vaddr + L3VoteOffset, gL3.index[at]);
    __asm__ volatile("dsb sy" ::: "memory");
    gL3.cur = at;
    gL3.reqMHz = gL3.khz[at] / 1000u;
    ++gL3.changes;
}

static bool parseCmdDbBcm(const uint8_t *db, size_t bytes, const char *name, bool needUnitWidth, BcmInfo &out)
{
    out = {};
    if (!db || bytes < 144u || le32p(db + 4) != CmdDbMagic) return false;
    uint8_t id[8]{};
    for (unsigned i = 0; i < 8u && name[i]; ++i) id[i] = uint8_t(name[i]);
    for (unsigned s = 0; s < 8u; ++s) {
        const uint8_t *slv = db + 8u + 16u * s;
        const uint16_t slvId = le16p(slv);
        if (!slvId) break;
        if (slvId != 5u) continue;
        const size_t heads = 144u + le16p(slv + 2);
        const size_t data = 144u + le16p(slv + 4);
        const size_t cnt = le16p(slv + 6);
        if (heads > bytes || cnt * 24u > bytes - heads) return false;
        for (size_t e = 0; e < cnt; ++e) {
            const uint8_t *ent = db + heads + 24u * e;
            bool match = true;
            for (unsigned i = 0; i < 8u; ++i) {
                if (ent[i] != id[i]) { match = false; break; }
            }
            if (!match) continue;
            const uint32_t addr = le32p(ent + 16);
            const size_t auxLen = le16p(ent + 20);
            const size_t auxOff = data + le16p(ent + 22);
            if (!addr || (addr & 3u) || auxLen != 8u || auxOff > bytes || auxLen > bytes - auxOff) return false;
            const uint8_t *aux = db + auxOff;
            const uint32_t unit = le32p(aux);
            const uint16_t width = le16p(aux + 4);
            const uint8_t vcd = aux[6];
            if (needUnitWidth && (!unit || !width)) return false;
            out.addr = addr;
            out.unit = unit;
            out.width = width;
            out.vcd = vcd;
            out.valid = true;
            return true;
        }
    }
    return false;
}

static bool initDdrVoter()
{
    if (gDdr.ready) return true;
    auto dbMem = IODeviceMemory::withRange(CmdDbBase, CmdDbSize);
    OSPtr<IOMemoryMap> dbMap = dbMem ? dbMem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    uint8_t *copy = dbMap ? static_cast<uint8_t *>(IOMallocZero(CmdDbSize)) : nullptr;
    bool ok = false;
    if (dbMap && copy) {
        const uintptr_t dbVa = dbMap->getVirtualAddress();
        for (uint32_t off = 0; off < CmdDbSize; off += 4u) {
            const uint32_t word = ml_io_read32(dbVa + off);
            memcpy(copy + off, &word, 4u);
        }
        const bool haveSh0 = parseCmdDbBcm(copy, CmdDbSize, "SH0", true, gDdr.sh0);
        const bool haveMc0 = parseCmdDbBcm(copy, CmdDbSize, "MC0", true, gDdr.mc0);
        const bool haveAcv = parseCmdDbBcm(copy, CmdDbSize, "ACV", false, gDdr.acv);
        if (haveSh0 && haveMc0) {
            const BcmInfo list[3] = {gDdr.sh0, gDdr.mc0, gDdr.acv};
            const unsigned busw[3] = {16u, 4u, 0u};
            const bool fixed[3] = {false, false, true};
            gDdr.count = haveAcv ? 3u : 2u;
            for (unsigned j = 0; j < gDdr.count; ++j) {
                gDdr.addrs[j] = list[j].addr;
                const bool commit = (j + 1u == gDdr.count) || (list[j].vcd != list[j + 1u].vcd);
                for (unsigned i = 0; i < DdrLevels; ++i) {
                    uint32_t data = commit ? 0x40000000u : 0u;
                    const uint32_t kbps = CpuDdrKbps[i];
                    if (kbps) {
                        data |= 0x20000000u;
                        if (fixed[j]) {
                            if (kbps >= 10687500u) data |= 4u;
                        } else {
                            uint64_t peak = (uint64_t(kbps) * list[j].width) / busw[j];
                            peak = (peak * 1000ULL) / list[j].unit;
                            const uint32_t vote = peak > 0x3fffULL ? 0x3fffu : (peak ? uint32_t(peak) : 1u);
                            data |= (vote << 14) | vote;
                        }
                    }
                    gDdr.words[i][j] = data;
                }
            }
            ok = true;
        }
    }
    if (copy) IOFree(copy, CmdDbSize);
    if (!ok) return false;

    auto rscMem = IODeviceMemory::withRange(RscBase, RscSize);
    gDdr.rscMap = rscMem ? rscMem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    gDdr.rscVa = gDdr.rscMap ? gDdr.rscMap->getVirtualAddress() : 0;
    gDdr.ready = (gDdr.rscVa != 0);
    gDdr.curLevel = 0;
    return gDdr.ready;
}

static inline RscLayout rscLayoutFor(uint32_t drvId)
{
    if (((drvId >> 16) & 0xffu) >= 3u)
        return {672u, 24u, 0x04u, 0x08u, 0x20u, 0x24u, 0x28u, 0x2cu, 0x34u, 0x38u, 0x3cu};
    return {672u, 20u, 0x04u, 0x08u, 0x10u, 0x14u, 0x18u, 0x1cu, 0x30u, 0x34u, 0x38u};
}

extern "C" bool zorn_tcs2_try(void) __attribute__((weak_import));
extern "C" void zorn_tcs2_release(bool) __attribute__((weak_import));

extern "C" void zorn_mpss_ddr(const uint32_t *, const uint32_t *, uint32_t *) __attribute__((weak_import));

static bool sendDdrVote(unsigned level)
{
    if (!gDdr.ready || !gDdr.rscVa || !gDdr.count || level >= DdrLevels) return false;
    // Do not stall the thermal worker behind a remote processor vote.
    const bool shared = zorn_tcs2_try && zorn_tcs2_release;
    if (shared && !zorn_tcs2_try()) return false;
    struct Slot {
        bool held, idle;
        ~Slot() { if (held) zorn_tcs2_release(idle); }
    } slot = {shared, true};
    const RscLayout layout = rscLayoutFor(ml_io_read32(gDdr.rscVa));
    const uint32_t bit = 1u << OwnedTcs;
    const uint32_t own = RscTcsOffset + OwnedTcs * layout.tcs_stride;

    const uint32_t irqEn = ml_io_read32(gDdr.rscVa + RscTcsOffset);
    if (irqEn == UINT32_MAX ||
        ml_io_read32(gDdr.rscVa + own + layout.status) != 1u ||
        ml_io_read32(gDdr.rscVa + own + layout.cmd_enable) != 0u) {
        ++gDdr.votesFail;
        return false;
    }

    uint32_t merged[3];
    const bool aggregate = shared && gDdr.count == 3 && zorn_mpss_ddr;
    const uint32_t *words = gDdr.words[level];
    if (aggregate) {
        zorn_mpss_ddr(gDdr.addrs, words, merged);
        words = merged;
    }
    if (irqEn & bit) {
        ml_io_write32(gDdr.rscVa + RscTcsOffset, irqEn & ~bit);
        __asm__ volatile("dsb sy" ::: "memory");
    }

    ml_io_write32(gDdr.rscVa + own + layout.control, 0u);
    ml_io_write32(gDdr.rscVa + RscTcsOffset + layout.irq_clear, bit);
    for (unsigned c = 0; c < gDdr.count; ++c) {
        const uint32_t cmd = own + layout.cmd_stride * c;
        ml_io_write32(gDdr.rscVa + cmd + layout.cmd_msgid, 0x00010108u);
        ml_io_write32(gDdr.rscVa + cmd + layout.cmd_addr, gDdr.addrs[c]);
        ml_io_write32(gDdr.rscVa + cmd + layout.cmd_data, words[c]);
    }
    const uint32_t mask = (1u << gDdr.count) - 1u;
    ml_io_write32(gDdr.rscVa + own + layout.wait_for_cmpl, mask);
    ml_io_write32(gDdr.rscVa + own + layout.cmd_enable, mask);
    ml_io_write32(gDdr.rscVa + own + layout.control, 1u << 16);
    ml_io_write32(gDdr.rscVa + own + layout.control, (1u << 16) | (1u << 24));
    __asm__ volatile("dsb sy" ::: "memory");
    (void)ml_io_read32(gDdr.rscVa + own + layout.control);
    IODelay(15);

    bool done = false;
    for (unsigned i = 0; i < 3000u; ++i) {
        if (ml_io_read32(gDdr.rscVa + own + layout.status) == 1u) {
            done = true;
            break;
        }
        IODelay(10);
    }

    if (!done) {
        slot.idle = false;
        gDdr.ready = false;
        ++gDdr.votesFail;
        return false;
    }
    ml_io_write32(gDdr.rscVa + own + layout.control, 1u << 16);
    ml_io_write32(gDdr.rscVa + RscTcsOffset + layout.irq_clear, bit);
    ml_io_write32(gDdr.rscVa + own + layout.control, 0u);
    ml_io_write32(gDdr.rscVa + own + layout.cmd_enable, 0u);
    ml_io_write32(gDdr.rscVa + own + layout.wait_for_cmpl, 0u);
    __asm__ volatile("dsb sy" ::: "memory");

    if (irqEn & bit) {
        ml_io_write32(gDdr.rscVa + RscTcsOffset, ml_io_read32(gDdr.rscVa + RscTcsOffset) | bit);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    if (aggregate) zorn_mpss_ddr(gDdr.addrs, gDdr.words[level], nullptr);
    gDdr.curLevel = level;
    ++gDdr.votesOk;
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
    uint64_t gpuBusyHoldTicks = 0;
    nanoseconds_to_absolutetime(ZornTouchBoost26::HoldNs, &touchBoostTicks);
    nanoseconds_to_absolutetime(300000000ULL, &frameBoostTicks);
    nanoseconds_to_absolutetime(80000000ULL, &gpuBusyHoldTicks);
    uint64_t presentUntil = 0;
    uint64_t ftTouchUntil = 0;
    uint64_t gpuBusyHoldUntil = 0;
    uint32_t lastFtEvents = 0;
    bool haveFtBaseline = false;
    // A coherent acquire can happen multiple times, or precede a failed
    // present. Use the writer's once-per-output progress for either path.
    uint64_t lastPresents = 0;
    houji_framebuffer_counts(nullptr, &lastPresents);
    unsigned ewmaBusy[DomainCount]{};
    unsigned thermalDiv = 0;
    uint32_t ddrEnabled = 1;
    PE_parse_boot_argn("zorn_ddr_dvfs", &ddrEnabled, sizeof(ddrEnabled));
    initL3();

    bool fastPoll = false;
    bool preferBig = false;
    ZornCpuRender26 render;
    ZornCpuStartup26 startup;
    uint64_t startupUntil = 0;
    clock_interval_to_deadline(90, NSEC_PER_SEC, &startupUntil);
    __atomic_store_n(&gStatus, 1u, __ATOMIC_RELEASE);
    for (;;) {
        IOSleep(fastPoll ? 10 : 20);
        const uint64_t now = mach_absolute_time();
        const uint64_t dt = now - lastTick;
        lastTick = now;
        if (!dt) continue;

        uint64_t curPresents = 0;
        houji_framebuffer_counts(nullptr, &curPresents);
        if (curPresents != lastPresents)
            presentUntil = now + frameBoostTicks;
        lastPresents = curPresents;
        const bool presenting = now < presentUntil;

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
        for (unsigned idx = 0; idx < DomainCount; ++idx) {
            if (busy[idx] >= 850u) ewmaBusy[idx] = (ewmaBusy[idx] + busy[idx] * 3u) / 4u;
            else ewmaBusy[idx] = (ewmaBusy[idx] * 3u + busy[idx]) / 4u;
        }

        uint32_t ftTrace[12]{};
        if (zorn26_ft3683_trace313(ftTrace)) {
            const uint32_t ftEvents = ftTrace[5] + ftTrace[6] + ftTrace[7];
            if (haveFtBaseline && ftEvents != lastFtEvents)
                ftTouchUntil = now + touchBoostTicks;
            lastFtEvents = ftEvents;
            haveFtBaseline = true;
        }
        if (__atomic_load_n(&zorn_touch_active_contacts, __ATOMIC_RELAXED) > 0
#ifdef ZORN_SWIPE_BENCH
            || (__atomic_load_n(&zorn_bench_epoch, __ATOMIC_ACQUIRE) & 1u)
#endif
        )
            ftTouchUntil = now + touchBoostTicks;
        const uint64_t touchTs = houji_dvfs_touch_time();
        const bool touched = (now < ftTouchUntil) ||
            (touchTs && now >= touchTs && (now - touchTs) < touchBoostTicks);
        const uint32_t gpuBusy = __atomic_load_n(&zorn_gpu_busy_permille, __ATOMIC_RELAXED);
        if (gpuBusy >= 400u)
            gpuBusyHoldUntil = now + gpuBusyHoldTicks;
        const bool gpuHot = (gpuBusy >= 400u) || (now < gpuBusyHoldUntil);
        fastPoll = presenting || touched || gpuHot || (gpuBusy >= 250u);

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
        const int effDeciC = (cpuDeciC > filteredDeciC) ? cpuDeciC : filteredDeciC;
        startup.update(tsensOk, effDeciC, touched, now >= startupUntil);
        render.update(tsensOk, presenting, effDeciC,
            unsigned(__atomic_load_n(&zorn_gpu_load_diag[0], __ATOMIC_RELAXED)));
        const bool interactive = touched && presenting && tsensOk &&
            __atomic_load_n(&gStatus, __ATOMIC_RELAXED) == 1u &&
            effDeciC < (preferBig ? ThermalTripDeciC : ThermalCoolDeciC);
        if (interactive != preferBig) {
            preferBig = interactive;
            __atomic_store_n(&zorn_ui_prefer_big, uint32_t(preferBig), __ATOMIC_RELAXED);
        }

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
            const unsigned allBigBusy = ewmaBusy[1] + ewmaBusy[2] + ewmaBusy[3];
            if (tsensOk && dom.rows > 1) {
                unsigned fastPct = 100u;
                if (effDeciC >= 1010) fastPct = (idx == 2) ? 32u : 38u;
                else if (effDeciC >= 970) fastPct = (idx == 2) ? 45u : 52u;
                else if (effDeciC >= 930) fastPct = (idx == 2) ? 58u : 64u;
                else if (effDeciC >= 890) fastPct = (idx == 2) ? 70u : 76u;
                else if (effDeciC >= 850) fastPct = (idx == 2) ? 80u : 86u;
                else if (idx != 0 && allBigBusy >= 1800u && effDeciC >= 800) {
                    fastPct = (idx == 2) ? 74u : 80u;
                }
                const uint32_t kneeKhz = (idx == 0) ? 2265600u : ((idx == 2) ? 2592000u : 2496000u);
                {
                    unsigned kneeIdx = 0;
                    while (kneeIdx + 1 < dom.rows && dom.khz[kneeIdx + 1] <= kneeKhz) ++kneeIdx;
                    if (kneeIdx + 1u < capLevels) capLevels = kneeIdx + 1u;
                }
                if (fastPct < 100u) {
                    const uint32_t capKhz = uint32_t(uint64_t(dom.khz[dom.rows - 1]) * fastPct / 100u);
                    unsigned maxIdx = 0;
                    while (maxIdx + 1 < dom.rows && dom.khz[maxIdx + 1] <= capKhz) ++maxIdx;
                    if (maxIdx + 1u < capLevels) capLevels = maxIdx + 1u;
                }
            }

            const unsigned floorIdx = interactiveFloor(dom.khz, dom.rows, dom.loadPermille,
                idx, touched, presenting, dom.quietCount);
            unsigned wantIdx = chooseIndex(dom.khz, dom.rows, dom.cur, dom.loadPermille, floorIdx, dom.lowCount);
            if (wantIdx >= capLevels) {
                wantIdx = capLevels - 1;
                dom.lowCount = 0;
            }
            const unsigned shared = render.constrain(idx, dom.khz, wantIdx);
            if (shared < wantIdx) {
                __atomic_fetch_add(&gRenderClips, 1u, __ATOMIC_RELAXED);
                dom.lowCount = 0;
                wantIdx = shared;
            }
            const unsigned startupVote = startup.constrain(idx, dom.khz, wantIdx);
            if (startupVote < wantIdx) {
                __atomic_fetch_add(&gStartupClips, 1u, __ATOMIC_RELAXED);
                dom.lowCount = 0;
                wantIdx = startupVote;
            }
            if (wantIdx != dom.cur) {
                if (!writeVote(dom, wantIdx)) {
                    dom.bad = true;
                    __atomic_store_n(&gStatus, 3u, __ATOMIC_RELEASE);
                }
            }
        }

        unsigned maxPBusy = ewmaBusy[1];
        if (ewmaBusy[2] > maxPBusy) maxPBusy = ewmaBusy[2];
        if (ewmaBusy[3] > maxPBusy) maxPBusy = ewmaBusy[3];

        if (gL3.ready && gL3.count) {
            const uint32_t l3St = ml_io_read32(gL3.vaddr + ZornEpssCap443::DomainState);
            const unsigned l3StMHz = ((l3St & 0xffu) * 19200u) / 1000u;
            gL3.stateMHz = l3StMHz ? l3StMHz : gL3.reqMHz;
            unsigned wantL3 = 0;
            if (gpuHot || (presenting && (touched || maxPBusy >= 220u))) {
                wantL3 = gL3.count - 1u;
            } else if (gpuBusy >= 150u || presenting || touched) {
                const uint32_t targetKhz = (presenting || gpuBusy >= 150u) ? 1728000u : 1555200u;
                while (wantL3 + 1u < gL3.count && gL3.khz[wantL3] < targetKhz) ++wantL3;
            } else if (maxPBusy >= 780u) {
                const uint32_t targetKhz = 1728000u;
                while (wantL3 + 1u < gL3.count && gL3.khz[wantL3] < targetKhz) ++wantL3;
            } else {
                wantL3 = unsigned(uint64_t(maxPBusy) * (gL3.count - 1u) / 900u);
            }
            if (tsensOk) {
                uint32_t l3CapKhz = 0;
                if (effDeciC >= 1000) l3CapKhz = 1555200u;
                else if (effDeciC >= 960) l3CapKhz = 1747200u;
                if (l3CapKhz) {
                    unsigned capIdx = 0;
                    while (capIdx + 1u < gL3.count && gL3.khz[capIdx + 1u] <= l3CapKhz) ++capIdx;
                    if (wantL3 > capIdx) wantL3 = capIdx;
                }
            }
            if (wantL3 > gL3.cur) {
                gL3.downCount = 0;
                writeL3Vote(wantL3);
            } else if (wantL3 < gL3.cur) {
                if (++gL3.downCount >= 6u) {
                    gL3.downCount = 0;
                    writeL3Vote(wantL3);
                }
            } else {
                gL3.downCount = 0;
            }
        }

        if (ddrEnabled && zorn26_wait_persistent_start_gpu(0)) {
            if (!gDdr.tried) {
                gDdr.tried = true;
                initDdrVoter();
            }
            if (gDdr.ready) {
                unsigned wantDdr = 0u;
                if (gpuHot || (presenting && (touched || maxPBusy >= 220u))) {
                    wantDdr = DdrLevels - 1u;
                } else if (gpuBusy >= 150u || presenting) {
                    wantDdr = 7u;
                } else if (touched) {
                    wantDdr = 6u;
                } else if (maxPBusy >= 780u) {
                    wantDdr = 7u;
                } else if (maxPBusy >= 260u) {
                    wantDdr = 2u + unsigned((uint64_t(maxPBusy - 260u) * 4u) / 520u);
                } else if (maxPBusy >= 120u || ewmaBusy[0] >= 650u) {
                    wantDdr = 2u;
                }
                if (tsensOk) {
                    if (effDeciC >= 1020 && wantDdr > 3u) wantDdr = 3u;
                    else if (effDeciC >= 990 && wantDdr > 5u) wantDdr = 5u;
                    else if (effDeciC >= 950 && wantDdr > 7u) wantDdr = 7u;
                }
                if (wantDdr > gDdr.curLevel) {
                    gDdr.downCount = 0;
                    sendDdrVote(wantDdr);
                } else if (wantDdr < gDdr.curLevel) {
                    if (++gDdr.downCount >= 8u) {
                        gDdr.downCount = 0;
                        sendDdrVote(wantDdr);
                    }
                } else {
                    gDdr.downCount = 0;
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
    int peak = __atomic_load_n(&ZornCpuDvfs26::gPeakCpuDeciC, __ATOMIC_RELAXED);
    while (cpuDeciC > peak && !__atomic_compare_exchange_n(&ZornCpuDvfs26::gPeakCpuDeciC, &peak, cpuDeciC, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    __atomic_store_n(&ZornCpuDvfs26::gTsensGpuDeciC, gpuDeciC, __ATOMIC_RELAXED);
    __atomic_store_n(&ZornCpuDvfs26::gTsensValid, valid ? 1u : 0u, __ATOMIC_RELEASE);
}

extern "C" int zorn26_tsens_cpu_peak_deci_c(void)
{
    const int cur = __atomic_load_n(&ZornCpuDvfs26::gTsensCpuDeciC, __ATOMIC_RELAXED);
    return __atomic_exchange_n(&ZornCpuDvfs26::gPeakCpuDeciC, cur, __ATOMIC_RELAXED);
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

extern "C" void zorn26_bus_dvfs_snapshot(uint32_t out[8])
{
    if (!out) return;
    out[0] = ZornCpuDvfs26::gL3.ready ? ZornCpuDvfs26::gL3.reqMHz : 0u;
    out[1] = ZornCpuDvfs26::gL3.ready ? ZornCpuDvfs26::gL3.stateMHz : 0u;
    out[2] = ZornCpuDvfs26::gDdr.ready ? 1u : 0u;
    out[3] = ZornCpuDvfs26::gDdr.curLevel;
    out[4] = ZornCpuDvfs26::gDdr.votesOk;
    out[5] = ZornCpuDvfs26::gDdr.votesFail;
    out[6] = ZornCpuDvfs26::gL3.changes;
    out[7] = (ZornCpuDvfs26::gDdr.curLevel < ZornCpuDvfs26::DdrLevels)
        ? (ZornCpuDvfs26::CpuDdrKbps[ZornCpuDvfs26::gDdr.curLevel] / 1000u) : 0u;
}
