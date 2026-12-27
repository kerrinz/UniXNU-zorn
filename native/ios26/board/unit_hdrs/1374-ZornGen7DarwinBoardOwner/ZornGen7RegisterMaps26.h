// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
class ZornGen7HostRing26;
#include "ZornGen7NativeSmmuIrqResult26.h"
#include "ZornGen7NativeCxTimerResult26.h"
#include "ZornGen7OperationGuard26.h"
#include "ArmSmmu4KProgram.h"
#include "ZornGen7CxTimerAuthority26.h"
#include "ZornGen7RegisterConfig.h"
#include "ZornGen7PdcRsc.h"
#include "ZornGen7GmuStartAuthority26.h"
#include "ZornGen7GpuStartAuthority26.h"
#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSObject.h>
class ZornGen7InactiveOwner26;
class ZornGen7MmioCallbacks26;
class ZornGen7PlatformMmioInputs26;
class ZornGen7DarwinBoardOwner;
class ZornGen7SmmuDomain26;
class ZornGen7GmuIrq26;
class ZornGen7AtomicSmmuIo26;
struct ZornGen7AtomicSmmuGuard26;
// Same native mapping/access primitives as the original callback owner,
// independently usable before FHR semantics exist. No FHR, power, MMIO or
// firmware operation is invoked by constructing these source definitions.
// Runtime creation must retain genuine descriptors, immutable guard/code
// context and real independent map/access authority for the entire epoch.
class ZornGen7RegisterMaps26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7RegisterMaps26);
public:
    enum class Phase {Unavailable,Retained,Borrowed,PlatformCapture,Mapping,
        DescriptorRejected,MapGuardRejected,MapUnavailable,MapViewRejected,Bound};
    enum class GpuBusStopPhase {Unavailable,WaitingForGmuIdle,GmuIdle,ClientHaltRequested,
        ClientHalted,ArbHaltRequested,Halted,ReleaseIdleCheck,ReleaseRequested,Released,Failed};
    struct GpuBusStopResult {
        GpuBusStopPhase phase=GpuBusStopPhase::Unavailable;
        bool attempted=false,status2ReadAttempted=false,clientHaltWriteAttempted=false,
            clientHaltWriteReturned=false,clientAckReadAttempted=false,arbHaltWriteAttempted=false,
            arbHaltWriteReturned=false,arbAckReadAttempted=false,releaseIdleReadAttempted=false,
            releaseWriteAttempted=false,releaseWriteReturned=false,releaseAckReadAttempted=false,
            restoreHaltWriteAttempted=false,restoreHaltWriteReturned=false,restoreAckReadAttempted=false;
        unsigned idlePolls=0,clientAckPolls=0,arbAckPolls=0,releaseIdlePolls=0,
            releaseAckPolls=0,restoreAckPolls=0;
        uint32_t busyStatus=0,busyStatus2=0,clientAck=0,arbAck=0,
            releaseBusyStatus=0,releaseAck=0,restoreAck=0;
        int idleReadRaw=0,status2ReadRaw=0,clientHaltWriteRaw=0,clientAckReadRaw=0,
            arbHaltWriteRaw=0,arbAckReadRaw=0,releaseIdleReadRaw=0,releaseWriteRaw=0,
            releaseAckReadRaw=0,restoreHaltWriteRaw=0,restoreAckReadRaw=0;
    };
    struct Result {
        Phase phase=Phase::Unavailable;
        bool borrowAcquired=false,platformCaptureAttempted=false,platformInputsCaptured=false;
        bool mappingAttempted=false,mapsReady=false;
        bool shapeRead[6]{},mapGuardReturned[6]{};int mapGuardStatus[6]{};
        bool mapCallReturned[6]{},mapObjectReturned[6]{},mapViewAccepted[6]{};
        // Separate resource: overlaps GMU partially and must never alias its view.
        bool cxDescriptorCaptured=false,cxMappingAttempted=false;
        bool cxMapGuardReturned=false;int cxMapGuardStatus=0;
        bool cxMapCallReturned=false,cxMapObjectReturned=false,cxMapViewAccepted=false;
        bool cxTimerAttempted=false,cxTimerAuthorityReturned=false;int cxTimerAuthorityStatus=0;
        bool cxTimerOperationReturned=false,cxTimerSeedWritesReturned=false;
        bool lastAccessGuardReturned=false;int lastAccessGuardStatus=0;
        bool lastAccessPrimitiveReturned=false,lastAccessObserverReturned=false;
        int lastAccessObserverStatus=0;
    };
    static IOReturn create(ZornGen7InactiveOwner26 &actualParent,
        OSObject &actualGuardStorageAndCodeOwner,const ZornGen7OperationGuard26 &,
        ZornGen7RegisterMaps26 *&actualPartialOutput,bool nativeSmmu=false);
    Result capturePlatformInputs(ZornGen7PlatformMmioInputs26 &);
    Result prepareMappings();
    Result readResult();
    GpuBusStopResult readGpuBusStopResult();
    void free() override;
private:
    friend class ZornGen7InactiveOwner26;
    bool matchesGuardMap(IOMemoryDescriptor &, uint64_t physical, size_t bytes);
    bool matchesGuardAccess(IOMemoryDescriptor &, uint32_t address, unsigned width, bool write);
    // Native CPU mappings only. No access callback or hardware lease is made.
    static IOReturn createNativeCpuMappings(ZornGen7InactiveOwner26 &,OSObject &,ZornGen7RegisterMaps26 *&);
    static IOReturn createImpl(ZornGen7InactiveOwner26 &,OSObject &,const ZornGen7OperationGuard26 *,ZornGen7RegisterMaps26 *&,bool nativeSmmu);
    friend class ZornGen7AppExecution26;
    // Real native-provider arbitration only. Not a power/security/DMA lease.
    // Sleepable CPU context;no mapping-owner gate spans base arbitration.
    bool providerClaimsHeld() const;
    bool boundAndReadyForGpuStart(ZornGen7InactiveOwner26 &) const;
    bool hostGpuStartPairIs(ZornGen7InactiveOwner26 &,IOService &,IOMemoryDescriptor &,
        IOService &,IOMemoryDescriptor &) const;
    friend class ZornGen7HostRing26;
    IOReturn createApplicationExecution(ZornGen7HostRing26 &,IORecursiveLock &,class IOUserClient &,task_t,
        OSObject &,const struct ZornGen7AppAuthority26 &,class ZornGen7AppExecution26 *&);
    bool bindHostRing(class ZornGen7HostRing26 &,ZornGen7InactiveOwner26 &,class ZornGen7GpuIrq26 &);
    IOReturn acquireKernelClientWindow(ZornGen7HostRing26 &,const struct ZornGen7DirectRuntimeAuthority26 &,class IOUserClient &);
    IOReturn acquireKernelTaskWindow(class ZornGen7HostRing26 &,const struct ZornGen7DirectRuntimeAuthority26 &,IOMemoryDescriptor &);
    IOReturn authorizeKernelTaskRelease(class ZornGen7HostRing26 &,const struct ZornGen7DirectRuntimeAuthority26 &,IOMemoryDescriptor &);
    IOReturn authorizeHostOobRelease(class ZornGen7HostRing26 &);
    IOReturn acquireAuthenticatedCpBootstrap(OSObject &,const struct ZornGen7CpBootstrapAuthority26 &,
        IOMemoryDescriptor &actualPool,IOMemoryDescriptor &actualCode,class ZornGen7ZapOwner26 &);
    IOReturn acquireHostCpWindow(OSObject &,const struct ZornGen7CpStartAuthority26 &,IOMemoryDescriptor &actualPool,IOMemoryDescriptor &actualCode);
    int accessHostRingWord(uint32_t sourceWord,bool write,uint32_t &actualValue);
    friend class ZornGen7GpuIrq26;
    bool bindGpuIrq(class ZornGen7GpuIrq26 &,ZornGen7InactiveOwner26 &,IOService &actualGpu);
    int accessGpuIrqWord(uint32_t sourceWord,bool write,uint32_t &actualValue);
    friend class ZornGen7HostGpuRegisters26;
    bool bindHostGpuRegisters(class ZornGen7HostGpuRegisters26 &,ZornGen7InactiveOwner26 &,IOService &actualGpu);
    IOReturn acquireHostGpuRegisterWindow(OSObject &,const struct ZornGen7GpuRegisterAuthority26 &,
        IOMemoryDescriptor &actualCode,const uint32_t (&actualScacheBefore)[2]);
    int accessHostGpuRegisterWord(uint32_t actualPhysical,bool write,uint32_t &actualValue);
    friend class ZornGen7HostGpuCode26;
    bool bindHostGpuCode(class ZornGen7HostGpuCode26 &,ZornGen7InactiveOwner26 &actualParent);
    int accessHostGpuCodeWord(uint32_t actualPhysical,bool write,uint32_t &actualValue);
    friend class ZornGen7DirectHfi26;
    friend class ZornGen7HwschedHfi26;
    int accessGmuHfiWord(uint32_t sourceWord,bool write,uint32_t &actualValue);
    IOReturn acquireHostGpuWindow(OSObject &actualOwner,const ZornGen7GpuStartAuthority26 &);
    friend class ZornGen7MmioCallbacks26;
    friend class ZornGen7DarwinBoardOwner;
    friend class ZornGen7SmmuDomain26;
    friend class ZornGen7GmuIrq26;
    IOReturn bindAtomicSmmuSubview(IOService &actualController,IOMemoryDescriptor &actualDescriptor,
        size_t actualOffset,size_t actualBytes,OSObject &actualGuardOwner,const ZornGen7AtomicSmmuGuard26 &,
        ZornGen7AtomicSmmuIo26 *&actualPartialOwner,ArmSmmu4KIo &actualPrivateOutput);
    bool bindCallbackOwner(OSObject &actualBorrower,ZornGen7InactiveOwner26 &actualParent,
        IOService *const (&actualProviders)[2],IOMemoryDescriptor *const (&actualResources)[4]);
    bool bindNativeSmmuProbeIo(OSObject &,IOService &,IOMemoryDescriptor &,
        class ZornGen7SmmuRuntimePm26 &,IORecursiveLock &,ArmSmmu4KIo &);
    static int nativeSmmuProbeRead32(void *,size_t,uint32_t *);
    IOReturn probeNativeSmmuConfiguration(IOService &,IORecursiveLock &,struct ZornGen7NativeSmmuIrqResult26 &);
    bool bindNativeGlobalSmmuFaultIo(IOService &,IORecursiveLock &,ArmSmmu4KIo &);
    static int nativeGlobalSmmuFaultRead32(void *,size_t,uint32_t *);
    bool bindNativeSmmuControlIo(IOService &,IORecursiveLock &,ArmSmmu4KIo &);
    static int nativeSmmuControlRead32(void *,size_t,uint32_t *);
    static int nativeSmmuControlWrite32(void *,size_t,uint32_t);
    static int nativeSmmuControlBarrier(void *);
    bool bindNativeColdSmmuIo(IOService &,IORecursiveLock &,unsigned groups,unsigned banks,
        size_t contextBase,size_t stride,bool matching,uint32_t expectedCr0,ArmSmmu4KIo &);
    static int nativeColdSmmuRead32(void *,size_t,uint32_t *);
    static int nativeColdSmmuWrite32(void *,size_t,uint32_t);
    int nativeColdSmmuAccess(size_t,bool,uint32_t &);
    int nativeSmmuControlAccess(size_t,bool,uint32_t &);
    bool bindSmmuIo(OSObject &actualBorrower,IOService &actualController,
        IOMemoryDescriptor &actualDescriptor,ArmSmmu4KIo &actualPrivateOutput);
    bool prepareCxMiscMapping();
    // Private native cold path reuses actual provider claims/maps and held
    // clock/PM epoch. General external-grant API remains independent.
    IOReturn initializeNativeFreshCxTimer(IOService &,IOService &,IORecursiveLock &,
        OSObject &,ZornGen7NativeCxTimerResult26 &);
    IOReturn initializeFreshCxTimer(OSObject &actualAuthorityCodeAndStorageOwner,
        const ZornGen7CxTimerAuthority26 &);
    IOReturn startHostCm3(OSObject &actualAuthorityCodeAndStorageOwner,
        const ZornGen7GmuStartAuthority26 &);
    ZornGen7RegisterConfig::CheckedResult configureGen7ControlRegisters(
        const ZornGen7RegisterConfig::Parameters &,OSObject &actualGmuIrqOwner,
        int (*actualClearSharedCm3Fault)(OSObject &));
    bool controlWordAvailable(uint32_t);
    int accessGen7ControlWord(uint32_t,bool,uint32_t &);
    static bool configValid(void *,uint32_t);
    static int configRead(void *,uint32_t,uint32_t *);
    static int configWrite(void *,uint32_t,uint32_t);
    static int configClear(void *);
    int accessGmuIrqWord(uint32_t,bool,uint32_t &);
    IOReturn loadPdcRsc(OSObject &actualFlagsOwner,volatile uint64_t *actualSharedFlags);
    static bool pdcRscValid(void *,ZornGen7PdcRsc::Region,uint32_t);
    static int pdcRscWrite(void *,ZornGen7PdcRsc::Region,uint32_t,uint32_t);
    int accessGmuTcmWord(uint32_t actualSourceWord,bool write,uint32_t &actualValue);
    int access(uint32_t,unsigned,bool,uint64_t &);
    static int smmuRead32(void *,size_t,uint32_t *);
    static int smmuRead64(void *,size_t,uint64_t *);
    static int smmuWrite32(void *,size_t,uint32_t);
    static int smmuWrite64(void *,size_t,uint64_t);
    static int smmuBarrier(void *);
    IOReturn haltGpuBusForSmmuTableUpdate();
    IOReturn releaseGpuBusAfterSmmuTableUpdate();
    struct Storage;Storage *storage_=nullptr;
    IOLock *gate_=nullptr;ZornGen7InactiveOwner26 *parent_=nullptr;
    OSObject *codeOwner_=nullptr;bool pinned_=false;
};
