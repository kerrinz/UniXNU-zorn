/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CLOCK_ROOT_H
#define ZORN_GEN7_NATIVE_CLOCK_ROOT_H
#include "ZornGen7NativeClockRegistry.h"
#include "ZornGen7NativeClockFirmware.h"
#include "ZornGen7InitialClockCaller.h"
class ZornGen7DarwinBoardOwner;
class ZornGen7IccInputs26;
namespace ZornGen7Icc {class NativeIccClock;}

namespace ZornGen7Clock {
class NativeClockHardware;struct NativeClockPrimaryConsumer;
struct ActualNativeGmuClockGraphInputs;struct GmuClockGraphResult;
struct NativeClockSourceOps {NativeRateOps rate;NativePrepareOps prepare;};
struct NativeClockSourceParent {
    NativeClockHardware *hardware;NativeClockRegistrationName firmware_name,global_name;int32_t firmware_index;
};
/* Genuine source provider bindings. Rate/count/gate/parent projections are
 * connected to THIS allocated CCF core below;actual hardware maps,config,VCO,
 * VDD classes/rails/IRQ requests/source flags remain real pinned borrows.
 * No operation result,successful getter/allocator/owner or board default input.
 */
struct ActualNativeClockProviderFields {
    ZornGen7RegisterConfig::Region controller;ActualNativeAtomicBindings atomic;
    const ActualPllPrepareBinding *pll_prepare;
    const ZornGen7Rpmh::ActualClockVddFields *vdd;
    const ZornGen7Rpmh::ActualClockVddRateFields *rate_hooks;
    const ActualPll1RateFields *pll_rate;const ActualRcgFields *rcg_rate;
    const volatile uint64_t *fixed_rate,*fixed_accuracy,*fixed_flags;
    const volatile uint64_t *pll_min_supported;
    const NativePllVcoRange *const *pll_vco;const volatile size_t *num_vco;size_t vco_capacity;
    HubReadOnlyDivider *divider;
    const ActualRpmhXoBinding *rpmh = nullptr; // Source XO pair only; no MMIO-address reuse for a native object.
};
struct ActualNativeClockInitData {
    NativeClockRegistrationName name;const NativeClockSourceOps *ops;uint64_t flags;uint8_t num_parents;
    const NativeClockRegistrationName *parent_names;size_t parent_names_capacity;
    const NativeClockSourceParent *parent_data;size_t parent_data_capacity;
    NativeClockHardware *const *parent_hws;size_t parent_hws_capacity;
    const volatile bool *runtime_pm_enabled,*provider_has_sync_state;
    const ActualNativeClockProviderFields *provider;
    const NativeClockFirmwareConsumer *firmware_consumer = nullptr;
};
/* Real native analogue of source clk_hw init/core/primary-clk storage. Root
 * owns/pins these genuine objects and init borrows;there is no public returned
 * core/address/provider accessor. Host never constructs a hardware/clock model.
 */
class NativeClockHardware final {
public:
    explicit NativeClockHardware(const ActualNativeClockInitData *actual_init):init_(actual_init){}
    NativeClockHardware(const NativeClockHardware &)=delete;NativeClockHardware &operator=(const NativeClockHardware &)=delete;
private:
    friend class NativeClockRoot;
    friend class NativeClockRegistry;
    const ActualNativeClockInitData *init_;NativeClockRateNode *core_=nullptr;NativeClockPrimaryConsumer *primary_=nullptr;
    bool attempted_=false;
};
enum class ClockCoreFactoryAssessment : uint32_t {InputUnavailable,IrqContextUnavailable,AllocationRetained,SourceErrorRetained,CoreInitRetained,CoreInitialized};
enum class ClockConsumerListAssessment : uint32_t {InputUnavailable,NativeAllocationRefused,SourceErrorRetained,ListPublished};
struct ClockConsumerListResult {
    ClockConsumerListAssessment assessment;bool source_return_available;int32_t source_return,entries_returned;
};
struct ControllerClockListResult {
    ClockConsumerListAssessment assessment;bool source_return_available;int32_t source_return;
    int32_t acquired,rate_queries,initialized;
    ClockRoundResult round;RateApplicationResult set;
};
struct ClockCoreFactoryResult {
    ClockCoreFactoryAssessment assessment;bool source_return_available;int32_t source_return;
    bool init_consumed,core_storage_allocated,parents_copied,primary_linked,core_initialized;
    ClockRegistrationAssessment registration;bool lower_return_available;int32_t lower_return;
};
/* Concrete CPU CCF core factory in source __clk_register order:consume actual
 * hw init before failable allocation,copy source name,validate original ops,
 * read actual PM metadata,copy parent map with original names>data>hws order,
 * allocate/link genuine primary consumer,then same real core-init call.
 * Primary default min0/maxULONG_MAX and all zero CPU counts/cache/list fields
 * are source allocation state,never a frequency/owner/lease/hardware result.
 * Every allocation is genuinely failable IOMallocZero,privately overallocated
 * to actual type alignment and linked into owner BEFORE native callbacks. No
 * allocation address/handle is returned,freed/reused on uncertain/error path.
 * Root/provider/hardware/init/maps/rails/IRQ objects must remain genuinely
 * pinned. Root must itself be owner-held,not a transient stack object.
 *
 * Copied core state supplies all rate/round/lifecycle/PLL-parent/VDD/hook
 * views;changing a real parent publishes typed and void/PLL projections under
 * original same gates. External actual VDD tables/classes/rail requests and
 * provider source cells remain shared;no rail state/result is copied or made.
 * Whole board-source materialization,FW/index/clkdev lookup/lazy-cache binding,
 * consumer put/retirement,actual PM(true),physical K80 startup owner and
 * complete Native backend remain open. This is not an instantiated service,
 * runtime/component choice or successful provider/stop/free contract.
 * Build executes no native allocator/clock/getter/parser/MMIO/API/callback/
 * provider/descriptor/model/device code and changes no wire/log/OS/SDK/pins.
 */
class NativeClockRoot final {
    friend class ::ZornGen7DarwinBoardOwner;friend class ::ZornGen7IccInputs26;
public:
    NativeClockRoot(IORecursiveLock *actual_prepare_gate,IOSimpleLock *actual_enable_gate);
    ClockCoreFactoryResult registerActual(NativeClockHardware &,OSObject &actual_hardware_storage);
    struct NamespaceResult {ClockNamespaceAssessment record;bool orphan_scan_returned;ClockRegistrationPrefixResult orphans;};
    NamespaceResult publishFirmwareProvider(const NativeClockFirmwareNode &,NativeClockProviderKind,
        NativeClockHardware *const *,size_t,OSObject &,NativeClockHardware *const * = nullptr,size_t = 0);
    ClockNamespaceAssessment publishClkdev(const char *,size_t,const char *,size_t,NativeClockHardware &,OSObject &);
    NativeClockRoot(const NativeClockRoot &)=delete;NativeClockRoot &operator=(const NativeClockRoot &)=delete;
private:
    // Private normal source sync callback. The actual provider lifecycle calls
    // it once after its downstream consumers are ready; graph registration
    // alone never invokes it or establishes device/stop permission.
    ClockSyncStateResult syncProviderWithActualHeldGate(const NativeClockFirmwareNode &);
    struct Allocation;struct Core;struct Consumer;struct GmuList;
    GmuList *gmu_list_=nullptr;bool list_attempted_=false;
    ClockConsumerListResult list_result_{};
    ClockConsumerListResult buildGmuList(const NativeClockFirmwareConsumer &,bool actual_qdss_stm_build,
        IORecursiveLock *actual_startup_gate,const volatile uint64_t *hub_frequency,volatile uint32_t *device_state,OSObject &actual_fields_owner);
    const ActualInitialClockFields *initialFields() const;const ActualCcfBulkFields *bulkFields() const;
    bool createConsumer(NativeClockHardware *,const NativeClockFirmwareNode &,Consumer *&);
    NativeClockFirmwareNamespace firmware_;NativeClockRegistry registry_;NativeClockNotifiers notifiers_;Allocation *allocations_=nullptr;Core *cores_=nullptr;
    bool stopped_=false;ClockCoreFactoryResult result_{};
    static bool cell(const volatile void *,size_t);static bool span(const void *,size_t,size_t,size_t);
    void *allocate(size_t,size_t);bool copyName(const NativeClockRegistrationName &,bool,NativeClockRegistrationName &);
    bool copyParents(const ActualNativeClockInitData &,ActualClockParentRegistration *);
    static bool sourceOps(const NativeClockSourceOps &);void sourceError(int32_t);
    void registerHeld(NativeClockHardware &,OSObject &);
    // Appended private graph state preserves all pre-existing Root field offsets.
    struct SourceGraph;SourceGraph *source_graph_=nullptr;bool graph_attempted_=false;
    GmuClockGraphResult materializeGmuGraph(const ActualNativeGmuClockGraphInputs &,OSObject &);
    bool actualCoreReady(NativeClockHardware &,const char *,size_t,NativeRateOps) const;
    struct ControllerList;ControllerList *smmu_list_=nullptr;bool smmu_list_attempted_=false;
    ControllerClockListResult smmu_list_result_{};
    ControllerClockListResult buildSmmuList(const NativeClockFirmwareConsumer &,
        IORecursiveLock *actual_startup_gate,OSObject &actual_fields_owner);
    const ActualCcfBulkFields *smmuBulkFields() const;
    // Independent genuine GEM consumer, not a second provider/core or a NULL clock.
    struct IccList;IccList *icc_list_=nullptr;bool icc_list_attempted_=false;
    ClockConsumerListResult icc_list_result_{};
    ClockConsumerListResult buildIccList(const NativeClockFirmwareConsumer &,IORecursiveLock *,OSObject &);
    const ActualCcfBulkFields *iccBulkFields() const;
    ZornGen7Icc::NativeIccClock *buildIccNodeClock(const NativeClockFirmwareConsumer &,IORecursiveLock *,OSObject &);
};
}
#endif
