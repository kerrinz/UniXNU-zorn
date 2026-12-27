class ZornGen7InactiveOwner26;
class HoujiFullHostNativeMemory;class NativeAdrenoMemory;
class IOMemoryDescriptor;class IOUserClient;
struct ZornGen7GpuIrqAuthority26;struct ZornGen7CpStartAuthority26;
struct ZornGen7GpuMmuAuthority26;struct ZornGen7GpuRegisterAuthority26;
struct ZornGen7SmmuFaultIrqAuthority26;
struct ZornGen7SmmuColdAuthority26;
struct ZornGen7SmmuStreamAuthority26;
struct ZornGen7GmuLoadAuthority26;
struct ZornGen7CxTimerAuthority26;
struct ZornGen7ScmAuthority26;
struct ZornGen7ZapAuthority26;
struct ZornGen7CpBootstrapAuthority26;struct ZornGen7DirectRuntimeAuthority26;
struct ZornGen7GmuIrqAuthority26;
struct ZornGen7GmuStartAuthority26;
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_DARWIN_BOARD_OWNER_H
#define ZORN_GEN7_DARWIN_BOARD_OWNER_H
#include "ZornGen7NativeSmmuIrqResult26.h"
#include "ZornGen7NativeCxTimerResult26.h"
#include "ZornGen7NativeGmuClockResult26.h"
#include "ZornGen7InitialClockCaller.h"
#include "ZornGen7NativeSmmuProbeResult26.h"
#include "ZornGen7NativeSmmuPowerProgress26.h"
#include "ZornGen7NativeClockRoot.h"
#include "ZornGen7CxScmOperation.h"
#include "ZornGen7NativeGmuClockGraph.h"
#include "ZornGen7StockClockGraph.h"
#include "ZornGen7PhysicalClockBindings.h"
#include "ZornGen7GpuccClockProbe.h"
#include "ZornGen7OwnedGpuccPrefix.h"
#include "ZornGen7GccGpuPrefix.h"
#include "ZornGen7NativeCxGdscProbe.h"
#include "ZornGen7OwnedCxCompletion.h"
#include "ZornGen7CxGdscRegisterEnable.h"
#include "ZornGen7GpuccProxyVote.h"
#include "ZornGen7OwnedClockRails.h"
#include "ZornGen7OwnedArcSource.h"
#include "ZornGen7OwnedArcCore.h"
#include "ZornGen7OwnedArcEnable.h"
#include "ZornGen7OwnedRegulatorProxy.h"
#include "ZornGen7OwnedArcStartup.h"
#include <IOKit/IOService.h>
#include <libkern/c++/OSObject.h>
class ZornGen7ClockResources26;
class ZornGen7HwschedHfi26;
struct ZornGen7HostTableSelection26;
struct ZornGen7GpuStartAuthority26;struct FhgStorage;class ZornGen7InactiveOwner26;
class HoujiFullHostNativeMemory;class NativeAdrenoMemory;
class IOMemoryDescriptor;
struct ZornGen7GpuIrqAuthority26;struct ZornGen7CpStartAuthority26;
struct ZornGen7GpuMmuAuthority26;struct ZornGen7GpuRegisterAuthority26;
class ZornGen7CommandDbSnapshot26;
class ZornGen7CommandDbResources26;
class ZornGen7RscRuntime26;
class ZornGen7ArcNodes26;
class ZornGen7ClockNodes26;
class ZornGen7CxGdscNodes26;
class ZornGen7RegisterMaps26;
struct ZornGen7IccQosAuthority26;
struct ZornGen7OperationGuard26;
class ZornGen7SmmuRuntimePm26;
struct ZornGen7SmmuRuntimeAuthority26;
struct ZornGen7SmmuBankAuthority26;
struct ZornGen7AtomicSmmuGuard26;

// Private, unselected OSObject composition. No IOService matching, service
// publication or boot/runtime entry registration is performed by this class.
class __attribute__((visibility("hidden"))) ZornGen7DarwinBoardOwner final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7DarwinBoardOwner)
public:
    struct CpuGates {
        IORecursiveLock *startup = nullptr, *clock_prepare = nullptr;
        IOSimpleLock *clock_enable = nullptr;
    };
    enum class Stage : uint32_t {
        CpuConstruction = 0, CpuReady = 1, StoppedRetained = 6
    };
    // A partially constructed owner is returned on CPU-lock failure once its
    // lifetime pin is established. The raw native failure stays in status.
    static IOReturn create(IOService &actual_platform,ZornGen7DarwinBoardOwner *&owner);
    const CpuGates *borrowCpuGates() const;
    const ZornGen7Clock::ActualClockParentFramework *borrowCpuClockFramework() const;
    ZornGen7Clock::ClockCoreFactoryResult registerBoardXoFromNativeNode(
        IORegistryEntry &actualNode,OSObject &actualStableNodeOwner);
    struct OwnedPhysicalClockInputs {
        ZornGen7Clock::NativeClockRegistrationName device_names[3];
        ZornGen7Clock::ActualGmuClockControllerMetadata controllers[3];
        const volatile bool *gpucc_regmap_device_pm;
        IOLock &global_vdd_gate;
        ZornGen7Rpmh::NativeVddRail &gcc_cx,&gpu_cx,&gpu_mx,&gpu_mxc;
    };
    // Use THIS registered XO and THIS bound GCC/GPUCC mappings. Remaining
    // controller/rail fields are actual; CommandDB and RSC come from this owner.
    ZornGen7Clock::PhysicalClockBindingResult constructOwnedPhysicalClockBindings(
        const OwnedPhysicalClockInputs &,OSObject &actual_fields_storage);
    ZornGen7Clock::StockGmuClockGraphResult constructOwnedStockGmuClockGraph(
        const uint8_t (&actual_source_digest)[32],bool actual_qdss_stm_build,
        const volatile uint64_t *actual_hub_frequency,volatile uint32_t *actual_device_state,
        OSObject &actual_fields_storage);
    enum class ClockStartupStage : uint32_t { Unavailable, PhysicalFields, GpuccProbe, ProxyVote, Graph, Returned };
    struct ClockStartupResult {
        ClockStartupStage stage=ClockStartupStage::Unavailable;
        ZornGen7Clock::PhysicalClockBindingResult physical{};
        ZornGen7Clock::GpuccProbeResult probe{};
        ZornGen7Clock::GpuccProxyResult proxy{};
        ZornGen7Clock::StockGmuClockGraphResult graph{};
        bool source_forward_returned=false;
    };
    // One actual forward source sequence. No cleanup/reset/retry branch and
    // no injected successful probe/vote/registration result are accepted.
    ClockStartupResult prepareOwnedClockGraph(const OwnedPhysicalClockInputs &,
        const uint8_t (&actual_source_digest)[32],bool actual_qdss_stm_build,
        const volatile uint64_t *actual_hub_frequency,volatile uint32_t *actual_device_state,
        OSObject &actual_fields_storage);
    ZornGen7Rpmh::OwnedArcStartupResult initializeArcRegulatorsFromOwnedSnapshot(
        const uint8_t (&actual_source_digest)[32],
        const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_nodes)[5][4],
        IOService *const (&actual_devices)[5][4]);
    ZornGen7Clock::ClockCoreFactoryResult registerClock(ZornGen7Clock::NativeClockHardware &,OSObject &actual_hardware_storage);
    ZornGen7Clock::NativeClockRoot::NamespaceResult publishClockProvider(
        const ZornGen7Clock::NativeClockFirmwareNode &,ZornGen7Clock::NativeClockProviderKind,
        ZornGen7Clock::NativeClockHardware *const *,size_t,OSObject &,
        ZornGen7Clock::NativeClockHardware *const * = nullptr,size_t = 0);
    ZornGen7Clock::ClockNamespaceAssessment publishClkdev(const char *,size_t,const char *,size_t,
        ZornGen7Clock::NativeClockHardware &,OSObject &);

    // Source-only composition. Actual input storage owns the physical borrows;
    // the same self-pinned board owns every new native clock and partial result.
    ZornGen7Clock::GmuClockGraphResult constructGmuSourceGraph(
        const ZornGen7Clock::ActualNativeGmuClockGraphInputs &,OSObject &actual_input_storage);

    // One same-owner composition from independently established source identity
    // and actual physical fields. No runtime FDT parser, selected profile,
    // metadata/node getter, clock frequency or provider-success input.
    ZornGen7Clock::StockGmuClockGraphResult constructStockGmuClockGraph(
        const uint8_t (&actual_source_fdt_digest)[32],const ZornGen7Clock::ActualStockGmuClockGraphFields &,
        bool actual_qdss_stm_build,const volatile uint64_t *actual_hub_frequency,
        volatile uint32_t *actual_device_state,OSObject &actual_fields_storage);

    // Constructs only the actual owned physical-field/class/config records.
    // It performs no controller initialization or graph/clock registration.
    ZornGen7Clock::PhysicalClockBindingResult constructPhysicalClockBindings(
        const ZornGen7Clock::ActualGmuPhysicalClockInputs &,OSObject &actual_fields_storage);
    // Explicit owned-map route: gcc/gpucc in this input must be empty. All
    // other fields remain actual caller-owned clocks/rails/CommandDB inputs.
    ZornGen7Clock::PhysicalClockBindingResult constructPhysicalClockBindingsWithOwnedMappings(
        const ZornGen7Clock::ActualGmuPhysicalClockInputs &,OSObject &actual_fields_storage);

    ZornGen7Clock::OwnedClockRailResult constructPhysicalClockBindingsWithOwnedRails(
        const ZornGen7Clock::ActualOwnedClockRailInputs &,OSObject &actual_fields_storage);
    // Actual owned core/consumer only; the source graph and every upstream
    // consumer must already be genuinely resolved/published. The request is
    // persistent and retained before the startup gate is released.
    ZornGen7Rpmh::OwnedSupplyEnableResult enableOwnedArcConsumer(
        const ZornGen7Clock::NativeClockFirmwareNode &,ZornGen7Rpmh::NativeCoreConsumer &,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,OSObject &actual_rsc_storage);
    // Private CPU consumer projection/list publication only. This does not
    // claim regulator_dev_lookup/resolve_supply/module/open_count/device links.
    ZornGen7Clock::OwnedClockRailResult constructClockConsumerProjectionsAndRails(
        const ZornGen7Clock::ActualClockRailResources &,
        ZornGen7Rpmh::NativeCoreConsumer **const (&actual_heads)[3],OSObject &actual_fields_storage);
    // One source-only, single-attempt same-owner ARC startup call. Every
    // required node/device is real caller-owned native input. They are copied
    // and retained before any phase/issue; no nodes or service peers are made.
    // This caller is not installed/published/selected and grants no HW rights.
    ZornGen7Rpmh::OwnedArcStartupResult initializeOwnedArcRegulatorSources(
        const uint8_t (&actual_source_digest)[32],
        const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_nodes)[5][4],
        IOService *const (&actual_devices)[5][4],
        const ZornGen7Rpmh::ActualXoCommandDbSnapshot &,OSObject &actual_snapshot_storage,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,OSObject &actual_rsc_storage);
    // Own actual ARC CPU fields from a retained immutable CommandDB snapshot.
    // This prefix sends no default/proxy/core request and registers no device.
    ZornGen7Rpmh::OwnedArcSourcesResult constructClockRegulatorArcSources(
        const uint8_t (&actual_source_digest)[32],const ZornGen7Rpmh::ActualXoCommandDbSnapshot &,
        OSObject &actual_snapshot_storage);
    // Prepare the consumed native core state, then register actual native node/
    // device identities. This is before the real proxy/sibling continuation.
    ZornGen7Rpmh::OwnedArcCoresResult constructAndRegisterOwnedClockRegulatorCores(
        const uint8_t (&actual_source_digest)[32],
        const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_nodes)[3],
        IOService *const (&actual_devices)[3]);
    // Same owned registry/core/voter objects. Real parent devices/nodes/names,
    // RSC cache/reservation and their actual storage owner are required.
    // Startup is released before native voltage/enable/IRQ waits.
    ZornGen7Rpmh::OwnedProxyBatchResult applyOwnedClockRegulatorProxies(
        const uint8_t (&actual_source_digest)[32],
        const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_parent_nodes)[3],
        IOService *const (&actual_parent_devices)[3],
        const ZornGen7Clock::NativeClockRegistrationName (&actual_parent_names)[3],
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,OSObject &actual_rsc_storage);
    // Sequential non-proxy sibling continuation after actual first-proxy0.
    // Upstream dependencies remain explicit; no absent supply is substituted.
    ZornGen7Rpmh::OwnedSiblingResult continueOwnedClockRegulatorSiblings(
        const uint8_t (&actual_source_digest)[32],
        const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_nodes)[3][4],
        IOService *const (&actual_devices)[3][4]);
    // Metadata/CommandDB CPU prefix only for MMCX and GFX. GFX has a no-supply
    // first core; MMCX's true upstream requirement is kept, not defaulted away.
    ZornGen7Rpmh::OwnedUpstreamPrefixesResult prepareOwnedRegulatorUpstreamPrefixes(
        const uint8_t (&actual_source_digest)[32],
        const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_first_nodes)[2],
        IOService *const (&actual_devices)[2]);
    // Genuine supplied-core source continuation. Cross-parent supplies need
    // the privately owned upstream group to have completed every source voter
    // and proxy phase. Retained/registered/matched state alone is insufficient.
    ZornGen7Rpmh::OwnedSuppliedCoreResult prepareOwnedSuppliedArcCore(
        const uint8_t (&actual_source_digest)[32],const ZornGen7Clock::NativeClockFirmwareNode &,
        IOService &actual_device,const ZornGen7Clock::NativeClockFirmwareNode &actual_upstream_node,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,OSObject &actual_rsc_storage);
    ZornGen7Rpmh::OwnedSuppliedProxyResult applyOwnedMmcxRegulatorProxy(
        const uint8_t (&actual_source_digest)[32],const ZornGen7Clock::NativeClockFirmwareNode &actual_parent,
        IOService &actual_parent_device,ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &,
        OSObject &actual_rsc_storage);
    ZornGen7Rpmh::OwnedSiblingResult continueOwnedMmcxRegulatorSiblings(
        const uint8_t (&actual_source_digest)[32],const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_nodes)[3],
        IOService *const (&actual_devices)[3]);
    // Private built-in native registry, never IOService publication/module load.
    // Real node/device/field references are pinned before registry membership.
    ZornGen7Clock::ClockRegulatorResult registerClockRegulator(
        const uint8_t (&actual_source_digest)[32],const ZornGen7Clock::ActualClockRegulatorRegistration &);
    // Actual normal-get lookup/list/open-count and lifetime before rail creation.
    // Missing/unresolved upstream state stops; no dummy/exclusive-get fallback.
    ZornGen7Clock::RegisteredClockRailResult constructClockRailsFromRegisteredRegulators(
        const ZornGen7Clock::ActualClockRailResources &,
        const ZornGen7Clock::NativeClockFirmwareNode *const (&actual_supplier_nodes)[3],
        IOService &actual_gcc_consumer,IOService &actual_gpucc_consumer,OSObject &actual_fields_storage);
    ZornGen7Clock::GpuccProbeResult initializeGpuccFromPhysicalFields();
    // Enter after the actual GPUCC prefix and before source graph registration.
    // Digest identifies immutable source metadata, never an installed-DT lease.
    ZornGen7Clock::GpuccProxyResult voteGpuccProxyFromPhysicalFields(const uint8_t (&actual_source_digest)[32]);

    // Private one-attempt indexed acquisition from this same registered root.
    // The actual QDSS build choice is an input, never chosen by this candidate.
    ZornGen7Clock::ClockConsumerListResult constructGmuClockList(
        const ZornGen7Clock::NativeClockFirmwareConsumer &,bool actual_qdss_stm_build,
        const volatile uint64_t *actual_hub_frequency,volatile uint32_t *actual_device_state,OSObject &actual_fields_owner);
    // Independently established source FDT identity plus actual native parent
    // and provider nodes. Nodes retain their real source HW-array association;
    // matching path/cells is metadata admission, never a physical capability.
    ZornGen7Clock::ClockConsumerListResult constructStockGmuClockList(
        const uint8_t (&actual_fdt_digest)[32],const ZornGen7Clock::NativeClockFirmwareNode &actual_soc,
        const ZornGen7Clock::NativeClockFirmwareNode &actual_gpucc,const ZornGen7Clock::NativeClockFirmwareNode &actual_gcc,
        bool actual_qdss_stm_build,const volatile uint64_t *actual_hub_frequency,
        volatile uint32_t *actual_device_state,OSObject &actual_fields_owner);
    const ZornGen7Clock::ActualInitialClockFields *borrowInitialClockFields() const;
    const ZornGen7Clock::ActualCcfBulkFields *borrowBulkClockFields() const;

    // The direct-ring startup caller supplies these clock fields to its real
    // platform operations. No HWSCHED host/client is constructed by this owner.
protected:
    void free() override;
private:
    friend class ZornGen7InactiveOwner26;
    // Continue this same owner's native-node route. The retained authority
    // already covers actual GPUCC accesses and stable unmanaged PM lifetime.
    ZornGen7Clock::OwnedGpuccPrefixResult prepareNativeGpuccPrefix();
    // Private continuations require this owner's startup gate already held.
    ZornGen7Clock::GpuccProbeResult initializeGpuccWithStartupHeld();
    ZornGen7Clock::GpuccProxyResult voteGpuccProxyWithStartupHeld(const uint8_t (&)[32]);
    IOReturn constructOwnedGccClockRails();
    ZornGen7Clock::GccGpuPrefixResult prepareGccGpuClockPrefix();
    ZornGen7Clock::GmuClockGraphResult constructOwnedNativeGmuClockGraph();
    ZornGen7Clock::ClockConsumerListResult constructOwnedNativeGmuClockList();
    IOReturn publishOwnedGen79HubMetadata();
    IOReturn captureOwnedDdrMetadata(IORegistryEntry &actualNativeRoot,OSObject &actualStableTreeOwner);
    IOReturn constructOwnedGen79CoreInputs();
    ZornGen7CxGdsc::NativeProbeResult initializeOwnedCxGdscRegisters();
    ZornGen7CxGdsc::OwnedCompletionResult registerOwnedCxCompletion();
    IOReturn constructOwnedSmmuPower(IOService &actualPlatform,IOService &actualController,
        IOMemoryDescriptor &actualDescriptor,OSObject &actualInputOwner);
    IOReturn bindOwnedSmmuGlobalIo(ZornGen7RegisterMaps26 &actualRegisterMaps);
    IOReturn constructOwnedSmmuRuntimePm(IOWorkLoop &actualRscCompletionLoop,
        OSObject &actualAuthorityCodeOwner,const ZornGen7SmmuRuntimeAuthority26 &);
    ZornGen7CxGdsc::EnablePrefixResult prepareCxForDomainProbe();
    ZornGen7CxGdsc::EnablePrefixResult prepareNativeCxPrimary();
    IOReturn probeNativeSmmuCapabilities(ZornGen7RegisterMaps26 &,OSObject &,ZornGen7NativeSmmuProbeResult26 &);
    ZornGen7ColdBoot::OperationResult resumeNativeSmmuPower(ZornGen7NativeSmmuPowerProgress26 &);
    IOReturn constructNativeHeldSmmuRuntimePm(IOWorkLoop &,OSObject &);
    IOReturn probeOwnedSmmuDomains(OSObject &actualAuthorityOwner,const ZornGen7SmmuBankAuthority26 &);
    ZornGen7ColdBoot::OperationResult reserveOwnedSmmuEndpoints(IORegistryEntry &,IOService &,OSObject &);
    IOReturn bindOwnedSmmuContextViews(ZornGen7RegisterMaps26 &,OSObject &,const ZornGen7AtomicSmmuGuard26 &);
    IOReturn prepareOwnedSmmuRootPages();
    IOReturn prepareOwnedSmmuSparseArenas();
    IOReturn prepareOwnedGmuContextImage();
    IOReturn prepareOwnedGmuFirmwareSeed(const HoujiFullHostNativeMemory &,OSObject &);
    IOReturn holdOwnedGmuFirmware(HoujiFullHostNativeMemory &,OSObject &);
    IOReturn prepareOwnedGlobalSmmuFaults(OSObject &,const ZornGen7SmmuFaultIrqAuthority26 &,unsigned explicitPollBudget);
    IOReturn prepareOwnedSmmuController(OSObject &,const ZornGen7SmmuColdAuthority26 &,
        const ZornGen7SmmuFaultIrqAuthority26 &,unsigned explicitPollBudget);
    IOReturn installOwnedGmuFaultIrq(OSObject &,const ZornGen7SmmuFaultIrqAuthority26 &);
    IOReturn prepareOwnedGmuStreamSlot(OSObject &,const ZornGen7SmmuStreamAuthority26 &);
    IOReturn programOwnedGmuContext(unsigned explicitPollBudget);
    IOReturn activateOwnedGmuStream();
    IOReturn prepareOwnedGmuIrqs(IOService &,ZornGen7RegisterMaps26 &,IOWorkLoop &,
        OSObject &,const ZornGen7GmuIrqAuthority26 &);
    IOReturn configureOwnedGmuRegisters();
    IOReturn prepareOwnedDirectHfi(IOWorkLoop &);
    IOReturn readOwnedHwschedGmuVersions();
    IOReturn readOwnedHostGmuVersions();
    IOReturn prepareOwnedHostTables(const ZornGen7HostTableSelection26 &);
    IOReturn runOwnedHostProfile();
    IOReturn requestOwnedHostDefaultClock(IOService &actualSameBoardGpu);
    IOReturn requestOwnedHostDefaultBandwidth();
    IOReturn acquireOwnedHostGpuOob(ZornGen7InactiveOwner26 &,ZornGen7RegisterMaps26 &,
        OSObject &,const ZornGen7GpuStartAuthority26 &);
    IOReturn configureOwnedHostGpuRegisters(FhgStorage &,HoujiFullHostNativeMemory &,ZornGen7InactiveOwner26 &,
        IORegistryEntry &,IOService &,ZornGen7RegisterMaps26 &,OSObject &,const ZornGen7GpuRegisterAuthority26 &);
    IOReturn prepareOwnedHostGpuIrq(IOService &,ZornGen7InactiveOwner26 &,ZornGen7RegisterMaps26 &,IOWorkLoop &,OSObject &,const ZornGen7GpuIrqAuthority26 &);
    IOReturn runOwnedKnownImage();
    IOReturn copyOwnedKnownImageToConsole();
    IOReturn publishOwnedKernelIo();
    IOReturn publishOwnedApplicationIo(OSObject &,const struct ZornGen7AppAuthority26 &);
    IOReturn prepareOwnedDirectRuntime(OSObject &,const ZornGen7DirectRuntimeAuthority26 &,size_t explicitSpanBudget);
    IOReturn completeOwnedHostBootstrap(OSObject &,const ZornGen7CpBootstrapAuthority26 &);
    IOReturn authenticateOwnedHostZap(IORegistryEntry &,IOService &,ZornGen7InactiveOwner26 &,
        OSObject &,const ZornGen7ZapAuthority26 &);
    IOReturn initializeOwnedHostCp(FhgStorage &,HoujiFullHostNativeMemory &,ZornGen7InactiveOwner26 &,ZornGen7RegisterMaps26 &,OSObject &,const ZornGen7CpStartAuthority26 &);
    IOReturn bindOwnedHostGpuCode(FhgStorage &,HoujiFullHostNativeMemory &,ZornGen7InactiveOwner26 &,ZornGen7RegisterMaps26 &);
    IOReturn prepareOwnedHostGpuTables(FhgStorage &,HoujiFullHostNativeMemory &,OSObject &);
    IOReturn startOwnedHostGpuMmu(NativeAdrenoMemory &,ZornGen7InactiveOwner26 &actualParent,
        ZornGen7RegisterMaps26 &actualMaps,OSObject &actualMmuOwner,
        OSObject &actualIrqStreamOwner,const ZornGen7GpuMmuAuthority26 &,
        const ZornGen7SmmuFaultIrqAuthority26 &,const ZornGen7SmmuStreamAuthority26 &,unsigned explicitPollBudget);
    IOReturn startOwnedHostGmu(OSObject &actualAuthorityOwner,const ZornGen7GmuStartAuthority26 &);
    IOReturn prepareOwnedHostHfi(IOWorkLoop &);
    IOReturn armOwnedHostIrqs();
    IOReturn prepareOwnedHwschedHfi(IOWorkLoop &);
    IOReturn prepareOwnedGpuIccInputs(IOService &actualPlatform,IORegistryEntry &actualRoot,IOService &actualGpu,OSObject &actualTreeOwner);
    IOReturn initializeOwnedGpuIccVotes();
    IOReturn armOwnedHwschedIrqs();
    IOReturn applyOwnedGpuBootstrapBandwidth();
    IOReturn configureOwnedGpuIccQos(OSObject &,const ZornGen7OperationGuard26 &,const ZornGen7IccQosAuthority26 &);
    IOReturn configureNativeOwnedGpuIccQos(OSObject &,const ZornGen7IccQosAuthority26 &);
    IOReturn loadOwnedPdcRsc(ZornGen7RegisterMaps26 &);
    IOReturn initializeOwnedCxSecurity(IORegistryEntry &actualRoot,IOService &actualGpu,
        OSObject &actualAuthorityOwner,const ZornGen7ScmAuthority26 &,uint32_t explicitEntryBudgetPerCall);
    IOReturn prepareOwnedGmuAhbSource();
    IOReturn prepareNativeGlobalMaskedSmmuIrq(ZornGen7RegisterMaps26 &,OSObject &,ZornGen7NativeSmmuIrqResult26 &);
    IOReturn initializeNativeCxTimer(ZornGen7RegisterMaps26 &,IOService &,IOService &,OSObject &,ZornGen7NativeCxTimerResult26 &);
    IOReturn initializeOwnedCxTimer(ZornGen7RegisterMaps26 &actualMaps,OSObject &actualAuthorityOwner,
        const ZornGen7CxTimerAuthority26 &);
    IOReturn enableOwnedGmuColdClocks(IOService &actualGpu,IOService &actualGmu,OSObject &actualTreeOwner);
    IOReturn enableOwnedHostGmuColdClocks(IOService &actualGpu,IOService &actualGmu,OSObject &actualTreeOwner);
    IOReturn enableNativeHostGmuColdClocks(IOService &,IOService &,OSObject &,ZornGen7NativeGmuClockResult26 &);
    IOReturn enableOwnedGmuColdClocksAtSourceLevel(IOService &,IOService &,OSObject &,unsigned actualSourceLevel);
    IOReturn loadOwnedGmuTcmAndShadow(OSObject &,const ZornGen7GmuLoadAuthority26 &);
    friend class ZornGen7CxGdscNodes26;
    bool cxCoreNodeInputsAdmitted(IOService &) const;
    IOReturn constructOwnedCxGdscCore(IOService &actualGdsc,IOService &actualGmu,uint32_t actualParentPhandle,
        const ZornGen7Clock::NativeClockRegistrationName &,OSObject &actualNodeOwner);
    friend class ZornGen7ClockNodes26;
    bool nativeClockNodeInputsAdmitted(IOService &) const;
    IOReturn bindNativeClockGraphInputs(IOService &actualPlatform,IOService &actualRpmh,
        IOService &actualGcc,IOService &actualGpucc,
        const ZornGen7Clock::NativeClockFirmwareConsumer (&actualConsumers)[4],
        const ZornGen7Clock::NativeClockFirmwareNode &actualSmmuNode,OSObject &actualNodeOwner);
    friend class ZornGen7ArcNodes26;
    IOReturn constructOwnedClockRails(const uint8_t (&sourceDigest)[32]);
    IOReturn constructOwnedPhysicalClockFields();
    ZornGen7Clock::ClockRegulatorResult acquireClockConsumerHeld(size_t rail,
        const uint8_t (&sourceDigest)[32],const ZornGen7Clock::NativeClockFirmwareNode &,
        const ZornGen7Clock::ActualClockSupplierFields &,IOService &,
        const ZornGen7Clock::NativeClockRegistrationName &,IOLock &actualGlobalVddGate);
    ZornGen7Clock::OwnedClockRailResult constructRegisteredRailsHeld(IOLock &,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &);
    bool arcNativeInputsAdmitted(IOService &,const uint8_t (&sourceDigest)[32]) const;
    IOReturn bindActualArcNodeOwner(IOService &,OSObject &,IOService *const (&groups)[5]);
    bool actualArcParentBound(size_t group,IOService &actual_parent) const;
    IOReturn setDisplayRegisterResources(bool hold);
    IOReturn probeDisplayRegisterResources325();
    friend class ZornGen7ClockResources26;
    friend class ZornGen7CommandDbSnapshot26;
    friend class ZornGen7CommandDbResources26;
    IOReturn bindActualCommandDbResources(IOService &,ZornGen7CommandDbResources26 &);
    ZornGen7Rpmh::OwnedArcStartupResult initializeArcSourcesFromInput(
        const uint8_t (&)[32],const ZornGen7Clock::NativeClockFirmwareNode *const (&)[5][4],
        IOService *const (&)[5][4],const ZornGen7Rpmh::ActualXoCommandDbSnapshot *,
        ZornGen7Rpmh::NativeCommandDbResourceReader *,OSObject &,ZornGen7Rpmh::NativeCommandCache &,
        ZornGen7Rpmh::NativeReservation &,OSObject &);
    ZornGen7Rpmh::OwnedArcSourcesResult constructArcSourcesFromResourceReader(
        const uint8_t (&)[32],ZornGen7Rpmh::NativeCommandDbResourceReader &,OSObject &);
    ZornGen7Rpmh::OwnedArcSourcesResult constructArcSourcesFromInput(
        const uint8_t (&)[32],const ZornGen7Rpmh::ActualXoCommandDbSnapshot *,
        ZornGen7Rpmh::NativeCommandDbResourceReader *,OSObject &);
    friend class ZornGen7RscRuntime26;
    IOReturn bindActualRscRuntime(IOService &,ZornGen7RscRuntime26 &,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &);
    IOReturn bindActualCommandDbSnapshot(IOService &,OSObject &,
        const ZornGen7Rpmh::ActualXoCommandDbSnapshot &);
    bool clockResourcePlatformAdmitted(IOService &) const;
    IOReturn bindActualClockResources(IOService &,OSObject &,IOService &actualGcc,IOService &actualGpucc,
        const ZornGen7RegisterConfig::Region &,const ZornGen7RegisterConfig::Region &);
    struct Storage;
    Storage *storage_ = nullptr;
    static bool normal();
    void *allocate(size_t,size_t);
    bool retainDependency(OSObject &);
    bool callable() const;
    static int acquireOwnedGpuMmuStartWindow(void *,IOService &,IOService &,IOService &,
        const uint16_t (&)[2],const uint16_t (&)[2],const uint32_t (&)[2],IOMemoryDescriptor &,uint64_t);
    static int authorizeOwnedPostCpUserRestore(void *,IOService &,IOService &,
        uint16_t,uint16_t,uint32_t,uint32_t);
    static int acquireOwnedNativeRuntimeWindow(void *,IOService &,IOService &,IOService &,class ZornGen7HostRing26 &);
    static int forwardDirectRuntimeKernelTaskGrant(void *,IOService &,IOMemoryDescriptor &,
        IOService &,IOMemoryDescriptor &,IOMemoryDescriptor &);
    static int forwardDirectRuntimeKernelTaskCheck(void *,IOMemoryDescriptor &,unsigned);
    static int forwardDirectRuntimeKernelTaskRelease(void *,IOService &,IOMemoryDescriptor &);
    static int forwardDirectRuntimeKernelClientGrant(void *,IOUserClient &,IOService &,IOMemoryDescriptor &,
        IOService &,IOMemoryDescriptor &);
    static int forwardDirectRuntimeKernelClientCheck(void *,IOUserClient &,unsigned);
    static int forwardDirectRuntimeKernelClientRelease(void *,IOUserClient &);
    static int acquireOwnedGpuStartWindow(void *,IOService &,IOMemoryDescriptor &,
        IOService &,IOMemoryDescriptor &);
};
#endif
