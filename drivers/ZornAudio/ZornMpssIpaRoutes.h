// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornMpssIpaDma.h"
#include "../../native/video/platform/Sm8650AppsSmmuPlan.h"

namespace ZornMpss {
// Caller holds the APPS SMMU configuration lease and keeps both masters
// quiescent, tables published, interrupts installed and clocks held.
// On uncertainty keep all storage until reset. Never adopt existing routes.
struct IpaRoutes {
    enum Phase { Fresh, Retain, Attached, Disabled };
    Phase phase;
    ArmSmmu4KStreamState states[2];
    unsigned banks[2];
    const ArmSmmu4KContextConfig *configs[2];
    static constexpr unsigned polls = 1000;

    ArmSmmu4KStatus attach(const ArmSmmu4KIo &io,const IpaDomains &domains,
                           const sm8650_apps_smmu_domain &ap,
                           const sm8650_apps_smmu_domain &uc) {
        if (phase != Fresh || ap.count != 1 || uc.count != 1 ||
            ap.sid[0] != 0x4a0 || uc.sid[0] != 0x4a2 ||
            !ap.bank || !uc.bank || ap.bank == uc.bank || ap.slot[0] == uc.slot[0] ||
            !domains.uc.state.prepared || domains.uc.state.poisoned ||
            ap.asid != domains.apContext.asid || uc.asid != domains.ucContext.asid ||
            !io.read32 || !io.read64 || !io.write32 || !io.write64 || !io.barrier)
            return ArmSmmu4KArgument;
        const ArmSmmu4KStream streams[] = {{ap.slot[0],ap.sid[0]}, {uc.slot[0],uc.sid[0]}};
        banks[0] = ap.bank;
        banks[1] = uc.bank;
        configs[0] = &domains.apContext;
        configs[1] = &domains.ucContext;
        ArmSmmu4KStreamResult route = {};
        ArmSmmu4KProgramResult bank = {};
        for (unsigned i = 0; i < 2; ++i) {
            const auto rc = ArmSmmu4KCheckFaultedStreams(&io,&streams[i],1,banks[i],&route);
            if (rc) return rc;
        }
        phase = Retain;
        for (unsigned i = 0; i < 2; ++i) {
            const auto rc = ArmSmmu4KProgramDisabledContext(&io,banks[i],configs[i],polls,&bank);
            if (rc) return rc;
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto rc = ArmSmmu4KAttachStreams(&io,&states[i],&streams[i],1,banks[i],configs[i],&route);
            if (rc) {
                if (i) (void)ArmSmmu4KFaultStreams(&io,&states[0],&route);
                return rc;
            }
        }
        phase = Attached;
        return ArmSmmu4KSuccess;
    }

    // Only after both DMA engines have stopped. Take away both routes
    // before disabling either bank. Leave exact faulting SMRs in place.
    ArmSmmu4KStatus stop(const ArmSmmu4KIo &io) {
        if (phase != Attached) return ArmSmmu4KArgument;
        phase = Retain;
        ArmSmmu4KStreamResult route = {};
        ArmSmmu4KProgramResult bank = {};
        auto uc = ArmSmmu4KFaultStreams(&io,&states[1],&route);
        auto ap = ArmSmmu4KFaultStreams(&io,&states[0],&route);
        if (uc || ap) return uc ? uc : ap;
        for (unsigned i = 0; i < 2; ++i) {
            const auto rc = ArmSmmu4KDisableOwnedContext(&io,banks[i],configs[i],polls,&bank);
            if (rc) return rc;
        }
        phase = Disabled;
        return ArmSmmu4KSuccess;
    }
};
}
