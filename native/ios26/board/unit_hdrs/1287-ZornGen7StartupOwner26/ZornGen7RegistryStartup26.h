/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "ZornGen7BoardInputs26.h"
#include "ZornGen7CommandDbRegion26.h"
#include "ZornGen7RscRegistry26.h"
#include "ZornGen7RegisterMaps26.h"
#include "ZornGen7SmmuRuntimePm26.h"
#include "ZornGen7SmmuDomain26.h"
#include "ZornGen7AtomicSmmuIo26.h"
#include "ZornGen7SmmuFaultIrq26.h"
#include "ZornGen7SmmuColdController26.h"
#include "ZornGen7SmmuStream26.h"
#include "ZornGen7GmuLoadAuthority26.h"
#include "ZornGen7GmuStartAuthority26.h"
#include "ZornGen7ScmOwner26.h"
#include "ZornGen7GmuIrq26.h"
#include "ZornGen7IccQosAuthority26.h"
struct ZornGen7RegistryStartupResult26 {
    ZornGen7ClockBoardInputResult26 clocks;
    bool commandDbConstructionReturned=false,commandDbPreparationReturned=false,rscReturned=false;
    IOReturn commandDbConstruction=0,commandDbPreparation=0,rscReturn=0;
    bool arcReturned=false;IOReturn arcReturn=0;
    bool clockNodesReturned=false;IOReturn clockNodesReturn=0;
    bool gpuccPrefixReturned=false;ZornGen7Clock::OwnedGpuccPrefixResult gpuccPrefix{};
    bool gccRailsReturned=false;IOReturn gccRailsReturn=0;
    bool gccPrefixReturned=false,clockGraphReturned=false;
    ZornGen7Clock::GccGpuPrefixResult gccPrefix{};
    ZornGen7Clock::GmuClockGraphResult clockGraph{};
    bool clockListReturned=false;ZornGen7Clock::ClockConsumerListResult clockList{};
    bool hubMetadataReturned=false;IOReturn hubMetadataReturn=0;
    bool ddrMetadataReturned=false;IOReturn ddrMetadataReturn=0;
    bool coreInputsReturned=false;IOReturn coreInputsReturn=0;
    bool cxGdscProbeReturned=false;ZornGen7CxGdsc::NativeProbeResult cxGdscProbe{};
    bool cxGdscCoreReturned=false;IOReturn cxGdscCoreReturn=0;
    bool cxCompletionReturned=false;ZornGen7CxGdsc::OwnedCompletionResult cxCompletion{};
    bool smmuPowerReturned=false;IOReturn smmuPowerReturn=0;
    bool registerMappingsReturned=false;IOReturn registerMappingsReturn=0;
    bool smmuPmReturned=false;IOReturn smmuPmReturn=0;
    bool probePrimaryReturned=false;ZornGen7CxGdsc::EnablePrefixResult probePrimary{};
    bool domainProbeReturned=false;IOReturn domainProbeReturn=0;
    bool endpointReservationReturned=false;ZornGen7ColdBoot::OperationResult endpointReservation{ZornGen7ColdBoot::Disposition::Unavailable,ZornGen7ColdBoot::StatusDomain::Unavailable,0,0};
    bool contextViewsReturned=false;IOReturn contextViewsReturn=0;
    bool rootPagesReturned=false;IOReturn rootPagesReturn=0;
    bool sparseArenasReturned=false;IOReturn sparseArenasReturn=0;
    bool gmuImageReturned=false;IOReturn gmuImageReturn=0;
    bool gmuFirmwareSeedReturned=false;IOReturn gmuFirmwareSeedReturn=0;
    bool gmuFirmwareHoldsReturned=false;IOReturn gmuFirmwareHoldsReturn=0;
    bool globalSmmuFaultReturned=false;IOReturn globalSmmuFaultReturn=0;
    bool gmuFaultIrqReturned=false;IOReturn gmuFaultIrqReturn=0;
    bool gmuStreamReturned=false;IOReturn gmuStreamReturn=0;
    bool gmuProgramReturned=false;IOReturn gmuProgramReturn=0;
    bool gmuActivationReturned=false;IOReturn gmuActivationReturn=0;
    bool gmuColdClocksReturned=false;IOReturn gmuColdClocksReturn=0;
    bool gmuAhbReturned=false;IOReturn gmuAhbReturn=0;
    bool cxTimerReturned=false;IOReturn cxTimerReturn=0;
    bool gmuLoadReturned=false;IOReturn gmuLoadReturn=0;
    bool gpuIccInputsReturned=false;IOReturn gpuIccInputsReturn=0;
    bool gpuIccInitialReturned=false;IOReturn gpuIccInitialReturn=0;
    bool gpuIccQosReturned=false;IOReturn gpuIccQosReturn=0;
    bool hwschedIrqArmReturned=false;IOReturn hwschedIrqArmReturn=0;
    bool gpuBootstrapBwReturned=false;IOReturn gpuBootstrapBwReturn=0;
    bool directHfiReturned=false;IOReturn directHfiReturn=0;
    bool gmuVersionsReturned=false;IOReturn gmuVersionsReturn=0;
    bool hostHfiReturned=false;IOReturn hostHfiReturn=0;
    bool hostIrqArmReturned=false;IOReturn hostIrqArmReturn=0;
    bool hostGmuStartReturned=false;IOReturn hostGmuStartReturn=0;
    bool hwschedHfiReturned=false;IOReturn hwschedHfiReturn=0;
    bool gmuConfigReturned=false;IOReturn gmuConfigReturn=0;
    bool gmuIrqReturned=false;IOReturn gmuIrqReturn=0;
    bool pdcRscReturned=false;IOReturn pdcRscReturn=0;
    bool cxSecurityReturned=false;IOReturn cxSecurityReturn=0;
};
// Real uninstalled source sequence. Supplied authority objects implement actual
// independently held conditions; none is created as an always-success peer.
// The real source version is an independent required input. The parent and
// partial CommandDB/RSC outputs remain retained after any uncertain failure.
ZornGen7RegistryStartupResult26 ZornGen7PrepareRegistryStartup26(IOService &actualPlatform,
    IORegistryEntry &actualNativeRoot,const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount,OSObject &actualForeignStorage,OSObject &actualTreeAndAuthorityOwner,
    const ZornGen7ClockWindowAuthority26 &,const ZornGen7OperationGuard26 &,const ZornGen7IccQosAuthority26 &,const ZornGen7SmmuRuntimeAuthority26 &,
    const ZornGen7SmmuBankAuthority26 &,
    const ZornGen7AtomicSmmuGuard26 &,
    const ZornGen7SmmuFaultIrqAuthority26 &,const ZornGen7SmmuColdAuthority26 &,
    const ZornGen7SmmuStreamAuthority26 &,unsigned explicitSmmuPollBudget,
    const ZornGen7CxTimerAuthority26 &,const ZornGen7GmuLoadAuthority26 &,
    OSObject &actualScmAuthorityOwner,const ZornGen7ScmAuthority26 &,uint32_t explicitScmEntryBudgetPerCall,
    const ZornGen7GmuIrqAuthority26 &,const ZornGen7GmuStartAuthority26 &,
    const ZornGen7CommandDbReadAuthority26 &,
    uint32_t independentlyExpectedCommandDbVersion,const uint8_t (&actualArcSourceDigest)[32],IOWorkLoop &,const ZornGen7RscIrqAuthority26 &,
    const ZornGen7RscColdAuthority26 &,ZornGen7InactiveOwner26 *&,
    ZornGen7CommandDbRegion26 *&,ZornGen7RscProvider26 *&,ZornGen7RscProbe26 *&,ZornGen7RegisterMaps26 *&);

// Actual K80 table selection is deliberately a separate prepareHostTables
// phase on the retained parent before host-profile execution. Early GMU/HFI
// validation does not require a fabricated/default power-bin selection.

// Actual creator owns this fresh result in persistent storage. Avoid a large
// returned aggregate on the native startup thread stack. Same source sequence.
void ZornGen7PrepareRegistryStartupInto26(IOService &actualPlatform,
    IORegistryEntry &actualNativeRoot,const HoujiFullHostNativeMemory::Span *actualForeign,
    unsigned actualForeignCount,OSObject &actualForeignStorage,OSObject &actualTreeAndAuthorityOwner,
    const ZornGen7ClockWindowAuthority26 &,const ZornGen7OperationGuard26 &,const ZornGen7IccQosAuthority26 &,const ZornGen7SmmuRuntimeAuthority26 &,
    const ZornGen7SmmuBankAuthority26 &,
    const ZornGen7AtomicSmmuGuard26 &,
    const ZornGen7SmmuFaultIrqAuthority26 &,const ZornGen7SmmuColdAuthority26 &,
    const ZornGen7SmmuStreamAuthority26 &,unsigned explicitSmmuPollBudget,
    const ZornGen7CxTimerAuthority26 &,const ZornGen7GmuLoadAuthority26 &,
    OSObject &actualScmAuthorityOwner,const ZornGen7ScmAuthority26 &,uint32_t explicitScmEntryBudgetPerCall,
    const ZornGen7GmuIrqAuthority26 &,const ZornGen7GmuStartAuthority26 &,
    const ZornGen7CommandDbReadAuthority26 &,
    uint32_t independentlyExpectedCommandDbVersion,const uint8_t (&actualArcSourceDigest)[32],IOWorkLoop &,const ZornGen7RscIrqAuthority26 &,
    const ZornGen7RscColdAuthority26 &,ZornGen7InactiveOwner26 *&,
    ZornGen7CommandDbRegion26 *&,ZornGen7RscProvider26 *&,ZornGen7RscProbe26 *&,ZornGen7RegisterMaps26 *&,ZornGen7RegistryStartupResult26 &actualFreshOutput);
