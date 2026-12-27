#include "ZornBenchScan26.h"
#include <kern/thread.h>
#include "ZornClientFailure261.h"
#include "ZornSurfaceBacking246.h"
/* SPDX-License-Identifier: MIT */
#include "ZornGen7DirectVm26.h"
#include "ZornGen7DirectVm26Alias.h"
#include "NativeAdrenoCoherencePolicy.h"
extern "C" volatile uint32_t native_adreno_trace_stage;
#include <libkern/libkern.h>
extern "C" void zorn_mpss_log_line(const char *line);
extern "C" void proc_selfname(void *buf, int size);
extern "C" bool zorn_surface_backing_disjoint_scanout246(const ZornSurfaceBacking246 &backing);
static volatile uint32_t zorn_vmmiss_logs = 0;
static volatile uint32_t zorn_vmdisj_logs = 0;
static volatile uint32_t zorn_disj_lock = 0;
struct ZornDisjointEntry { const void *vm; uint64_t handle; };
static ZornDisjointEntry zorn_disj_table[256] = {};
static inline void zorn_disj_acquire() {
    while (__atomic_exchange_n(&zorn_disj_lock, 1u, __ATOMIC_ACQUIRE)) { __asm__ volatile("yield"); }
}
static inline void zorn_disj_release() {
    __atomic_store_n(&zorn_disj_lock, 0u, __ATOMIC_RELEASE);
}
static void zorn26_vm_disjoint_add(const void *vm, uint64_t handle) {
    if (!vm || !handle) return;
    zorn_disj_acquire();
    for (unsigned i = 0; i < 256u; ++i) {
        if (!zorn_disj_table[i].vm) {
            zorn_disj_table[i].vm = vm;
            zorn_disj_table[i].handle = handle;
            break;
        }
    }
    zorn_disj_release();
}
static void zorn26_vm_disjoint_remove(const void *vm, uint64_t handle) {
    if (!vm || !handle) return;
    zorn_disj_acquire();
    for (unsigned i = 0; i < 256u; ++i) {
        if (zorn_disj_table[i].vm == vm && zorn_disj_table[i].handle == handle) {
            zorn_disj_table[i].vm = nullptr;
            zorn_disj_table[i].handle = 0;
            break;
        }
    }
    zorn_disj_release();
}
static void zorn26_vm_disjoint_clear_vm(const void *vm) {
    if (!vm) return;
    zorn_disj_acquire();
    for (unsigned i = 0; i < 256u; ++i) {
        if (zorn_disj_table[i].vm == vm) {
            zorn_disj_table[i].vm = nullptr;
            zorn_disj_table[i].handle = 0;
        }
    }
    zorn_disj_release();
}
extern "C" bool zorn26_vm_is_disjoint_scanout(const void *vm, uint64_t handle) {
    if (!vm || !handle) return false;
    bool found = false;
    zorn_disj_acquire();
    for (unsigned i = 0; i < 256u; ++i) {
        if (zorn_disj_table[i].vm == vm && zorn_disj_table[i].handle == handle) {
            found = true;
            break;
        }
    }
    zorn_disj_release();
    return found;
}
extern "C" {int (*zorn_direct_dram_read32)(uint64_t,uint32_t *);int (*zorn_direct_cached_read32)(uint64_t,uint32_t *);
    int (*zorn_direct_line_audit)(uint64_t,size_t,uint32_t *,uint32_t *);}
#include <string.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
/* Nonzero only once the board proved the GPU's cacheable inner-shareable accesses coherent with the CPU's caches in both directions (the A740's
 * ADRENO_QUIRK_HAS_CACHED_COHERENT behind the dma-coherent GPU SMMU, which Linux maps with IOMMU_CACHE): a mapping with write-back
 * attributes then needs no CPU cache maintenance. 0 keeps every mapping maintained as before. Counters: maintenance passes skipped for
 * coherent mappings at map, unmap, submission and completion. Mode 2 additionally
 * selects writable imports after same-boot WB render-target proofs. */
extern "C" {volatile uint32_t zorn_direct_io_coherent;volatile uint32_t zorn_direct_coherent_skips[4];}
extern "C" {volatile uint32_t zorn_direct_coherent_import_fallbacks; volatile uint64_t zorn_wc_reassert_gen = 1; volatile uint32_t zorn_vm_any_noncoherent = 0;}
static bool coherentMapping(unsigned writeback,unsigned shareability)
{return NativeAdrenoCoherentMapping(zorn_direct_io_coherent,writeback,shareability);}
/* Houji's CPU presenter does read imported surfaces. Never adopt upstream's
 * importedUntouched shortcut for NC mappings. Only qualified WB/inner-shareable
 * mappings can skip maintenance, at the same map/submit/complete/unmap edges. */
static bool overlap(uint64_t a,uint64_t ab,uint64_t b,uint64_t bb)
{return a<b+bb && b<a+ab;}
/* Mappings of one cache/shareability/privilege class may share pages; only pages shared across classes refuse. */
static unsigned aliasClass(unsigned permissions,unsigned writeback,unsigned shareability)
{return writeback|(shareability<<1)|((permissions&ZornSmmuSparse4KPrivileged)?8u:0u);}
static unsigned aliasClass(const ZornSmmuSparse4KRange &range)
{return aliasClass(range.permissions, range.writeback, range.shareability);}
static void reverse(ZornSmmuSparse4KRange *first,ZornSmmuSparse4KRange *last)
{while(first<last && first<--last) {const ZornSmmuSparse4KRange t=*first;*first++=*last;*last=t;}}
IOReturn ZornGen7DirectVm26::bindVisibility(ZornGen7SmmuTablePages26 *owner,ZornSmmuSparse4KLiveVisibility *out)
{
    if(!owner || !out)return kIOReturnBadArgument;const auto actual=owner->visibility();
    if(!actual.cookie || !actual.publish_table_page)return kIOReturnNotReady;*out=actual;return kIOReturnSuccess;
}
bool ZornGen7DirectVm26::validBinding(const ZornGen7DirectVm26Region &r,unsigned upper)
{
    return r.tables && r.arena && r.state && !r.tables->quarantined() && r.tables->provider() &&
        r.arena->pages==r.tables->provider() && r.arena->upper_region==upper &&
        r.tables->provider()->find(r.tables->provider()->cookie,r.arena->config.table_physical) &&
        r.state->prepared && !r.state->poisoned;
}
ZornSmmuSparse4KLiveRegion ZornGen7DirectVm26::region(unsigned upper,ZornSmmuSparse4KLiveArena &view) const
{
    const auto *arena=regions_[upper].arena;
    if(arena) {
        view=*arena;
        // Houji's retained GMU owner hashes the original arena. Scratch is
        // CPU-only call metadata: never rewrite that sealed descriptor, even
        // temporarily. The same table mapping/config/state remain authoritative.
        if(alias_scratch_) {view.alias_scratch=alias_scratch_;view.alias_scratch_entries=capacity_;}
    }
    return {arena?&view:nullptr,regions_[upper].state,
        ranges_+(upper?lower_count_:0),upper?upper_count_:lower_count_};
}
// OS diagnostic time has kernel lifetime and no per-call context. The real
// submission/fence deadlines continue to use their supplied NativeAdrenoRingClock.
extern "C" uint64_t zorn_direct_vm_now_us(void)
{
    uint64_t absolute=0,ns=0;clock_get_uptime(&absolute);absolutetime_to_nanoseconds(absolute,&ns);return ns/1000;
}
/* Board hook and per-phase time of the two table transactions, for the log: [0] map, [1] unmap; each row is count, the phases in order, the slowest call
 * and the bytes mapped (int-134: BoMap averaged 135 ms and the desktop crawled). */
extern "C" {volatile uint64_t zorn_direct_vm_phase_us[2][8];}
// Successful map/unmap cumulative CPU counters only. They are not a live-PTE
// snapshot or permission to release resources. No per-object pointer is exported.
extern "C" void zorn26_vm_completed_totals264(uint64_t *out)
{
    if(!out)return;
    out[0]=__atomic_load_n(&zorn_direct_vm_phase_us[0][0],__ATOMIC_RELAXED);
    out[1]=__atomic_load_n(&zorn_direct_vm_phase_us[1][0],__ATOMIC_RELAXED);
    out[2]=__atomic_load_n(&zorn_direct_vm_phase_us[0][7],__ATOMIC_RELAXED);
    out[3]=__atomic_load_n(&zorn_direct_vm_phase_us[1][7],__ATOMIC_RELAXED);
}

extern "C" {uint64_t zorn_direct_vm_phase_max_us[2][6];}
extern "C" {uint64_t zorn_direct_vm_alias_paths[2];} // indexed / pairwise preflight
namespace {
struct PhaseClock {
    uint64_t last=zorn_direct_vm_now_us(),began=last;
    void lap(unsigned row,unsigned slot) {
        const uint64_t now=zorn_direct_vm_now_us(),elapsed=now-last;
        zorn_direct_vm_phase_us[row][slot]+=elapsed;last=now;
        uint64_t old=__atomic_load_n(&zorn_direct_vm_phase_max_us[row][slot],__ATOMIC_RELAXED);
        while(elapsed>old && !__atomic_compare_exchange_n(&zorn_direct_vm_phase_max_us[row][slot],&old,elapsed,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED)){}
    }
    void done(unsigned row,uint64_t bytes) {
        const uint64_t total=zorn_direct_vm_now_us()-began;
        __atomic_fetch_add(&zorn_direct_vm_phase_us[row][0],UINT64_C(1),__ATOMIC_RELAXED);
        __atomic_fetch_add(&zorn_direct_vm_phase_us[row][7],uint64_t(bytes),__ATOMIC_RELAXED);
        if(total>zorn_direct_vm_phase_us[row][6])zorn_direct_vm_phase_us[row][6]=total;
    }
};
}
ZornSmmuSparse4KStatus ZornGen7DirectVm26::observe() const
{
    ZornSmmuSparse4KStatus status=streams_->observe(streams_->cookie,true);if(status)return status;
    ZornSmmuSparse4KLiveArena views[2]{};
    ZornSmmuSparse4KLiveRegion lower=region(0,views[0]),upper=region(1,views[1]);ZornSmmuSparse4KLiveResult audit;

    auto *stamp = zornBenchScan26.paths.find(thread_tid(current_thread()));
    const auto auditBegin = stamp ? zorn_direct_vm_now_us() : 0;
    status=ZornSmmuSparse4KLiveAuditContext(context_,lower.arena?&lower:nullptr,upper.arena?&upper:nullptr,&audit);
    if (stamp && !status) stamp->stream.walked(auditBegin, zorn_direct_vm_now_us());
    if(status)return status;
    return streams_->observe(streams_->cookie,true);
}
/* Global policy, the context image and the owned routes only. The scan of every other slot for a conflicting route read each
 * SMR/S2CR of the SMMU twice per map and unmap (int-152: 0.75 ms a pass, 1.3 s of the 3.2 s of 807 maps); the periodic route check keeps that conflict scan. */
ZornSmmuSparse4KStatus ZornGen7DirectVm26::observeStreamsOnly() const
{
    return streams_->observe(streams_->cookie,false);
}
/* Every 64th table operation scans the SMMU's routes for a conflict with the owned ones; the ones between read no SMMU register
 * before the table transaction (int-159: a map read the owned routes before and after its transaction, 0.4 ms of its 1.7 ms). The
 * tables are not walked here: attach proved them whole and each transaction proves what it changes (i557u: a whole walk of both
 * regions every 64th operation stalled a map 37 ms). */
ZornSmmuSparse4KStatus ZornGen7DirectVm26::observeCheap()
{
    if(++since_audit_>=64) {
        since_audit_=0;
            return streams_->observe(streams_->cookie,true);
    }
    return ZornSmmuSparse4KSuccess;
}
IOReturn ZornGen7DirectVm26::fail(ZornSmmuSparse4KStatus status)
{
    poisoned_=true;result_.operation=status;result_.complete=false;
    for(size_t i=0;mappings_ && i<objects_;++i)if(mappings_[i].memory)mappings_[i].memory->quarantine();
    for(auto &r:regions_)if(r.arena) {r.tables->quarantine();r.state->poisoned=1;}
    result_.quarantine=streams_->fault(streams_->cookie);
    return kIOReturnIOError;
}
IOReturn ZornGen7DirectVm26::attach(const ZornSmmuSparse4KIo *io,ZornSmmuSparse4KContextConfig *context,
    ZornGen7DirectVm26Routes *streams,const ZornGen7DirectVm26Region *lower,const ZornGen7DirectVm26Region *upper,
    size_t capacity,unsigned budget)
{
    return attachSeeded(io,context,streams,lower,upper,capacity,budget,nullptr,0,nullptr,0);
}
IOReturn ZornGen7DirectVm26::attachSeeded(const ZornSmmuSparse4KIo *io,ZornSmmuSparse4KContextConfig *context,
    ZornGen7DirectVm26Routes *streams,const ZornGen7DirectVm26Region *lower,const ZornGen7DirectVm26Region *upper,
    size_t capacity,unsigned budget,const ZornSmmuSparse4KRange *lower_seeds,size_t lower_count,
    const ZornSmmuSparse4KRange *upper_seeds,size_t upper_count,bool per_page_tlb_invalidation,bool allocate_alias_workspace)
{
    if(attached_ || ranges_ || alias_scratch_ || poisoned_)return kIOReturnBusy;
    if(!io || !context || !streams || !streams->cookie || !streams->observe || !streams->fault ||
        !streams->haltForTableUpdate || !streams->releaseAfterTableUpdate || !streams->beginSubmission || !streams->endSubmission ||
        (!lower && !upper) || !capacity || capacity>262144 ||
        !budget || budget>1048576 || (lower && !validBinding(*lower,0)) || (upper && !validBinding(*upper,1)))
        return kIOReturnBadArgument;
    if(lower_count>capacity || upper_count>capacity-lower_count ||
        (lower_count && (!lower || !lower_seeds)) || (upper_count && (!upper || !upper_seeds)))return kIOReturnBadArgument;
    ZornSmmuSparse4KLiveResult seeded{};
    if((lower && ZornSmmuSparse4KLiveAudit(lower->arena,lower->state,lower_seeds,lower_count,&seeded)) ||
       (upper && ZornSmmuSparse4KLiveAudit(upper->arena,upper->state,upper_seeds,upper_count,&seeded)))return kIOReturnBadArgument;
    capacity_=capacity;
    ranges_=IONewData(ZornSmmuSparse4KRange,capacity);
    mappings_=IONewData(Mapping,ZornGen7DirectVm26MaxObjects);
    if(allocate_alias_workspace)alias_scratch_=IONewData(uint32_t,capacity);
    if (!ranges_ || !mappings_ || (allocate_alias_workspace && !alias_scratch_) || !handle_index_.allocate()) {
        freeMetadata();
        return kIOReturnNoMemory;
    }
    memset(mappings_,0,sizeof(Mapping)*ZornGen7DirectVm26MaxObjects);
    for(size_t i=0;i<lower_count;i++)ranges_[i]=lower_seeds[i];
    for(size_t i=0;i<upper_count;i++)ranges_[lower_count+i]=upper_seeds[i];
    lower_count_=lower_count;upper_count_=upper_count;
    // Both seed ledgers passed the live audit, including their attribute bounds.
    for (size_t i = 0; i < spanCount(); ++i) ++alias_class_spans_[aliasClass(ranges_[i])];
    capacity_=capacity;io_=*io;context_=context;streams_=streams;budget_=budget;
    per_page_tlb_invalidation_=per_page_tlb_invalidation;
    if(lower)regions_[0]=*lower;if(upper)regions_[1]=*upper;
    for(unsigned i=0;i<2;++i)if(regions_[i].arena) {
        if(bindVisibility(regions_[i].tables,&visibility_[i])!=kIOReturnSuccess) {
            freeMetadata();return kIOReturnBadArgument;
        }
    }
    attached_=true;
    ZornSmmuSparse4KStatus status=observe();if(status)return fail(status);
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::enableAliasWorkspace()
{
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    if(alias_scratch_)return kIOReturnSuccess;
    if(objects_)return kIOReturnBusy;
    ZornSmmuSparse4KStatus status=observe();if(status)return fail(status);
    uint32_t *scratch=IONewData(uint32_t,capacity_);
    if(!scratch)return kIOReturnNoMemory;
    alias_scratch_=scratch;
    status=observe();if(status)return fail(status);
    return kIOReturnSuccess;
}
void ZornGen7DirectVm26::freeMetadata()
{
    handle_index_.release();
    if(alias_scratch_)IODeleteData(alias_scratch_,uint32_t,capacity_);
    if(mappings_)IODeleteData(mappings_,Mapping,ZornGen7DirectVm26MaxObjects);
    if(ranges_)IODeleteData(ranges_,ZornSmmuSparse4KRange,capacity_);
    alias_scratch_=nullptr;mappings_=nullptr;ranges_=nullptr;
    regions_[0]={};regions_[1]={};
    visibility_[0]={};visibility_[1]={};context_=nullptr;streams_=nullptr;
    capacity_=lower_count_=upper_count_=objects_=0;
    memset(alias_class_spans_, 0, sizeof(alias_class_spans_));
    memset(writable_imports_, 0, sizeof(writable_imports_));
}
IOReturn ZornGen7DirectVm26::detach()
{
    if(poisoned_ || objects_ || spanCount() || submission_resources_)return kIOReturnBusy;
    if(!attached_)return kIOReturnNotReady;
    zorn26_vm_disjoint_clear_vm(this);
    freeMetadata();attached_=false;
    __atomic_fetch_add(&zorn_wc_reassert_gen,1ull,__ATOMIC_RELEASE);
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::findAddress(unsigned upper,size_t bytes,uint64_t alignment,uint64_t *out) const
{
    if(!out)return kIOReturnBadArgument;*out=0;
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    if(upper>1 || !regions_[upper].arena || !bytes || (bytes&4095) || alignment<4096 ||
        (alignment&(alignment-1)))return kIOReturnBadArgument;
    const ZornSmmuSparse4KLiveArena *a=regions_[upper].arena;
    uint64_t offset=0;
    for(size_t i=upper?lower_count_:0;;++i) {
        uint64_t rem=(a->iova+offset)&(alignment-1),padding=rem?alignment-rem:0;
        if(padding>a->bytes-offset)return kIOReturnNoResources;offset+=padding;
        if(bytes>a->bytes-offset)return kIOReturnNoResources;
        if(i==(upper?spanCount():lower_count_) ||
            (ranges_[i].iova-a->iova>=offset && bytes<=ranges_[i].iova-a->iova-offset))
            {*out=a->iova+offset;return kIOReturnSuccess;}
        uint64_t end=ranges_[i].iova-a->iova+ranges_[i].bytes;
        if(end>offset)offset=end;
    }
}
// Attach audits each region's disjoint, ascending ranges. Map inserts into
// that order and unmap removes a consecutive run. Never search across the split.
size_t ZornGen7DirectVm26::rangeLowerBound(unsigned upper, uint64_t iova) const
{
    size_t first = upper ? lower_count_ : 0;
    size_t end = upper ? spanCount() : lower_count_;
    while (first < end) {
        const size_t middle = first + (end - first) / 2;
        if (ranges_[middle].iova < iova) first = middle + 1;
        else end = middle;
    }
    return first;
}
bool ZornGen7DirectVm26::rangeOverlaps(unsigned upper, uint64_t iova, size_t bytes) const
{
    const size_t first = upper ? lower_count_ : 0;
    const size_t end = upper ? spanCount() : lower_count_;
    const size_t at = rangeLowerBound(upper, iova);
    // Compare distances to avoid wrapping at the end of the upper aperture.
    return (at > first && iova - ranges_[at - 1].iova < ranges_[at - 1].bytes) ||
           (at < end && ranges_[at].iova - iova < bytes);
}
IOReturn ZornGen7DirectVm26::preflight(const NativeAdrenoMemory *memory,unsigned upper,uint64_t iova,
    unsigned permissions,unsigned writeback,unsigned shareability) const
{
    if(!memory || upper>1 || !regions_[upper].arena || !memory->backed() || memory->quarantined() ||
        !memory->bytes() || !memory->spanCount() || !(permissions&ZornSmmuSparse4KRead) || (permissions&~15u) ||
        writeback>1 || (shareability!=2 && shareability!=3))return kIOReturnBadArgument;
    const ZornSmmuSparse4KLiveArena *a=regions_[upper].arena;
    if((iova&4095) || iova<a->iova || iova-a->iova>=a->bytes || memory->bytes()>a->bytes-(iova-a->iova))
        return kIOReturnBadArgument;
    if(objects_>=ZornGen7DirectVm26MaxObjects || memory->spanCount()>capacity_-spanCount()){
        // The exact existing preflight refusal,not a larger resource allowance.
        // CPU scalar sizes only:no IOVA/PA/task pointers or hardware access.
        const bool objectLimit262=objects_>=ZornGen7DirectVm26MaxObjects;
        const size_t first262=objectLimit262?objects_:capacity_-spanCount();
        const size_t second262=objectLimit262?ZornGen7DirectVm26MaxObjects:memory->spanCount();
        zorn_failure_note261(ZornFailureMapPreflight262,uint32_t(kIOReturnNoResources),ZornFailureBackend261,
            objectLimit262?ZornFailureObjectCapacity262:ZornFailureSpanCapacity262,
            first262>UINT32_MAX?UINT32_MAX:uint32_t(first262),second262>UINT32_MAX?UINT32_MAX:uint32_t(second262));
        return kIOReturnNoResources;
    }
    if (rangeOverlaps(upper, iova, memory->bytes())) return kIOReturnBusy;
    if(a->config.output_bits<32 || a->config.output_bits>48)return kIOReturnBadArgument;
    uint64_t offset=0,limit=UINT64_C(1)<<a->config.output_bits;
    for(size_t j=0;j<memory->spanCount();++j) {
        const auto &span=memory->spans()[j];
        if(span.offset!=offset || !span.physical || !span.bytes || ((span.physical|span.bytes)&4095) ||
            span.bytes>memory->bytes()-offset || span.physical>=limit || span.bytes>limit-span.physical)
            return kIOReturnBadArgument;
        for(const auto &r:regions_)if(r.arena && r.tables->overlaps(span.physical,span.bytes))return kIOReturnBadArgument;
        offset+=span.bytes;
    }
    if(offset!=memory->bytes())return kIOReturnBadArgument;
    /* Only another cache/shareability/privilege class can conflict. Reuse the
     * arena's caller-owned temporary alias scratch before the table transaction
     * uses it. Index the smaller side and query the other in O(log n); neither
     * the resource spans nor the actual page tables are modified here. */
    const unsigned mine=aliasClass(permissions,writeback,shareability);
    const size_t same = alias_class_spans_[mine];
    if (same > spanCount()) return kIOReturnIOError;
    const size_t other = spanCount() - same;
    if(!other)return kIOReturnSuccess;
    const bool indexNew=memory->spanCount()<=other;
    const size_t smaller=indexNew?memory->spanCount():other;
    uint32_t *order=alias_scratch_?alias_scratch_:a->alias_scratch;
    const size_t scratch_entries=alias_scratch_?capacity_:a->alias_scratch_entries;
    if(order && smaller<=scratch_entries) {
        __atomic_fetch_add(&zorn_direct_vm_alias_paths[0],1ull,__ATOMIC_RELAXED);
        if(indexNew) {
            for(size_t i=0;i<smaller;++i)order[i]=(uint32_t)i;
            NativeAdrenoPhysicalIndex index(memory->spans(),order,smaller);
            for(size_t i=0;i<spanCount();++i) {
                const auto &r=ranges_[i];
                if(aliasClass(r)!=mine && index.overlaps(r.physical,r.bytes))return kIOReturnBadArgument;
            }
        } else {
            size_t n=0;
            for(size_t i=0;i<spanCount();++i)
                if(aliasClass(ranges_[i])!=mine)order[n++]=(uint32_t)i;
            NativeAdrenoPhysicalIndex index(ranges_,order,n);
            for(size_t j=0;j<memory->spanCount();++j)
                if(index.overlaps(memory->spans()[j].physical,memory->spans()[j].bytes))return kIOReturnBadArgument;
        }
        return kIOReturnSuccess;
    }
    /* Small/unconfigured callers retain the conservative allocation-free path. */
    __atomic_fetch_add(&zorn_direct_vm_alias_paths[1],1ull,__ATOMIC_RELAXED);
    for(size_t i=0;i<spanCount();++i) {
        const ZornSmmuSparse4KRange &r=ranges_[i];
        if(aliasClass(r)==mine)continue;
        for(size_t j=0;j<memory->spanCount();++j)
            if(overlap(memory->spans()[j].physical,memory->spans()[j].bytes,r.physical,r.bytes))return kIOReturnBadArgument;
    }
    return kIOReturnSuccess;
}
ZornGen7DirectVm26::Mapping *ZornGen7DirectVm26::find(uint64_t handle) const
{
    const uint32_t slot = handle_index_.find(handle);
    if (!mappings_ || slot >= objects_) return nullptr;
    Mapping &mapping = mappings_[slot];
    return mapping.handle == handle && mapping.memory ? &mapping : nullptr;
}
// A diagnostic must remain inside the same mapping as the validated IB.
const ZornGen7DirectVm26::Mapping *ZornGen7DirectVm26::findAt(uint64_t handle, uint64_t iova) const
{
    const Mapping *mapping = find(handle);
    if (!mapping || iova < mapping->iova || iova - mapping->iova >= mapping->memory->bytes())
        return nullptr;
    return mapping;
}
/* The n ranges just past the table's end (one mapping's spans, consecutive in IOVA and all in one gap) take their sorted place. */
void ZornGen7DirectVm26::insert(size_t n,unsigned upper)
{
    const size_t count=spanCount();
    const size_t at = rangeLowerBound(upper, ranges_[count].iova);
    if (at < count) {
        if (n == 1) {
            const auto added = ranges_[count];
            memmove(ranges_ + at + 1, ranges_ + at, (count - at) * sizeof(*ranges_));
            ranges_[at] = added;
        } else {
            reverse(ranges_ + at, ranges_ + count);
            reverse(ranges_ + count, ranges_ + count + n);
            reverse(ranges_ + at, ranges_ + count + n);
        }
    }
    if(upper)upper_count_+=n;else lower_count_+=n;
}
void ZornGen7DirectVm26::erase(size_t at,size_t n,unsigned upper)
{
    const size_t count=spanCount();
    memmove(ranges_+at,ranges_+at+n,(count-at-n)*sizeof(*ranges_));
    if(upper)upper_count_-=n;else lower_count_-=n;
}
IOReturn ZornGen7DirectVm26::map(NativeAdrenoMemory *memory,unsigned upper,uint64_t iova,
    unsigned permissions,unsigned writeback,unsigned shareability,uint64_t *handle)
{
    if(!handle)return kIOReturnBadArgument;*handle=0;result_={};
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    if(!coherentMapping(writeback,shareability)){
        __atomic_store_n(&zorn_vm_any_noncoherent,1u,__ATOMIC_RELEASE);
        __atomic_fetch_add(&zorn_wc_reassert_gen,1ull,__ATOMIC_RELEASE);
    }
    // A new mapping also changes live page tables. Refuse while any submitted
    // job still owns the VM namespace; the host owner drains and retries.
    if(submission_resources_)return kIOReturnBusy;
    PhaseClock clock;
    IOReturn checked=preflight(memory,upper,iova,permissions,writeback,shareability);if(checked)return checked;
    if(next_handle_==UINT64_MAX)return zorn_failure_return261(ZornFailureMapHandle262,kIOReturnNoResources,ZornFailureBackend261,ZornFailureHandleCapacity262);
    clock.lap(0,5); /* Previously omitted preflight; map slot 5 was unused. */
    ZornSmmuSparse4KStatus status=observeCheap();if(status)return fail(status);
    clock.lap(0,1);
    checked=memory->holdForDevice();if(checked)return zorn_failure_return261(ZornFailureMapHold262,checked,ZornFailureBackend261,ZornFailureReference261);
    // The serialized VM owner keeps the live records packed. Publish the
    // held record before later fallible steps so fail() can quarantine it.
    if (objects_ >= ZornGen7DirectVm26MaxObjects || mappings_[objects_].memory) {
        memory->quarantine();
        return fail(ZornSmmuSparse4KStateMismatch);
    }
    Mapping *record = &mappings_[objects_++];
    *record={memory,0,iova,memory->spanCount(),0,permissions,writeback,shareability,0};
    if(coherentMapping(writeback,shareability))zorn_direct_coherent_skips[0]=zorn_direct_coherent_skips[0]+1;
    else {
        checked=memory->publishForDevice(0,memory->bytes(),permissions&ZornSmmuSparse4KWrite,distrust_write_combined_);
        if(checked)return fail(ZornSmmuSparse4KIoError);
    }
    clock.lap(0,2);
    /* Every span in one table transaction, staged in the table's free tail (preflight checked the room). */
    const size_t spans=record->spans;
    ZornSmmuSparse4KRange *changes=ranges_+spanCount();
    for(size_t i=0;i<spans;++i) {
        const auto &span=memory->spans()[i];
        changes[i]={iova+span.offset,span.physical,span.bytes,permissions,writeback,shareability};
    }
    ZornSmmuSparse4KLiveArena views[2]{};
    ZornSmmuSparse4KLiveRegion lower=region(0,views[0]),high=region(1,views[1]);ZornSmmuSparse4KLiveResult update;
    status=streams_->haltForTableUpdate(streams_->cookie);
    if(status)return fail(status);
    status=ZornSmmuSparse4KLiveUpdateContextBatch(&io_,streams_->bank,context_,lower.arena?&lower:nullptr,
        high.arena?&high:nullptr,upper,&visibility_[upper],changes,spans,1,budget_,&update);
    if(status)return fail(status);
    status=streams_->releaseAfterTableUpdate(streams_->cookie);
    if(status)return fail(status);
    clock.lap(0,3);
    insert(spans,upper);record->mapped_spans=spans;result_.completed_spans=spans;
    alias_class_spans_[aliasClass(permissions, writeback, shareability)] += spans;
    clock.lap(0,4);clock.done(0,memory->bytes());
    if(memory->imported()) {
        // The matcher walks offsets in order and starts at zero for each candidate.
        struct SpanCursor { NativeAdrenoMemory *memory; size_t index; } cursor{memory, 0};
        ZornSurfaceBacking246 backing{&cursor, memory->bytes(), [](void *cookie, uint64_t at,
                uint64_t *physical, uint64_t *remaining) -> bool {
            auto &cursor = *static_cast<SpanCursor *>(cookie);
            const auto *spans = cursor.memory->spans();
            const size_t count = cursor.memory->spanCount();
            if (cursor.index >= count || at < spans[cursor.index].offset)
                cursor.index = 0;
            for (; cursor.index < count; ++cursor.index) {
                const auto &span = spans[cursor.index];
                if (at < span.offset) return false;
                const uint64_t delta = at - span.offset;
                if (delta < span.bytes) {
                    *physical = span.physical + delta;
                    *remaining = span.bytes - delta;
                    return true;
                }
            }
            return false;
        }};
        unsigned match=ZornSurfaceInvalid246;
        record->surface246=zorn_surface_copy_backing246(backing,&match);
        const bool isDisj = ((permissions & ZornSmmuSparse4KWrite) && !record->surface246 &&
                             match == ZornSurfaceNone246 &&
                             zorn_surface_backing_disjoint_scanout246(backing));
        record->handle = next_handle_++;
        if (isDisj) {
            zorn26_vm_disjoint_add(this, record->handle);
            const uint32_t dn = __atomic_fetch_add(&zorn_vmdisj_logs, 1u, __ATOMIC_RELAXED);
            if (dn < 8u) {
                char pn[32] = "?";
                proc_selfname(pn, sizeof(pn));
                char line[192];
                snprintf(line, sizeof(line), "K80 VMDISJ #%u proc=%s bytes=%llu spans=%zu",
                         dn + 1u, pn, (unsigned long long)memory->bytes(), memory->spanCount());
                zorn_mpss_log_line(line);
            }
        } else if ((permissions & ZornSmmuSparse4KWrite) && !record->surface246) {
            const uint32_t n = __atomic_fetch_add(&zorn_vmmiss_logs, 1u, __ATOMIC_RELAXED);
            if (n < 16u) {
                char pn[32] = "?";
                proc_selfname(pn, sizeof(pn));
                char line[192];
                snprintf(line, sizeof(line), "K80 VMMISS #%u proc=%s match=%u bytes=%llu spans=%zu",
                         n + 1u, pn, match, (unsigned long long)memory->bytes(), memory->spanCount());
                zorn_mpss_log_line(line);
            }
        }
    } else {
        record->handle = next_handle_++;
    }
    const size_t slot = record - mappings_;
    setWritableImport(slot, *record);
    handle_index_.insert(record->handle, static_cast<uint32_t>(slot));
    *handle = record->handle;
    result_.complete = true;
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::unmap(uint64_t handle)
{
    native_adreno_trace_stage=10;
    result_={};if(!attached_ || poisoned_)return kIOReturnNotReady;
    Mapping *record=find(handle);if(!record)return kIOReturnBadArgument;
    if(record->jobs || submission_resources_)return kIOReturnBusy;
    PhaseClock clock;
    ZornSmmuSparse4KStatus status=observeCheap();
    native_adreno_trace_stage=11;
    if(status)return fail(status);
    clock.lap(1,1);
    unsigned upper=regions_[1].arena && record->iova>=regions_[1].arena->iova;
    if(coherentMapping(record->writeback,record->shareability))zorn_direct_coherent_skips[1]=zorn_direct_coherent_skips[1]+1;
    else if(record->permissions&ZornSmmuSparse4KWrite) {
        if(record->memory->acquireDeviceWrites(0,record->memory->bytes())!=kIOReturnSuccess)
            return fail(ZornSmmuSparse4KIoError);
    }
    clock.lap(1,2);
    /* The mapping's spans are consecutive in the table; unmap them in one transaction. */
    const size_t spans=record->spans;
    auto &class_spans = alias_class_spans_[aliasClass(record->permissions, record->writeback, record->shareability)];
    if (class_spans < spans) return fail(ZornSmmuSparse4KStateMismatch);
    const size_t end = upper ? spanCount() : lower_count_;
    const size_t at = rangeLowerBound(upper, record->iova);
    if (at == end || ranges_[at].iova != record->iova || spans > end - at)
        return fail(ZornSmmuSparse4KStateMismatch);
    for(size_t i=0;i<spans;++i) {
        const auto &span=record->memory->spans()[i];
        const ZornSmmuSparse4KRange &r=ranges_[at+i];
        if(r.iova!=record->iova+span.offset || r.physical!=span.physical || r.bytes!=span.bytes ||
            r.permissions!=record->permissions || r.writeback!=record->writeback || r.shareability!=record->shareability)
            return fail(ZornSmmuSparse4KStateMismatch);
    }
    ZornSmmuSparse4KLiveArena views[2]{};
    ZornSmmuSparse4KLiveRegion lower=region(0,views[0]),high=region(1,views[1]);ZornSmmuSparse4KLiveResult update;
    native_adreno_trace_stage=12;
    status=streams_->haltForTableUpdate(streams_->cookie);
    if(status)return fail(status);
    if(per_page_tlb_invalidation_)
        status=ZornSmmuSparse4KLiveUpdateContextBatch(&io_,streams_->bank,context_,lower.arena?&lower:nullptr,
            high.arena?&high:nullptr,upper,&visibility_[upper],ranges_+at,spans,0,budget_,&update);
    else
        status=ZornSmmuSparse4KLiveUnmapContextBatchAsid(&io_,streams_->bank,context_,lower.arena?&lower:nullptr,
            high.arena?&high:nullptr,upper,&visibility_[upper],ranges_+at,spans,budget_,&update);
    native_adreno_trace_stage=13;
    if(status)return fail(status);
    status=streams_->releaseAfterTableUpdate(streams_->cookie);
    if(status)return fail(status);
    clock.lap(1,3);
    erase(at,spans,upper);record->mapped_spans=0;result_.completed_spans=spans;
    class_spans -= spans;
    native_adreno_trace_stage=14;
    clock.lap(1,4);
    if(record->memory->retireAfterQuiescence()!=kIOReturnSuccess)return fail(ZornSmmuSparse4KStateMismatch);
    clock.lap(1,5);clock.done(1,record->memory->bytes());
    zorn26_vm_disjoint_remove(this, handle);
    if(record->surface246)zorn_surface_drop246(record->surface246);
    // Handles identify records, and all Mapping pointers are call-local.
    // Move the last record only after unmap, TLBSYNC and reference return.
    handle_index_.erase(handle);
    Mapping &last = mappings_[--objects_];
    if (record != &last) {
        *record = last;
        const size_t slot = record - mappings_;
        setWritableImport(slot, *record);
        handle_index_.insert(record->handle, static_cast<uint32_t>(slot));
    }
    last = {};
    setWritableImport(objects_, last);
    result_.complete=true;return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::describe(uint64_t handle,uint64_t *iova,size_t *bytes,
    unsigned *permissions) const
{
    if(!iova || !bytes || !permissions)return kIOReturnBadArgument;
    *iova=0;*bytes=0;*permissions=0;
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    const Mapping *mapping = find(handle);
    if (!mapping) return kIOReturnBadArgument;
    *iova = mapping->iova;
    *bytes = mapping->memory->bytes();
    *permissions = mapping->permissions;
    return mapping->mapped_spans == mapping->spans ? kIOReturnSuccess : kIOReturnNotReady;
}
/* Explicit TLBIALL of the bank. Where a table update has observed the bank's image (each region's whole-verification
 * update remembers its register offset), the invalidation alone: the image and faults were observed there and every 64th table
 * operation since (int-159: a submission spent 1.3 ms in the kernel, most of it reading SMMU registers). */
IOReturn ZornGen7DirectVm26::invalidateTlb()
{
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    ZornSmmuSparse4KProgramResult r;
    uint64_t offset=0;
    for(const auto &region:regions_)if(region.state && region.state->context_offset)offset=region.state->context_offset;
    const ZornSmmuSparse4KStatus status=offset?ZornSmmuSparse4KSyncContextTlb(&io_,offset,context_->asid,1,budget_,&r):
        ZornSmmuSparse4KInvalidateAllOwnedContext(&io_,streams_->bank,context_,budget_,&r);
    return status?fail(status):kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::publishMapped()
{
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    struct _ZornPubSlot { const ZornGen7DirectVm26 *vm; uint64_t gen; };
    static _ZornPubSlot _zornPubCache[8]{};
    static uint32_t _zornPubNext = 0;
    const uint64_t _curPubGen = __atomic_load_n(&zorn_wc_reassert_gen, __ATOMIC_ACQUIRE);
    if(!distrust_write_combined_){
        for(unsigned _pi=0;_pi<8u;++_pi){
            if(_zornPubCache[_pi].vm==this && _zornPubCache[_pi].gen==_curPubGen){
                zorn_direct_coherent_skips[2]=zorn_direct_coherent_skips[2]+1;
                return kIOReturnSuccess;
            }
        }
    }
    bool _didPublish = false;
    for(size_t i=0;i<objects_;++i) {
        const Mapping &m=mappings_[i];
        if(!m.memory)continue;
        if(coherentMapping(m.writeback,m.shareability)) {zorn_direct_coherent_skips[2]=zorn_direct_coherent_skips[2]+1;continue;}
        if(!m.memory->imported() && m.memory->writeCombined() && !distrust_write_combined_)continue;
        _didPublish = true;
        if(m.memory->publishForDevice(0,m.memory->bytes(),true,distrust_write_combined_))return fail(ZornSmmuSparse4KIoError);
    }
    if(!distrust_write_combined_ && !_didPublish){
        _ZornPubSlot *_ps = nullptr;
        for(unsigned _pi=0;_pi<8u;++_pi){ if(_zornPubCache[_pi].vm==this){ _ps=&_zornPubCache[_pi]; break; } }
        if(!_ps) _ps = &_zornPubCache[_zornPubNext++ & 7u];
        _ps->vm = this; _ps->gen = _curPubGen;
    }
    return kIOReturnSuccess;
}
void ZornGen7DirectVm26::setWritableImport(size_t slot, const Mapping &mapping)
{
    const uint64_t bit = UINT64_C(1) << (slot % 64);
    auto &word = writable_imports_[slot / 64];
    const bool writable = mapping.memory && mapping.memory->imported() &&
                          (mapping.permissions & ZornSmmuSparse4KWrite);
    word = writable ? word | bit : word & ~bit;
}

size_t ZornGen7DirectVm26::nextWritableImport(size_t first) const
{
    while (first < objects_) {
        const size_t word = first / 64;
        const uint64_t bits = writable_imports_[word] & (~UINT64_C(0) << (first % 64));
        if (bits) return word * 64 + __builtin_ctzll(bits);
        first = (word + 1) * 64;
    }
    return objects_;
}

IOReturn ZornGen7DirectVm26::acquireImported()
{
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    for (size_t i = nextWritableImport(0); i < objects_; i = nextWritableImport(i + 1)) {
        const Mapping &m=mappings_[i];
        if(!m.memory || !m.memory->imported() || !(m.permissions&ZornSmmuSparse4KWrite))continue;
        if(coherentMapping(m.writeback,m.shareability)) {zorn_direct_coherent_skips[3]=zorn_direct_coherent_skips[3]+1;continue;}
        const auto cacheRaw=m.memory->acquireDeviceWrites(0,m.memory->bytes());
        if(cacheRaw){zorn_failure_note261(ZornFailureVmCache261,uint32_t(cacheRaw),ZornFailureBackend261,ZornFailureCache261,uint32_t(i),0);return fail(ZornSmmuSparse4KIoError);}
    }
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::sampleWord(uint64_t handle, uint64_t iova,uint32_t *cached,uint32_t *dram) const
{
    if(!cached || !dram)return kIOReturnBadArgument;
    *cached=*dram=~0u;
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    if(iova&3)return kIOReturnBadArgument;
    const Mapping *mapping = findAt(handle, iova);
    if (!mapping) return kIOReturnBadArgument;
    const size_t offset=(size_t)(iova-mapping->iova);
    if(mapping->memory->mapping())*cached=static_cast<const volatile uint32_t *>(mapping->memory->mapping())[offset/4];
    for(size_t j=0;j<mapping->memory->spanCount();++j) {
        const auto &span=mapping->memory->spans()[j];
        if(offset<span.offset || offset-span.offset>=span.bytes)continue;
        uint32_t value=0;
        /* DRAM first: the cached reader writes its line back, so read after it DRAM would always agree (int-099). */
        if(zorn_direct_dram_read32 && !zorn_direct_dram_read32(span.physical+(offset-span.offset),&value))*dram=value;
        /* A write-combined BO's own mapping is non-cacheable: read the cacheable alias instead, so a dirty line is still seen. */
        if(zorn_direct_cached_read32 && !zorn_direct_cached_read32(span.physical+(offset-span.offset),&value))*cached=value;
        break;
    }
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::reassertWriteCombined(uint32_t *reset) const
{
    if(!reset)return kIOReturnBadArgument;
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    struct _ZornReSlot { const ZornGen7DirectVm26 *vm; uint64_t gen; uint32_t tick; };
    static _ZornReSlot _zornReCache[8]{};
    static uint32_t _zornReNext = 0;
    static uint32_t _zornReSawReset = 0;
    const uint64_t _curReGen = __atomic_load_n(&zorn_wc_reassert_gen, __ATOMIC_ACQUIRE);
    _ZornReSlot *_reSlot = nullptr;
    for(unsigned _ri=0;_ri<8u;++_ri){ if(_zornReCache[_ri].vm==this){ _reSlot=&_zornReCache[_ri]; break; } }
    if(!_zornReSawReset && _reSlot && _reSlot->gen==_curReGen && ((_reSlot->tick++ & 63u) != 0u)){
        return kIOReturnSuccess;
    }
    uint32_t _localReset = 0;
    for(size_t i=0;i<objects_;++i) {
        const Mapping &m=mappings_[i];
        if(!m.memory || !m.memory->writeCombined() || coherentMapping(m.writeback,m.shareability))continue;
        const IOReturn status=m.memory->reassertWriteCombined(&_localReset);
        if(status) {m.memory->quarantine();return status;}
    }
    *reset += _localReset;
    if(!_reSlot) _reSlot = &_zornReCache[_zornReNext++ & 7u];
    _reSlot->vm = this; _reSlot->gen = _localReset ? 0ull : _curReGen; _reSlot->tick = 1u;
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::auditRange(uint64_t handle, uint64_t iova,size_t bytes,uint32_t *lines,uint32_t *dirty,uint32_t *stale) const
{
    if(!lines || !dirty || !stale)return kIOReturnBadArgument;
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    if(!zorn_direct_line_audit)return kIOReturnUnsupported;
    if(!bytes || iova>UINT64_MAX-bytes)return kIOReturnBadArgument;
    const Mapping *mapping = findAt(handle, iova);
    if (!mapping) return kIOReturnBadArgument;
    if(!mapping->memory->writeCombined() || coherentMapping(mapping->writeback,mapping->shareability))return kIOReturnSuccess;   /* maintained before every submission anyway */
    /* Whole lines; the range is clipped to its BO. */
    const size_t offset = size_t(iova - mapping->iova);
    const size_t available = mapping->memory->bytes() - offset;
    const size_t end = offset + (bytes < available ? bytes : available);
    size_t at = offset & ~size_t(63);
    const auto *spans = mapping->memory->spans();
    const size_t count = mapping->memory->spanCount();
    // The map preflight verified ordered, gap-free spans. Start with the
    // last span beginning at or before the first cache line of this IB.
    size_t index = 0, high = count;
    while (index < high) {
        const size_t mid = index + (high - index) / 2;
        if (spans[mid].offset <= at) index = mid + 1;
        else high = mid;
    }
    if (!index) return kIOReturnBadArgument;
    --index;
    while(at<end) {
        while (index < count && at >= spans[index].offset &&
               at - spans[index].offset >= spans[index].bytes) ++index;
        if (index == count || at < spans[index].offset) return kIOReturnBadArgument;
        const auto *span = &spans[index];
        const uint64_t physical=span->physical+(at-span->offset);
        size_t chunk=4096-(size_t)(physical&4095);
        if(chunk>span->offset+span->bytes-at)chunk=span->offset+span->bytes-at;
        if(chunk>end-at)chunk=(end-at+63)&~(size_t)63;
        if(zorn_direct_line_audit(physical,chunk,dirty,stale))return kIOReturnIOError;
        *lines+=(uint32_t)(chunk/64);at+=chunk;
    }
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::peekWords(uint64_t handle, uint64_t iova,uint32_t *out,size_t count) const
{
    if(!out || !attached_ || poisoned_)return kIOReturnBadArgument;
    for(size_t k=0;k<count;++k)out[k]=0;
    const Mapping *mapping = findAt(handle, iova);
    if (!mapping || !mapping->memory->mapping()) return kIOReturnBadArgument;
    const size_t offset=(size_t)(iova-mapping->iova);
    const size_t available = (mapping->memory->bytes() - offset) / sizeof(uint32_t);
    const auto *words = static_cast<const volatile uint32_t *>(mapping->memory->mapping());
    for (size_t k = 0; k < count && k < available; ++k) out[k] = words[offset / sizeof(uint32_t) + k];
    return kIOReturnSuccess;
}
// Called only by the serialized submit owner. These count owned submission
// references; no count is a fence, quiescence or a hardware permission.
IOReturn ZornGen7DirectVm26::holdSubmissionResources()
{
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    if(submission_resources_==UINT32_MAX)return kIOReturnNoResources;
    ++submission_resources_;return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::cancelUnpublishedSubmissionResources()
{
    // Only the new reference of a job known not to have reached the ring is
    // cancelled. Older jobs keep their own namespace references unchanged.
    if(!attached_ || poisoned_ || !submission_resources_)return kIOReturnNotReady;
    --submission_resources_;return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::retireSubmissionResourcesAfterCompletion()
{
    // The submit owner first observes this job's real fence, retires its IB
    // references and acquires GPU-written imports. Any failure retains this.
    if(!attached_ || poisoned_ || !submission_resources_)return zorn_failure_return261(ZornFailureVmResources261,kIOReturnNotReady,ZornFailureBackend261,ZornFailureResources261,submission_resources_,(attached_?1u:0u)|(poisoned_?2u:0u));
    --submission_resources_;return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::holdJob(uint64_t handle)
{
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    Mapping *record=find(handle);if(!record)return kIOReturnBadArgument;
    if(record->jobs==UINT32_MAX)return kIOReturnNoResources;
    IOReturn status=record->memory->holdForDevice();if(status)return status;
    ++record->jobs;return kIOReturnSuccess;
}
IOReturn ZornGen7DirectVm26::retireJobAfterCompletion(uint64_t handle)
{
    if(!attached_ || poisoned_)return zorn_failure_return261(ZornFailureVmJob261,kIOReturnNotReady,ZornFailureBackend261,ZornFailureState261,attached_,poisoned_);
    Mapping *record=find(handle);if(!record || !record->jobs)return zorn_failure_return261(ZornFailureVmJob261,kIOReturnBadArgument,ZornFailureBackend261,ZornFailureHandle261,record?record->jobs:0,record?1:0);
    IOReturn status=record->memory->retireAfterQuiescence();if(status)return zorn_failure_return261(ZornFailureVmJob261,status,ZornFailureBackend261,ZornFailureReference261,record->jobs,record->memory->deviceReferences());
    --record->jobs;return kIOReturnSuccess;
}

IOReturn ZornGen7DirectVm26::detachSeeded(const ZornSmmuSparse4KRange *lower,size_t lower_count,
    const ZornSmmuSparse4KRange *upper,size_t upper_count)
{
    if(!attached_ || poisoned_ || objects_ || submission_resources_)return kIOReturnBusy;
    if(lower_count!=lower_count_ || upper_count!=upper_count_ ||
       (lower_count && !lower) || (upper_count && !upper))return kIOReturnBadArgument;
    auto same=[](const ZornSmmuSparse4KRange &a,const ZornSmmuSparse4KRange &b){
        return a.iova==b.iova && a.physical==b.physical && a.bytes==b.bytes &&
            a.permissions==b.permissions && a.writeback==b.writeback && a.shareability==b.shareability;};
    for(size_t i=0;i<lower_count;++i)if(!same(ranges_[i],lower[i]))return kIOReturnNotReady;
    for(size_t i=0;i<upper_count;++i)if(!same(ranges_[lower_count+i],upper[i]))return kIOReturnNotReady;
    const auto status=observe();if(status)return fail(status);
    // No live Mapping owns a BO reference. Free only CPU mapper metadata;
    // seed backing/table lifetime belongs to the parent and actual creator.
    freeMetadata();attached_=false;return kIOReturnSuccess;
}

// Only DirectSubmit calls after a real job completion,all import cache acquires
// and successful namespace retirement. Writable mapping means accessible,not
// proof the GPU wrote these pixels. Zero fence never creates an observation.
void ZornGen7DirectVm26::noteSurfaceCompletion246(uint32_t fence)
{
    if(!fence || !attached_ || poisoned_ || !mappings_)return;
    for (size_t i = nextWritableImport(0); i < objects_; i = nextWritableImport(i + 1)) {
        const auto &m=mappings_[i];
        if(m.surface246 && m.memory && (m.permissions&ZornSmmuSparse4KWrite))zorn_surface_completed246(m.surface246,fence);
    }
}
