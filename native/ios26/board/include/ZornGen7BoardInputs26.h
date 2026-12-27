// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornGen7InactiveOwner26.h"

struct ZornGen7BoardInputResult26 {
    bool constructionReturned = false;
    IOReturn constructionStatus = kIOReturnNotReady;
    bool preparationReturned = false;
    ZornGen7InactiveOwner26::Result preparation = {};
};

// Private uninstalled source entry. The caller owns the real attached GPU/GMU
// providers and freezes both resource lists during this call. Foreign spans
// describe the actual complete immutable existing-backing inventory retained
// by actualForeignStorage. These are prerequisites, never fabricated here.
// Actual partial construction remains in ownerOutput on failure. This entry
// does not enable a bus node/service, issue a hardware claim, start a thread,
// map registers, program PRR/SMMU, call fhr_run, or start/stop any device.
ZornGen7BoardInputResult26 ZornGen7PrepareBoardInputs26(
    IOService &actualPlatform, IOService &actualGpuProvider,
    IOService &actualGmuProvider,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    ZornGen7InactiveOwner26 *&ownerOutput);

// Alternative private source composition for genuine unconsumed K80 ADT
// entries, using the actual IODT platform expert and standard resource
// translation. Caller holds exclusive node/topology access throughout;
// init transfers DT links, so already constructed service nodes are refused.
// No lookup of a guessed path, publication, component selection or execution.
ZornGen7BoardInputResult26 ZornGen7PreparePlatformBoardInputs26(
    IODTPlatformExpert &actualPlatform, IORegistryEntry &actualGpuNode,
    IORegistryEntry &actualGmuNode,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    ZornGen7InactiveOwner26 *&ownerOutput);

// Genuine relative-registry producer; same complete immutable foreign backing
// inventory and retained-failure CPU preparation contract. No boot installation.
ZornGen7BoardInputResult26 ZornGen7PrepareRegistryBoardInputs26(
    IOService &actualPlatform, IORegistryEntry &actualNativeDtRoot,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    ZornGen7InactiveOwner26 *&ownerOutput);

struct ZornGen7ClockBoardInputResult26 {
    ZornGen7BoardInputResult26 board;
    bool clocksReturned = false;
    IOReturn clocksStatus = kIOReturnNotReady;
    bool xoReturned = false;
    ZornGen7Clock::ClockCoreFactoryResult xo{};
};
// Explicit registry preparation including the independently authorized real
// read/write clock windows. A failed clock step prevents runtime borrowing.
ZornGen7ClockBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithClocks26(
    IOService &actualPlatform, IORegistryEntry &actualNativeDtRoot,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    OSObject &actualStableTreeAndClockAuthorityOwner,
    const ZornGen7ClockWindowAuthority26 &actualClockAuthority,
    ZornGen7InactiveOwner26 *&ownerOutput);
// Fresh private native controller construction;no external clock grant.
ZornGen7ClockBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithNativeClocks26(
    IOService &actualPlatform, IORegistryEntry &actualNativeDtRoot,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    OSObject &actualStableTreeAndClockAuthorityOwner,
    ZornGen7InactiveOwner26 *&ownerOutput);

struct ZornGen7SnapshotBoardInputResult26 {
    ZornGen7ClockBoardInputResult26 clocks;
    bool snapshotReturned=false;
    IOReturn snapshotStatus=kIOReturnNotReady;
};
ZornGen7SnapshotBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithSnapshot26(
    IOService &actualPlatform,IORegistryEntry &actualNativeDtRoot,
    const HoujiFullHostNativeMemory::Span *actualForeign,unsigned actualForeignCount,
    OSObject &actualForeignStorage,OSObject &actualStableTreeAndClockAuthorityOwner,
    const ZornGen7ClockWindowAuthority26 &actualClockAuthority,
    IOMemoryDescriptor &actualCompleteReadonlyCommandDb,uint32_t independentlyExpectedVersion,
    OSObject &actualCommandDbSourceOwner,ZornGen7InactiveOwner26 *&ownerOutput);

struct ZornGen7RscBoardInputResult26 {
    ZornGen7SnapshotBoardInputResult26 snapshot;
    bool rscReturned=false;
    IOReturn rscStatus=kIOReturnNotReady;
};
ZornGen7RscBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithRsc26(
    IOService &,IORegistryEntry &,const HoujiFullHostNativeMemory::Span *,unsigned,
    OSObject &actualForeignStorage,OSObject &actualStableTreeAndClockAuthorityOwner,
    const ZornGen7ClockWindowAuthority26 &,IOMemoryDescriptor &actualCompleteReadonlyCommandDb,
    uint32_t independentlyExpectedVersion,OSObject &actualCommandDbSourceOwner,
    const ZornGen7RscInputs26 &,ZornGen7InactiveOwner26 *&);
