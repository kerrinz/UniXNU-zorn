// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ArmSmmu4KAudit.h"
#include "ArmSmmu4KStreams.h"
#include "ZornFt3683DmaMemory.h"
#include "ZornFt3683GpiRoute.h"

namespace ZornFt3683AppsSmmu {

constexpr size_t ApertureBytes = 0x100000;
constexpr size_t PageBytes = 0x1000;
constexpr uint32_t Fault = 2u << 16;
constexpr uint32_t GlobalFaultSpi = 65;
// Context order is the OEM APPs SMMU interrupt array after its one global SPI.
constexpr uint16_t ContextFaultSpis[] = {
    97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112,
    113, 114, 115, 116, 117, 118, 181, 182, 183, 184, 185, 186, 187, 188, 189, 190,
    191, 192, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 325, 326, 327, 328,
    329, 330, 331, 332, 333, 334, 335, 336, 337, 338, 339, 340, 341, 342, 343, 344,
    345, 395, 396, 397, 398, 399, 400, 401, 402, 403, 404, 405, 406, 407, 408, 409,
    418, 419, 412, 421, 706, 423, 424, 425, 689, 690, 691, 692, 693, 694, 695, 696
};
constexpr unsigned ContextCount = sizeof(ContextFaultSpis) / sizeof(ContextFaultSpis[0]);

struct Domain {
    ArmSmmu4KStream route;
    unsigned bank;
    uint32_t originalS2cr;
    ArmSmmu4KContextImage originalContext;
};

struct Plan {
    Domain domains[2];
    uint32_t control, id0, id1, id2;
    size_t contextBase;
};

inline bool readImage(const ArmSmmu4KIo &io, size_t base, unsigned bank, ArmSmmu4KContextImage &image)
{
    const auto cb = base + bank * PageBytes;
    return !io.read32(io.cookie, 0x1000 + bank * 4, &image.cbar) &&
           !io.read32(io.cookie, 0x1800 + bank * 4, &image.cba2r) &&
           !io.read32(io.cookie, cb + 0x30, &image.tcr) &&
           !io.read32(io.cookie, cb + 0x10, &image.tcr2) &&
           !io.read64(io.cookie, cb + 0x20, &image.ttbr0) &&
           !io.read64(io.cookie, cb + 0x28, &image.ttbr1) &&
           !io.read32(io.cookie, cb + 0x38, &image.mair0) &&
           !io.read32(io.cookie, cb + 0x3c, &image.mair1) &&
           !io.read32(io.cookie, cb, &image.sctlr);
}

inline bool sameImage(const ArmSmmu4KContextImage &a, const ArmSmmu4KContextImage &b)
{
    return a.cbar == b.cbar && a.cba2r == b.cba2r && a.tcr == b.tcr && a.tcr2 == b.tcr2 &&
           a.ttbr0 == b.ttbr0 && a.ttbr1 == b.ttbr1 && a.mair0 == b.mair0 &&
           a.mair1 == b.mair1 && a.sctlr == b.sctlr;
}

inline ArmSmmu4KStatus select(const ArmSmmu4KIo &io, unsigned ufsBank, Plan &out)
{
    out = {};
    if (io.register_bytes != ApertureBytes || !io.read32 || !io.read64) return ArmSmmu4KArgument;
    Plan plan{};
    uint32_t faults = 0;
    if (io.read32(io.cookie, 0, &plan.control) || io.read32(io.cookie, 0x20, &plan.id0) ||
        io.read32(io.cookie, 0x24, &plan.id1) || io.read32(io.cookie, 0x28, &plan.id2) ||
        io.read32(io.cookie, 0x48, &faults)) return ArmSmmu4KIoError;
    if (faults) return ArmSmmu4KFault;
    const unsigned groups = plan.id0 & 255u, banks = plan.id1 & 255u;
    const unsigned stage2 = (plan.id1 >> 16) & 255u;
    plan.contextBase = PageBytes << (((plan.id1 >> 28) & 7u) + 1);
    // v362 observes legacy stream matching with unmatched access faulted.
    // Preserve the existing global policy and every inherited occupied slot.
    if ((plan.control & 0x40f) != 0x406 || (plan.id0 & (1u << 8)) ||
        (plan.id0 & 0x48004000) != 0x48004000 || !(plan.id2 & (1u << 12)) ||
        (plan.id1 >> 31) || plan.contextBase * 2 != ApertureBytes ||
        !groups || banks > ContextCount || stage2 >= banks || ufsBank >= banks) return ArmSmmu4KUnsupported;

    bool occupied[ContextCount]{};
    bool asids[ContextCount]{};
    occupied[ufsBank] = true;
    unsigned slots = 0;
    for (unsigned i = 0; i < groups; ++i) {
        uint32_t smr = 0, s2cr = 0;
        if (io.read32(io.cookie, 0x800 + 4 * i, &smr) || io.read32(io.cookie, 0xc00 + 4 * i, &s2cr))
            return ArmSmmu4KIoError;
        if (smr & (1u << 31)) {
            const uint32_t mask = (smr >> 16) & 0x7fffu;
            for (const auto sid : ZornFt3683GpiRoute::StreamIds)
                if (!((sid ^ smr) & 0xffffu & ~mask)) return ArmSmmu4KOverlap;
            const unsigned bank = s2cr & 255u;
            if (!(s2cr & (3u << 16)) && bank < banks) occupied[bank] = true;
        } else if (slots < 2 && !smr && (!s2cr || s2cr == Fault)) {
            plan.domains[slots].route = {i, uint16_t(ZornFt3683GpiRoute::StreamIds[slots])};
            plan.domains[slots++].originalS2cr = s2cr;
        }
    }
    if (slots != 2) return ArmSmmu4KCapacity;
    // ASIDs follow the vendor bank-index convention. Protect inherited
    // active stage-1 contexts even if firmware chose a different ASID.
    for (unsigned bank = stage2; bank < banks; ++bank) {
        uint32_t ctl = 0, cba2r = 0;
        const auto cb = plan.contextBase + bank * PageBytes;
        if (io.read32(io.cookie, cb, &ctl) || ctl == UINT32_MAX) return ArmSmmu4KIoError;
        if (!(ctl & 1u)) continue;
        occupied[bank] = true;
        if (io.read32(io.cookie, 0x1800 + bank * 4, &cba2r)) return ArmSmmu4KIoError;
        if (cba2r & 1u) {
            uint64_t ttbr0 = 0, ttbr1 = 0;
            if (io.read64(io.cookie, cb + 0x20, &ttbr0) || io.read64(io.cookie, cb + 0x28, &ttbr1))
                return ArmSmmu4KIoError;
            if ((ttbr0 >> 48) < ContextCount) asids[ttbr0 >> 48] = true;
            if ((ttbr1 >> 48) < ContextCount) asids[ttbr1 >> 48] = true;
        } else {
            uint32_t contextId = 0;
            if (io.read32(io.cookie, cb + 0x34, &contextId)) return ArmSmmu4KIoError;
            if ((contextId & 255u) < ContextCount) asids[contextId & 255u] = true;
        }
    }
    unsigned selected = 0;
    for (unsigned bank = banks; bank-- > stage2 && selected < 2;) {
        if (occupied[bank] || asids[bank]) continue;
        ArmSmmu4KContextImage saved{};
        uint32_t fault = 0, actlr = 0;
        const auto cb = plan.contextBase + bank * PageBytes;
        if (!readImage(io, plan.contextBase, bank, saved) || io.read32(io.cookie, cb + 0x58, &fault) ||
            io.read32(io.cookie, cb + 4, &actlr)) return ArmSmmu4KIoError;
        if (saved.sctlr || saved.ttbr0 || saved.ttbr1 || fault || actlr) continue;
        plan.domains[selected].bank = bank;
        plan.domains[selected++].originalContext = saved;
    }
    if (selected != 2) return ArmSmmu4KCapacity;
    out = plan;
    return ArmSmmu4KSuccess;
}

inline bool samePlan(const Plan &a, const Plan &b)
{
    if (a.control != b.control || a.id0 != b.id0 || a.id1 != b.id1 ||
        a.id2 != b.id2 || a.contextBase != b.contextBase) return false;
    for (unsigned i = 0; i < 2; ++i) {
        const auto &before = a.domains[i];
        const auto &after = b.domains[i];
        if (before.bank != after.bank || before.route.sid != after.route.sid ||
            before.route.slot != after.route.slot || before.originalS2cr != after.originalS2cr ||
            !sameImage(before.originalContext, after.originalContext)) return false;
    }
    return true;
}

inline ArmSmmu4KStatus audit(const ArmSmmu4KContextConfig &config, const ArmSmmu4KRange (&ranges)[2],
                            ZornFt3683DmaMemory::Page page)
{
    using namespace ZornFt3683DmaMemory;
    if (!valid(page) || !config.lower || !config.lower_tables ||
        page.physical != config.lower->table_physical) return ArmSmmu4KArgument;
    const ArmSmmu4KTableIo tableIo{&page, [](void *cookie, uint64_t pa, uint64_t *value) {
        const auto &pool = *static_cast<const Page *>(cookie);
        if (pa < pool.physical || (pa & 7) || pa - pool.physical > CpuPageBytes - 8) return -1;
        *value = *reinterpret_cast<const uint64_t *>(pool.cpu + (pa - pool.physical));
        return 0;
    }};
    unsigned char visited[CpuPageBytes / SmmuPageBytes]{};
    const ArmSmmu4KAuditRegion region{ranges, 2, sizeof(visited), 4 * 512, visited, sizeof(visited)};
    ArmSmmu4KTableAuditResult result{};
    return ArmSmmu4KAuditTables(&tableIo, config.lower, config.lower_tables, &region,
                                page.physical, &result);
}

enum class Phase : uint32_t { Empty, Planned, Retained, Active, Released };

// One real APPs SMMU owner serializes selection, attach and detach with all
// other config writers. Attach requires stopped masters, coherent owned RAM,
// and live handlers for the global and two selected context fault sources.
// The owner holds every resource on Retained, including the fault handlers.
class Lease {
    Plan plan_{};
    Phase phase_ = Phase::Empty;
    unsigned ufsBank_ = 0;
    ArmSmmu4KConfig configs_[2]{};
    ArmSmmu4KResult tables_[2]{};
    ArmSmmu4KContextConfig contexts_[2]{};
    ArmSmmu4KStreamState streams_[2]{};

    bool restore(const ArmSmmu4KIo &io, const Domain &domain)
    {
        const auto cb = plan_.contextBase + domain.bank * PageBytes;
        const auto &saved = domain.originalContext;
        const auto smr = 0x800 + domain.route.slot * 4;
        const auto s2cr = 0xc00 + domain.route.slot * 4;
        uint32_t value = 0;
        // FaultStreams has already blocked this SID; removing its valid SMR
        // returns the SID to global unmatched-fault before restoring S2CR.
        if (io.write32(io.cookie, smr, 0) || io.barrier(io.cookie) ||
            io.read32(io.cookie, smr, &value) || value ||
            io.write32(io.cookie, s2cr, domain.originalS2cr) || io.barrier(io.cookie) ||
            io.read32(io.cookie, s2cr, &value) || value != domain.originalS2cr) return false;
        if (io.write32(io.cookie, 0x1800 + domain.bank * 4, saved.cba2r) ||
            io.write32(io.cookie, 0x1000 + domain.bank * 4, saved.cbar) ||
            io.write32(io.cookie, cb + 0x10, saved.tcr2) ||
            io.write32(io.cookie, cb + 0x30, saved.tcr) ||
            io.write64(io.cookie, cb + 0x20, saved.ttbr0) ||
            io.write64(io.cookie, cb + 0x28, saved.ttbr1) ||
            io.write32(io.cookie, cb + 0x38, saved.mair0) ||
            io.write32(io.cookie, cb + 0x3c, saved.mair1) || io.barrier(io.cookie)) return false;
        ArmSmmu4KContextImage image{};
        return readImage(io, plan_.contextBase, domain.bank, image) && sameImage(saved, image);
    }

public:
    Lease() = default;
    Lease(const Lease &) = delete;
    Lease &operator=(const Lease &) = delete;

    Phase phase() const { return phase_; }
    const Plan &plan() const { return plan_; }

    ArmSmmu4KStatus prepare(const ArmSmmu4KIo &io, unsigned ufsBank)
    {
        if (phase_ != Phase::Empty) return ArmSmmu4KBusy;
        const auto status = select(io, ufsBank, plan_);
        if (status != ArmSmmu4KSuccess) return status;
        ufsBank_ = ufsBank;
        phase_ = Phase::Planned;
        return ArmSmmu4KSuccess;
    }

    ArmSmmu4KStatus attachQuiesced(const ArmSmmu4KIo &io, const ZornFt3683DmaMemory::Mapping &map,
                                 const ZornFt3683DmaMemory::Page (&tablePages)[2], unsigned pollBudget)
    {
        if (phase_ != Phase::Planned) return ArmSmmu4KBusy;
        if (!io.write32 || !io.write64 || !io.barrier || !pollBudget || pollBudget > 1048576 ||
            !ZornFt3683DmaMemory::distinct(tablePages[0], tablePages[1])) return ArmSmmu4KArgument;
        configs_[0] = map.gpi;
        configs_[1] = map.qup;
        tables_[0] = map.gpiTables;
        tables_[1] = map.qupTables;
        for (unsigned i = 0; i < 2; ++i) {
            contexts_[i] = {&configs_[i], nullptr, &tables_[i], nullptr, plan_.id0, plan_.id2,
                            plan_.domains[i].bank, 1, 0, 0};
            ArmSmmu4KContextImage image{};
            auto status = ArmSmmu4KEncodeContext(&contexts_[i], &image);
            if (status != ArmSmmu4KSuccess) return status;
            status = audit(contexts_[i], i ? map.qupRanges : map.gpiRanges, tablePages[i]);
            if (status != ArmSmmu4KSuccess) return status;
        }
        Plan current{};
        auto status = select(io, ufsBank_, current);
        if (status != ArmSmmu4KSuccess) return status;
        if (!samePlan(plan_, current)) return ArmSmmu4KStateMismatch;

        phase_ = Phase::Retained;
        for (const auto &domain : plan_.domains) {
            const auto at = 0xc00 + domain.route.slot * 4;
            uint32_t value = 0;
            if (io.write32(io.cookie, at, Fault) || io.barrier(io.cookie) ||
                io.read32(io.cookie, at, &value) || value != Fault) return ArmSmmu4KIoError;
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto &domain = plan_.domains[i];
            ArmSmmu4KStreamResult stream{};
            status = ArmSmmu4KCheckFaultedStreams(&io, &domain.route, 1, domain.bank, &stream);
            if (status != ArmSmmu4KSuccess) return status;
            ArmSmmu4KProgramResult context{};
            status = ArmSmmu4KProgramDisabledContext(&io, domain.bank, &contexts_[i], pollBudget, &context);
            if (status != ArmSmmu4KSuccess) return status;
            status = ArmSmmu4KAttachStreams(&io, &streams_[i], &domain.route, 1, domain.bank,
                                           &contexts_[i], &stream);
            if (status != ArmSmmu4KSuccess) return status;
        }
        phase_ = Phase::Active;
        return ArmSmmu4KSuccess;
    }

    ArmSmmu4KStatus detachStopped(const ArmSmmu4KIo &io, unsigned pollBudget)
    {
        if (phase_ != Phase::Active) return ArmSmmu4KBusy;
        if (!io.write32 || !io.write64 || !io.barrier || !pollBudget || pollBudget > 1048576)
            return ArmSmmu4KArgument;
        phase_ = Phase::Retained;
        for (unsigned i = 0; i < 2; ++i) {
            ArmSmmu4KStreamResult stream{};
            const auto status = ArmSmmu4KObserveStreams(&io, &streams_[i], &contexts_[i], &stream);
            if (status != ArmSmmu4KSuccess) return status;
        }
        for (auto &state : streams_) {
            ArmSmmu4KStreamResult stream{};
            const auto status = ArmSmmu4KFaultStreams(&io, &state, &stream);
            if (status != ArmSmmu4KSuccess) return status;
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto &domain = plan_.domains[i];
            ArmSmmu4KProgramResult context{};
            const auto status = ArmSmmu4KDisableOwnedContext(&io, domain.bank, &contexts_[i], pollBudget, &context);
            if (status != ArmSmmu4KSuccess) return status;
            if (!context.disabled_verified || !context.tlb_synchronized || !restore(io, domain))
                return ArmSmmu4KStateMismatch;
        }
        phase_ = Phase::Released;
        return ArmSmmu4KSuccess;
    }
};

} // namespace ZornFt3683AppsSmmu
