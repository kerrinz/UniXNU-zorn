/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCcfParentMigration.h"
namespace ZornGen7Clock {
NativeCcfParentMigration::NativeCcfParentMigration(const ActualClockParentFramework &f):framework_(f){}
bool NativeCcfParentMigration::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeCcfParentMigration::held(IORecursiveLock *gate) const
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    return gate && gate==framework_.prepare_gate && framework_.enable_gate &&
        (__builtin_arm_rsr64("DAIF")&aif)==0 && IORecursiveLockHaveLock(gate);
}
bool NativeCcfParentMigration::view(NativeClockRateNode *node) const
{
    if (!node) return true;const auto &f=node->fields_;const auto &r=node->round_.fields_;
    auto *life=node->topology_.lifecycle;if (!life) return false;const auto &l=life->fields_;
    if (f.prepare_gate!=framework_.prepare_gate || r.prepare_gate!=f.prepare_gate ||
        !cell(f.parent,8) || !cell(r.parent,8) || !cell(l.parent,8) ||
        !cell(f.rate,8) || !cell(f.prepare_count,4) || !cell(f.flags,8) ||
        f.rate!=r.rate || f.rate!=l.actual_current_rate || f.flags!=r.flags || f.flags!=l.flags ||
        f.protect_count!=r.protect_count || f.protect_count!=l.protect_count || f.prepare_count!=l.prepare_count ||
        f.num_parents!=r.num_parents || f.num_parents!=l.num_parents) return false;
    const auto *parent=*f.parent;if (parent && !parent->topology_.lifecycle) return false;
    if (*r.parent!=(parent?&parent->round_:nullptr) || *l.parent!=(parent?parent->topology_.lifecycle:nullptr)) return false;
    const auto *derived=node->derived_;
    if (!derived || !derived->own || !cell(derived->pll_parent_hw,8) || !cell(derived->parent_core_parent,8) ||
        derived->own->core_rate!=f.rate || derived->own->core_num_parents!=f.num_parents ||
        derived->own->parent_core_parent!=derived->parent_core_parent || *derived->parent_core_parent!=parent ||
        (parent && (!parent->derived_ || !parent->derived_->own)) ||
        *derived->pll_parent_hw!=(parent?parent->derived_->own:nullptr)) return false;
    const auto &map=node->recalc_.fields_.gpucc;
    auto same=[&](const ZornGen7RegisterConfig::Region &r) {return r.mapped==map.mapped && r.bytes==map.bytes && r.source_word_origin==map.source_word_origin;};
    switch (node->round_.ops_) {
    case NativeRateOps::MiCodePineapplePll0LucidOle:
    case NativeRateOps::MiCodePineapplePll1LucidOle:
    case NativeRateOps::MiCodeGccFixedGpll0Ao:
    case NativeRateOps::MiCodeGccFixedGpll1Ao:
    case NativeRateOps::MiCodeGccFixedGpll3Ao:
    case NativeRateOps::MiCodeGccFixedGpll4Ao:
    case NativeRateOps::MiCodeGccFixedGpll6Ao:
    case NativeRateOps::MiCodeGccFixedGpll0: {
        const bool pll0=node->round_.ops_==NativeRateOps::MiCodePineapplePll0LucidOle;
        const bool gpu=pll0 || node->round_.ops_==NativeRateOps::MiCodePineapplePll1LucidOle;const auto *p=life->atomic_.pll;
        return life->ops_==(pll0?NativePrepareOps::MiCodePineapplePll0LucidOle:gpu?NativePrepareOps::MiCodePineapplePll1LucidOle:nativeAoFixedPll(node->round_.ops_)?NativePrepareOps::MiCodeGccFixedLucidOleAoVdd:NativePrepareOps::MiCodeGccFixedGpll0Vdd) && p && cell(p->flags,1) &&
            (nativeAoFixedPll(node->round_.ops_)?(gccAoFixedPll(p->source) && pllSourceBase(p->source)==nativePllBase(node->round_.ops_)):p->source==(pll0?PllEnableSource::MiCodeD9e81e6PineapplePll0:gpu?PllEnableSource::MiCodeD9e81e6PineapplePll1:PllEnableSource::MiCodeD9e81e6GccFixedGpll0)) && same(p->controller);
    }
    case NativeRateOps::MiCodePineappleGmuRcg2:
    case NativeRateOps::MiCodeGccCpussUbwcpRcg2:
    case NativeRateOps::MiCodePineappleHubRcg2: {
        const bool hub=node->round_.ops_==NativeRateOps::MiCodePineappleHubRcg2;const auto *p=life->atomic_.rcg;
        return life->ops_==(node->round_.ops_==NativeRateOps::MiCodeGccCpussUbwcpRcg2?NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd:hub?NativePrepareOps::MiCodePineappleHubRcg2Vdd:NativePrepareOps::MiCodePineappleGmuRcg2Vdd) && p &&
            p->source==nativeRcgSource(node->round_.ops_) && same(p->controller) && p->state.actual_current_frequency==node->recalc_.fields_.rcg_current_frequency;
    }
    case NativeRateOps::MiCodePineappleCxGmuAon:
    case NativeRateOps::MiCodePineappleHubAon:
    case NativeRateOps::MiCodePineappleHubCxInt: {
        const auto kind=node->round_.ops_;const auto *p=life->atomic_.branch;
        const auto life_kind=kind==NativeRateOps::MiCodePineappleCxGmuAon?NativePrepareOps::MiCodePineappleCxGmuAonNoPrepare:kind==NativeRateOps::MiCodePineappleHubAon?NativePrepareOps::MiCodePineappleHubAonNoPrepare:NativePrepareOps::MiCodePineappleHubIntNoPrepare;
        const auto source=kind==NativeRateOps::MiCodePineappleCxGmuAon?BranchSource::MiCodeD9e81e6PineappleCxGmu:kind==NativeRateOps::MiCodePineappleHubAon?BranchSource::MiCodeD9e81e6PineappleHubAon:BranchSource::MiCodeD9e81e6PineappleHubCxInt;
        return life->ops_==life_kind && p && p->source==source && same(p->controller) && p->rate==f.rate;
    }
    case NativeRateOps::MiCodePineappleXoPadRpmh: {
        const auto *binding=life->rpmh_;
        return binding && binding->pair && binding->pair->bound_ && binding->pair->ccf_gate_==framework_.prepare_gate &&
            life->ops_==(binding->active_only?NativePrepareOps::MiCodePineappleXoPadAoRpmh:NativePrepareOps::MiCodePineappleXoPadRpmh);
    }
    case NativeRateOps::MiCodePineappleBiTcxoFactor:return life->ops_==NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare;
    case NativeRateOps::MiCodeRegisteredFixedRate:return life->ops_==NativePrepareOps::MiCodeRegisteredFixedRateNoPrepare;
    case NativeRateOps::MiCodePineappleHubReadOnlyDiv:return life->ops_==NativePrepareOps::MiCodePineappleHubDivNoPrepare;
    case NativeRateOps::MiCodeGccGpuGpll0Main:
    case NativeRateOps::MiCodeGccGpuGpll0Div: {
        const bool main=node->round_.ops_==NativeRateOps::MiCodeGccGpuGpll0Main;const auto *p=life->atomic_.gcc;
        return life->ops_==(main?NativePrepareOps::MiCodeGccGpuGpll0MainVdd:NativePrepareOps::MiCodeGccGpuGpll0DivVdd) && p &&
            p->source==(main?GccGpuBranchSource::MiCodeD9e81e6Gpll0Main:GccGpuBranchSource::MiCodeD9e81e6Gpll0Div) && same(p->controller);
    }
    case NativeRateOps::MiCodePineappleCxoBranch2:
    case NativeRateOps::MiCodeGccDdrssGpuAxiAon: {
        const bool cxo=node->round_.ops_==NativeRateOps::MiCodePineappleCxoBranch2;const auto *p=life->atomic_.gcc;
        return life->ops_==(cxo?NativePrepareOps::MiCodePineappleCxoBranch2:NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare) &&
            life->auxBranch() && same(p->controller);
    }
    case NativeRateOps::MiCodeGpuSmmuBranch2: {
        const auto *p=life->atomic_.gcc;
        return life->smmuBranch(false) && same(p->controller);
    }
    case NativeRateOps::MiCodeGccGpll0PostDiv:return life->ops_==NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare;
    case NativeRateOps::Unknown:return false;
    }
    return false;
}
bool NativeCcfParentMigration::enable(NativeClockRateNode *node)
{
    if (!node) return true;if (!view(node)) {result_.assessment=ParentMigrationAssessment::LifecycleUnavailable;return false;}
    NativeCcfEnable op(framework_.enable_gate,nullptr);
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(framework_.enable_gate);
    const auto step=op.enableNode(node->topology_.lifecycle);
    if (step.available) {op.result_.assessment=CcfEnableAssessment::SourceReturned;op.result_.source_return_available=true;op.result_.source_return=step.raw;}
    result_.enable=op.result_;IOSimpleLockUnlockEnableInterrupt(framework_.enable_gate,prior);
    if (!step.available || step.raw) {result_.assessment=ParentMigrationAssessment::EnableRetained;result_.lower_return_available=step.available;result_.lower_return=step.raw;return false;}
    return true;
}
bool NativeCcfParentMigration::prepareEnable(NativeClockRateNode *node)
{
    if (!node) return true;if (!view(node)) {result_.assessment=ParentMigrationAssessment::LifecycleUnavailable;return false;}
    NativeCcfPrepare op(framework_.prepare_gate,nullptr);const auto step=op.prepareNode(node->topology_.lifecycle);
    if (step.available) {op.result_.assessment=CcfPrepareAssessment::SourceReturned;op.result_.source_return_available=true;op.result_.source_return=step.raw;}
    result_.prepare=op.result_;
    if (!step.available || step.raw) {result_.assessment=ParentMigrationAssessment::PrepareRetained;result_.lower_return_available=step.available;result_.lower_return=step.raw;return false;}
    return enable(node); // Source prepare->enable;approved retain skips original error unprepare.
}
bool NativeCcfParentMigration::disable(NativeClockRateNode *node)
{
    if (!node) return true;if (!view(node)) {result_.assessment=ParentMigrationAssessment::LifecycleUnavailable;return false;}
    NativeCcfDisable op(framework_.enable_gate,nullptr);
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(framework_.enable_gate);
    const bool complete=op.disableNode(node->topology_.lifecycle);
    if (complete) {op.result_.assessment=CcfDisableAssessment::SourceVoidReturned;op.result_.source_void_returned=true;}
    result_.disable=op.result_;IOSimpleLockUnlockEnableInterrupt(framework_.enable_gate,prior);
    if (!complete) {result_.assessment=ParentMigrationAssessment::DisableRetained;return false;}return true;
}
bool NativeCcfParentMigration::disableUnprepare(NativeClockRateNode *node)
{
    if (!disable(node)) return false;if (!node) return true;
    NativeCcfUnprepare op(framework_.prepare_gate,nullptr);const bool complete=op.unprepareNode(node->topology_.lifecycle);
    if (complete) {op.result_.assessment=CcfUnprepareAssessment::SourceVoidReturned;op.result_.source_void_returned=true;}
    result_.unprepare=op.result_;
    if (!complete) {result_.assessment=ParentMigrationAssessment::UnprepareRetained;return false;}return true;
}
bool NativeCcfParentMigration::orphanStatus(NativeClockRateNode *node,bool orphan)
{
    if (!node || node->orphan_updating_ || !cell(node->topology_.orphan,1) || !cell(node->fields_.children,8)) return false;
    node->orphan_updating_=true;auto done=[&](bool value) {node->orphan_updating_=false;return value;};
    __atomic_store_n(node->topology_.orphan,orphan,__ATOMIC_RELAXED);
    for (auto *child=*node->fields_.children;child;) {
        if (!orphanStatus(child,orphan) || !cell(child->fields_.next_sibling,8)) return done(false);
        child=*child->fields_.next_sibling;
    }
    return done(true);
}
bool NativeCcfParentMigration::reparent(NativeClockRateNode &node,NativeClockRateNode *parent)
{
    const auto &f=node.fields_;const auto &t=node.topology_;
    if (!view(&node) || !view(parent) || !cell(t.orphan,1) || !cell(t.previous_next,8) || !cell(f.next_sibling,8)) return false;
    auto **incoming=*t.previous_next;auto *next=*f.next_sibling;
    auto **head=parent?parent->fields_.children:framework_.orphan_head;
    if (!cell(incoming,8) || *incoming!=&node || !cell(head,8) ||
        (parent && (!cell(parent->fields_.new_child,8) || !cell(parent->topology_.orphan,1)))) return false;
    if (next && (!cell(next->topology_.previous_next,8) || *next->topology_.previous_next!=f.next_sibling)) return false;
    // Root owns genuine acyclic list membership;checks below do not create it or a lease.
    auto *first=*head;
    if (first && (!cell(first->topology_.previous_next,8) || *first->topology_.previous_next!=head)) return false;
    const bool was_orphan=__atomic_load_n(t.orphan,__ATOMIC_RELAXED);
    const bool becomes_orphan=parent?__atomic_load_n(parent->topology_.orphan,__ATOMIC_RELAXED):true;
    __atomic_store_n(incoming,next,__ATOMIC_RELAXED);
    if (next) __atomic_store_n(next->topology_.previous_next,incoming,__ATOMIC_RELAXED); // Source hlist_del WRITE_ONCE order.
    if (parent && *parent->fields_.new_child==&node) *parent->fields_.new_child=nullptr;
    first=*head;__atomic_store_n(f.next_sibling,first,__ATOMIC_RELAXED);
    if (first) __atomic_store_n(first->topology_.previous_next,f.next_sibling,__ATOMIC_RELAXED);
    __atomic_store_n(head,&node,__ATOMIC_RELAXED);__atomic_store_n(t.previous_next,head,__ATOMIC_RELAXED); // Source hlist_add_head WRITE_ONCE order.
    result_.topology_changed=true; // Partial update remains visible if later input/operation becomes unavailable.
    if (was_orphan!=becomes_orphan && !orphanStatus(&node,becomes_orphan)) return false;
    *f.parent=parent;*node.round_.fields_.parent=parent?&parent->round_:nullptr;
    *t.lifecycle->fields_.parent=parent?parent->topology_.lifecycle:nullptr;
    *node.derived_->parent_core_parent=parent;*node.derived_->pll_parent_hw=parent?parent->derived_->own:nullptr;
    return true;
}
ParentMigrationResult NativeCcfParentMigration::beforeWithActualHeldGate(IORecursiveLock *gate,NativeClockRateNode &core,NativeClockRateNode *parent)
{
    if (before_attempted_ || !held(gate)) return {};before_attempted_=true;
    if (!view(&core) || !view(parent)) {result_.assessment=ParentMigrationAssessment::LifecycleUnavailable;return result_;}
    core_=&core;parent_=parent;old_parent_=*core.fields_.parent;
    if (__atomic_load_n(core.fields_.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<12)) {
        if (!prepareEnable(old_parent_) || !prepareEnable(parent_)) return result_;
    }
    if (__atomic_load_n(core.fields_.prepare_count,__ATOMIC_RELAXED)) {
        if (!prepareEnable(parent_) || !enable(core_)) return result_;
    }
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(framework_.enable_gate);
    const bool changed=reparent(core,parent_);IOSimpleLockUnlockEnableInterrupt(framework_.enable_gate,prior);
    if (!changed) {result_.assessment=ParentMigrationAssessment::TopologyUnavailable;return result_;}
    result_.assessment=ParentMigrationAssessment::BeforeReturned;result_.before_returned=true;return result_;
}
ParentMigrationResult NativeCcfParentMigration::afterWithActualHeldGate(IORecursiveLock *gate)
{
    if (after_attempted_ || !result_.before_returned || !held(gate)) return {};after_attempted_=true;
    if (!view(core_) || !view(parent_) || !view(old_parent_) || *core_->fields_.parent!=parent_) {
        result_.assessment=ParentMigrationAssessment::LifecycleUnavailable;return result_;
    }
    if (__atomic_load_n(core_->fields_.prepare_count,__ATOMIC_RELAXED)) {
        if (!disable(core_) || !disableUnprepare(old_parent_)) return result_;
    }
    if (__atomic_load_n(core_->fields_.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<12)) {
        if (!disableUnprepare(parent_) || !disableUnprepare(old_parent_)) return result_;
    }
    result_.assessment=ParentMigrationAssessment::AfterReturned;result_.after_void_returned=true;return result_;
}
static_assert(sizeof(unsigned long)==8 && sizeof(unsigned int)==4,"Actual LP64 CCF widths");
}
