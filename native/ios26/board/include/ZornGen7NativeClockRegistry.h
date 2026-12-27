/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CLOCK_REGISTRY_H
#define ZORN_GEN7_NATIVE_CLOCK_REGISTRY_H
#include "ZornGen7NativeClockCoreStateInit.h"
class ZornGen7DarwinBoardOwner;

namespace ZornGen7Clock {
class NativeClockFirmwareNamespace;
struct NativeClockFirmwareConsumer;
struct NativeClockFirmwareNode;
struct ClockSyncStateResult {
    bool source_void_returned=false;
    size_t nodes_visited=0,balanced_calls_returned=0;
    ParentMigrationResult last{};
};
/* Genuine copied/pinned native registration source bytes,not a returned name
 * from a provider peer. Extent includes actual NUL;root owns every input/map/
 * node/cache/field/epoch through partial publication and native errors.
 */
struct NativeClockRegistrationName {const char *bytes;size_t extent;};
struct ActualClockParentRegistration {
    NativeClockRateNode *const *hardware_core;
    NativeClockRegistrationName firmware_name,global_name;int32_t firmware_index;
};
struct ActualClockRegistrationFields {
    NativeClockRegistrationName name;NativeClockRateNode **hardware_core;
    const ActualClockCoreInitState *init_state;
    const ActualClockParentRegistration *parents;size_t parents_capacity;
    NativeClockRateNode **parent_cache;NativeClockRound **round_parent_cache;size_t cache_capacity;
    NativeClockFirmwareNamespace *firmware_namespace;
    const NativeClockFirmwareConsumer *firmware_consumer;
    volatile int32_t *core_references; // Actual zero-initialized native core cell;source kref_init,not owner/lease.
};
enum class ClockRegistrationAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,NeedsActualRuntimePm,
    SourceErrorRetained,NeedsActualFirmwareParentLookup,ParentInputUnavailable,
    NativeTailRetained,PrefixAndTailReturned,OrphanMigrationRetained,
    OrphanAccuracyRetained,OrphanRatesRetained,OrphanHoldRetained,ReferenceInputUnavailable,CoreInitReturned
};
struct ClockRegistrationPrefixResult {
    ClockRegistrationAssessment assessment;bool source_error_available;int32_t source_error;
    bool hardware_core_published,parent_published,parent_listed,tail_returned;
    CoreStateInitResult tail;
    bool orphan_scan_returned,core_reference_initialized,core_init_returned;
    ParentMigrationAssessment orphan_migration;ClockRecalcAssessment orphan_recalc;
    bool orphan_lower_return_available;int32_t orphan_lower_return;
};
class NativeClockRegistrationPrefix;
/* Actual native manager tree heads/shared source gates. No standalone root,
 * node/provider fixture is constructed by host compile. Real NativeClockRoot
 * (still required) owns this manager and constructs real nodes/fields using
 * its private framework;no public parent/address/provider accessor is added.
 * Count tracks genuinely linked native records,not chosen K80 capacity/lease.
 */
class NativeClockRegistry final {
    friend class ::ZornGen7DarwinBoardOwner;
public:
    NativeClockRegistry(IORecursiveLock *actual_prepare_gate,IOSimpleLock *actual_enable_gate);
    NativeClockRegistry(const NativeClockRegistry &)=delete;NativeClockRegistry &operator=(const NativeClockRegistry &)=delete;
private:
    friend class NativeClockRegistrationPrefix;friend class NativeClockRoot;friend class NativeClockRound;friend class NativeCcfSetRate;
    NativeClockRateNode *roots_=nullptr,*orphans_=nullptr,*pending_=nullptr;
    const ActualClockParentFramework framework_;NativeCcfParentMigration view_;
    size_t linked_=0;bool stopped_=false;
    ClockSyncStateResult syncProviderWithActualHeldGate(const NativeClockFirmwareNode &);
    bool syncSubtree(NativeClockRateNode *,const NativeClockFirmwareNode &,ClockSyncStateResult &);
    static bool cell(const volatile void *,size_t);static bool span(const void *,size_t,size_t,size_t);
    static bool validName(const NativeClockRegistrationName &);
    static bool sameName(const NativeClockRegistrationName &,const NativeClockRegistrationName &,bool &);
    bool findTree(NativeClockRateNode *,const NativeClockRegistrationName &,size_t &,NativeClockRateNode *&);
    bool lookup(const NativeClockRegistrationName &,NativeClockRateNode *&);
    bool read(const ZornGen7RegisterConfig::Region &,uint32_t,uint32_t &) const;
    bool parent(NativeClockRateNode &,NativeClockRateNode *&,ClockRegistrationPrefixResult &);
    bool parentMap(NativeClockRateNode &,const ActualClockRegistrationFields *&,uint8_t &) const;
    bool parentAtIndex(NativeClockRateNode &,uint8_t,NativeClockRateNode *&,ClockRegistrationAssessment &);
    bool roundParent(NativeClockRound &,uint8_t,NativeClockRound *&);
    bool fetchParentIndex(NativeClockRateNode &,NativeClockRateNode &,uint8_t &,bool &);
    bool cacheParent(const ActualClockRegistrationFields &,uint8_t,NativeClockRateNode &);
    bool publishParentAndList(NativeClockRateNode &,NativeClockRateNode *,ClockRegistrationPrefixResult &);
    void runPrefix(NativeClockRateNode &,ClockRegistrationPrefixResult &,NativeClockCoreStateInit &);
    __attribute__((noinline)) bool migrateOrphan(NativeClockRateNode &,NativeClockRateNode &,ClockRegistrationPrefixResult &);
    bool accuracySubtree(NativeClockRateNode &,NativeClockCoreStateInit &,size_t &);
    bool ratesSubtree(NativeClockRateNode &,ClockRegistrationPrefixResult &,size_t &);
    __attribute__((noinline)) bool holdNode(NativeClockRateNode &,ClockRegistrationPrefixResult &);
    bool holdSubtree(NativeClockRateNode &,ClockRegistrationPrefixResult &,size_t &);
    bool orphanSuffix(ClockRegistrationPrefixResult &,NativeClockCoreStateInit &);
};
/* Functional native __clk_core_init publication/name/parent/list prefix and
 * existing concrete metadata/rate/boot/critical/hold tail. Actual source
 * get_parent reads supported RCG CFG and map rows;source NULL callback types
 * use index0,unknown source never callback0. Direct HW and cached relations
 * consume actual native cells;global legacy lookup traverses actual root then
 * orphan subtrees. FW/index routes are explicitly unavailable until actual
 * native firmware/clkdev producer exists;no fabricated ENOENT/fallback peer.
 * Linux .init hooks of these exact qcom sources only install optional Linux
 * debug regmap operations. Native source bodies do not install/execute that
 * Linux diagnostic API or claim its callback return;no init-success stub is
 * substituted. Actual native source methods are the existing concrete classes.
 *
 * Actual root owns the concrete per-core tail operation throughout this
 * registration;it is not a large stack temporary or supplied callback success.
 * Same call/gate continues through actual safe orphan-list traversal,paired
 * prepare/enable migration,whole accuracy subtree,whole cached-parent rate/
 * req subtree,then original boot-hold subtree. Phase/duty/boot caches are not
 * reset by orphan accuracy/rate refresh. Msg0 emits no rate notifications.
 * Only after actual suffix completion is the real core's native software
 * reference cell initialized to source1 and pending cleared. This is solely
 * __clk_core_init completion,not whole __clk_register allocation/name/parent
 * copies/primary consumer registration or ref-get/put/retirement/owner/lease.
 * A stopped/unobservable/error path retains pending and all actual partial
 * CPU publications/resources under prior approval,no Linux failure cleanup.
 * NativeClockRoot/factory/FW lookup/PM(true)/safe lifetime still required.
 * No kernel/native/allocator/getter/clock/MMIO/provider/tree/model/fixture/
 * callback/device execution or runtime/component/ABI/log selection in build.
 */
class NativeClockRegistrationPrefix final {
public:
    NativeClockRegistrationPrefix(NativeClockRegistry &,NativeClockRateNode &,NativeClockCoreStateInit &actual_owned_tail);
    ClockRegistrationPrefixResult registerActual();
private:
    friend class NativeClockRoot;bool registerImpl();
    NativeClockRegistry &registry_;NativeClockRateNode &core_;NativeClockCoreStateInit &tail_;bool attempted_=false;ClockRegistrationPrefixResult result_{};
};
}
#endif
