// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7PlatformBoardStart26.h"
#include "ZornGen7NativeBoardStage26.h"
#include "ZornGen7StartupOwner26.h"
#include "ZornGen7NativeDtEntry26.h"
#include "ZornGen7RegistryNames26.h"
#include <IOKit/IODeviceTreeSupport.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
static_assert(static_cast<uint32_t>(ZornGen7NativeBoardStage26::Phase::Prepared)==ZornGen7BoardPreparedPhase26);
void ZornGen7PreparePlatformBoardStage26(IOService &platform,IORegistryEntry &root,OSObject &owner,
    IORecursiveLock &composition,ZornGen7NativeBoardStage26 *&stage,IORegistryEntry *(&retained)[4],
    ZornGen7PlatformBoardStatus26 &out)
{
    out={};out.inputReturned=true;
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !IORecursiveLockHaveLock(&composition) || IOService::getPlatform()!=&platform || stage)return;
    const char *paths[4]={ZornGen7RegistryNames26::Paths[0],ZornGen7RegistryNames26::Paths[1],"gcc","arm-io/gpucc"};
    for(unsigned i=0;i<4;++i){
        if(retained[i]){out.inputRaw=kIOReturnExclusiveAccess;return;}
        OSSharedPtr<IORegistryEntry> node(IORegistryEntry::fromPath(paths[i],gIODTPlane,nullptr,nullptr,&root),OSNoRetain);
        if(!node){out.inputRaw=kIOReturnNotFound;return;}
        // Reject an attached/matched provider;never seize live state. Adoption
        // eligibility is CPU topology only,not clock/power/security permission.
        if(!ZornGen7NativeDtEntry26::canPromote(*node)){out.inputRaw=kIOReturnExclusiveAccess;return;}
        retained[i]=node.detach();
    }
    out.inputRaw=kIOReturnSuccess;
    // The explicit fresh preparation-only platform entry has no GPU backing
    // imports or earlier GPU startup caller. It owns this empty import list;
    // this says nothing about other XNU/UFS memory or active hardware masters.
    out.preparationRaw=ZornGen7NativeBoardStage26::createAndPrepare(platform,root,nullptr,0,
        owner,owner,composition,stage);out.preparationReturned=true;
    if(stage){
        const auto actual=stage->readStatus();out.stage.phase=static_cast<uint32_t>(actual.phase);
        out.stage.boardConstructionReturned=actual.boardConstructionReturned;out.stage.boardPreparationReturned=actual.boardPreparationReturned;
        out.stage.boardConstructionRaw=actual.boardConstructionRaw;out.stage.clocksReturned=actual.clocksReturned;
        out.stage.clocksRaw=actual.clocksRaw;out.stage.xoReturned=actual.xoReturned;out.stage.xoCoreInitialized=actual.xoCoreInitialized;
        out.stage.providerClaimRequested=actual.providerClaimRequested;
        out.stage.providerClaimAttempted=actual.providerClaimAttempted;
        out.stage.providerClaimHeld=actual.providerClaimHeld;
        out.stage.providerClaimRaw=actual.providerClaimRaw;
        const auto copyProvider=[](const ZornGen7NativeBoardStage26::ProviderObservation &from,
            ZornGen7PlatformBoardStatus26::ProviderObservation &to){
            to.entryFound=from.entryFound;to.serviceFound=from.serviceFound;to.parentFound=from.parentFound;
            to.isOpen=from.isOpen;to.isInactive=from.isInactive;
            to.parentIsOpen=from.parentIsOpen;to.parentIsInactive=from.parentIsInactive;
            to.entryId=from.entryId;to.parentId=from.parentId;
            for(unsigned i=0;i<sizeof(to.className);++i)to.className[i]=from.className[i];
            for(unsigned i=0;i<sizeof(to.parentClassName);++i)to.parentClassName[i]=from.parentClassName[i];
        };
        copyProvider(actual.gpuProvider,out.stage.gpuProvider);
        copyProvider(actual.gmuProvider,out.stage.gmuProvider);
        // Both observations came from this same retained native DT root.
        // Matching parent registry IDs are useful for the next owner-binding
        // step, but this census never treats them as a start authorization.
        const auto &gpu=out.stage.gpuProvider;
        const auto &gmu=out.stage.gmuProvider;
        out.stage.gpuGmuShareParentObserved =
            gpu.entryFound && gpu.serviceFound && gpu.parentFound && gpu.entryId && gpu.parentId &&
            gmu.entryFound && gmu.serviceFound && gmu.parentFound && gmu.entryId && gmu.parentId &&
            gpu.entryId != gmu.entryId && gpu.parentId == gmu.parentId;
    }
}

bool ZornGen7PlatformBoardStageGpuProviderClaimsHeld26(ZornGen7NativeBoardStage26 &stage)
{return stage.gpuProviderClaimsHeld();}

IOReturn ZornGen7SchedulePlatformDirect26(IOService &platform,IORegistryEntry &root,OSObject &owner,
    IORecursiveLock &composition,ZornGen7NativeBoardStage26 &prepared,
    const ZornGen7StartupGpuInputs26 &input,ZornGen7PlatformDirectStage26 stage,
    ZornGen7StartupOwner26 *&output)
{
    const auto &source=input.host.startup;
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !IORecursiveLockHaveLock(&composition) || IOService::getPlatform()!=&platform || output ||
       &source.platform!=&platform || &source.root!=&root || source.foreignCount ||
       !prepared.matchesPreparedInputs(platform,root,nullptr,0,owner,owner))return kIOReturnBadArgument;
    // Bind actual topology/inventory ownership to this platform. The caller's
    // separately retained code/storage owner keeps every real callback alive;
    // no authority function or numeric input is manufactured here.
    const ZornGen7StartupInputs26 bound{platform,root,owner,owner,source.scmOwner,
        nullptr,0,source.commandDbVersion,source.arcDigest,source.smmuPollBudget,source.scmEntryBudget,
        source.clocks,source.registers,source.iccQos,source.smmuPm,source.banks,source.atomic,
        source.smmuFaults,source.smmuCold,source.streams,source.cxTimer,source.load,source.scm,
        source.gmuIrqs,source.gmuStart,source.commandDb,source.rscIrqs,source.rscCold};
    const ZornGen7StartupHostInputs26 host{bound,input.host.actualStockAccessOwner,
        input.host.stockMap,input.host.stockAtomic,input.host.explicitStockLockPollBudget};
    const ZornGen7StartupGpuInputs26 gpu{host,input.actualGpuStartOwner,input.gpuStart,
        input.actualGpuMmuOwner,input.gpuMmu,input.actualGpuRegisterOwner,input.gpuRegisters,
        input.actualGpuIrqOwner,input.gpuIrqs,input.actualCpStartOwner,input.cpStart,
        input.actualZapOwner,input.zap,input.actualBootstrapOwner,input.bootstrap,
        input.actualDirectRuntimeOwner,input.runtime,input.explicitVmSpanBudget};
    switch(stage){
    case ZornGen7PlatformDirectStage26::GpuPrefix:
        return ZornGen7StartupOwner26::createAndSchedulePreparedGpuPrefix(gpu,prepared,output);
    case ZornGen7PlatformDirectStage26::KernelImage:
        return ZornGen7StartupOwner26::createAndSchedulePreparedKernelImage(gpu,prepared,output);
    case ZornGen7PlatformDirectStage26::KernelIo:
        return ZornGen7StartupOwner26::createAndSchedulePreparedKernelIo(gpu,prepared,output);
    case ZornGen7PlatformDirectStage26::ConsoleImage:
        return ZornGen7StartupOwner26::createAndSchedulePreparedConsoleImage(gpu,prepared,output);
    }
    return kIOReturnBadArgument;
}

IOReturn ZornGen7SchedulePlatformAuthenticatedPrefix26(IOService &platform,IORegistryEntry &root,OSObject &owner,
    IORecursiveLock &composition,ZornGen7NativeBoardStage26 &prepared,
    const ZornGen7StartupAuthenticatedPrefixInputs26 &input,ZornGen7StartupOwner26 *&output)
{
    const auto &source=input.host.startup;
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !IORecursiveLockHaveLock(&composition) || IOService::getPlatform()!=&platform || output ||
       &source.platform!=&platform || &source.root!=&root || source.foreignCount ||
       !prepared.matchesPreparedInputs(platform,root,nullptr,0,owner,owner))return kIOReturnBadArgument;
    const ZornGen7StartupInputs26 bound{platform,root,owner,owner,source.scmOwner,
        nullptr,0,source.commandDbVersion,source.arcDigest,source.smmuPollBudget,source.scmEntryBudget,
        source.clocks,source.registers,source.iccQos,source.smmuPm,source.banks,source.atomic,
        source.smmuFaults,source.smmuCold,source.streams,source.cxTimer,source.load,source.scm,
        source.gmuIrqs,source.gmuStart,source.commandDb,source.rscIrqs,source.rscCold};
    const ZornGen7StartupHostInputs26 host{bound,input.host.actualStockAccessOwner,
        input.host.stockMap,input.host.stockAtomic,input.host.explicitStockLockPollBudget};
    const ZornGen7StartupAuthenticatedPrefixInputs26 prefix{host,input.actualGpuStartOwner,input.gpuStart,
        input.actualGpuMmuOwner,input.gpuMmu,input.actualGpuRegisterOwner,input.gpuRegisters,
        input.actualGpuIrqOwner,input.gpuIrqs,input.actualCpStartOwner,input.cpStart,
        input.actualZapOwner,input.zap,input.actualBootstrapOwner,input.bootstrap};
    return ZornGen7StartupOwner26::createAndSchedulePreparedAuthenticatedPrefix(prefix,prepared,output);
}

IOReturn ZornGen7SchedulePlatformCommandDb26(IOService &platform,IORegistryEntry &root,OSObject &owner,
    IORecursiveLock &composition,ZornGen7NativeBoardStage26 &prepared,
    const ZornGen7StartupInputs26 &source,
    ZornGen7StartupOwner26 *&output)
{
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !IORecursiveLockHaveLock(&composition) || IOService::getPlatform()!=&platform || output ||
       &source.platform!=&platform || &source.root!=&root || source.foreignCount ||
       !prepared.matchesPreparedInputs(platform,root,nullptr,0,owner,owner))return kIOReturnBadArgument;
    // Bind actual topology/inventory ownership to this platform. The caller's
    // separately retained code/storage owner keeps every real callback alive;
    // no authority function or numeric input is manufactured here.
    const ZornGen7StartupInputs26 bound{platform,root,owner,owner,source.scmOwner,
        nullptr,0,source.commandDbVersion,source.arcDigest,source.smmuPollBudget,source.scmEntryBudget,
        source.clocks,source.registers,source.iccQos,source.smmuPm,source.banks,source.atomic,
        source.smmuFaults,source.smmuCold,source.streams,source.cxTimer,source.load,source.scm,
        source.gmuIrqs,source.gmuStart,source.commandDb,source.rscIrqs,source.rscCold};
    return ZornGen7StartupOwner26::createAndSchedulePreparedCommandDbPrefix(bound,prepared,output);
}

IOReturn ZornGen7SchedulePlatformCommandDbObservation26(IOService &platform,IORegistryEntry &root,OSObject &owner,
    IORecursiveLock &composition,ZornGen7NativeBoardStage26 &prepared,
    const ZornGen7StartupInputs26 &source,
    ZornGen7StartupOwner26 *&output)
{
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !IORecursiveLockHaveLock(&composition) || IOService::getPlatform()!=&platform || output ||
       &source.platform!=&platform || &source.root!=&root || source.foreignCount ||
       !prepared.matchesPreparedInputs(platform,root,nullptr,0,owner,owner))return kIOReturnBadArgument;
    // Bind actual topology/inventory ownership to this platform. The caller's
    // separately retained code/storage owner keeps every real callback alive;
    // no authority function or numeric input is manufactured here.
    const ZornGen7StartupInputs26 bound{platform,root,owner,owner,source.scmOwner,
        nullptr,0,source.commandDbVersion,source.arcDigest,source.smmuPollBudget,source.scmEntryBudget,
        source.clocks,source.registers,source.iccQos,source.smmuPm,source.banks,source.atomic,
        source.smmuFaults,source.smmuCold,source.streams,source.cxTimer,source.load,source.scm,
        source.gmuIrqs,source.gmuStart,source.commandDb,source.rscIrqs,source.rscCold};
    return ZornGen7StartupOwner26::createAndSchedulePreparedCommandDbObservation(bound,prepared,output);
}

bool ZornGen7CopyCompletedPlatformCommandDbObservation26(ZornGen7StartupOwner26 &owner,ZornGen7CommandDbWorkerObservation26 &out)
{return owner.copyCompletedCommandDbObservation(out);}

IOReturn ZornGen7SchedulePlatformCommandDbObservationOnly26(IOService &platform,IORegistryEntry &root,OSObject &owner,
    IORecursiveLock &composition,ZornGen7NativeBoardStage26 &prepared,ZornGen7StartupOwner26 *&out)
{
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !IORecursiveLockHaveLock(&composition) || IOService::getPlatform()!=&platform || out ||
       !prepared.matchesPreparedInputs(platform,root,nullptr,0,owner,owner))return kIOReturnBadArgument;
    return ZornGen7StartupOwner26::createAndSchedulePreparedCommandDbObservationOnly(platform,root,owner,owner,prepared,out);
}

bool ZornGen7CopyCompletedPlatformCommandDbStatus26(ZornGen7StartupOwner26 &owner,ZornGen7CommandDbStatus26 &out)
{return owner.copyCompletedCommandDbStatus(out);}

IOReturn ZornGen7SchedulePlatformCapturedCommandDb26(IOService &platform,IORegistryEntry &root,OSObject &owner,
    IORecursiveLock &composition,ZornGen7NativeBoardStage26 &prepared,ZornGen7StartupOwner26 *&out)
{
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       !IORecursiveLockHaveLock(&composition) || IOService::getPlatform()!=&platform || out ||
       !prepared.matchesPreparedInputs(platform,root,nullptr,0,owner,owner))return kIOReturnBadArgument;
    return ZornGen7StartupOwner26::createAndSchedulePreparedCommandDbCapturedResources(platform,root,owner,owner,prepared,out);
}
bool ZornGen7CopyCompletedPlatformCapturedCommandDb26(ZornGen7StartupOwner26 &owner,ZornGen7CommandDbCapturedStatus26 &out)
{return owner.copyCompletedCommandDbCapturedResources(out);}

bool ZornGen7CopyCompletedPlatformRscControllerRead26(ZornGen7StartupOwner26 &owner,ZornGen7RscControllerStatus26 &out,IOReturn &raw)
{return owner.copyCompletedRscControllerRead(out,raw);}

bool ZornGen7CopyCompletedPlatformRscManaged26(ZornGen7StartupOwner26 &owner,ZornGen7RscManagedStatus26 &out)
{return owner.copyCompletedRscManagedStatus(out);}

bool ZornGen7CopyCompletedPlatformStartupResult26(ZornGen7StartupOwner26 &owner,ZornGen7RegistryStartupResult26 &out)
{return owner.copyCompletedResult(out);}
