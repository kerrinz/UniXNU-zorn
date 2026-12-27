/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCcfSetRate.h"
#include "ZornGen7NativeCcfParentMigration.h"
#include "ZornGen7NativeClockRegistry.h"
#include "ZornGen7HubReadOnlyDivider.h"
#include "ZornGen7GccGpll0PostDivRate.h"
namespace ZornGen7Clock {
NativeClockRateNode::NativeClockRateNode(const ActualClockRateTreeFields &fields,NativeClockRound &round,NativeClockRecalc &recalc,const ActualClockRateHooks &hooks,const ActualClockParentTopology &topology,const ActualClockHardwareBindings &hardware,const ActualClockInitMetadataFields *metadata,const ActualClockRegistrationFields *registration,const ActualClockDerivedParentViews *derived):fields_(fields),round_(round),recalc_(recalc),hooks_(hooks),topology_(topology),hardware_(hardware),metadata_(metadata),registration_(registration),derived_(derived){}
NativeCcfSetRate::NativeCcfSetRate(const ActualClockRateConsumer &consumer,const ActualClockParentFramework &framework):consumer_(consumer),framework_(framework){}
bool NativeCcfSetRate::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeCcfSetRate::span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
bool NativeCcfSetRate::view(NativeClockRateNode *node) const
{
    if (!node) return true;const auto &f=node->fields_;const auto &r=node->round_.fields_;
    if (f.prepare_gate!=consumer_.prepare_gate || r.prepare_gate!=f.prepare_gate || node->recalc_.fields_.prepare_gate!=f.prepare_gate ||
        node->round_.ops_!=node->recalc_.ops_ || node->round_.ops_==NativeRateOps::Unknown ||
        !cell(f.rate,8) || !cell(f.protect_count,4) || !cell(f.flags,8) || !cell(f.parent,8) || !cell(r.parent,8) ||
        f.rate!=r.rate || f.protect_count!=r.protect_count || f.flags!=r.flags || f.num_parents!=r.num_parents) return false;
    if (node->round_.ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv) {
        auto *divider=node->round_.divider_;const auto &map=node->recalc_.fields_.gpucc;
        if (!divider || divider->gate_!=f.prepare_gate || divider->gpucc_.mapped!=map.mapped || divider->gpucc_.bytes!=map.bytes || divider->gpucc_.source_word_origin!=map.source_word_origin) return false;
    }
    auto *parent=*f.parent;
    return *r.parent==(parent?&parent->round_:nullptr);
}
bool NativeCcfSetRate::protect(NativeClockRateNode *node)
{
    if (!node) return true;if (!view(node) || node->protecting_) return false;node->protecting_=true;
    auto done=[&](bool value) {node->protecting_=false;return value;};const auto &f=node->fields_;
    const uint32_t count=__atomic_load_n(f.protect_count,__ATOMIC_RELAXED);
    if (!count && !protect(*f.parent)) return done(false);
    __atomic_store_n(f.protect_count,count+1u,__ATOMIC_RELAXED);return done(true);
}
bool NativeCcfSetRate::unprotect(NativeClockRateNode *node)
{
    if (!node) return true;if (!view(node) || node->protecting_) return false;node->protecting_=true;
    auto done=[&](bool value) {node->protecting_=false;return value;};const auto &f=node->fields_;
    const uint32_t count=__atomic_load_n(f.protect_count,__ATOMIC_RELAXED);
    if (!count) return done(true); // Original source WARN/no-op,not new errno/log.
    const uint32_t next=count-1u;__atomic_store_n(f.protect_count,next,__ATOMIC_RELAXED);
    return done(next?true:unprotect(*f.parent));
}
bool NativeCcfSetRate::nuke(NativeClockRateNode *node,int32_t &raw)
{
    if (!node) {raw=-22;return true;}if (!view(node)) return false;
    const uint32_t count=__atomic_load_n(node->fields_.protect_count,__ATOMIC_RELAXED);raw=int32_t(count);
    if (!count) return true;__atomic_store_n(node->fields_.protect_count,1u,__ATOMIC_RELAXED);return unprotect(node);
}
bool NativeCcfSetRate::restore(NativeClockRateNode *node,int32_t count)
{
    if (!node || !count) return true;if (!protect(node)) return false;
    __atomic_store_n(node->fields_.protect_count,uint32_t(count),__ATOMIC_RELAXED);return true;
}
bool NativeCcfSetRate::lowerError(const ClockRoundResult &r) const
{return (r.source_return_available && r.source_return) || (r.wrapped_parent_return_available && r.wrapped_parent_return) || (r.provider_callback_bits_available && int64_t(r.provider_callback_bits)<0);}
bool NativeCcfSetRate::requestedRound(NativeClockRateNode *node,uint64_t requested,uint64_t &rate)
{
    if (!node) {rate=0;return true;}int32_t count;
    if (!nuke(node,count)) {result_.assessment=RatePreparationAssessment::ProtectionUnavailable;return false;}
    result_.protection_source_return_available=true;result_.protection_source_return=count;
    if (count<0) {result_.assessment=RatePreparationAssessment::LowerRoundRetained;return false;} // Source req-round exits before restore on negative int representation;no invented setter errno.
    result_.round=node->round_.roundWithActualHeldGate(consumer_.prepare_gate,requested);
    if (!restore(node,count)) {result_.assessment=RatePreparationAssessment::ProtectionUnavailable;return false;}
    if (!result_.round.source_return_available || !result_.round.rounded_rate_available || lowerError(result_.round)) {
        result_.assessment=RatePreparationAssessment::LowerRoundRetained;return false;
    }
    rate=result_.round.rounded_rate;return true;
}
bool NativeCcfSetRate::selectedParent(NativeClockRateNode &node,NativeClockRound *selected,NativeClockRateNode *&parent)
{
    const auto &f=node.fields_;if (!selected) {parent=nullptr;return true;}
    if (*f.parent && selected==&(*f.parent)->round_) {parent=*f.parent;return true;}
    if (!cell(f.num_parents,1)) return false;const uint8_t n=__atomic_load_n(f.num_parents,__ATOMIC_RELAXED);
    if (!n || size_t(n)>f.parents_capacity || !span(f.parents_by_index,n,sizeof(NativeClockRateNode *),alignof(NativeClockRateNode *))) return false;
    for (uint32_t i=0;i<n;++i) {auto *candidate=f.parents_by_index[i];if (candidate && &candidate->round_==selected) {parent=candidate;return true;}}
    return false; // Missing real native relation is unavailable,not a synthesized peer.
}
bool NativeCcfSetRate::parentIndex(NativeClockRateNode &node,NativeClockRateNode *parent,uint8_t &index,bool &found)
{
    index=0;found=true;if (!parent) return true;const auto &f=node.fields_;
    if (!cell(f.num_parents,1)) return false;const uint8_t n=__atomic_load_n(f.num_parents,__ATOMIC_RELAXED);
    if (n<=1) return true; // Exact calc_new source bypasses fetch unless real parent && n>1.
    auto *registry=node.round_.registry_;
    if (!registry || node.round_.core_!=&node || registry->framework_.prepare_gate!=consumer_.prepare_gate ||
        registry->framework_.enable_gate!=framework_.enable_gate || registry->framework_.orphan_head!=framework_.orphan_head) return false;
    return registry->fetchParentIndex(node,*parent,index,found);
}
bool NativeCcfSetRate::subtree(NativeClockRateNode *node,uint64_t new_rate,NativeClockRateNode *parent,uint8_t index)
{
    if (!node || !view(node) || node->subtree_) return false;node->subtree_=true;
    auto done=[&](bool value) {node->subtree_=false;return value;};const auto &f=node->fields_;
    if (!cell(f.new_rate,8) || !cell(f.new_parent,8) || !cell(f.new_parent_index,1) || !cell(f.new_child,8)) return done(false);
    __atomic_store_n(f.new_rate,new_rate,__ATOMIC_RELAXED);*f.new_parent=parent;__atomic_store_n(f.new_parent_index,index,__ATOMIC_RELAXED);*f.new_child=nullptr;
    if (parent && parent!=*f.parent) {if (!view(parent) || !cell(parent->fields_.new_child,8)) return done(false);*parent->fields_.new_child=node;}
    if (!cell(f.children,8)) return done(false);
    for (auto *child=*f.children;child;) {
        if (!view(child) || !cell(child->fields_.new_rate,8)) return done(false);
        result_.recalc=child->recalc_.recalcWithActualHeldGate(consumer_.prepare_gate,new_rate);
        if (!result_.recalc.source_value_available) {result_.assessment=RatePreparationAssessment::NativeRecalcUnavailable;return done(false);}
        __atomic_store_n(child->fields_.new_rate,result_.recalc.source_value,__ATOMIC_RELAXED);
        if (!subtree(child,result_.recalc.source_value,nullptr,0)) return done(false);
        if (!cell(child->fields_.next_sibling,8)) return done(false);child=*child->fields_.next_sibling;
    }
    return done(true);
}
NativeCcfSetRate::Calc NativeCcfSetRate::calcNew(NativeClockRateNode *node,uint64_t requested)
{
    if (!node) return {true,nullptr};if (!view(node) || node->calculating_) return {};node->calculating_=true;
    auto done=[&](Calc value) {node->calculating_=false;return value;};const auto &f=node->fields_;
    NativeClockRateNode *top=node,*parent=*f.parent,*old_parent=parent;uint64_t new_rate,best_parent_rate=0,lo,hi;
    const uint64_t flags=__atomic_load_n(f.flags,__ATOMIC_RELAXED);
    if (parent) {if (!view(parent)) return done({});best_parent_rate=__atomic_load_n(parent->fields_.rate,__ATOMIC_RELAXED);}
    if (!node->round_.boundaries(lo,hi)) return done({});
    const bool provider=node->round_.ops_==NativeRateOps::MiCodePineappleBiTcxoFactor || node->round_.ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv || nativeRcg(node->round_.ops_) || (node->round_.ops_==NativeRateOps::MiCodePineapplePll1LucidOle || node->round_.ops_==NativeRateOps::MiCodePineapplePll0LucidOle) || (node->round_.ops_==NativeRateOps::MiCodeGccFixedGpll0 || nativeAoFixedPll(node->round_.ops_)) || node->round_.ops_==NativeRateOps::MiCodeGccGpll0PostDiv;
    uint8_t index=0;
    if (provider) {
        result_.round=node->round_.roundWithActualHeldGate(consumer_.prepare_gate,requested);
        if (!result_.round.source_return_available) return done({});
        if (result_.round.source_return) return done({true,nullptr,true}); // Original calc_new returns NULL;outer EINVAL,raw round retained.
        if (!result_.round.rounded_rate_available || lowerError(result_.round)) {result_.assessment=RatePreparationAssessment::LowerRoundRetained;return done({});}
        new_rate=result_.round.rounded_rate;best_parent_rate=result_.round.best_parent_rate;
        if (!selectedParent(*node,node->round_.last_best_parent_,parent)) return done({});
        if (new_rate<lo || new_rate>hi) return done({true,nullptr});
    } else if (!parent || !(flags&(uint64_t(1)<<2))) {
        if (!cell(f.new_rate,8)) return done({});__atomic_store_n(f.new_rate,__atomic_load_n(f.rate,__ATOMIC_RELAXED),__ATOMIC_RELAXED);return done({true,nullptr});
    } else {
        const Calc above=calcNew(parent,requested);if (!above.available || !above.top) return done(above);top=above.top;
        if (!cell(parent->fields_.new_rate,8)) return done({});new_rate=__atomic_load_n(parent->fields_.new_rate,__ATOMIC_RELAXED);
        return done(subtree(node,new_rate,parent,0)?Calc{true,top}:Calc{}); // Approved stop-forward variant stops on known NULL parent calculation before this branch.
    }
    if (parent!=old_parent && (flags&(uint64_t(1)<<1))) {
        if (!cell(f.prepare_count,4)) return done({});if (__atomic_load_n(f.prepare_count,__ATOMIC_RELAXED)) return done({true,nullptr});
    }
    bool found;if (!parentIndex(*node,parent,index,found)) return done({});if (!found) return done({true,nullptr});
    if ((flags&(uint64_t(1)<<2)) && parent) {
        if (!view(parent)) return done({});
        if (best_parent_rate!=__atomic_load_n(parent->fields_.rate,__ATOMIC_RELAXED)) {const Calc above=calcNew(parent,best_parent_rate);if (!above.available || !above.top) return done(above);top=above.top;}
    }
    return done(subtree(node,new_rate,parent,index)?Calc{true,top}:Calc{});
}
bool NativeCcfSetRate::propagatePre(NativeClockRateNode *node)
{
    if (!node || !view(node) || node->propagating_) return false;node->propagating_=true;
    auto done=[&](bool value) {node->propagating_=false;return value;};const auto &f=node->fields_;
    if (!cell(f.new_rate,8)) return done(false);
    const uint64_t old_rate=__atomic_load_n(f.rate,__ATOMIC_RELAXED),new_rate=__atomic_load_n(f.new_rate,__ATOMIC_RELAXED);
    if (old_rate==new_rate) return done(true); // Exact source skips this entire subtree.
    if (!cell(f.notifier_count,4)) return done(false);
    if (__atomic_load_n(f.notifier_count,__ATOMIC_RELAXED)) {
        if (!consumer_.notifications) {result_.assessment=RatePreparationAssessment::NativeNotificationUnavailable;return done(false);}
        result_.notification=consumer_.notifications->callWithActualHeldGate(consumer_.prepare_gate,node,1u,old_rate,new_rate);
        if (!result_.notification.actual_return_available) {result_.assessment=RatePreparationAssessment::NativeNotificationUnavailable;return done(false);}
        if (result_.notification.actual_return&0x8000) {terminal(-16);return done(false);}
    }
    if (nativeRcg(node->round_.ops_) || node->round_.ops_==NativeRateOps::MiCodeGccGpuGpll0Main || node->round_.ops_==NativeRateOps::MiCodeGccGpuGpll0Div || (node->round_.ops_==NativeRateOps::MiCodePineapplePll1LucidOle || node->round_.ops_==NativeRateOps::MiCodePineapplePll0LucidOle) || (node->round_.ops_==NativeRateOps::MiCodeGccFixedGpll0 || nativeAoFixedPll(node->round_.ops_)) || node->round_.ops_==NativeRateOps::MiCodeGpuSmmuBranch2 || node->round_.ops_==NativeRateOps::MiCodePineappleCxoBranch2) {
        auto *pre=node->hooks_.pre;
        if (!pre || pre->vote.ccf_prepare_lock!=consumer_.prepare_gate ||
            pre->vote.actual_current_ccf_rate!=f.rate || pre->new_rate!=f.new_rate || pre->prepare_count!=f.prepare_count) {
            result_.assessment=RatePreparationAssessment::NativePreChangeUnavailable;return done(false);
        }
        ZornGen7Rpmh::ClockVddRateChange fresh(*pre,node->round_.ops_);result_.pre=fresh.changeWithActualHeldGate(consumer_.prepare_gate,true);
        if (!result_.pre.source_return_available) {result_.assessment=RatePreparationAssessment::NativePreChangeUnavailable;return done(false);}
        if (result_.pre.source_return) {terminal(-16);return done(false);}
    }
    if (!cell(f.children,8)) return done(false);
    for (auto *child=*f.children;child;) {
        if (!view(child) || !cell(child->fields_.new_parent,8) || !cell(child->fields_.next_sibling,8)) return done(false);
        if ((!*child->fields_.new_parent || *child->fields_.new_parent==node) && !propagatePre(child)) return done(false);
        child=*child->fields_.next_sibling;
    }
    if (!cell(f.new_child,8)) return done(false);
    if (*f.new_child && !propagatePre(*f.new_child)) return done(false);
    return done(true);
}
void NativeCcfSetRate::terminal(int32_t raw)
{result_.assessment=RatePreparationAssessment::SourceTerminalReturn;result_.source_return_available=true;result_.source_return=raw;}
RatePreparationResult NativeCcfSetRate::prepareNewRatesActual(uint64_t requested) {return prepareImpl(requested,false,false);}
RatePreparationResult NativeCcfSetRate::prepareThroughPreChangeActual(uint64_t requested) {return prepareImpl(requested,true,false);}
RatePreparationResult NativeCcfSetRate::prepareImpl(uint64_t requested,bool through_pre,bool apply)
{
    if (attempted_) return result_;attempted_=true;const auto &c=consumer_;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=RatePreparationAssessment::IrqContextUnavailable;return result_;}
    if (!c.prepare_gate || !cell(c.core,8) || !cell(c.exclusive_count,4)) return result_;
    IORecursiveLockLock(c.prepare_gate);
    if (c.notifications && (c.notifications->gate_!=c.prepare_gate || c.notifications->calling_)) {
        result_.assessment=RatePreparationAssessment::NativeNotificationUnavailable;IORecursiveLockUnlock(c.prepare_gate);return result_;
    }
    auto *core=*c.core;
    const bool exclusive=__atomic_load_n(c.exclusive_count,__ATOMIC_RELAXED)!=0;
    auto finish=[&]() {
        if (exclusive) {result_.consumer_reprotected=protect(core);if (!result_.consumer_reprotected) {result_.assessment=RatePreparationAssessment::ProtectionUnavailable;result_.source_return_available=false;result_.new_rates_ready=false;result_.pre_change_ready=false;}}
        const RatePreparationResult saved=result_;IORecursiveLockUnlock(c.prepare_gate);return saved;
    };
    if (exclusive && !unprotect(core)) {result_.assessment=RatePreparationAssessment::ProtectionUnavailable;return finish();}
    if (!core) {terminal(0);return finish();}
    uint64_t rounded,current;
    if (!view(core) || !requestedRound(core,requested,rounded) || !core->round_.effectiveRate(current)) return finish();
    if (rounded==current) {terminal(0);return finish();}
    if (__atomic_load_n(core->fields_.protect_count,__ATOMIC_RELAXED)) {terminal(-16);return finish();}
    const Calc next=calcNew(core,requested);if (!next.available) return finish();
    if (!next.top) {terminal(-22);return finish();}
    top_=next.top;result_.new_rates_ready=true;result_.assessment=RatePreparationAssessment::NewRatesCalculated;
    if (through_pre) {
        const auto *rpm=core->recalc_.fields_.rpm_enabled;
        if (!cell(rpm,1) || __atomic_load_n(rpm,__ATOMIC_RELAXED)) {result_.assessment=RatePreparationAssessment::NativeRuntimePmUnavailable;return finish();}
        result_.actual_pm_noop=true;
        if (!propagatePre(top_)) return finish();
        result_.pre_change_ready=true;result_.assessment=RatePreparationAssessment::PreChangeReturned;
    }
    if (apply) {
        if (!changeRate(top_)) return finish();application_.whole_subtree_returned=true;
        if (!cell(core->fields_.req_rate,8)) return finish();
        __atomic_store_n(core->fields_.req_rate,requested,__ATOMIC_RELAXED);application_.req_rate_published=true;
        if (!actualPmNoop(core)) return finish(); // Original outer PM-put after req_rate;retain partial store on unknown.
        terminal(0);
    }
    return finish();
}
RateApplicationResult NativeCcfSetRate::setRateActual(uint64_t requested)
{
    if (attempted_) return {}; // A prefix/cached result cannot complete a fresh full setter.
    (void)prepareImpl(requested,true,true);application_.preparation=result_;
    application_.source_return_available=result_.source_return_available;
    if (result_.source_return_available) {application_.assessment=RateApplicationAssessment::SourceReturned;application_.source_return=result_.source_return;}
    return application_;
}
bool NativeCcfSetRate::actualPmNoop(NativeClockRateNode *node)
{
    const auto *rpm=node->recalc_.fields_.rpm_enabled;
    if (!cell(rpm,1) || __atomic_load_n(rpm,__ATOMIC_RELAXED)) {application_.assessment=RateApplicationAssessment::NativeRuntimePmUnavailable;return false;}
    return true; // Actual source PM-disabled state,not a fabricated powered/owner observation.
}
bool NativeCcfSetRate::lifecycle(NativeClockRateNode *node,NativeCcfParentMigration &fresh)
{
    const auto *binding=node->hardware_.migration;
    if (!binding || framework_.prepare_gate!=consumer_.prepare_gate || !framework_.enable_gate ||
        !cell(framework_.orphan_head,8) || binding->prepare_gate!=framework_.prepare_gate ||
        binding->enable_gate!=framework_.enable_gate || binding->orphan_head!=framework_.orphan_head || !fresh.view(node)) {
        application_.assessment=RateApplicationAssessment::LifecycleRetained;return false;
    }
    return true;
}
void NativeCcfSetRate::retainLifecycle(const NativeCcfParentMigration &op)
{
    const auto &r=op.result_;application_.parent_assessment=r.assessment;application_.parent_before_returned=r.before_returned;
    application_.parent_after_void_returned=r.after_void_returned;application_.parent_lower_return_available=r.lower_return_available;
    application_.parent_lower_return=r.lower_return;application_.assessment=RateApplicationAssessment::LifecycleRetained;
}
bool NativeCcfSetRate::applyHardware(NativeClockRateNode &node,uint64_t parent_rate)
{
    const auto &f=node.fields_;const auto &map=node.recalc_.fields_.gpucc;
    if (node.round_.ops_==NativeRateOps::MiCodeGccGpll0PostDiv) {
        GccGpll0PostDivRate fresh(consumer_.prepare_gate,map);
        application_.postdiv=fresh.setWithActualHeldGate(consumer_.prepare_gate,f.new_rate,parent_rate);
        if (!application_.postdiv.source_return_available || application_.postdiv.source_return) {application_.assessment=RateApplicationAssessment::HardwareRetained;return false;}
        return true; // Keep real raw outcome in private owning result before leaf destruction.
    }
    if(node.round_.ops_==NativeRateOps::MiCodePineappleBiTcxoFactor || node.round_.ops_==NativeRateOps::MiCodePineappleXoPadRpmh)
        return true; // Exact fixed-factor set_rate returns0; RPMh ARC ops has no set_rate callback.
    if (node.round_.ops_==NativeRateOps::MiCodePineapplePll1LucidOle || node.round_.ops_==NativeRateOps::MiCodePineapplePll0LucidOle) {
        const auto *fields=node.hardware_.pll;if (!fields) {application_.assessment=RateApplicationAssessment::HardwareRetained;return false;}
        GmuPll1Rate fresh(map,*fields,node.round_.ops_==NativeRateOps::MiCodePineapplePll0LucidOle?Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle:Pll1Source::MiCodeD9e81e6PineappleLucidOle);
        application_.pll=fresh.runFromActualCcf(consumer_.prepare_gate,f.new_rate,parent_rate);
        if (!application_.pll.source_return_available || application_.pll.source_return) {application_.assessment=RateApplicationAssessment::HardwareRetained;return false;}
        return true;
    }
    if (nativeRcg(node.round_.ops_)) {
        const auto *fields=node.hardware_.rcg;
        if (!fields || fields->actual_current_frequency!=node.recalc_.fields_.rcg_current_frequency) {application_.assessment=RateApplicationAssessment::HardwareRetained;return false;}
        const auto source=nativeRcgSource(node.round_.ops_);
        GmuRcg2 fresh(map,*fields,source);application_.rcg=fresh.runFromActualCcf(consumer_.prepare_gate,f.new_rate,f.prepare_count);
        if (!application_.rcg.source_return_available || application_.rcg.source_return) {application_.assessment=RateApplicationAssessment::HardwareRetained;return false;}
        return true;
    }
    if (node.round_.ops_==NativeRateOps::MiCodePineappleCxGmuAon || node.round_.ops_==NativeRateOps::MiCodeRegisteredFixedRate || node.round_.ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv || node.round_.ops_==NativeRateOps::MiCodePineappleHubAon || node.round_.ops_==NativeRateOps::MiCodePineappleHubCxInt || node.round_.ops_==NativeRateOps::MiCodeGccGpuGpll0Main || node.round_.ops_==NativeRateOps::MiCodeGccGpuGpll0Div || (node.round_.ops_==NativeRateOps::MiCodeGccFixedGpll0 || nativeAoFixedPll(node.round_.ops_)) || node.round_.ops_==NativeRateOps::MiCodeGpuSmmuBranch2 || node.round_.ops_==NativeRateOps::MiCodePineappleCxoBranch2 || node.round_.ops_==NativeRateOps::MiCodeGccDdrssGpuAxiAon) return true; // Actual source ops has no set_rate.
    application_.assessment=RateApplicationAssessment::HardwareRetained;return false;
}
bool NativeCcfSetRate::postHook(NativeClockRateNode *node)
{
    if (node->round_.ops_==NativeRateOps::MiCodeGccGpll0PostDiv || node->round_.ops_==NativeRateOps::MiCodePineappleCxGmuAon || node->round_.ops_==NativeRateOps::MiCodeRegisteredFixedRate || node->round_.ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv || node->round_.ops_==NativeRateOps::MiCodePineappleHubAon || node->round_.ops_==NativeRateOps::MiCodePineappleHubCxInt) return true; // Exact registered NULL post_rate_change.
    const auto &f=node->fields_;auto *post=node->hooks_.post;
    if (!post || post!=node->hooks_.pre || post->vote.ccf_prepare_lock!=consumer_.prepare_gate ||
        post->vote.actual_current_ccf_rate!=f.rate || post->new_rate!=f.new_rate || post->prepare_count!=f.prepare_count) {application_.assessment=RateApplicationAssessment::PostHookRetained;return false;}
    ZornGen7Rpmh::ClockVddRateChange fresh(*post,node->round_.ops_);application_.post=fresh.changeWithActualHeldGate(consumer_.prepare_gate,false);
    if (!application_.post.source_return_available || application_.post.source_return) {application_.assessment=RateApplicationAssessment::PostHookRetained;return false;}
    return true;
}
bool NativeCcfSetRate::applyNodeRate(NativeClockRateNode *node)
{
    const auto &f=node->fields_;
    if (!cell(f.new_parent,8) || !cell(f.new_rate,8)) return false;
    const uint64_t old_rate=__atomic_load_n(f.rate,__ATOMIC_RELAXED);auto *parent=*f.new_parent?*f.new_parent:*f.parent;uint64_t parent_rate=0;
    if (parent) {if (!view(parent)) return false;parent_rate=__atomic_load_n(parent->fields_.rate,__ATOMIC_RELAXED);}
    if (!actualPmNoop(node)) return false;NativeCcfParentMigration migration(framework_);if (!lifecycle(node,migration)) return false;
    uint64_t flags=__atomic_load_n(f.flags,__ATOMIC_RELAXED);
    if (flags&(uint64_t(1)<<10)) {
        if (!migration.prepareEnable(node)) {retainLifecycle(migration);return false;} // Actual source UNGATE prepare then enable.
    }
    bool skip_set_rate=false;
    if (*f.new_parent && *f.new_parent!=*f.parent) {
        if (migration.before_attempted_) {retainLifecycle(migration);return false;}
        (void)migration.beforeWithActualHeldGate(consumer_.prepare_gate,*node,*f.new_parent);
        if (!migration.result_.before_returned) {retainLifecycle(migration);return false;}
        if (nativeRcg(node->round_.ops_)) {
            if (!cell(f.new_parent_index,1)) return false;const uint8_t index=__atomic_load_n(f.new_parent_index,__ATOMIC_RELAXED);
            (void)index; // Exact RCG combined callback takes but does not consume index/parent_rate.
            skip_set_rate=true;if (!applyHardware(*node,parent_rate)) return false;
        } // PLL/AON/fixed source ops has no set_parent/combined callback.
        if (migration.after_attempted_) {retainLifecycle(migration);return false;}
        (void)migration.afterWithActualHeldGate(consumer_.prepare_gate);
        if (!migration.result_.after_void_returned) {retainLifecycle(migration);return false;}
    }
    flags=__atomic_load_n(f.flags,__ATOMIC_RELAXED);
    if ((flags&(uint64_t(1)<<12)) && !migration.prepareEnable(parent)) {retainLifecycle(migration);return false;}
    if (!skip_set_rate && !applyHardware(*node,parent_rate)) return false;
    result_.recalc=node->recalc_.recalcWithActualHeldGate(consumer_.prepare_gate,parent_rate);
    if (!result_.recalc.source_value_available) {application_.assessment=RateApplicationAssessment::RecalcRetained;return false;}
    __atomic_store_n(f.rate,result_.recalc.source_value,__ATOMIC_RELAXED);application_.current_rate_published=true;
    flags=__atomic_load_n(f.flags,__ATOMIC_RELAXED);
    if ((flags&(uint64_t(1)<<10)) && !migration.disableUnprepare(node)) {retainLifecycle(migration);return false;}
    flags=__atomic_load_n(f.flags,__ATOMIC_RELAXED);
    if ((flags&(uint64_t(1)<<12)) && !migration.disableUnprepare(parent)) {retainLifecycle(migration);return false;}
    if (!cell(f.notifier_count,4)) return false;
    const uint64_t current=__atomic_load_n(f.rate,__ATOMIC_RELAXED);
    if (__atomic_load_n(f.notifier_count,__ATOMIC_RELAXED) && old_rate!=current) {
        if (!consumer_.notifications) {application_.assessment=RateApplicationAssessment::PostNotificationRetained;return false;}
        application_.notification=consumer_.notifications->callWithActualHeldGate(consumer_.prepare_gate,node,2u,old_rate,current);
        if (!application_.notification.actual_return_available || (application_.notification.actual_return&0x8000)) {application_.assessment=RateApplicationAssessment::PostNotificationRetained;return false;}
    }
    flags=__atomic_load_n(f.flags,__ATOMIC_RELAXED);
    if (flags&(uint64_t(1)<<9)) {
        const Calc next=calcNew(node,__atomic_load_n(f.new_rate,__ATOMIC_RELAXED));
        if (!next.available || next.lower_error) {application_.assessment=RateApplicationAssessment::RecalcNewRatesRetained;return false;}
    }
    return postHook(node);
}
bool NativeCcfSetRate::changeRate(NativeClockRateNode *node)
{
    if (!node || !view(node) || node->changing_) return false;node->changing_=true;
    auto done=[&](bool value) {node->changing_=false;return value;};const auto &f=node->fields_;
    if (!applyNodeRate(node) || !cell(f.children,8)) return done(false);
    for (auto *child=*f.children;child;) {
        if (!view(child) || !cell(child->fields_.new_parent,8) || !cell(child->fields_.next_sibling,8)) return done(false);
        auto *next=*child->fields_.next_sibling; // Source safe-iteration next saved BEFORE recursive parent mutation.
        if ((!*child->fields_.new_parent || *child->fields_.new_parent==node) && !changeRate(child)) return done(false);
        child=next;
    }
    if (!cell(f.new_child,8)) return done(false);if (*f.new_child && !changeRate(*f.new_child)) return done(false);
    if (!actualPmNoop(node)) return done(false);return done(true);
}
static_assert(__is_trivially_destructible(GmuPll1Rate) && __is_trivially_destructible(GmuRcg2) && __is_trivially_destructible(GccGpll0PostDivRate) && __is_trivially_destructible(NativeCcfParentMigration),"Synchronous hardware and paired migration frames neither escape nor perform destructor cleanup");
static_assert(__is_trivially_destructible(ZornGen7Rpmh::ClockVddRateChange),"Synchronous PRE/POST wrappers perform no destructor cleanup;real rail IRQ requests remain owned");
static_assert(sizeof(unsigned int)==4 && sizeof(int)==4 && sizeof(unsigned long)==8,"Actual source/native CCF widths");
}
