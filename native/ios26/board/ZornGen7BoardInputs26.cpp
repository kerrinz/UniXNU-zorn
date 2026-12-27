// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7BoardInputs26.h"

ZornGen7BoardInputResult26 ZornGen7PrepareBoardInputs26(
    IOService &actualPlatform, IOService &actualGpuProvider,
    IOService &actualGmuProvider,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    ZornGen7InactiveOwner26 *&ownerOutput)
{
    ZornGen7BoardInputResult26 result;
    result.constructionStatus =
        ZornGen7InactiveOwner26::create(actualPlatform, ownerOutput);
    result.constructionReturned = true;
    if (result.constructionStatus) return result;
    result.preparation = ownerOutput->prepare(actualForeign, actualForeignCount,
                                             actualForeignStorage);
    result.preparationReturned = true;
    if (result.preparation.phase != ZornGen7InactiveOwner26::Phase::PreparedCpuOnly ||
        !result.preparation.zeroPreparedCpuOnly) return result;
    result.preparation = ownerOutput->captureDeviceMemory(actualGpuProvider,
                                                          actualGmuProvider);
    // Return the actual phase/partial references; no completion-to-hardware
    // promotion, automatic cleanup or second construction/preparation attempt.
    return result;
}

ZornGen7BoardInputResult26 ZornGen7PreparePlatformBoardInputs26(
    IODTPlatformExpert &actualPlatform, IORegistryEntry &actualGpuNode,
    IORegistryEntry &actualGmuNode,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    ZornGen7InactiveOwner26 *&ownerOutput)
{
    ZornGen7BoardInputResult26 result;
    result.constructionStatus =
        ZornGen7InactiveOwner26::create(actualPlatform, ownerOutput);
    result.constructionReturned = true;
    if (result.constructionStatus) return result;
    result.preparation = ownerOutput->prepare(actualForeign, actualForeignCount,
                                             actualForeignStorage);
    result.preparationReturned = true;
    if (result.preparation.phase != ZornGen7InactiveOwner26::Phase::PreparedCpuOnly ||
        !result.preparation.zeroPreparedCpuOnly) return result;
    result.preparation = ownerOutput->preparePlatformProviders(actualGpuNode,
                                                               actualGmuNode);
    return result;
}

ZornGen7BoardInputResult26 ZornGen7PrepareRegistryBoardInputs26(
    IOService &actualPlatform, IORegistryEntry &actualNativeDtRoot,
    const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount, OSObject &actualForeignStorage,
    ZornGen7InactiveOwner26 *&ownerOutput)
{
    ZornGen7BoardInputResult26 result;
    result.constructionStatus =
        ZornGen7InactiveOwner26::create(actualPlatform, ownerOutput);
    result.constructionReturned = true;
    if (result.constructionStatus) return result;
    result.preparation = ownerOutput->prepare(actualForeign, actualForeignCount,
                                             actualForeignStorage);
    result.preparationReturned = true;
    if (result.preparation.phase != ZornGen7InactiveOwner26::Phase::PreparedCpuOnly ||
        !result.preparation.zeroPreparedCpuOnly) return result;
    result.preparation = ownerOutput->prepareRegistryProviders(actualNativeDtRoot);
    return result;
}

ZornGen7ClockBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithClocks26(
    IOService &platform, IORegistryEntry &root,
    const HoujiFullHostNativeMemory::Span *foreign, unsigned count,
    OSObject &foreignStorage, OSObject &clockAuthorityOwner,
    const ZornGen7ClockWindowAuthority26 &authority,
    ZornGen7InactiveOwner26 *&ownerOutput)
{
    ZornGen7ClockBoardInputResult26 result;
    result.board=ZornGen7PrepareRegistryBoardInputs26(platform,root,foreign,count,foreignStorage,ownerOutput);
    if(!result.board.constructionReturned || result.board.constructionStatus ||
       !result.board.preparationReturned ||
       result.board.preparation.phase!=ZornGen7InactiveOwner26::Phase::ResourcesRetainedCpuOnly)
        return result;
    result.clocksStatus=ownerOutput->prepareClockResources(root,clockAuthorityOwner,authority);
    result.clocksReturned=true;
    if(result.clocksStatus)return result;
    result.xo=ownerOutput->prepareBoardXo();
    result.xoReturned=true;
    return result;
}

ZornGen7ClockBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithNativeClocks26(
    IOService &platform, IORegistryEntry &root,
    const HoujiFullHostNativeMemory::Span *foreign, unsigned count,
    OSObject &foreignStorage, OSObject &clockAuthorityOwner,
    ZornGen7InactiveOwner26 *&ownerOutput)
{
    ZornGen7ClockBoardInputResult26 result;
    result.board=ZornGen7PrepareRegistryBoardInputs26(platform,root,foreign,count,foreignStorage,ownerOutput);
    if(!result.board.constructionReturned || result.board.constructionStatus ||
       !result.board.preparationReturned ||
       result.board.preparation.phase!=ZornGen7InactiveOwner26::Phase::ResourcesRetainedCpuOnly)
        return result;
    result.clocksStatus=ownerOutput->prepareNativeClockResources(root,clockAuthorityOwner);
    result.clocksReturned=true;
    if(result.clocksStatus)return result;
    result.xo=ownerOutput->prepareBoardXo();
    result.xoReturned=true;
    return result;
}

ZornGen7SnapshotBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithSnapshot26(
    IOService &platform,IORegistryEntry &root,
    const HoujiFullHostNativeMemory::Span *foreign,unsigned count,
    OSObject &foreignStorage,OSObject &clockOwner,const ZornGen7ClockWindowAuthority26 &authority,
    IOMemoryDescriptor &commandDb,uint32_t version,OSObject &commandDbOwner,
    ZornGen7InactiveOwner26 *&ownerOutput)
{
    ZornGen7SnapshotBoardInputResult26 result;
    result.clocks=ZornGen7PrepareRegistryBoardInputsWithClocks26(platform,root,foreign,count,
        foreignStorage,clockOwner,authority,ownerOutput);
    if(!result.clocks.clocksReturned || result.clocks.clocksStatus ||
       !result.clocks.xoReturned || !result.clocks.xo.core_initialized)return result;
    result.snapshotStatus=ownerOutput->prepareCommandDbSnapshot(commandDb,version,commandDbOwner);
    result.snapshotReturned=true;return result;
}

ZornGen7RscBoardInputResult26 ZornGen7PrepareRegistryBoardInputsWithRsc26(
    IOService &platform,IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned count,
    OSObject &foreignOwner,OSObject &treeOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    IOMemoryDescriptor &snapshot,uint32_t version,OSObject &snapshotOwner,
    const ZornGen7RscInputs26 &rsc,ZornGen7InactiveOwner26 *&output)
{
    ZornGen7RscBoardInputResult26 result;
    result.snapshot=ZornGen7PrepareRegistryBoardInputsWithSnapshot26(platform,root,foreign,count,
        foreignOwner,treeOwner,clockAuthority,snapshot,version,snapshotOwner,output);
    if(!result.snapshot.snapshotReturned || result.snapshot.snapshotStatus!=kIOReturnSuccess || !output)return result;
    result.rscStatus=output->prepareRscRuntime(rsc);result.rscReturned=true;return result;
}
