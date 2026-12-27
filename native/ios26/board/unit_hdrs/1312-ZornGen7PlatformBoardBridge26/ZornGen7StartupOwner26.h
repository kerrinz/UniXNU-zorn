// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornGen7RegistryStartup26.h"
#include "ZornGen7CommandDbStatus26.h"
#include "ZornGen7RscControllerStatus26.h"
#include "ZornGen7StockIdentity26.h"
#include "ZornGen7GpuStartAuthority26.h"
#include "ZornGen7GpuMmuAuthority26.h"
#include "ZornGen7GpuRegisterAuthority26.h"
#include "ZornGen7GpuIrq26.h"
#include "ZornGen7CpStartAuthority26.h"
#include "ZornGen7ZapAuthority26.h"
#include "ZornGen7CpBootstrapAuthority26.h"
#include "ZornGen7DirectRuntimeAuthority26.h"
#include "ZornGen7AppExecution26.h"
#include <kern/thread.h>
// Explicit actual inputs. Reference fields have no empty/default provider,
// source version,epoch,foreign inventory or authority implementation.
// The authority owner must own every supplied code/cookie and frozen DT
// lifetime;the SCM owner separately owns its conduit/exclusion context.
struct ZornGen7StartupInputs26 {
    IOService &platform;IORegistryEntry &root;
    OSObject &foreignOwner,&authorityOwner,&scmOwner;
    const HoujiFullHostNativeMemory::Span *foreign;unsigned foreignCount;
    uint32_t commandDbVersion;const uint8_t (&arcDigest)[32];
    unsigned smmuPollBudget;uint32_t scmEntryBudget;
    const ZornGen7ClockWindowAuthority26 &clocks;
    const ZornGen7OperationGuard26 &registers;
    const ZornGen7IccQosAuthority26 &iccQos;
    const ZornGen7SmmuRuntimeAuthority26 &smmuPm;
    const ZornGen7SmmuBankAuthority26 &banks;
    const ZornGen7AtomicSmmuGuard26 &atomic;
    const ZornGen7SmmuFaultIrqAuthority26 &smmuFaults;
    const ZornGen7SmmuColdAuthority26 &smmuCold;
    const ZornGen7SmmuStreamAuthority26 &streams;
    const ZornGen7CxTimerAuthority26 &cxTimer;
    const ZornGen7GmuLoadAuthority26 &load;
    const ZornGen7ScmAuthority26 &scm;
    const ZornGen7GmuIrqAuthority26 &gmuIrqs;
    const ZornGen7GmuStartAuthority26 &gmuStart;
    const ZornGen7CommandDbReadAuthority26 &commandDb;
    const ZornGen7RscIrqAuthority26 &rscIrqs;
    const ZornGen7RscColdAuthority26 &rscCold;
};
// Explicit stock-reader extension for the full host-profile candidate. The
// independent owner holds all new map/atomic callbacks and their real cookie.
// No unknown hardware value,successful grant or default bin is supplied here.
struct ZornGen7StartupHostInputs26 {
    const ZornGen7StartupInputs26 &startup;
    OSObject &actualStockAccessOwner;
    const ZornGen7OperationGuard26 &stockMap;
    const ZornGen7StockAtomicAccess26 &stockAtomic;
    unsigned explicitStockLockPollBudget;
};
// A stage-specific authenticated CP/bootstrap entry. Every actual owner below
// stays retained through the attempt. This input deliberately has no client VM,
// kernel task/client grant, alias workspace or client span-budget requirement.
// It ends after the original authenticated bootstrap and successful OOB release;
// no runtime/client is advertised and no resource is released on return.
struct ZornGen7StartupAuthenticatedPrefixInputs26 {
    const ZornGen7StartupHostInputs26 &host;
    OSObject &actualGpuStartOwner;
    const ZornGen7GpuStartAuthority26 &gpuStart;
    OSObject &actualGpuMmuOwner;const ZornGen7GpuMmuAuthority26 &gpuMmu;
    OSObject &actualGpuRegisterOwner;const ZornGen7GpuRegisterAuthority26 &gpuRegisters;
    OSObject &actualGpuIrqOwner;const ZornGen7GpuIrqAuthority26 &gpuIrqs;
    OSObject &actualCpStartOwner;const ZornGen7CpStartAuthority26 &cpStart;
    OSObject &actualZapOwner;const ZornGen7ZapAuthority26 &zap;
    OSObject &actualBootstrapOwner;const ZornGen7CpBootstrapAuthority26 &bootstrap;
};
// Existing full runtime input remains unchanged for its original callers.
struct ZornGen7StartupGpuInputs26 {
    const ZornGen7StartupHostInputs26 &host;
    OSObject &actualGpuStartOwner;
    const ZornGen7GpuStartAuthority26 &gpuStart;
    OSObject &actualGpuMmuOwner;const ZornGen7GpuMmuAuthority26 &gpuMmu;
    OSObject &actualGpuRegisterOwner;const ZornGen7GpuRegisterAuthority26 &gpuRegisters;
    OSObject &actualGpuIrqOwner;const ZornGen7GpuIrqAuthority26 &gpuIrqs;
    OSObject &actualCpStartOwner;const ZornGen7CpStartAuthority26 &cpStart;
    OSObject &actualZapOwner;const ZornGen7ZapAuthority26 &zap;
    OSObject &actualBootstrapOwner;const ZornGen7CpBootstrapAuthority26 &bootstrap;
    OSObject &actualDirectRuntimeOwner;const ZornGen7DirectRuntimeAuthority26 &runtime;size_t explicitVmSpanBudget;
};
// Distinct application-service publication input. Real authority code/storage
// is mandatory;no fallback to bootstrap or kernel-client execution rights.
struct ZornGen7StartupApplicationInputs26 {
    const ZornGen7StartupGpuInputs26 &gpu;
    OSObject &actualApplicationAuthorityOwner;const ZornGen7AppAuthority26 &application;
};
// Terminal observation report only. It cannot be used as a CommandDB reader,
// stable-firmware grant,clock readiness or a GPU-start result.
struct ZornGen7CommandDbWorkerObservation26 {
    bool intentConstructionReturned=false;
    IOReturn intentConstructionRaw=kIOReturnNotReady;
    bool registryReturned=false;
    ZornGen7RegistryStartupResult26 registry;
    ZornGen7CommandDbRegion26::Observation observation;
    ZornGen7CommandDbRegion26::Result region;
};
// Actual native creator/workloop/thread owner. It drives the real single
// startup sequence off its completion workloop,retains all partial outputs
// and publishes only completed CPU snapshots. Construction does not install
// a runtime service/profile or supply missing hardware authority callbacks.
class ZornGen7StartupOwner26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7StartupOwner26);
public:
    enum class Phase {Unavailable,Retained,InputsCopied,ThreadSubmitted,Running,Returned,ThreadCreationFailed};
    struct Status {
        Phase phase=Phase::Unavailable;
        bool threadCreationReturned=false,threadHandleReturned=false;
        kern_return_t threadCreationRaw=KERN_FAILURE;
        bool startupReturned=false,firstQueryReturned=false;
        IOReturn firstQueryRaw=kIOReturnNotReady;
        bool hostContinuationRequested=false,stockResourcesReturned=false,stockReadReturned=false;
        bool hostTablesReturned=false,hostProfileReturned=false,hostClockReturned=false,hostBandwidthReturned=false;
        bool gpuPrefixRequested=false,gpuOobReturned=false,gpuTablesReturned=false,gpuMmuReturned=false,gpuCodeReturned=false,gpuRegistersReturned=false,gpuIrqReturned=false,cpInitReturned=false;
        IOReturn gpuOobRaw=kIOReturnNotReady,gpuTablesRaw=kIOReturnNotReady,gpuMmuRaw=kIOReturnNotReady,gpuCodeRaw=kIOReturnNotReady,gpuRegistersRaw=kIOReturnNotReady,gpuIrqRaw=kIOReturnNotReady,cpInitRaw=kIOReturnNotReady;
        bool authenticatedPrefixOnlyRequested=false;
        bool consoleImageRequested=false,consoleImageReturned=false;IOReturn consoleImageRaw=kIOReturnNotReady;
        bool zapReturned=false,bootstrapReturned=false,directRuntimeReturned=false,kernelImageReturned=false,kernelIoReturned=false;
        IOReturn zapRaw=kIOReturnNotReady,bootstrapRaw=kIOReturnNotReady,directRuntimeRaw=kIOReturnNotReady,kernelImageRaw=kIOReturnNotReady,kernelIoRaw=kIOReturnNotReady;
        IOReturn stockResourcesRaw=kIOReturnNotReady,stockReadRaw=kIOReturnNotReady;
        IOReturn hostTablesRaw=kIOReturnNotReady,hostProfileRaw=kIOReturnNotReady,hostClockRaw=kIOReturnNotReady,hostBandwidthRaw=kIOReturnNotReady;
    };
    // At most one creator attempt per boot. Success means the real kernel
    // thread was submitted,never GMU/HFI/GPU success. out retains partials.
    // One retained prepared CommandDB-only operation. No RSC/clock-enable,
    // SCM,SMMU,firmware or GPU continuation is entered by this factory.
    // Stage-specific boot entry:only the actual prepared topology/code owners.
    // No full-startup callback table,version,digest or numeric hardware inputs.
    static IOReturn createAndSchedulePreparedCommandDbCapturedResources(IOService &,IORegistryEntry &,
        OSObject &,OSObject &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedCommandDbObservationOnly(IOService &,IORegistryEntry &,
        OSObject &actualForeignOwner,OSObject &actualCodeAndTreeOwner,
        ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedCommandDbObservation(const ZornGen7StartupInputs26 &,
        ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedCommandDbPrefix(const ZornGen7StartupInputs26 &,
        ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedule(const ZornGen7StartupInputs26 &,
        ZornGen7StartupOwner26 *&actualPartialOutput);
    // Separate entry preserves the original first-query-only candidate.
    // Same single creator attempt and original failure-retain contract.
    static IOReturn createAndScheduleHost(const ZornGen7StartupHostInputs26 &,
        ZornGen7StartupOwner26 *&actualPartialOutput);
    // Explicit candidate uses fresh native clock resources. The selected
    // platform must reserve its clock nodes via zorn26_owned_clocks=1.
    static IOReturn createAndScheduleNativeClockHost(const ZornGen7StartupHostInputs26 &,
        ZornGen7StartupOwner26 *&actualPartialOutput);
    static IOReturn createAndScheduleAuthenticatedPrefix(const ZornGen7StartupAuthenticatedPrefixInputs26 &,
        ZornGen7StartupOwner26 *&actualPartialOutput);
    static IOReturn createAndScheduleApplicationIo(const ZornGen7StartupApplicationInputs26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndScheduleKernelIo(const ZornGen7StartupGpuInputs26 &,ZornGen7StartupOwner26 *&);
    // Separate single boot-console tile entry. No full presenter/service/client
    // publication; returned status is CPU copy completion, not scanout ACK.
    static IOReturn createAndScheduleConsoleImage(const ZornGen7StartupGpuInputs26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndScheduleKernelImage(const ZornGen7StartupGpuInputs26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndScheduleGpuPrefix(const ZornGen7StartupGpuInputs26 &,
        ZornGen7StartupOwner26 *&actualPartialOutput);
    static IOReturn createAndSchedulePreparedNativeClockHost(const ZornGen7StartupHostInputs26 &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedAuthenticatedPrefix(const ZornGen7StartupAuthenticatedPrefixInputs26 &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedApplicationIo(const ZornGen7StartupApplicationInputs26 &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    // Reuse the actual retained native prefix for direct-ring milestones.
    // All original stage-specific callback/task/client checks remain in schedule;
    // this never grants hardware access or reruns CPU board preparation.
    static IOReturn createAndSchedulePreparedGpuPrefix(const ZornGen7StartupGpuInputs26 &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedKernelImage(const ZornGen7StartupGpuInputs26 &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedKernelIo(const ZornGen7StartupGpuInputs26 &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    static IOReturn createAndSchedulePreparedConsoleImage(const ZornGen7StartupGpuInputs26 &,ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&);
    Status readStatus();
    bool copyCompletedRscManagedStatus(ZornGen7RscManagedStatus26 &);
    bool copyCompletedRscControllerRead(ZornGen7RscControllerStatus26 &,IOReturn &actualCreationRaw);
    bool copyCompletedCommandDbCapturedResources(ZornGen7CommandDbCapturedStatus26 &);
    bool copyCompletedCommandDbStatus(ZornGen7CommandDbStatus26 &);
    bool copyCompletedCommandDbObservation(ZornGen7CommandDbWorkerObservation26 &);
    bool copyCompletedResult(ZornGen7RegistryStartupResult26 &actualOutput);
    void free() override;
private:
    static IOReturn schedule(const ZornGen7StartupInputs26 &,
        const ZornGen7StartupHostInputs26 *,const ZornGen7StartupGpuInputs26 *,ZornGen7StartupOwner26 *&,bool kernelImage=false,bool kernelIo=false,
        const ZornGen7StartupAuthenticatedPrefixInputs26 *authenticatedPrefix=nullptr,bool consoleImage=false,bool nativeOwnedClocks=false,const ZornGen7StartupApplicationInputs26 *application=nullptr,ZornGen7NativeBoardStage26 *prepared=nullptr,bool commandDbOnly=false,bool commandDbObservation=false);
    static IOReturn createPreparedCommandDbWorker(IOService &,IORegistryEntry &,OSObject &,OSObject &,
        ZornGen7NativeBoardStage26 &,ZornGen7StartupOwner26 *&,bool);
    static IOReturn submitWorker(ZornGen7StartupOwner26 &);
    void runOnce();
    static void worker(void *,wait_result_t);
    struct Storage;Storage *storage_=nullptr;IOLock *gate_=nullptr;bool pinned_=false;
};
