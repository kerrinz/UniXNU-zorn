struct ZornGen7HostTableSelection26;
// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
struct ZornGen7IccQosAuthority26;
#include "ZornGen7NativeSmmuIrqResult26.h"
#include "ZornGen7NativeCxTimerResult26.h"
#include "ZornGen7NativeGmuClockResult26.h"
#include "ZornGen7InitialClockCaller.h"
#include "ZornGen7NativeSmmuProbeResult26.h"
#include "ZornGen7NativeSmmuPowerProgress26.h"
#include <libkern/c++/OSObject.h>
#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/cpu_data.h>
#include <IOKit/IOPlatformExpert.h>
// Genuine kernel globals: mach/arm/vm_param.h:348, same declarations as the
// retained original HoujiUfsRead.cpp consumer. That header exposes them only
// under MACH_KERNEL_PRIVATE; this IOKit unit retains its normal header scope.
extern unsigned long gPhysBase, gPhysSize;
#include "HoujiFullHostNativeMemory.h"
#include "ZornGen7NativeClockRoot.h"
#include "ZornGen7CxScmOperation.h"
#include "ZornGen7OwnedGpuccPrefix.h"
#include "ZornGen7GccGpuPrefix.h"
#include "ZornGen7NativeCxGdscProbe.h"
#include "ZornGen7OwnedCxCompletion.h"
#include "ZornGen7CxGdscRegisterEnable.h"

struct ZornGen7ScmAuthority26;
struct ZornGen7ZapAuthority26;
struct ZornGen7CpBootstrapAuthority26;struct ZornGen7DirectRuntimeAuthority26;
struct ZornGen7GmuIrqAuthority26;
class ZornGen7PreparedRuntime26;
class ZornGen7DarwinBoardOwner;
class ZornGen7ClockResources26;
class ZornGen7RegisterMaps26;
struct ZornGen7OperationGuard26;
struct ZornGen7CxTimerAuthority26;
struct ZornGen7SmmuRuntimeAuthority26;
struct ZornGen7SmmuBankAuthority26;
struct ZornGen7AtomicSmmuGuard26;
struct ZornGen7SmmuFaultIrqAuthority26;
struct ZornGen7SmmuColdAuthority26;
struct ZornGen7SmmuStreamAuthority26;
struct ZornGen7GmuLoadAuthority26;
struct ZornGen7GmuStartAuthority26;struct ZornGen7GpuStartAuthority26;
struct ZornGen7GpuIrqAuthority26;struct ZornGen7CpStartAuthority26;
struct ZornGen7GpuMmuAuthority26;struct ZornGen7GpuRegisterAuthority26;
class ZornGen7CommandDbSnapshot26;
struct ZornGen7ClockWindowAuthority26;
struct ZornGen7RscInputs26;
struct ZornGen7RscInstallStatus26;
struct ZornGen7PreparedObjects26;

// Unselected CPU preparation prefix of the board owner. No IOService matching,
// publication, hardware mapping/start, resource getter or device lease API.
// Lifetime follows the approved private-owner retained-failure contract.
class ZornGen7InactiveOwner26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7InactiveOwner26);
public:
    enum class Phase {
        Unavailable, CpuQuery, CpuShapeRejected, MemoryBegin,
        GraphInit, GraphPrepare, GraphSeal, ZeroAllocate, ZeroCache,
        ZeroVerify, PreparedCpuOnly, ResourceProperty, ResourceDescriptor,
        ResourcesRetainedCpuOnly, PlatformNubInput, PlatformNubAllocate,
        PlatformNubInit, PlatformNubAttach, PlatformNubResources, RegistryLookup
    };
    struct Result {
        Phase phase = Phase::Unavailable;
        bool cpuQueryReturned = false;
        IOReturn cpuQueryStatus = kIOReturnNotReady;
        uint64_t cpuPageBytes = 0; // Only valid after a successful CPU query.
        bool graphStatusReturned = false;
        int graphStatus = 0;       // Only valid when graphStatusReturned.
        bool prepareCodeReturned = false;
        uint32_t prepareCode = 0;  // Only valid when prepareCodeReturned.
        bool graphFailureValid = false;
        FhgFailure graphFailure = {};
        bool nativeFailureValid = false;
        HoujiFullHostNativeMemory::Failure nativeFailure = {};
        bool zeroAllocationReturned = false;
        IOReturn zeroAllocationStatus = kIOReturnNotReady;
        bool zeroCacheReturned = false;
        IOReturn zeroCacheStatus = kIOReturnNotReady;
        bool zeroPreparedCpuOnly = false;
        bool resourceCaptureAttempted = false;
        bool resourceCountReturned[2] = {};
        uint32_t resourceCount[2] = {}; // Actual GPU and GMU properties, separately.
        uint32_t retainedResourceMask = 0;
        bool registryLookupAttempted = false;
        bool registryLookupReturned[2] = {}, registryNodeFound[2] = {};
        bool reusedProvider[2] = {};
        bool platformNubAttempted = false;
        bool nubAllocated[2] = {};
        bool nubInitReturned[2] = {}, nubInitialized[2] = {};
        bool nubAttachReturned[2] = {}, nubAttached[2] = {};
        bool nubResourceReturned[2] = {};
        IOReturn nubResourceStatus[2] = {kIOReturnNotReady, kIOReturnNotReady};
    };

    // On lock-construction failure, output retains the actual partial owner.
    static IOReturn create(IOService &actualPlatform, ZornGen7InactiveOwner26 *&output);

    // actualForeignStorage owns a complete, immutable inventory of existing
    // same-epoch CPU backings. Its real reference is retained before borrowing
    // spans. Neither those scalar spans nor the platform reference prove DMA,
    // controller/SMMU ownership, stop, or a successful runtime handoff.
    Result prepare(const HoujiFullHostNativeMemory::Span *actualForeign,
                   unsigned actualForeignCount, OSObject &actualForeignStorage);

    // Both providers must be attached and their IODeviceMemory lists frozen by
    // their actual owner for this call. copyProperty retains each property;
    // it does not freeze a mutable OSArray. Capture only genuine descriptors.
    // No range factory, CPU map, MMIO, power/security/SMMU/IRQ grant or address
    // getter is provided. The retained references survive uncertain failure.
    Result captureDeviceMemory(IOService &actualGpuProvider,
                               IOService &actualGmuProvider);
    // Consumes actual unpublished, exclusive K80 ADT nodes, with their real
    // DT-plane ancestry. init(from,gIODTPlane) transfers the plane links: it is
    // not a read-only clone. Caller serializes the whole startup composition,
    // keeps nodes/properties/ancestors stable, and supplies the qualified native
    // ADT representation, never raw FDT cells. Existing IOService nodes reject.
    // Actual nubs remain unregistered/unstarted and retained on every outcome.
    Result preparePlatformProviders(IORegistryEntry &actualGpuNode,
                                    IORegistryEntry &actualGmuNode);
    // Relative lookup only from the real supplied native root. The caller
    // freezes topology/properties as for the existing provider admission.
    // Existing services retain their identity; only raw nodes transfer links.
    // No boot caller, capability, map, hardware or runtime choice is supplied.
    Result prepareRegistryProviders(IORegistryEntry &actualNativeDtRoot);
    // Optional early software claim of the exact retained GPU/GMU services.
    // This holds both base providers under one private IOService client and
    // records client exclusion only; hardware-master quiescence is separate.
    IOReturn prepareGpuProviderClaims();
    bool gpuProviderClaimsHeld() const;
    // Supplies the policy for this owner's retained register-map borrower.
    // Callers still need their operation-specific power, DMA and start grants.
    IOReturn prepareRegisterOperationGuard(ZornGen7OperationGuard26 &);
    // Separate read/write clock-resource authorization, never the existing
    // read-only GCC check view. Caller freezes the same real root/topology.
    // Must succeed before PreparedRuntime::create may borrow this owner.
    IOReturn prepareClockResources(IORegistryEntry &actualNativeDtRoot,
        OSObject &actualStableTreeAndAuthorityOwner,const ZornGen7ClockWindowAuthority26 &);
    // Explicit native-owned clock candidate;keeps legacy callback route intact.
    IOReturn prepareNativeClockResources(IORegistryEntry &,OSObject &actualStableTreeOwner);
    ZornGen7Clock::ClockCoreFactoryResult prepareBoardXo();
    IOReturn prepareCommandDbSnapshot(IOMemoryDescriptor &actualCompleteReadonlySnapshot,
        uint32_t independentlyExpectedVersion,OSObject &actualSnapshotSourceOwner);
    IOReturn prepareRscRuntime(const ZornGen7RscInputs26 &actualCanonicalRscInputs);
    bool copyRscRuntimeInstallStatus(ZornGen7RscInstallStatus26 &);
    // Uses this owner's ready RSC/CommandDB and real native tree. The source
    // digest identifies the separately qualified immutable build input only.
    IOReturn prepareArcNodes(IORegistryEntry &actualNativeRoot,IOService &actualRscProvider,
        OSObject &actualStableTreeOwner,const uint8_t (&actualSourceDigest)[32]);
    IOReturn prepareClockNodes(IORegistryEntry &actualNativeRoot,OSObject &actualStableTreeOwner);
    ZornGen7Clock::OwnedGpuccPrefixResult prepareNativeGpuccPrefix();
    IOReturn prepareGccClockRails();
    ZornGen7Clock::GccGpuPrefixResult prepareGccGpuClockPrefix();
    ZornGen7Clock::GmuClockGraphResult prepareNativeGmuClockGraph();
    ZornGen7Clock::ClockConsumerListResult prepareNativeGmuClockList();
    IOReturn prepareGen79HubMetadata();
    IOReturn prepareDdrMetadata(IORegistryEntry &actualNativeRoot,OSObject &actualStableTreeOwner);
    IOReturn prepareGen79CoreInputs();
    ZornGen7CxGdsc::NativeProbeResult prepareCxGdscRegisters();
    IOReturn prepareCxGdscCore(IORegistryEntry &actualNativeRoot,OSObject &actualStableTreeOwner);
    ZornGen7CxGdsc::OwnedCompletionResult prepareCxCompletion();
    IOReturn prepareSmmuPowerResources(IORegistryEntry &actualRoot,OSObject &actualStableTreeOwner);
    IOReturn prepareRegisterMappings(IORegistryEntry &actualRoot,OSObject &actualGuardAndTreeOwner,
        const ZornGen7OperationGuard26 &,ZornGen7RegisterMaps26 *&actualPartialOutput,bool nativeSmmu=false);
    IOReturn prepareSmmuRuntimePm(IOWorkLoop &actualRscCompletionLoop,OSObject &actualAuthorityOwner,
        const ZornGen7SmmuRuntimeAuthority26 &);
    ZornGen7CxGdsc::EnablePrefixResult prepareCxForDomainProbe();
    ZornGen7CxGdsc::EnablePrefixResult prepareNativeCxPrimary();
    IOReturn probeNativeSmmuCapabilities(ZornGen7RegisterMaps26 &,OSObject &,ZornGen7NativeSmmuProbeResult26 &,
        const ZornGen7SmmuBankAuthority26 *authority=nullptr);
    ZornGen7ColdBoot::OperationResult resumeNativeSmmuPower(ZornGen7NativeSmmuPowerProgress26 &,
        const ZornGen7SmmuRuntimeAuthority26 *authority=nullptr);
    IOReturn prepareNativeHeldSmmuRuntimePm(IOWorkLoop &,OSObject &,const ZornGen7SmmuRuntimeAuthority26 *authority=nullptr);
    IOReturn probeSmmuDomains(OSObject &actualAuthorityOwner,const ZornGen7SmmuBankAuthority26 &);
    ZornGen7ColdBoot::OperationResult reserveSmmuEndpoints(IORegistryEntry &,OSObject &actualTreeOwner);
    IOReturn bindSmmuContextViews(ZornGen7RegisterMaps26 &,OSObject &,const ZornGen7AtomicSmmuGuard26 &);
    IOReturn prepareSmmuRootPages();
    IOReturn prepareSmmuSparseArenas();
    IOReturn prepareGmuContextImage();
    IOReturn prepareGmuFirmwareSeed();
    IOReturn holdGmuFirmware();
    IOReturn prepareGlobalSmmuFaults(OSObject &,const ZornGen7SmmuFaultIrqAuthority26 &,unsigned explicitPollBudget);
    IOReturn prepareSmmuController(OSObject &,const ZornGen7SmmuColdAuthority26 &,
        const ZornGen7SmmuFaultIrqAuthority26 &,unsigned explicitPollBudget,ZornGen7NativeSmmuIrqResult26 *nativeResult=nullptr);
    IOReturn installGmuFaultIrq(OSObject &,const ZornGen7SmmuFaultIrqAuthority26 &);
    IOReturn prepareGmuStreamSlot(OSObject &,const ZornGen7SmmuStreamAuthority26 &);
    IOReturn programGmuContext(unsigned explicitPollBudget);
    IOReturn activateGmuStream();
    IOReturn configureGmuRegisters();
    IOReturn prepareDirectHfi(IOWorkLoop &);
    IOReturn readHwschedGmuVersions();
    IOReturn readHostGmuVersions();
    IOReturn prepareHostTables(const ZornGen7HostTableSelection26 &);
    IOReturn prepareHostHfi(IOWorkLoop &);
    IOReturn armHostIrqs();
    IOReturn startHostGmu(OSObject &actualAuthorityOwner,const ZornGen7GmuStartAuthority26 &);
    IOReturn runHostProfile();
    IOReturn requestHostDefaultClock();
    IOReturn requestHostDefaultBandwidth();
    IOReturn acquireHostGpuOob(OSObject &,const ZornGen7GpuStartAuthority26 &);
    IOReturn prepareHostGpuTables();
    IOReturn bindHostGpuCode();
    IOReturn runHostKnownImage();
    IOReturn copyHostKnownImageToConsole();
    IOReturn publishHostKernelIo();
    IOReturn publishHostApplicationIo(OSObject &,const struct ZornGen7AppAuthority26 &);
    IOReturn prepareHostDirectRuntime(OSObject &,const ZornGen7DirectRuntimeAuthority26 &,size_t explicitSpanBudget);
    IOReturn completeHostBootstrap(OSObject &,const ZornGen7CpBootstrapAuthority26 &);
    IOReturn authenticateHostZap(OSObject &,const ZornGen7ZapAuthority26 &);
    IOReturn initializeHostCp(OSObject &,const ZornGen7CpStartAuthority26 &);
    IOReturn prepareHostGpuIrq(IOWorkLoop &,OSObject &,const ZornGen7GpuIrqAuthority26 &);
    IOReturn configureHostGpuRegisters(OSObject &,const ZornGen7GpuRegisterAuthority26 &);
    IOReturn startHostGpuMmu(OSObject &actualMmuOwner,OSObject &actualIrqStreamOwner,
        const ZornGen7GpuMmuAuthority26 &,const ZornGen7SmmuFaultIrqAuthority26 &,
        const ZornGen7SmmuStreamAuthority26 &,unsigned explicitPollBudget);
    IOReturn prepareHwschedHfi(IOWorkLoop &);
    IOReturn prepareGpuIccInputs(OSObject &actualTreeOwner);
    IOReturn initializeGpuIccVotes();
    IOReturn armHwschedIrqs();
    IOReturn applyGpuBootstrapBandwidth();
    IOReturn configureNativeGpuIccQos(OSObject &,const ZornGen7IccQosAuthority26 &);
    IOReturn configureGpuIccQos(OSObject &,const ZornGen7OperationGuard26 &,const ZornGen7IccQosAuthority26 &);
    IOReturn prepareGmuIrqs(IOWorkLoop &,OSObject &,const ZornGen7GmuIrqAuthority26 &);
    IOReturn loadPdcRsc();
    IOReturn initializeCxSecurity(OSObject &actualScmAuthorityOwner,
        const ZornGen7ScmAuthority26 &,uint32_t explicitEntryBudgetPerCall);
    IOReturn prepareGmuAhbSource();
    IOReturn prepareNativeGlobalMaskedSmmuIrq(OSObject &,ZornGen7NativeSmmuIrqResult26 &);
    IOReturn initializeNativeCxTimer(OSObject &,ZornGen7NativeCxTimerResult26 &);
    IOReturn initializeCxTimer(OSObject &actualAuthorityOwner,const ZornGen7CxTimerAuthority26 &);
    IOReturn enableGmuColdClocks(OSObject &actualTreeOwner);
    IOReturn enableHostGmuColdClocks(OSObject &actualTreeOwner);
    IOReturn enableNativeHostGmuColdClocks(OSObject &,ZornGen7NativeGmuClockResult26 &);
    IOReturn loadGmuTcmAndShadow(OSObject &,const ZornGen7GmuLoadAuthority26 &);
    void free() override;
    // Identity/stage admission before any RSC provider or hardware operation.
    bool rscPlatformAdmitted(IOService &) const;
private:
    friend class ZornGen7StartupOwner26;
    IOReturn prepareNativeCpuRegisterMappings(IORegistryEntry &,OSObject &,ZornGen7RegisterMaps26 *&);
    friend class ZornGen7CommandDbRegion26;
    IOReturn bindCommandDbResources(class ZornGen7CommandDbResources26 &);
    bool commandDbPlatformAdmitted(IOService &) const;
    friend class ZornGen7RscProbe26;
    friend class ZornGen7PreparedRuntime26;
    friend class ZornGen7RegisterMaps26;
    bool borrowForRegisterMappings(ZornGen7RegisterMaps26 &,IOService *(&)[2],IOMemoryDescriptor *(&)[4],
        IOService *&,IOService *&);
    bool borrowForRuntime(ZornGen7PreparedRuntime26 &,
                          ZornGen7PreparedObjects26 &);
    Result resolvePlatformProviders(IORegistryEntry &, IORegistryEntry &,
                                    bool allowExistingServices);
    static int admitRegisterMap(void *, IOMemoryDescriptor &, uint64_t, size_t);
    static int admitRegisterAccess(void *, IOMemoryDescriptor &, uint32_t, unsigned, bool, uint64_t);
    static int observeRegisterAccess(void *, IOMemoryDescriptor &, uint32_t, unsigned, bool, uint64_t);
    bool registerGuardReady(bool access) const;
    struct Storage;
    Storage *storage_ = nullptr;
};
