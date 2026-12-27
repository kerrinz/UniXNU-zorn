// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ArmSmmu4KProgram.h"
#include <IOKit/IOService.h>
// Cold-controller authority is distinct from bank/stream/fault-control grants.
// The real owner holds ALL clients,including secure/foreign users,quiesced and
// drained;owns all mapping groups/context banks and global invalidation;and
// authorizes source initialization plus the final CLIENTPD clear. It retains
// that exclusion/resources on failure. A disabled sCR0,snapshot,DT,CPU bitmap
// or ownership of GMU SID5 alone establishes none of these conditions.
struct ZornGen7SmmuColdAuthority26 {
    void *cookie=nullptr;
    int (*acquireActualColdController)(void *,IOService &actualController,
        const uint32_t (&actualId)[3],uint32_t actualCr0,uint32_t proposedCr0,
        unsigned actualGroups,unsigned actualBanks,size_t actualContextBase,
        size_t actualRegisterStride)=nullptr;
};
namespace ZornGen7SmmuCold26 {
// Actual ID-derived register geometry,not CPU page size or a hardware lease.
struct Geometry {uint32_t id[3]{};unsigned groups=0,banks=0;size_t contextBase=0,stride=0;bool matching=false;};
enum class Stage {Unavailable,Observed,GlobalFault,Streams,Contexts,Invalidation,Synchronization,Enable,Returned};
struct Result {
    Stage stage=Stage::Unavailable;bool attempted=false,complete=false;
    int lastRaw=0;size_t lastOffset=0;uint32_t lastValue=0;bool lastWrite=false,lastReturned=false;
    uint32_t cr0Before=0,cr0Expected=0,cr0Readback=0,globalFsrBefore=0,globalFsrAfter=0,syncStatus=0;
    unsigned snapshotGroups=0,snapshotBanks=0,streamsInitialized=0,banksInitialized=0,syncReads=0;
    uint32_t smrBefore[256]{},s2crBefore[256]{},sctlrBefore[256]{},fsrBefore[256]{};
};
// Source arm_smmu_device_reset non-handoff/unassigned-bank branch. This
// candidate deliberately selects its source disable_bypass=true branch for
// unmatched faults;it does not claim the Android boot's module parameter.
// Caller has the genuine whole-controller grant;all I/O still uses the actual
// retained per-access backend. No simulated provider or automatic recovery.
bool ExpectedCr0(const Geometry &,uint32_t before,uint32_t &out);
IOReturn Initialize(const ArmSmmu4KIo &,const Geometry &,uint32_t actualBefore,
    unsigned explicitPollBudget,const volatile uint32_t &actualFaultLatch,Result &actualFreshResult);
}
