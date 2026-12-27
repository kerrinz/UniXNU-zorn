/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeClockRegistry.h"
#include "ZornGen7NativeClockRoot.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
bool NativeClockRegistry::syncSubtree(NativeClockRateNode *node,const NativeClockFirmwareNode &provider,
    ClockSyncStateResult &out)
{
    if(!node || out.nodes_visited>=linked_ || !view_.view(node) || !cell(node->fields_.children,8))return false;
    ++out.nodes_visited;
    // Exact source order: children before the matching provider's boot hold.
    // The count bound is this genuine registry's linked records, not geometry.
    for(auto *child=*node->fields_.children;child;) {
        if(!syncSubtree(child,provider,out) || !cell(child->fields_.next_sibling,8))return false;
        child=*child->fields_.next_sibling;
    }
    const auto *r=node->registration_;
    if(!r || !r->init_state || !cell(r->init_state->need_sync,1))return false;
    const auto *consumer=r->firmware_consumer;
    if(!consumer || consumer->node!=&provider || !__atomic_load_n(r->init_state->need_sync,__ATOMIC_RELAXED))return true;
    NativeCcfParentMigration operation(framework_);
    const bool complete=operation.disableUnprepare(node);out.last=operation.result_;
    if(!complete)return false;
    ++out.balanced_calls_returned;
    // Pinned clk_sync_state does not clear need_sync. Do not invent that write,
    // stop/off evidence, or retry a partially completed normal release.
    return true;
}
ClockSyncStateResult NativeClockRegistry::syncProviderWithActualHeldGate(const NativeClockFirmwareNode &provider)
{
    ClockSyncStateResult out{};
    if(!framework_.prepare_gate || !IORecursiveLockHaveLock(framework_.prepare_gate) ||
       stopped_ || pending_ || !provider.lifetime)return out;
    auto tree=[&](NativeClockRateNode *head) {
        for(auto *node=head;node;) {
            if(!syncSubtree(node,provider,out) || !cell(node->fields_.next_sibling,8))return false;
            node=*node->fields_.next_sibling;
        }
        return true;
    };
    if(!tree(roots_) || !tree(orphans_)){stopped_=true;return out;}
    out.source_void_returned=true;return out;
}
NativeClockRegistry::NativeClockRegistry(IORecursiveLock *prepare,IOSimpleLock *enable):framework_{prepare,enable,&orphans_},view_(framework_){}
NativeClockRegistrationPrefix::NativeClockRegistrationPrefix(NativeClockRegistry &registry,NativeClockRateNode &core,NativeClockCoreStateInit &tail):registry_(registry),core_(core),tail_(tail){}
bool NativeClockRegistry::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeClockRegistry::span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
bool NativeClockRegistry::validName(const NativeClockRegistrationName &n)
{
    if (!span(n.bytes,n.extent,1,1)) return false;
    for (size_t i=0;i<n.extent;++i) if (!n.bytes[i]) return true;return false;
}
bool NativeClockRegistry::sameName(const NativeClockRegistrationName &a,const NativeClockRegistrationName &b,bool &equal)
{
    equal=false;if (!span(a.bytes,a.extent,1,1) || !span(b.bytes,b.extent,1,1)) return false;
    for (size_t i=0;i<a.extent && i<b.extent;++i) {
        if (a.bytes[i]!=b.bytes[i]) return true;if (!a.bytes[i]) {equal=true;return true;}
    }
    return false;
}
bool NativeClockRegistry::findTree(NativeClockRateNode *node,const NativeClockRegistrationName &name,size_t &left,NativeClockRateNode *&found)
{
    if (!node) return true;if (!left) return false;--left;
    const auto *r=node->registration_;if (!r) return false;bool equal;
    if (!sameName(name,r->name,equal)) return false;if (equal) {found=node;return true;}
    if (!cell(node->fields_.children,8)) return false;
    for (auto *child=*node->fields_.children;child;) {
        if (!findTree(child,name,left,found)) return false;if (found) return true;
        if (!cell(child->fields_.next_sibling,8)) return false;child=*child->fields_.next_sibling;
    }
    return true;
}
bool NativeClockRegistry::lookup(const NativeClockRegistrationName &name,NativeClockRateNode *&found)
{
    found=nullptr;if (!validName(name)) return false;size_t left=linked_;
    for (auto *node=roots_;node;) {
        if (!findTree(node,name,left,found)) return false;if (found) return true;
        if (!cell(node->fields_.next_sibling,8)) return false;node=*node->fields_.next_sibling;
    }
    for (auto *node=orphans_;node;) {
        if (!findTree(node,name,left,found)) return false;if (found) return true;
        if (!cell(node->fields_.next_sibling,8)) return false;node=*node->fields_.next_sibling;
    }
    return true; // Genuine complete native membership search,no invented lower lookup status.
}
bool NativeClockRegistry::read(const ZornGen7RegisterConfig::Region &r,uint32_t byte,uint32_t &out) const
{
    if (byte&3u) return false;const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if (!base || (base&3u) || word<r.source_word_origin) return false;const size_t at=size_t(word-r.source_word_origin)*4u;
    if (at>r.bytes || 4u>r.bytes-at || base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-3u) return false;
    out=OSReadLittleInt32(r.mapped,at);OSSynchronizeIO();return true;
}
bool NativeClockRegistry::parent(NativeClockRateNode &node,NativeClockRateNode *&out,ClockRegistrationPrefixResult &result)
{
    out=nullptr;const auto &f=node.fields_;
    if (!node.registration_ || !cell(f.num_parents,1)) return false;const uint8_t n=__atomic_load_n(f.num_parents,__ATOMIC_RELAXED);uint8_t index=0;
    const auto ops=node.recalc_.ops_;const bool rcg=nativeRcg(ops);
    if (rcg) {
        const auto *s=rcgSourceData(nativeRcgSource(ops));
        if (!s || n!=s->parent_count) return false;
        if (n>1) {
            uint32_t cfg;if (!read(node.recalc_.fields_.gpucc,s->cmd+4u,cfg)) return false;const uint32_t source=(cfg>>8u)&7u;
            for (uint32_t i=0;i<n;++i) if (source==s->parents[i].config) {index=uint8_t(i);break;}
            // Exact source unknown CFG map returns0 after diagnostic WARN;not a guessed K80 parent or fake MMIO failure.
        }
    } else if (n>1) {result.assessment=ClockRegistrationAssessment::SourceErrorRetained;result.source_error_available=true;result.source_error=-22;return false;}
    return parentAtIndex(node,index,out,result.assessment);
}
bool NativeClockRegistry::parentMap(NativeClockRateNode &node,const ActualClockRegistrationFields *&r,uint8_t &n) const
{
    r=node.registration_;n=0;
    if (stopped_ || !framework_.prepare_gate || !IORecursiveLockHaveLock(framework_.prepare_gate) ||
        node.round_.registry_!=this || node.round_.core_!=&node || !r || !view_.view(&node) ||
        !cell(r->hardware_core,8) || *r->hardware_core!=&node || !cell(node.fields_.num_parents,1)) return false;
    n=__atomic_load_n(node.fields_.num_parents,__ATOMIC_RELAXED);if (!n) return true;
    return size_t(n)<=r->parents_capacity && size_t(n)<=r->cache_capacity &&
        span(r->parents,n,sizeof(ActualClockParentRegistration),alignof(ActualClockParentRegistration)) &&
        span(r->parent_cache,n,sizeof(NativeClockRateNode *),alignof(NativeClockRateNode *)) &&
        span(r->round_parent_cache,n,sizeof(NativeClockRound *),alignof(NativeClockRound *)) &&
        node.fields_.parents_by_index==r->parent_cache && node.round_.fields_.parents_by_index==r->round_parent_cache;
}
bool NativeClockRegistry::cacheParent(const ActualClockRegistrationFields &r,uint8_t index,NativeClockRateNode &parent)
{
    if (parent.round_.registry_!=this || parent.round_.core_!=&parent || !view_.view(&parent)) return false;
    r.parent_cache[index]=&parent;r.round_parent_cache[index]=&parent.round_;return true;
}
bool NativeClockRegistry::parentAtIndex(NativeClockRateNode &node,uint8_t index,NativeClockRateNode *&out,ClockRegistrationAssessment &assessment)
{
    out=nullptr;const ActualClockRegistrationFields *r;uint8_t n;if (!parentMap(node,r,n)) return false;
    if (index>=n) return true; // Actual source u8 index bound,before any parent-array access.
    out=r->parent_cache[index];
    if (!out) {
        const auto &p=r->parents[index];
        if (p.hardware_core) {if (!cell(p.hardware_core,8)) return false;out=*p.hardware_core;}
        else {
            if (p.firmware_name.bytes || p.firmware_index>=0) {
                if (!r->firmware_namespace) {assessment=ClockRegistrationAssessment::NeedsActualFirmwareParentLookup;return false;}
                const auto actual=r->firmware_namespace->lookup(r->firmware_consumer,p.firmware_name,p.firmware_index);
                if (!actual.returned) {assessment=ClockRegistrationAssessment::NeedsActualFirmwareParentLookup;return false;}
                if (!actual.source_status) {
                    if (!actual.hardware) {assessment=ClockRegistrationAssessment::ParentInputUnavailable;return false;}
                    out=actual.hardware->core_;
                    return !out || cacheParent(*r,index,*out);
                }
                if (actual.source_status!=-2) return true; // Actual error: no cache and no legacy-name fallback.
            }
            // Exact no-FW/index route has no lower lookup to execute. Global
            // fallback is a real native root/orphan search,not fabricated ENOENT.
            if (p.global_name.bytes && !lookup(p.global_name,out)) return false;
        }
    }
    return !out || cacheParent(*r,index,*out); // Actual NULL HW stays uncached;no error/unknown provider result cached.
}
bool NativeClockRegistry::roundParent(NativeClockRound &round,uint8_t index,NativeClockRound *&out)
{
    out=nullptr;if (round.registry_!=this || !round.core_ || &round.core_->round_!=&round) return false;
    NativeClockRateNode *parent=nullptr;ClockRegistrationAssessment assessment=ClockRegistrationAssessment::InputUnavailable;
    if (!parentAtIndex(*round.core_,index,parent,assessment)) return false;
    if (parent) out=&parent->round_;return true;
}
bool NativeClockRegistry::fetchParentIndex(NativeClockRateNode &node,NativeClockRateNode &parent,uint8_t &index,bool &found)
{
    found=false;index=0;const ActualClockRegistrationFields *r;uint8_t n;
    if (!parentMap(node,r,n) || !parent.registration_ || parent.round_.registry_!=this || parent.round_.core_!=&parent || !view_.view(&parent)) return false;
    for (uint32_t i=0;i<n;++i) {
        auto *cached=r->parent_cache[i];
        if (cached==&parent) {index=uint8_t(i);found=true;return cacheParent(*r,index,parent);}
        if (cached) continue; // Source populated-other entry suppresses all further lookup/name comparison for this row.
        const auto &p=r->parents[i];
        if (p.hardware_core) {
            if (p.hardware_core!=parent.registration_->hardware_core) continue; // Actual HW identity,not dereferenced core-value alias.
        } else {
            // Source clk_core_get precedes unconditional legacy-name compare.
            // Needed actual native FW/index producer is still unavailable;
            // cannot skip that call or fabricate its result to reach fallback.
            if (p.firmware_name.bytes || p.firmware_index>=0) {
                if (!r->firmware_namespace) return false;
                const auto actual=r->firmware_namespace->lookup(r->firmware_consumer,p.firmware_name,p.firmware_index);
                if (!actual.returned || (!actual.source_status && !actual.hardware)) return false;
                if (!actual.source_status && actual.hardware->core_==&parent) {index=uint8_t(i);found=true;return cacheParent(*r,index,parent);}
            }
            bool equal=false;if (!p.global_name.bytes) continue;
            if (!sameName(parent.registration_->name,p.global_name,equal)) return false;if (!equal) continue;
        }
        index=uint8_t(i);found=true;return cacheParent(*r,index,parent);
    }
    return true; // Actual complete scan/no-match is original caller EINVAL path,not supplied errno or provider success.
}
bool NativeClockRegistry::publishParentAndList(NativeClockRateNode &node,NativeClockRateNode *parent,ClockRegistrationPrefixResult &result)
{
    const auto &f=node.fields_;const auto &t=node.topology_;auto *life=t.lifecycle;
    if (!life || !cell(f.parent,8) || !cell(node.round_.fields_.parent,8) || !cell(life->fields_.parent,8)) return false;
    const auto *derived=node.derived_;
    if (!derived || !derived->own || !cell(derived->parent_core_parent,8) || !cell(derived->pll_parent_hw,8) ||
        (parent && (!parent->derived_ || !parent->derived_->own))) return false;
    *f.parent=parent;*node.round_.fields_.parent=parent?&parent->round_:nullptr;*life->fields_.parent=parent?parent->topology_.lifecycle:nullptr;
    *derived->parent_core_parent=parent;*derived->pll_parent_hw=parent?parent->derived_->own:nullptr;result.parent_published=true;
    if (!cell(f.num_parents,1) || !cell(f.next_sibling,8) || !cell(t.previous_next,8) || !cell(t.orphan,1) || linked_==SIZE_MAX) return false;
    const uint8_t n=__atomic_load_n(f.num_parents,__ATOMIC_RELAXED);NativeClockRateNode **head;bool orphan;
    if (parent) {
        if (!cell(parent->fields_.children,8) || !cell(parent->topology_.orphan,1)) return false;
        head=parent->fields_.children;orphan=__atomic_load_n(parent->topology_.orphan,__ATOMIC_RELAXED);
    } else {head=n?&orphans_:&roots_;orphan=n!=0;}
    auto *first=*head;if (first && !cell(first->topology_.previous_next,8)) return false;
    __atomic_store_n(f.next_sibling,first,__ATOMIC_RELAXED);
    if (first) __atomic_store_n(first->topology_.previous_next,f.next_sibling,__ATOMIC_RELAXED);
    __atomic_store_n(head,&node,__ATOMIC_RELAXED);__atomic_store_n(t.previous_next,head,__ATOMIC_RELAXED);
    __atomic_store_n(t.orphan,orphan,__ATOMIC_RELAXED);++linked_;result.parent_listed=true;return true;
}
bool NativeClockRegistry::migrateOrphan(NativeClockRateNode &orphan,NativeClockRateNode &selected,ClockRegistrationPrefixResult &result)
{
    if (!view_.view(&orphan) || !view_.view(&selected) || selected.registration_==nullptr ||
        !cell(orphan.fields_.parent,8) || *orphan.fields_.parent || &orphan==&selected) return false;
    // Fresh paired synchronous migration per real orphan. The heavy frame
    // finishes BEFORE any accuracy/rate/hold child recursion;no actor reset.
    NativeCcfParentMigration operation(framework_);
    operation.beforeWithActualHeldGate(framework_.prepare_gate,orphan,&selected);
    result.orphan_migration=operation.result_.assessment;
    result.orphan_lower_return_available=operation.result_.lower_return_available;result.orphan_lower_return=operation.result_.lower_return;
    if (!operation.result_.before_returned) return false;
    operation.afterWithActualHeldGate(framework_.prepare_gate);
    result.orphan_migration=operation.result_.assessment;
    result.orphan_lower_return_available=operation.result_.lower_return_available;result.orphan_lower_return=operation.result_.lower_return;
    return operation.result_.after_void_returned; // Actual old parent was NULL,as original orphan caller passes NULL.
}
bool NativeClockRegistry::accuracySubtree(NativeClockRateNode &node,NativeClockCoreStateInit &tail,size_t &left)
{
    if (!left || !view_.view(&node) || !tail.accuracy(node) || !cell(node.fields_.children,8)) return false;--left;
    for (auto *child=*node.fields_.children;child;) {
        if (!accuracySubtree(*child,tail,left) || !cell(child->fields_.next_sibling,8)) return false;child=*child->fields_.next_sibling;
    }
    return true;
}
bool NativeClockRegistry::ratesSubtree(NativeClockRateNode &node,ClockRegistrationPrefixResult &result,size_t &left)
{
    if (!left || !view_.view(&node) || !cell(node.fields_.parent,8) || !cell(node.fields_.rate,8) ||
        !cell(node.fields_.req_rate,8) || !cell(node.fields_.children,8)) return false;
    --left;
    auto *parent=*node.fields_.parent;uint64_t parent_cached=0;
    if (parent) {if (!view_.view(parent) || !cell(parent->fields_.rate,8)) return false;parent_cached=__atomic_load_n(parent->fields_.rate,__ATOMIC_RELAXED);}
    const auto ops=node.recalc_.ops_;
    if ((nativeRcg(ops)) &&
        node.recalc_.fields_.prepare_count!=node.fields_.prepare_count) return false;
    const auto actual=node.recalc_.recalcWithActualHeldGate(framework_.prepare_gate,parent_cached);result.orphan_recalc=actual.assessment;
    if (!actual.source_value_available) return false;
    __atomic_store_n(node.fields_.rate,actual.source_value,__ATOMIC_RELAXED);__atomic_store_n(node.fields_.req_rate,actual.source_value,__ATOMIC_RELAXED);
    // Source __clk_recalc_rates(update_req=true,msg=0):cached parent operand;
    // no notification call,source0/error substitute,phase/duty/boot refresh.
    for (auto *child=*node.fields_.children;child;) {
        if (!ratesSubtree(*child,result,left) || !cell(child->fields_.next_sibling,8)) return false;child=*child->fields_.next_sibling;
    }
    return true;
}
bool NativeClockRegistry::holdNode(NativeClockRateNode &node,ClockRegistrationPrefixResult &result)
{
    const auto *registration=node.registration_;if (!registration || !registration->init_state) return false;
    const auto &state=*registration->init_state;
    if (state.core!=registration->hardware_core || !cell(state.core,8) || *state.core!=&node || !view_.view(&node) ||
        !cell(state.need_sync,1) || !cell(state.boot_enabled,1)) return false;
    if (__atomic_load_n(state.need_sync,__ATOMIC_RELAXED) || !__atomic_load_n(state.boot_enabled,__ATOMIC_RELAXED)) return true;
    if (!cell(node.topology_.orphan,1)) return false;if (__atomic_load_n(node.topology_.orphan,__ATOMIC_RELAXED)) return true;
    if (!cell(state.provider_has_sync_state,1)) return false;if (!__atomic_load_n(state.provider_has_sync_state,__ATOMIC_RELAXED)) return true;
    if (!cell(node.fields_.flags,8)) return false;if (__atomic_load_n(node.fields_.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<14)) return true;
    NativeCcfParentMigration operation(framework_);const bool completed=operation.prepareEnable(&node);
    result.orphan_migration=operation.result_.assessment;
    result.orphan_lower_return_available=operation.result_.lower_return_available;result.orphan_lower_return=operation.result_.lower_return;
    if (!completed) return false;__atomic_store_n(state.need_sync,true,__ATOMIC_RELAXED);return true;
}
bool NativeClockRegistry::holdSubtree(NativeClockRateNode &node,ClockRegistrationPrefixResult &result,size_t &left)
{
    if (!left || !cell(node.topology_.orphan,1)) return false;--left;
    if (__atomic_load_n(node.topology_.orphan,__ATOMIC_RELAXED)) return true; // Exact source short circuit skips children too.
    if (!holdNode(node,result) || !cell(node.fields_.children,8)) return false;
    for (auto *child=*node.fields_.children;child;) {
        if (!holdSubtree(*child,result,left) || !cell(child->fields_.next_sibling,8)) return false;child=*child->fields_.next_sibling;
    }
    return true;
}
bool NativeClockRegistry::orphanSuffix(ClockRegistrationPrefixResult &result,NativeClockCoreStateInit &tail)
{
    size_t remaining=linked_;
    for (auto *orphan=orphans_;orphan;) {
        if (!remaining || !cell(orphan->fields_.next_sibling,8)) return false;--remaining;
        auto *next=*orphan->fields_.next_sibling; // Actual safe-list cursor saved BEFORE reparent removes this root.
        NativeClockRateNode *selected=nullptr;if (!parent(*orphan,selected,result)) return false;
        if (selected) {
            result.assessment=ClockRegistrationAssessment::OrphanMigrationRetained;
            if (!migrateOrphan(*orphan,*selected,result)) return false;
            size_t left=linked_;result.assessment=ClockRegistrationAssessment::OrphanAccuracyRetained;
            if (!accuracySubtree(*orphan,tail,left)) return false;
            left=linked_;result.assessment=ClockRegistrationAssessment::OrphanRatesRetained;
            if (!ratesSubtree(*orphan,result,left)) return false;
            left=linked_;result.assessment=ClockRegistrationAssessment::OrphanHoldRetained;
            if (!holdSubtree(*orphan,result,left) || !cell(orphan->fields_.rate,8) || !cell(orphan->fields_.req_rate,8)) return false;
            __atomic_store_n(orphan->fields_.req_rate,__atomic_load_n(orphan->fields_.rate,__ATOMIC_RELAXED),__ATOMIC_RELAXED);
        }
        orphan=next;
    }
    result.orphan_scan_returned=true;return true;
}
void NativeClockRegistry::runPrefix(NativeClockRateNode &node,ClockRegistrationPrefixResult &result,NativeClockCoreStateInit &tail)
{
    if (stopped_ || pending_ || node.registration_attempted_) return;node.registration_attempted_=true;pending_=&node;
    auto fail=[&](ClockRegistrationAssessment a) {stopped_=true;result.assessment=a;};
    const auto *r=node.registration_;
    if (!r || !cell(r->hardware_core,8) || !r->init_state || r->init_state->core!=r->hardware_core || !validName(r->name) || !view_.view(&node)) {fail(ClockRegistrationAssessment::InputUnavailable);return;}
    if (tail.attempted_ || tail.state_.core!=r->hardware_core || tail.state_.boot_enabled!=r->init_state->boot_enabled ||
        tail.state_.need_sync!=r->init_state->need_sync || tail.state_.provider_has_sync_state!=r->init_state->provider_has_sync_state ||
        tail.framework_.prepare_gate!=framework_.prepare_gate || tail.framework_.enable_gate!=framework_.enable_gate ||
        tail.framework_.orphan_head!=framework_.orphan_head) {fail(ClockRegistrationAssessment::InputUnavailable);return;}
    *r->hardware_core=&node;result.hardware_core_published=true; // Source publication under real prepare gate BEFORE PM/name work.
    const auto *pm=node.recalc_.fields_.rpm_enabled;
    if (!cell(pm,1)) {fail(ClockRegistrationAssessment::InputUnavailable);return;}
    if (__atomic_load_n(pm,__ATOMIC_RELAXED)) {fail(ClockRegistrationAssessment::NeedsActualRuntimePm);return;}
    NativeClockRateNode *duplicate=nullptr;if (!lookup(r->name,duplicate)) {fail(ClockRegistrationAssessment::InputUnavailable);return;}
    if (duplicate) {result.source_error_available=true;result.source_error=-17;fail(ClockRegistrationAssessment::SourceErrorRetained);return;}
    NativeClockRateNode *selected=nullptr;
    if (!parent(node,selected,result)) {stopped_=true;if (result.assessment==ClockRegistrationAssessment::InputUnavailable) result.assessment=ClockRegistrationAssessment::ParentInputUnavailable;return;}
    if (selected && (!selected->topology_.lifecycle || !view_.view(selected))) {fail(ClockRegistrationAssessment::ParentInputUnavailable);return;}
    if (!publishParentAndList(node,selected,result)) {fail(ClockRegistrationAssessment::ParentInputUnavailable);return;}
    result.tail=tail.initializeActual();
    if (!result.tail.tail_returned) {fail(ClockRegistrationAssessment::NativeTailRetained);return;}
    result.tail_returned=true;result.assessment=ClockRegistrationAssessment::PrefixAndTailReturned;
    if (!orphanSuffix(result,tail)) {stopped_=true;return;}
    // Exact same-source kref_init -> refcount_set -> atomic_set(1),after
    // actual orphan work. This actual newly allocated CPU core cell is not
    // a successful provider,physical owner/lease or implemented ref retirement.
    if (!cell(r->core_references,4) || __atomic_load_n(r->core_references,__ATOMIC_RELAXED)!=0) {fail(ClockRegistrationAssessment::ReferenceInputUnavailable);return;}
    __atomic_store_n(r->core_references,int32_t(1),__ATOMIC_RELAXED);result.core_reference_initialized=true;
    result.core_init_returned=true;result.assessment=ClockRegistrationAssessment::CoreInitReturned;pending_=nullptr;
    // Actual runtime-PM(false) put is source no-op;true/unknown already stop.
    // Full __clk_register allocation/copied names/maps/primary consumer/root
    // still required;no debug callback/whole factory/owner success is claimed.
}
bool NativeClockRegistrationPrefix::registerImpl()
{
    if (attempted_) return false;attempted_=true;constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=ClockRegistrationAssessment::IrqContextUnavailable;return true;}
    if (!registry_.framework_.prepare_gate || !registry_.framework_.enable_gate) return true;
    IORecursiveLockLock(registry_.framework_.prepare_gate);registry_.runPrefix(core_,result_,tail_);
    IORecursiveLockUnlock(registry_.framework_.prepare_gate);return true;
}
ClockRegistrationPrefixResult NativeClockRegistrationPrefix::registerActual()
{if (!registerImpl()) return {};return result_;}
static_assert(sizeof(unsigned long)==8 && sizeof(uint8_t)==1 && sizeof(int)==4,"Actual source LP64/U8 parent index/int namespace widths");
}
