/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ZornGen7RegistryStartup26.h"
#include "ZornGen7CommandDbReadIntent26.h"
#include "ZornGen7CommandDbStatus26.h"
#include "ZornGen7NativeBoardStage26.h"
#include <pexpert/pexpert.h>
ZornGen7RegistryStartupResult26 ZornGen7PrepareRegistryStartup26(IOService &platform,
    IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned foreignCount,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    const ZornGen7OperationGuard26 &registerGuard,const ZornGen7IccQosAuthority26 &iccQosAuthority,
    const ZornGen7SmmuRuntimeAuthority26 &smmuPmAuthority,
    const ZornGen7SmmuBankAuthority26 &bankAuthority,
    const ZornGen7AtomicSmmuGuard26 &atomicGuard,
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaultAuthority,const ZornGen7SmmuColdAuthority26 &smmuColdAuthority,
    const ZornGen7SmmuStreamAuthority26 &streamAuthority,unsigned smmuPollBudget,
    const ZornGen7CxTimerAuthority26 &cxTimerAuthority,const ZornGen7GmuLoadAuthority26 &gmuLoadAuthority,
    OSObject &scmAuthorityOwner,const ZornGen7ScmAuthority26 &scmAuthority,uint32_t scmEntryBudget,
    const ZornGen7GmuIrqAuthority26 &gmuIrqAuthority,const ZornGen7GmuStartAuthority26 &gmuStartAuthority,
    const ZornGen7CommandDbReadAuthority26 &commandDbAuthority,uint32_t version,const uint8_t (&arcDigest)[32],IOWorkLoop &loop,
    const ZornGen7RscIrqAuthority26 &irqAuthority,const ZornGen7RscColdAuthority26 &coldAuthority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7RscProvider26 *&rsc,ZornGen7RscProbe26 *&probe,ZornGen7RegisterMaps26 *&registerMaps)
{
    ZornGen7RegistryStartupResult26 out;
    ZornGen7PrepareRegistryStartupInto26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,clockAuthority,registerGuard,iccQosAuthority,smmuPmAuthority,bankAuthority,atomicGuard,smmuFaultAuthority,smmuColdAuthority,streamAuthority,smmuPollBudget,cxTimerAuthority,gmuLoadAuthority,scmAuthorityOwner,scmAuthority,scmEntryBudget,gmuIrqAuthority,gmuStartAuthority,commandDbAuthority,version,arcDigest,loop,irqAuthority,coldAuthority,parent,commandDb,rsc,probe,registerMaps,out);
    return out;
}

bool ZornGen7PrepareNativeClockPrefixInto26(ZornGen7InactiveOwner26 &parent,IORegistryEntry &root,
    IOService &rsc,OSObject &treeOwner,const uint8_t (&arcDigest)[32],ZornGen7RegistryStartupResult26 &out)
{
    out.arcReturn=parent.prepareArcNodes(root,rsc,treeOwner,arcDigest);out.arcReturned=true;
    if(out.arcReturn!=kIOReturnSuccess)return false;
    out.clockNodesReturn=parent.prepareClockNodes(root,treeOwner);out.clockNodesReturned=true;
    if(out.clockNodesReturn!=kIOReturnSuccess)return false;
    out.gccRailsReturn=parent.prepareGccClockRails();out.gccRailsReturned=true;
    if(out.gccRailsReturn!=kIOReturnSuccess)return false;
    out.gccPrefix=parent.prepareGccGpuClockPrefix();out.gccPrefixReturned=true;
    if(!out.gccPrefix.native_closure_prefix_returned)return false;
    out.gpuccPrefix=parent.prepareNativeGpuccPrefix();out.gpuccPrefixReturned=true;
    if(!out.gpuccPrefix.source_prefix_complete)return false;
    out.clockGraph=parent.prepareNativeGmuClockGraph();out.clockGraphReturned=true;
    if(!out.clockGraph.cpu_graph_complete)return false;
    out.clockList=parent.prepareNativeGmuClockList();out.clockListReturned=true;
    if(out.clockList.assessment!=ZornGen7Clock::ClockConsumerListAssessment::ListPublished)return false;
    return true;
}

bool ZornGen7PrepareNativeDomainPrefixInto26(ZornGen7InactiveOwner26 &parent,IORegistryEntry &root,
    OSObject &treeOwner,ZornGen7RegistryStartupResult26 &out)
{
    out.hubMetadataReturn=parent.prepareGen79HubMetadata();out.hubMetadataReturned=true;
    if(out.hubMetadataReturn!=kIOReturnSuccess)return false;
    out.ddrMetadataReturn=parent.prepareDdrMetadata(root,treeOwner);out.ddrMetadataReturned=true;
    if(out.ddrMetadataReturn!=kIOReturnSuccess)return false;
    out.coreInputsReturn=parent.prepareGen79CoreInputs();out.coreInputsReturned=true;
    if(out.coreInputsReturn!=kIOReturnSuccess)return false;
    out.cxGdscProbe=parent.prepareCxGdscRegisters();out.cxGdscProbeReturned=true;
    if(!out.cxGdscProbe.native_prefix_returned)return false;
    out.cxGdscCoreReturn=parent.prepareCxGdscCore(root,treeOwner);out.cxGdscCoreReturned=true;
    if(out.cxGdscCoreReturn!=kIOReturnSuccess)return false;
    out.cxCompletion=parent.prepareCxCompletion();out.cxCompletionReturned=true;
    if(!out.cxCompletion.registered)return false;
    out.smmuPowerReturn=parent.prepareSmmuPowerResources(root,treeOwner);out.smmuPowerReturned=true;
    if(out.smmuPowerReturn!=kIOReturnSuccess)return false;
    return true;
}

static void prepareRegistryStartupImpl26(IOService &platform,
    IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned foreignCount,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    const ZornGen7OperationGuard26 &registerGuard,const ZornGen7IccQosAuthority26 &iccQosAuthority,
    const ZornGen7SmmuRuntimeAuthority26 &smmuPmAuthority,
    const ZornGen7SmmuBankAuthority26 &bankAuthority,
    const ZornGen7AtomicSmmuGuard26 &atomicGuard,
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaultAuthority,const ZornGen7SmmuColdAuthority26 &smmuColdAuthority,
    const ZornGen7SmmuStreamAuthority26 &streamAuthority,unsigned smmuPollBudget,
    const ZornGen7CxTimerAuthority26 &cxTimerAuthority,const ZornGen7GmuLoadAuthority26 &gmuLoadAuthority,
    OSObject &scmAuthorityOwner,const ZornGen7ScmAuthority26 &scmAuthority,uint32_t scmEntryBudget,
    const ZornGen7GmuIrqAuthority26 &gmuIrqAuthority,const ZornGen7GmuStartAuthority26 &gmuStartAuthority,
    const ZornGen7CommandDbReadAuthority26 &commandDbAuthority,uint32_t version,const uint8_t (&arcDigest)[32],IOWorkLoop &loop,
    const ZornGen7RscIrqAuthority26 &irqAuthority,const ZornGen7RscColdAuthority26 &coldAuthority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7RscProvider26 *&rsc,ZornGen7RscProbe26 *&probe,ZornGen7RegisterMaps26 *&registerMaps,ZornGen7RegistryStartupResult26 &out,bool nativeOwnedClocks,ZornGen7NativeBoardStage26 *prepared=nullptr,OSObject *borrower=nullptr,bool resourceRoute=false,ZornGen7CommandDbReadIntent26 *capturedIntent=nullptr,ZornGen7CommandDbCapturedStatus26 *captured=nullptr)
{
    unsigned nativeSmmuSelection=0;
    if(PE_parse_boot_argn("zorn26_native_smmu_full",&nativeSmmuSelection,sizeof(nativeSmmuSelection)) &&
       nativeSmmuSelection>1)return;
    const bool nativeSmmu=nativeSmmuSelection==1;
    if(nativeSmmu && (!nativeOwnedClocks || !smmuPmAuthority.admitRuntimeUse || !bankAuthority.acquireActualBank))return;
    if((capturedIntent==nullptr)!=(captured==nullptr))return;
    if(capturedIntent && (!prepared || !borrower || !nativeOwnedClocks || !resourceRoute || !capturedIntent->isCapturedResourceIntent()))return;
    if(parent || commandDb || rsc || probe || registerMaps || !smmuPollBudget || smmuPollBudget>1048576 ||
       !gmuLoadAuthority.acquireResetHeldFirmwareLoad || (!nativeSmmu && !cxTimerAuthority.acquireFreshTimerWindow) || !scmEntryBudget ||
       !scmAuthority.acquireExclusiveCxEpoch || !iccQosAuthority.acquireExclusiveProgrammingWindow ||
       !gmuStartAuthority.acquireColdStartWindow || !gmuStartAuthority.acquireHfiQueueReset)return;
    if(prepared){
        if(!nativeOwnedClocks || !borrower || !prepared->takePreparedPrefixOnce(platform,root,foreign,foreignCount,
            foreignOwner,authorityOwner,*borrower,parent,out.clocks))return;
    }else{
    out.clocks=nativeOwnedClocks ?
        ZornGen7PrepareRegistryBoardInputsWithNativeClocks26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,parent) :
        ZornGen7PrepareRegistryBoardInputsWithClocks26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,clockAuthority,parent);
    }
    if(!parent || !out.clocks.xoReturned || !out.clocks.xo.core_initialized)return;
    out.commandDbConstruction=capturedIntent ?
        ZornGen7CommandDbRegion26::createForCapturedResources(platform,root,authorityOwner,*capturedIntent,commandDb) : resourceRoute ?
        ZornGen7CommandDbRegion26::createForResources(platform,root,authorityOwner,commandDbAuthority,commandDb) :
        ZornGen7CommandDbRegion26::create(platform,root,authorityOwner,commandDbAuthority,version,commandDb);
    out.commandDbConstructionReturned=true;
    if(captured){captured->source.constructionReturned=true;captured->source.constructionRaw=out.commandDbConstruction;}
    if(out.commandDbConstruction!=kIOReturnSuccess || !commandDb)return;
    out.commandDbPreparation=captured ? commandDb->captureAndBindPrivateResources(*parent,*captured) :
        resourceRoute ? commandDb->prepareAndBindResources(*parent) : commandDb->prepareAndBind(*parent);out.commandDbPreparationReturned=true;
    if(out.commandDbPreparation!=kIOReturnSuccess)return;
    out.rscReturn=ZornGen7PrepareRscFromRegistry26(*parent,platform,root,loop,authorityOwner,
        irqAuthority,coldAuthority,rsc,probe);out.rscReturned=true;
    if(out.rscReturn!=kIOReturnSuccess || !rsc)return;
    if(!ZornGen7PrepareNativeClockPrefixInto26(*parent,root,*rsc,authorityOwner,arcDigest,out))return;
    if(!ZornGen7PrepareNativeDomainPrefixInto26(*parent,root,authorityOwner,out))return;
    out.registerMappingsReturn=parent->prepareRegisterMappings(root,authorityOwner,registerGuard,registerMaps,nativeSmmu);
    out.registerMappingsReturned=true;
    if(out.registerMappingsReturn!=kIOReturnSuccess)return;
    if(nativeSmmu){
        out.probePrimary=parent->prepareNativeCxPrimary();out.probePrimaryReturned=true;
        if(out.probePrimary.wait.assessment!=ZornGen7CxGdsc::WaitAssessment::Completed ||
           out.probePrimary.regulator.disposition!=ZornGen7ColdBoot::Disposition::Complete)return;
        out.nativeSmmuPower=parent->resumeNativeSmmuPower(out.nativeSmmuPowerProgress,&smmuPmAuthority);
        out.nativeSmmuPowerReturned=true;
        if(out.nativeSmmuPower.disposition!=ZornGen7ColdBoot::Disposition::Complete)return;
        out.smmuPmReturn=parent->prepareNativeHeldSmmuRuntimePm(loop,authorityOwner,&smmuPmAuthority);
        out.smmuPmReturned=true;
        if(out.smmuPmReturn!=kIOReturnSuccess)return;
        out.domainProbeReturn=parent->probeNativeSmmuCapabilities(*registerMaps,authorityOwner,out.nativeSmmuProbe,&bankAuthority);
    }else{
        out.smmuPmReturn=parent->prepareSmmuRuntimePm(loop,authorityOwner,smmuPmAuthority);out.smmuPmReturned=true;
        if(out.smmuPmReturn!=kIOReturnSuccess)return;
        out.probePrimary=parent->prepareCxForDomainProbe();out.probePrimaryReturned=true;
        if(out.probePrimary.wait.assessment!=ZornGen7CxGdsc::WaitAssessment::Completed ||
           out.probePrimary.regulator.disposition!=ZornGen7ColdBoot::Disposition::Complete)return;
        out.domainProbeReturn=parent->probeSmmuDomains(authorityOwner,bankAuthority);
    }
    out.domainProbeReturned=true;
    if(out.domainProbeReturn!=kIOReturnSuccess)return;
    // TBU power voting during SMMU bring-up depends on the initialized ICC path.
    out.gpuIccInputsReturn=parent->prepareGpuIccInputs(authorityOwner);out.gpuIccInputsReturned=true;
    if(out.gpuIccInputsReturn!=kIOReturnSuccess)return;
    out.gpuIccInitialReturn=parent->initializeGpuIccVotes();out.gpuIccInitialReturned=true;
    if(out.gpuIccInitialReturn!=kIOReturnSuccess)return;
    unsigned nativeGemQos=0;
    if(PE_parse_boot_argn("zorn26_native_gem_qos",&nativeGemQos,sizeof(nativeGemQos)) && nativeGemQos>1)return;
    out.gpuIccQosReturn=nativeGemQos==1 ? parent->configureNativeGpuIccQos(authorityOwner,iccQosAuthority) :
        parent->configureGpuIccQos(authorityOwner,registerGuard,iccQosAuthority);
    out.gpuIccQosReturned=true;
    if(out.gpuIccQosReturn!=kIOReturnSuccess)return;
    if(nativeSmmu){
        out.gmuColdClocksReturn=parent->enableNativeHostGmuColdClocks(authorityOwner,out.nativeGmuClockResult);
        out.gmuColdClocksReturned=true;
        if(out.gmuColdClocksReturn!=kIOReturnSuccess)return;
        out.gmuAhbReturn=parent->prepareGmuAhbSource();out.gmuAhbReturned=true;
        if(out.gmuAhbReturn!=kIOReturnSuccess)return;
        out.cxTimerReturn=parent->initializeNativeCxTimer(authorityOwner,out.nativeCxTimerResult);out.cxTimerReturned=true;
        if(out.cxTimerReturn!=kIOReturnSuccess)return;
        out.globalSmmuFaultReturn=parent->prepareSmmuController(authorityOwner,smmuColdAuthority,smmuFaultAuthority,
            smmuPollBudget,&out.nativeGlobalSmmuIrq);
        out.globalSmmuFaultReturned=true;
        if(out.globalSmmuFaultReturn!=kIOReturnSuccess)return;
    }
    out.endpointReservation=parent->reserveSmmuEndpoints(root,authorityOwner);out.endpointReservationReturned=true;
    if(out.endpointReservation.disposition!=ZornGen7ColdBoot::Disposition::Complete)return;
    out.contextViewsReturn=parent->bindSmmuContextViews(*registerMaps,authorityOwner,atomicGuard);out.contextViewsReturned=true;
    if(out.contextViewsReturn!=kIOReturnSuccess)return;
    if(!nativeSmmu){
        out.globalSmmuFaultReturn=parent->prepareSmmuController(authorityOwner,smmuColdAuthority,smmuFaultAuthority,smmuPollBudget);
        out.globalSmmuFaultReturned=true;
        if(out.globalSmmuFaultReturn!=kIOReturnSuccess)return;
    }
    out.rootPagesReturn=parent->prepareSmmuRootPages();out.rootPagesReturned=true;
    if(out.rootPagesReturn!=kIOReturnSuccess)return;
    out.sparseArenasReturn=parent->prepareSmmuSparseArenas();out.sparseArenasReturned=true;
    if(out.sparseArenasReturn!=kIOReturnSuccess)return;
    out.gmuImageReturn=parent->prepareGmuContextImage();out.gmuImageReturned=true;
    if(out.gmuImageReturn!=kIOReturnSuccess)return;
    out.gmuFirmwareSeedReturn=parent->prepareGmuFirmwareSeed();out.gmuFirmwareSeedReturned=true;
    if(out.gmuFirmwareSeedReturn!=kIOReturnSuccess)return;
    out.gmuFirmwareHoldsReturn=parent->holdGmuFirmware();out.gmuFirmwareHoldsReturned=true;
    if(out.gmuFirmwareHoldsReturn!=kIOReturnSuccess)return;
    out.gmuFaultIrqReturn=parent->installGmuFaultIrq(authorityOwner,smmuFaultAuthority);out.gmuFaultIrqReturned=true;
    if(out.gmuFaultIrqReturn!=kIOReturnSuccess)return;
    out.gmuStreamReturn=parent->prepareGmuStreamSlot(authorityOwner,streamAuthority);out.gmuStreamReturned=true;
    if(out.gmuStreamReturn!=kIOReturnSuccess)return;
    out.gmuProgramReturn=parent->programGmuContext(smmuPollBudget);out.gmuProgramReturned=true;
    if(out.gmuProgramReturn!=kIOReturnSuccess)return;
    out.gmuActivationReturn=parent->activateGmuStream();out.gmuActivationReturned=true;
    if(out.gmuActivationReturn!=kIOReturnSuccess)return;
    if(!nativeSmmu){
        out.gmuColdClocksReturn=parent->enableHostGmuColdClocks(authorityOwner);out.gmuColdClocksReturned=true;
        if(out.gmuColdClocksReturn!=kIOReturnSuccess)return;
        out.gmuAhbReturn=parent->prepareGmuAhbSource();out.gmuAhbReturned=true;
        if(out.gmuAhbReturn!=kIOReturnSuccess)return;
        out.cxTimerReturn=parent->initializeCxTimer(authorityOwner,cxTimerAuthority);out.cxTimerReturned=true;
        if(out.cxTimerReturn!=kIOReturnSuccess)return;
    }
    out.gmuLoadReturn=parent->loadGmuTcmAndShadow(authorityOwner,gmuLoadAuthority);out.gmuLoadReturned=true;
    if(out.gmuLoadReturn!=kIOReturnSuccess)return;
    out.pdcRscReturn=parent->loadPdcRsc();out.pdcRscReturned=true;
    if(out.pdcRscReturn!=kIOReturnSuccess)return;
    out.cxSecurityReturn=parent->initializeCxSecurity(scmAuthorityOwner,scmAuthority,scmEntryBudget);
    out.cxSecurityReturned=true;
    if(out.cxSecurityReturn!=kIOReturnSuccess)return;
    out.gmuIrqReturn=parent->prepareGmuIrqs(loop,authorityOwner,gmuIrqAuthority);out.gmuIrqReturned=true;
    if(out.gmuIrqReturn!=kIOReturnSuccess)return;
    out.gmuConfigReturn=parent->configureGmuRegisters();out.gmuConfigReturned=true;
    if(out.gmuConfigReturn!=kIOReturnSuccess)return;
    out.gmuVersionsReturn=parent->readHostGmuVersions();out.gmuVersionsReturned=true;
    if(out.gmuVersionsReturn!=kIOReturnSuccess)return;
    out.hostHfiReturn=parent->prepareHostHfi(loop);out.hostHfiReturned=true;
    if(out.hostHfiReturn!=kIOReturnSuccess)return;
    out.hostIrqArmReturn=parent->armHostIrqs();out.hostIrqArmReturned=true;
    if(out.hostIrqArmReturn!=kIOReturnSuccess)return;
    out.gpuBootstrapBwReturn=parent->applyGpuBootstrapBandwidth();out.gpuBootstrapBwReturned=true;
    if(out.gpuBootstrapBwReturn!=kIOReturnSuccess)return;
    out.hostGmuStartReturn=parent->startHostGmu(authorityOwner,gmuStartAuthority);out.hostGmuStartReturned=true;
    return;
}

void ZornGen7PrepareRegistryStartupInto26(IOService &platform,
    IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned foreignCount,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    const ZornGen7OperationGuard26 &registerGuard,const ZornGen7IccQosAuthority26 &iccQosAuthority,
    const ZornGen7SmmuRuntimeAuthority26 &smmuPmAuthority,
    const ZornGen7SmmuBankAuthority26 &bankAuthority,
    const ZornGen7AtomicSmmuGuard26 &atomicGuard,
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaultAuthority,const ZornGen7SmmuColdAuthority26 &smmuColdAuthority,
    const ZornGen7SmmuStreamAuthority26 &streamAuthority,unsigned smmuPollBudget,
    const ZornGen7CxTimerAuthority26 &cxTimerAuthority,const ZornGen7GmuLoadAuthority26 &gmuLoadAuthority,
    OSObject &scmAuthorityOwner,const ZornGen7ScmAuthority26 &scmAuthority,uint32_t scmEntryBudget,
    const ZornGen7GmuIrqAuthority26 &gmuIrqAuthority,const ZornGen7GmuStartAuthority26 &gmuStartAuthority,
    const ZornGen7CommandDbReadAuthority26 &commandDbAuthority,uint32_t version,const uint8_t (&arcDigest)[32],IOWorkLoop &loop,
    const ZornGen7RscIrqAuthority26 &irqAuthority,const ZornGen7RscColdAuthority26 &coldAuthority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7RscProvider26 *&rsc,ZornGen7RscProbe26 *&probe,ZornGen7RegisterMaps26 *&registerMaps,ZornGen7RegistryStartupResult26 &out)
{prepareRegistryStartupImpl26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,clockAuthority,registerGuard,iccQosAuthority,smmuPmAuthority,bankAuthority,atomicGuard,smmuFaultAuthority,smmuColdAuthority,streamAuthority,smmuPollBudget,cxTimerAuthority,gmuLoadAuthority,scmAuthorityOwner,scmAuthority,scmEntryBudget,gmuIrqAuthority,gmuStartAuthority,commandDbAuthority,version,arcDigest,loop,irqAuthority,coldAuthority,parent,commandDb,rsc,probe,registerMaps,out,false);}

void ZornGen7PrepareRegistryStartupNativeClocksInto26(IOService &platform,
    IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned foreignCount,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    const ZornGen7OperationGuard26 &registerGuard,const ZornGen7IccQosAuthority26 &iccQosAuthority,
    const ZornGen7SmmuRuntimeAuthority26 &smmuPmAuthority,
    const ZornGen7SmmuBankAuthority26 &bankAuthority,
    const ZornGen7AtomicSmmuGuard26 &atomicGuard,
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaultAuthority,const ZornGen7SmmuColdAuthority26 &smmuColdAuthority,
    const ZornGen7SmmuStreamAuthority26 &streamAuthority,unsigned smmuPollBudget,
    const ZornGen7CxTimerAuthority26 &cxTimerAuthority,const ZornGen7GmuLoadAuthority26 &gmuLoadAuthority,
    OSObject &scmAuthorityOwner,const ZornGen7ScmAuthority26 &scmAuthority,uint32_t scmEntryBudget,
    const ZornGen7GmuIrqAuthority26 &gmuIrqAuthority,const ZornGen7GmuStartAuthority26 &gmuStartAuthority,
    const ZornGen7CommandDbReadAuthority26 &commandDbAuthority,uint32_t version,const uint8_t (&arcDigest)[32],IOWorkLoop &loop,
    const ZornGen7RscIrqAuthority26 &irqAuthority,const ZornGen7RscColdAuthority26 &coldAuthority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7RscProvider26 *&rsc,ZornGen7RscProbe26 *&probe,ZornGen7RegisterMaps26 *&registerMaps,ZornGen7RegistryStartupResult26 &out)
{prepareRegistryStartupImpl26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,clockAuthority,registerGuard,iccQosAuthority,smmuPmAuthority,bankAuthority,atomicGuard,smmuFaultAuthority,smmuColdAuthority,streamAuthority,smmuPollBudget,cxTimerAuthority,gmuLoadAuthority,scmAuthorityOwner,scmAuthority,scmEntryBudget,gmuIrqAuthority,gmuStartAuthority,commandDbAuthority,version,arcDigest,loop,irqAuthority,coldAuthority,parent,commandDb,rsc,probe,registerMaps,out,true);}

void ZornGen7PrepareRegistryStartupPreparedNativeClocksInto26(ZornGen7NativeBoardStage26 &prepared,OSObject &borrower,IOService &platform,
    IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned foreignCount,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    const ZornGen7OperationGuard26 &registerGuard,const ZornGen7IccQosAuthority26 &iccQosAuthority,
    const ZornGen7SmmuRuntimeAuthority26 &smmuPmAuthority,
    const ZornGen7SmmuBankAuthority26 &bankAuthority,
    const ZornGen7AtomicSmmuGuard26 &atomicGuard,
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaultAuthority,const ZornGen7SmmuColdAuthority26 &smmuColdAuthority,
    const ZornGen7SmmuStreamAuthority26 &streamAuthority,unsigned smmuPollBudget,
    const ZornGen7CxTimerAuthority26 &cxTimerAuthority,const ZornGen7GmuLoadAuthority26 &gmuLoadAuthority,
    OSObject &scmAuthorityOwner,const ZornGen7ScmAuthority26 &scmAuthority,uint32_t scmEntryBudget,
    const ZornGen7GmuIrqAuthority26 &gmuIrqAuthority,const ZornGen7GmuStartAuthority26 &gmuStartAuthority,
    const ZornGen7CommandDbReadAuthority26 &commandDbAuthority,uint32_t version,const uint8_t (&arcDigest)[32],IOWorkLoop &loop,
    const ZornGen7RscIrqAuthority26 &irqAuthority,const ZornGen7RscColdAuthority26 &coldAuthority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7RscProvider26 *&rsc,ZornGen7RscProbe26 *&probe,ZornGen7RegisterMaps26 *&registerMaps,ZornGen7RegistryStartupResult26 &out)
{prepareRegistryStartupImpl26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,clockAuthority,registerGuard,iccQosAuthority,smmuPmAuthority,bankAuthority,atomicGuard,smmuFaultAuthority,smmuColdAuthority,streamAuthority,smmuPollBudget,cxTimerAuthority,gmuLoadAuthority,scmAuthorityOwner,scmAuthority,scmEntryBudget,gmuIrqAuthority,gmuStartAuthority,commandDbAuthority,version,arcDigest,loop,irqAuthority,coldAuthority,parent,commandDb,rsc,probe,registerMaps,out,true,&prepared,&borrower);}

void ZornGen7PrepareRegistryStartupPreparedResourcesInto26(ZornGen7NativeBoardStage26 &prepared,OSObject &borrower,IOService &platform,
    IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned foreignCount,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    const ZornGen7OperationGuard26 &registerGuard,const ZornGen7IccQosAuthority26 &iccQosAuthority,
    const ZornGen7SmmuRuntimeAuthority26 &smmuPmAuthority,
    const ZornGen7SmmuBankAuthority26 &bankAuthority,
    const ZornGen7AtomicSmmuGuard26 &atomicGuard,
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaultAuthority,const ZornGen7SmmuColdAuthority26 &smmuColdAuthority,
    const ZornGen7SmmuStreamAuthority26 &streamAuthority,unsigned smmuPollBudget,
    const ZornGen7CxTimerAuthority26 &cxTimerAuthority,const ZornGen7GmuLoadAuthority26 &gmuLoadAuthority,
    OSObject &scmAuthorityOwner,const ZornGen7ScmAuthority26 &scmAuthority,uint32_t scmEntryBudget,
    const ZornGen7GmuIrqAuthority26 &gmuIrqAuthority,const ZornGen7GmuStartAuthority26 &gmuStartAuthority,
    const ZornGen7CommandDbReadAuthority26 &commandDbAuthority,const uint8_t (&arcDigest)[32],IOWorkLoop &loop,
    const ZornGen7RscIrqAuthority26 &irqAuthority,const ZornGen7RscColdAuthority26 &coldAuthority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7RscProvider26 *&rsc,ZornGen7RscProbe26 *&probe,ZornGen7RegisterMaps26 *&registerMaps,ZornGen7RegistryStartupResult26 &out)
{prepareRegistryStartupImpl26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,clockAuthority,registerGuard,iccQosAuthority,smmuPmAuthority,bankAuthority,atomicGuard,smmuFaultAuthority,smmuColdAuthority,streamAuthority,smmuPollBudget,cxTimerAuthority,gmuLoadAuthority,scmAuthorityOwner,scmAuthority,scmEntryBudget,gmuIrqAuthority,gmuStartAuthority,commandDbAuthority,0,arcDigest,loop,irqAuthority,coldAuthority,parent,commandDb,rsc,probe,registerMaps,out,true,&prepared,&borrower,true);}

void ZornGen7PrepareRegistryPreparedCommandDbInto26(ZornGen7NativeBoardStage26 &prepared,OSObject &borrower,
    IOService &platform,IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned count,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7CommandDbReadAuthority26 &authority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,ZornGen7RegistryStartupResult26 &out)
{
    if(parent || commandDb || !authority.authorizeStableWritebackRead ||
       !prepared.takePreparedPrefixOnce(platform,root,foreign,count,foreignOwner,authorityOwner,borrower,parent,out.clocks))return;
    if(!parent || !out.clocks.xoReturned || !out.clocks.xo.core_initialized)return;
    out.commandDbConstruction=ZornGen7CommandDbRegion26::createForResources(platform,root,authorityOwner,authority,commandDb);
    out.commandDbConstructionReturned=true;
    if(out.commandDbConstruction!=kIOReturnSuccess || !commandDb)return;
    out.commandDbPreparation=commandDb->prepareAndBindResources(*parent);out.commandDbPreparationReturned=true;
    // Terminal prefix boundary:read-source CPU dependency binding only.
    // No RSC/ARC vote,register map,clock-enable,SCM,SMMU,GMU or GPU continuation.
}

void ZornGen7PrepareRegistryPreparedCommandDbObservationInto26(ZornGen7NativeBoardStage26 &prepared,OSObject &borrower,
    IOService &platform,IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned count,
    OSObject &foreignOwner,OSObject &authorityOwner,ZornGen7CommandDbReadIntent26 &intent,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7CommandDbRegion26::Observation &observation,ZornGen7RegistryStartupResult26 &out)
{
    if(parent || commandDb ||
       !prepared.takePreparedPrefixOnce(platform,root,foreign,count,foreignOwner,authorityOwner,borrower,parent,out.clocks))return;
    if(!parent || !out.clocks.xoReturned || !out.clocks.xo.core_initialized)return;
    out.commandDbConstruction=ZornGen7CommandDbRegion26::createForObservation(platform,root,authorityOwner,intent,commandDb);
    out.commandDbConstructionReturned=true;
    if(out.commandDbConstruction!=kIOReturnSuccess || !commandDb)return;
    out.commandDbPreparation=commandDb->captureObservation(*parent,observation);out.commandDbPreparationReturned=true;
    // Terminal observation boundary. No resource reader,clock binding,
    // RSC,SCM,SMMU,firmware,GMU or GPU continuation follows this operation.
}

void ZornGen7PrepareRegistryPreparedCapturedResourcesInto26(ZornGen7NativeBoardStage26 &prepared,OSObject &borrower,
    IOService &platform,IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned count,
    OSObject &foreignOwner,OSObject &authorityOwner,ZornGen7CommandDbReadIntent26 &intent,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&region,
    ZornGen7CommandDbCapturedStatus26 &captured,ZornGen7RegistryStartupResult26 &out)
{
    if(parent || region || !intent.isCapturedResourceIntent() ||
       !prepared.takePreparedPrefixOnce(platform,root,foreign,count,foreignOwner,authorityOwner,borrower,parent,out.clocks))return;
    if(!parent || !out.clocks.xoReturned || !out.clocks.xo.core_initialized)return;
    out.commandDbConstruction=ZornGen7CommandDbRegion26::createForCapturedResources(platform,root,authorityOwner,intent,region);
    out.commandDbConstructionReturned=true;captured.source.constructionRaw=out.commandDbConstruction;
    captured.source.constructionReturned=true;
    if(out.commandDbConstruction!=kIOReturnSuccess || !region)return;
    out.commandDbPreparation=region->captureAndBindPrivateResources(*parent,captured);out.commandDbPreparationReturned=true;
    // Terminal CPU-data binding. No RSC/clock-enable/SCM/SMMU/GMU/GPU follows.
}

void ZornGen7PrepareRegistryStartupPreparedCapturedInto26(ZornGen7NativeBoardStage26 &prepared,OSObject &borrower,IOService &platform,
    IORegistryEntry &root,const HoujiFullHostNativeMemory::Span *foreign,unsigned foreignCount,
    OSObject &foreignOwner,OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &clockAuthority,
    const ZornGen7OperationGuard26 &registerGuard,const ZornGen7IccQosAuthority26 &iccQosAuthority,
    const ZornGen7SmmuRuntimeAuthority26 &smmuPmAuthority,
    const ZornGen7SmmuBankAuthority26 &bankAuthority,
    const ZornGen7AtomicSmmuGuard26 &atomicGuard,
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaultAuthority,const ZornGen7SmmuColdAuthority26 &smmuColdAuthority,
    const ZornGen7SmmuStreamAuthority26 &streamAuthority,unsigned smmuPollBudget,
    const ZornGen7CxTimerAuthority26 &cxTimerAuthority,const ZornGen7GmuLoadAuthority26 &gmuLoadAuthority,
    OSObject &scmAuthorityOwner,const ZornGen7ScmAuthority26 &scmAuthority,uint32_t scmEntryBudget,
    const ZornGen7GmuIrqAuthority26 &gmuIrqAuthority,const ZornGen7GmuStartAuthority26 &gmuStartAuthority,
    ZornGen7CommandDbReadIntent26 &intent,ZornGen7CommandDbCapturedStatus26 &captured,const uint8_t (&arcDigest)[32],IOWorkLoop &loop,
    const ZornGen7RscIrqAuthority26 &irqAuthority,const ZornGen7RscColdAuthority26 &coldAuthority,
    ZornGen7InactiveOwner26 *&parent,ZornGen7CommandDbRegion26 *&commandDb,
    ZornGen7RscProvider26 *&rsc,ZornGen7RscProbe26 *&probe,ZornGen7RegisterMaps26 *&registerMaps,ZornGen7RegistryStartupResult26 &out)
{prepareRegistryStartupImpl26(platform,root,foreign,foreignCount,foreignOwner,authorityOwner,clockAuthority,registerGuard,iccQosAuthority,smmuPmAuthority,bankAuthority,atomicGuard,smmuFaultAuthority,smmuColdAuthority,streamAuthority,smmuPollBudget,cxTimerAuthority,gmuLoadAuthority,scmAuthorityOwner,scmAuthority,scmEntryBudget,gmuIrqAuthority,gmuStartAuthority,{},0,arcDigest,loop,irqAuthority,coldAuthority,parent,commandDb,rsc,probe,registerMaps,out,true,&prepared,&borrower,true,&intent,&captured);}
