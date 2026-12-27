/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeClockRoot.h"
#include "ZornGen7NativeIccProvider.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Clock {
ClockSyncStateResult NativeClockRoot::syncProviderWithActualHeldGate(const NativeClockFirmwareNode &provider)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || stopped_ || !registry_.framework_.prepare_gate ||
       !IORecursiveLockHaveLock(registry_.framework_.prepare_gate))return {};
    const auto result=registry_.syncProviderWithActualHeldGate(provider);
    if(!result.source_void_returned)stopped_=true;
    return result;
}
struct NativeClockRoot::Allocation {Allocation *next;void *original;size_t bytes;};
struct NativeClockPrimaryConsumer {
    NativeClockRateUser user{nullptr,0,UINT64_MAX};uint32_t exclusive=0;ActualClockRateConsumer consumer;
    NativeClockPrimaryConsumer(IORecursiveLock *gate,NativeClockRateNode *const *core,NativeClockNotifiers &notifications):consumer{gate,core,&exclusive,&notifications}{}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
struct NativeClockRoot::Core {
    Core *next=nullptr;NativeClockHardware &hardware;OSObject &storage_lifetime;
    uint64_t rate=0,new_rate=0,req_rate=0,flags,min_rate=0,max_rate=UINT64_MAX,accuracy=0;
    uint32_t prepare_count=0,enable_count=0,protect_count=0,notifier_count=0,duty_num=0,duty_den=0;
    uint8_t num_parents,new_parent_index=0;bool rpm_enabled,boot_enabled=false,need_sync=false,orphan=false;
    NativeClockRateNode *parent=nullptr,*children=nullptr,*next_sibling=nullptr,*new_parent=nullptr,*new_child=nullptr;
    NativeClockRateNode **previous_next=nullptr;NativeClockRound *round_parent=nullptr;NativeCcfPrepareNode *lifecycle_parent=nullptr;
    const void *parent_core_parent=nullptr;const ActualPll1ParentRateFields *pll_parent_hw=nullptr;int32_t references=0;
    NativeClockRateUser *users=nullptr;
    ActualPll1ParentRateFields own_parent_view;ActualClockDerivedParentViews derived;
    ActualClockCoreInitState init_state;ActualClockRegistrationFields registration;
    ActualClockInitMetadataFields metadata;
    ActualPllAtomicBinding pll_atomic;ActualRcgAtomicBinding rcg_atomic;ActualBranchAtomicBinding branch_atomic;ActualGccAtomicBinding gcc_atomic;
    ActualNativeAtomicBindings atomic;ActualPllPrepareBinding pll_prepare;
    ZornGen7Rpmh::ActualClockVddFields vdd;ZornGen7Rpmh::ActualClockVddRateFields rate_hooks;
    ActualPll1RateFields pll_rate;ActualRcgFields rcg_rate;
    NativeClockRound round;NativeClockRecalc recalc;NativeCcfPrepareNode lifecycle;NativeClockRateNode node;
    NativeClockCoreStateInit state;NativeClockRegistrationPrefix operation;
    Core(NativeClockRoot &root,NativeClockHardware &hw,OSObject &lifetime,const ActualNativeClockInitData &init,NativeClockRegistrationName name,
         ActualClockParentRegistration *parents,NativeClockRateNode **cache,NativeClockRound **round_cache,bool pm):
      hardware(hw),storage_lifetime(lifetime),flags(init.flags),num_parents(init.num_parents),rpm_enabled(pm),
      own_parent_view{&rate,&num_parents,&parent_core_parent},derived{&own_parent_view,&pll_parent_hw,&parent_core_parent},
      init_state{&hw.core_,&boot_enabled,&need_sync,init.provider_has_sync_state},
      registration{name,&hw.core_,&init_state,parents,num_parents,cache,round_cache,num_parents,&root.firmware_,init.firmware_consumer,&references},
      metadata{&accuracy,&duty_num,&duty_den,init.provider->fixed_accuracy,init.provider->fixed_flags},
      pll_atomic(init.provider->atomic.pll?*init.provider->atomic.pll:ActualPllAtomicBinding{}),
      rcg_atomic(init.provider->atomic.rcg?*init.provider->atomic.rcg:ActualRcgAtomicBinding{}),
      branch_atomic(init.provider->atomic.branch?*init.provider->atomic.branch:ActualBranchAtomicBinding{}),
      gcc_atomic(init.provider->atomic.gcc?*init.provider->atomic.gcc:ActualGccAtomicBinding{}),
      atomic{init.provider->atomic.pll?&pll_atomic:nullptr,init.provider->atomic.rcg?&rcg_atomic:nullptr,init.provider->atomic.branch?&branch_atomic:nullptr,init.provider->atomic.gcc?&gcc_atomic:nullptr},
      pll_prepare(init.provider->pll_prepare?*init.provider->pll_prepare:ActualPllPrepareBinding{}),
      vdd(init.provider->vdd?*init.provider->vdd:ZornGen7Rpmh::ActualClockVddFields{}),
      rate_hooks(init.provider->rate_hooks?*init.provider->rate_hooks:ZornGen7Rpmh::ActualClockVddRateFields{}),
      pll_rate(init.provider->pll_rate?*init.provider->pll_rate:ActualPll1RateFields{}),
      rcg_rate(init.provider->rcg_rate?*init.provider->rcg_rate:ActualRcgFields{}),
      round({root.registry_.framework_.prepare_gate,&rate,&flags,&min_rate,&max_rate,&users,&round_parent,&num_parents,&protect_count,round_cache,num_parents,
             init.provider->pll_min_supported,init.provider->pll_vco,init.provider->num_vco,init.provider->vco_capacity},init.ops->rate,init.provider->divider),
      recalc({root.registry_.framework_.prepare_gate,init.provider->controller,&rpm_enabled,&prepare_count,init.provider->rcg_rate?init.provider->rcg_rate->actual_current_frequency:nullptr,init.provider->fixed_rate},init.ops->rate),
      lifecycle({&lifecycle_parent,&prepare_count,&protect_count,&flags,&rate,&rpm_enabled,&enable_count,&num_parents},init.ops->prepare,
                init.provider->pll_prepare?&pll_prepare:nullptr,init.provider->vdd?&vdd:nullptr,atomic,init.provider->rpmh),
      node({root.registry_.framework_.prepare_gate,&rate,&new_rate,&req_rate,&flags,&protect_count,&prepare_count,&num_parents,&new_parent_index,&parent,&children,&next_sibling,&new_parent,&new_child,cache,num_parents,&notifier_count},
           round,recalc,{init.provider->rate_hooks?&rate_hooks:nullptr,init.provider->rate_hooks?&rate_hooks:nullptr},{&lifecycle,&previous_next,&orphan},
           {init.provider->pll_rate?&pll_rate:nullptr,init.provider->rcg_rate?&rcg_rate:nullptr,&root.registry_.framework_},&metadata,&registration,&derived),
      state(init_state,root.registry_.framework_),operation(root.registry_,node,state)
    {
        // Bind actual round->core->registry identity before any native core-init
        // or provider callback can ask for an uncached source parent.
        round.registry_=&root.registry_;round.core_=&node;
        // Canonical allocated core fields,not separate copies of live CPU state.
        branch_atomic.rate=&rate;
        if (init.provider->pll_prepare) {pll_prepare.atomic=atomic.pll;pll_prepare.fields.parent_hw=&pll_parent_hw;}
        if (init.provider->vdd) {vdd.ccf_prepare_lock=root.registry_.framework_.prepare_gate;vdd.actual_current_ccf_rate=&rate;}
        if (init.provider->rate_hooks) {rate_hooks.vote=vdd;rate_hooks.prepare_count=&prepare_count;rate_hooks.new_rate=&new_rate;}
        if (init.provider->pll_rate) pll_rate.actual_rounded_request_rate=&new_rate;
        if (init.provider->rcg_rate) {
            rcg_rate.actual_determined_request_rate=&new_rate;
            if (init.provider->atomic.rcg) {rcg_atomic.state.actual_current_frequency=rcg_rate.actual_current_frequency;rcg_atomic.state.actual_configured_frequency=rcg_rate.actual_configured_frequency;}
        }
    }
    static void *operator new(size_t,void *p) noexcept {return p;}
};
NativeClockRoot::NativeClockRoot(IORecursiveLock *prepare,IOSimpleLock *enable):firmware_(prepare),registry_(prepare,enable),notifiers_(prepare){}
bool NativeClockRoot::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeClockRoot::span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
void NativeClockRoot::sourceError(int32_t raw)
{result_.assessment=ClockCoreFactoryAssessment::SourceErrorRetained;result_.source_return_available=true;result_.source_return=raw;}
void *NativeClockRoot::allocate(size_t bytes,size_t alignment)
{
    const size_t a=alignment>alignof(Allocation)?alignment:alignof(Allocation);
    if (!bytes || !a || (a&(a-1u)) || a-1u>SIZE_MAX-sizeof(Allocation) || bytes>SIZE_MAX-sizeof(Allocation)-(a-1u)) return nullptr;
    const size_t total=sizeof(Allocation)+bytes+a-1u;void *original=IOMallocZero(total);
    if (!original) {sourceError(-12);return nullptr;} // Actual failable native allocation,not injected failure/errno.
    const uintptr_t base=reinterpret_cast<uintptr_t>(original);
    // Header alignment consumes no extra gap beyond payload alignment bound:
    // actual IOMalloc storage is overallocated for BOTH header and payload.
    const uintptr_t header=(base+alignof(Allocation)-1u)&~uintptr_t(alignof(Allocation)-1u);
    auto *owned=reinterpret_cast<Allocation *>(header);owned->original=original;owned->bytes=total;owned->next=allocations_;allocations_=owned;
    const uintptr_t start=header+sizeof(Allocation);return reinterpret_cast<void *>((start+alignment-1u)&~uintptr_t(alignment-1u));
}
bool NativeClockRoot::copyName(const NativeClockRegistrationName &in,bool must,NativeClockRegistrationName &out)
{
    out={};if (!in.bytes) {if (must) {sourceError(-22);return false;}return true;}
    if (!span(in.bytes,in.extent,1,1)) return false;size_t length=0;
    while (length<in.extent && in.bytes[length]) ++length;
    if (length==in.extent || length==SIZE_MAX) return false;++length;
    auto *copy=static_cast<char *>(allocate(length,alignof(char)));if (!copy) return false;
    for (size_t i=0;i<length;++i) copy[i]=in.bytes[i];out={copy,length};return true;
}
bool NativeClockRoot::copyParents(const ActualNativeClockInitData &init,ActualClockParentRegistration *parents)
{
    const size_t n=init.num_parents;if (!n) return true;
    if (init.parent_names) {if (n>init.parent_names_capacity || !span(init.parent_names,n,sizeof(NativeClockRegistrationName),alignof(NativeClockRegistrationName))) return false;}
    else if (init.parent_data) {if (n>init.parent_data_capacity || !span(init.parent_data,n,sizeof(NativeClockSourceParent),alignof(NativeClockSourceParent))) return false;}
    else if (init.parent_hws) {if (n>init.parent_hws_capacity || !span(init.parent_hws,n,sizeof(NativeClockHardware *),alignof(NativeClockHardware *))) return false;}
    else {sourceError(-22);return false;}
    for (size_t i=0;i<n;++i) {
        parents[i].firmware_index=-1;
        if (init.parent_names) {if (!copyName(init.parent_names[i],true,parents[i].global_name)) return false;}
        else if (init.parent_data) {
            const auto &in=init.parent_data[i];parents[i].hardware_core=in.hardware?&in.hardware->core_:nullptr;parents[i].firmware_index=in.firmware_index;
            if (!copyName(in.firmware_name,false,parents[i].firmware_name) || !copyName(in.global_name,false,parents[i].global_name)) return false;
        } else parents[i].hardware_core=init.parent_hws[i]?&init.parent_hws[i]->core_:nullptr;
    }
    return true;
}
bool NativeClockRoot::sourceOps(const NativeClockSourceOps &ops)
{
    switch (ops.rate) {
    case NativeRateOps::MiCodePineapplePll0LucidOle:return ops.prepare==NativePrepareOps::MiCodePineapplePll0LucidOle;
    case NativeRateOps::MiCodePineapplePll1LucidOle:return ops.prepare==NativePrepareOps::MiCodePineapplePll1LucidOle;
    case NativeRateOps::MiCodePineappleGmuRcg2:return ops.prepare==NativePrepareOps::MiCodePineappleGmuRcg2Vdd;
    case NativeRateOps::MiCodePineappleCxGmuAon:return ops.prepare==NativePrepareOps::MiCodePineappleCxGmuAonNoPrepare;
    case NativeRateOps::MiCodeRegisteredFixedRate:return ops.prepare==NativePrepareOps::MiCodeRegisteredFixedRateNoPrepare;
    case NativeRateOps::MiCodeGccCpussUbwcpRcg2:return ops.prepare==NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd;
    case NativeRateOps::MiCodePineappleHubRcg2:return ops.prepare==NativePrepareOps::MiCodePineappleHubRcg2Vdd;
    case NativeRateOps::MiCodePineappleHubReadOnlyDiv:return ops.prepare==NativePrepareOps::MiCodePineappleHubDivNoPrepare;
    case NativeRateOps::MiCodePineappleHubAon:return ops.prepare==NativePrepareOps::MiCodePineappleHubAonNoPrepare;
    case NativeRateOps::MiCodePineappleHubCxInt:return ops.prepare==NativePrepareOps::MiCodePineappleHubIntNoPrepare;
    case NativeRateOps::MiCodeGccGpuGpll0Main:return ops.prepare==NativePrepareOps::MiCodeGccGpuGpll0MainVdd;
    case NativeRateOps::MiCodeGccGpuGpll0Div:return ops.prepare==NativePrepareOps::MiCodeGccGpuGpll0DivVdd;
    case NativeRateOps::MiCodeGccFixedGpll0Ao:
    case NativeRateOps::MiCodeGccFixedGpll1Ao:
    case NativeRateOps::MiCodeGccFixedGpll3Ao:
    case NativeRateOps::MiCodeGccFixedGpll4Ao:
    case NativeRateOps::MiCodeGccFixedGpll6Ao:
        return ops.prepare==NativePrepareOps::MiCodeGccFixedLucidOleAoVdd;
    case NativeRateOps::MiCodeGccFixedGpll0:return ops.prepare==NativePrepareOps::MiCodeGccFixedGpll0Vdd;
    case NativeRateOps::MiCodeGccGpll0PostDiv:return ops.prepare==NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare;
    case NativeRateOps::MiCodeGpuSmmuBranch2:return ops.prepare==NativePrepareOps::MiCodeGpuSmmuBranch2;
    case NativeRateOps::MiCodePineappleCxoBranch2:return ops.prepare==NativePrepareOps::MiCodePineappleCxoBranch2;
    case NativeRateOps::MiCodeGccDdrssGpuAxiAon:return ops.prepare==NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare;
    case NativeRateOps::MiCodePineappleXoPadRpmh:
        return ops.prepare==NativePrepareOps::MiCodePineappleXoPadRpmh || ops.prepare==NativePrepareOps::MiCodePineappleXoPadAoRpmh;
    case NativeRateOps::MiCodePineappleBiTcxoFactor:return ops.prepare==NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare;
    case NativeRateOps::Unknown:return false;
    }
    return false;
}
void NativeClockRoot::registerHeld(NativeClockHardware &hw,OSObject &lifetime)
{
    if (stopped_ || registry_.stopped_ || registry_.pending_ || hw.attempted_) return;hw.attempted_=true;
    const auto *init=hw.init_;hw.init_=nullptr;result_.init_consumed=true;
    auto fail=[&] {stopped_=true;if (!result_.source_return_available) result_.assessment=ClockCoreFactoryAssessment::InputUnavailable;};
    if (!init) {fail();return;}
    void *storage=allocate(sizeof(Core),alignof(Core));if (!storage) {fail();return;}result_.core_storage_allocated=true;
    NativeClockRegistrationName name;if (!copyName(init->name,false,name)) {fail();return;}
    if (!name.bytes) {sourceError(-12);fail();return;} // Actual source kzalloc/name branch,not unknown extent failure.
    if (!init->ops) {sourceError(-22);fail();return;}
    if (!sourceOps(*init->ops) || !init->provider || !cell(init->runtime_pm_enabled,1) ||
        (init->provider->rate_hooks && !init->provider->vdd)) {fail();return;}
    if (init->ops->rate==NativeRateOps::MiCodeGpuSmmuBranch2) {
        const auto &provider=*init->provider;
        const auto *branch=provider.atomic.gcc;
        const auto *source=branch?smmuClockBranchData(branch->source):nullptr;
        if (!source || init->num_parents!=source->parent_count || init->flags!=source->flags ||
            !provider.vdd || !provider.rate_hooks || !cell(provider.vdd->rate_max,8) || *provider.vdd->rate_max ||
            branch->controller.mapped!=provider.controller.mapped ||
            branch->controller.bytes!=provider.controller.bytes ||
            branch->controller.source_word_origin!=provider.controller.source_word_origin) {fail();return;}
        // AHB uses the original direct hub divider hardware parent. Its core can
        // still be unresolved at registration and must be present for prepare.
        if (source->parent_count && (init->parent_names || init->parent_data ||
            init->parent_hws_capacity<1 || !span(init->parent_hws,1,8,8) || !init->parent_hws[0])) {fail();return;}
    }
    if(init->ops->rate==NativeRateOps::MiCodePineapplePll0LucidOle) {
        const auto &provider=*init->provider;const auto *binding=provider.atomic.pll;
        if(init->num_parents!=1 || init->flags || !provider.pll_prepare || !provider.pll_rate || !provider.vdd || !provider.rate_hooks ||
           !binding || binding->source!=PllEnableSource::MiCodeD9e81e6PineapplePll0 ||
           provider.pll_prepare->atomic!=binding || binding->controller.mapped!=provider.controller.mapped ||
           binding->controller.bytes!=provider.controller.bytes || binding->controller.source_word_origin!=provider.controller.source_word_origin) {fail();return;}
        constexpr char expected[]="gpu_cc_pll0";
        if(name.extent!=sizeof(expected)){fail();return;}for(size_t i=0;i<sizeof(expected);++i)if(name.bytes[i]!=expected[i]){fail();return;}
    }
    if(init->ops->rate==NativeRateOps::MiCodePineappleCxoBranch2 || init->ops->rate==NativeRateOps::MiCodeGccDdrssGpuAxiAon) {
        const bool cxo=init->ops->rate==NativeRateOps::MiCodePineappleCxoBranch2;const auto &provider=*init->provider;
        const auto *binding=provider.atomic.gcc;const auto *source=binding?gmuAuxClockBranchData(binding->source):nullptr;
        if(!source || source->prepare_vdd!=cxo || init->num_parents || init->flags!=source->flags ||
           binding->controller.mapped!=provider.controller.mapped || binding->controller.bytes!=provider.controller.bytes ||
           binding->controller.source_word_origin!=provider.controller.source_word_origin ||
           (cxo?(!provider.vdd || !provider.rate_hooks || !cell(provider.vdd->rate_max,8) || *provider.vdd->rate_max):(provider.vdd || provider.rate_hooks))) {fail();return;}
        size_t i=0;for(;;++i) {if(i>=name.extent || name.bytes[i]!=source->name[i]){fail();return;}if(!source->name[i])break;}
    }
    if(init->ops->rate==NativeRateOps::MiCodePineappleXoPadRpmh || init->ops->rate==NativeRateOps::MiCodePineappleBiTcxoFactor) {
        const bool rpmh=init->ops->rate==NativeRateOps::MiCodePineappleXoPadRpmh;const auto &provider=*init->provider;
        auto matches=[&](NativeClockRegistrationName n,const char *expected) {
            if(!n.bytes || !span(n.bytes,n.extent,1,1))return false;
            for(size_t i=0;i<n.extent;++i){if(n.bytes[i]!=expected[i])return false;if(!expected[i])return true;}return false;
        };
        if(init->num_parents!=1 || init->flags || init->parent_names || init->parent_hws ||
           !init->parent_data || init->parent_data_capacity<1 || !span(init->parent_data,1,sizeof(NativeClockSourceParent),alignof(NativeClockSourceParent)) ||
           init->parent_data[0].hardware || provider.vdd || provider.rate_hooks || provider.pll_prepare || provider.pll_rate || provider.rcg_rate) {fail();return;}
        const auto &parent=init->parent_data[0];
        if(rpmh) {
            const auto *binding=provider.rpmh;
            const bool active=init->ops->prepare==NativePrepareOps::MiCodePineappleXoPadAoRpmh;
            if(!binding || !binding->pair || binding->active_only!=active || !binding->pair->bound_ ||
               binding->pair->ccf_gate_!=registry_.framework_.prepare_gate ||
               !matches(name,active?"xo_pad_ao":"xo_pad") || !matches(parent.firmware_name,"xo") || !matches(parent.global_name,"xo_board")) {fail();return;}
            // The two source siblings must be the SAME real pair, not independently
            // supplied state or a fabricated peer with a successful return.
            for(auto *other=cores_;other;other=other->next)
                if(other->lifecycle.rpmh_ && other->lifecycle.rpmh_->pair!=binding->pair) {fail();return;}
        } else {
            const bool active=matches(name,"bi_tcxo_ao");
            if(provider.rpmh || (!active && !matches(name,"bi_tcxo")) ||
               !matches(parent.firmware_name,active?"xo_pad_ao":"xo_pad") ||
               !matches(parent.global_name,active?"xo_pad_ao":"xo_pad")) {fail();return;}
        }
    }
    if (init->firmware_consumer) {
        if (!init->firmware_consumer->lifetime) {fail();return;}
        init->firmware_consumer->lifetime->retain();
    }
    const bool pm=__atomic_load_n(init->runtime_pm_enabled,__ATOMIC_RELAXED);
    ActualClockParentRegistration *parents=nullptr;NativeClockRateNode **cache=nullptr;NativeClockRound **round_cache=nullptr;
    const size_t n=init->num_parents;
    if (n) {
        parents=static_cast<ActualClockParentRegistration *>(allocate(n*sizeof(*parents),alignof(ActualClockParentRegistration)));if (!parents) {fail();return;}
        cache=static_cast<NativeClockRateNode **>(allocate(n*sizeof(*cache),alignof(NativeClockRateNode *)));if (!cache) {fail();return;}
        round_cache=static_cast<NativeClockRound **>(allocate(n*sizeof(*round_cache),alignof(NativeClockRound *)));if (!round_cache) {fail();return;}
        if (!copyParents(*init,parents)) {fail();return;}
    }
    result_.parents_copied=true;
    void *primary_storage=allocate(sizeof(NativeClockPrimaryConsumer),alignof(NativeClockPrimaryConsumer));if (!primary_storage) {fail();return;}
    auto *primary=new(primary_storage) NativeClockPrimaryConsumer(registry_.framework_.prepare_gate,&hw.core_,notifiers_);hw.primary_=primary;
    lifetime.retain();
    auto *core=new(storage) Core(*this,hw,lifetime,*init,name,parents,cache,round_cache,pm);core->next=cores_;cores_=core;
    primary->user.next=core->users;core->users=&primary->user;result_.primary_linked=true;
    core->operation.registerImpl();const auto &step=core->operation.result_;result_.registration=step.assessment;
    result_.lower_return_available=step.orphan_lower_return_available?true:step.tail.lower_return_available;
    result_.lower_return=step.orphan_lower_return_available?step.orphan_lower_return:step.tail.lower_return;
    if (!step.core_init_returned) {
        if (step.source_error_available) sourceError(step.source_error);else result_.assessment=ClockCoreFactoryAssessment::CoreInitRetained;
        stopped_=true;return;
    }
    result_.core_initialized=true;result_.assessment=ClockCoreFactoryAssessment::CoreInitialized;result_.source_return_available=true;result_.source_return=0;
}
ClockCoreFactoryResult NativeClockRoot::registerActual(NativeClockHardware &hw,OSObject &lifetime)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {ClockCoreFactoryResult out{};out.assessment=ClockCoreFactoryAssessment::IrqContextUnavailable;return out;}
    if (!registry_.framework_.prepare_gate || !registry_.framework_.enable_gate) return {};
    IORecursiveLockLock(registry_.framework_.prepare_gate);
    if (stopped_ || registry_.stopped_ || registry_.pending_ || hw.attempted_) {IORecursiveLockUnlock(registry_.framework_.prepare_gate);return {};}
    result_={};registerHeld(hw,lifetime);const auto saved=result_;IORecursiveLockUnlock(registry_.framework_.prepare_gate);return saved;
}
NativeClockRoot::NamespaceResult NativeClockRoot::publishFirmwareProvider(const NativeClockFirmwareNode &node,
    NativeClockProviderKind kind,NativeClockHardware *const *hw,size_t count,OSObject &owner,
    NativeClockHardware *const *regmap,size_t regmap_count)
{
    NamespaceResult result{};
    if (!NativeClockFirmwareNamespace::normal() || !registry_.framework_.prepare_gate) return result;
    IORecursiveLockLock(registry_.framework_.prepare_gate);
    if (!stopped_ && !registry_.stopped_ && !registry_.pending_) {
        result.record=firmware_.publishProvider(node,kind,hw,count,owner,regmap,regmap_count);
        if (result.record==ClockNamespaceAssessment::RecordPublished) {
            result.orphan_scan_returned=cores_?registry_.orphanSuffix(result.orphans,cores_->state):registry_.linked_==0;
            if (!result.orphan_scan_returned) {stopped_=true;registry_.stopped_=true;}
        } else if (result.record==ClockNamespaceAssessment::NativeAllocationRefused) stopped_=true;
    }
    IORecursiveLockUnlock(registry_.framework_.prepare_gate);
    return result;
}
ClockNamespaceAssessment NativeClockRoot::publishClkdev(const char *device,size_t dn,const char *connection,size_t cn,
    NativeClockHardware &hw,OSObject &owner)
{
    if (!NativeClockFirmwareNamespace::normal() || !registry_.framework_.prepare_gate) return ClockNamespaceAssessment::InputUnavailable;
    IORecursiveLockLock(registry_.framework_.prepare_gate);
    auto result=ClockNamespaceAssessment::InputUnavailable;
    if (!stopped_ && !registry_.stopped_ && !registry_.pending_) {
        result=firmware_.publishClkdev(device,dn,connection,cn,hw,owner);
        if (result==ClockNamespaceAssessment::NativeAllocationRefused) stopped_=true;
    }
    IORecursiveLockUnlock(registry_.framework_.prepare_gate);
    return result;
}
bool NativeClockRoot::actualCoreReady(NativeClockHardware &hardware,const char *name,size_t bytes,NativeRateOps ops) const
{
    if(stopped_ || registry_.stopped_ || registry_.pending_ || !registry_.framework_.prepare_gate ||
       !IORecursiveLockHaveLock(registry_.framework_.prepare_gate))return false;
    for(auto *core=cores_;core;core=core->next) {
        if(&core->hardware!=&hardware)continue;
        if(hardware.core_!=&core->node || core->references<=0 || core->orphan ||
           (core->num_parents && !core->parent) || core->round.ops_!=ops ||
           !core->registration.name.bytes || core->registration.name.extent!=bytes)return false;
        for(size_t i=0;i<bytes;++i)if(core->registration.name.bytes[i]!=name[i])return false;
        return true;
    }
    return false;
}
// A distinct allocated clk consumer for every actual indexed acquisition.
// The real native storage OSObject (and its code class) is retained before
// linking; no Linux module-get result is synthesized. The board's lifetime pin
// owns Root and its direct compiled operations. Uncertain paths never retire
// this code/storage or undo an earlier consumer acquisition.
struct NativeClockRoot::Consumer {
    NativeClockRateNode *core;NativeCcfPrepareNode *lifecycle;
    NativeClockRateUser user{nullptr,0,UINT64_MAX};uint32_t exclusive=0;
    const char *device_id;ActualClockRateConsumer rate;
    Consumer(NativeClockRoot &root,Core &c,const char *device):core(&c.node),lifecycle(&c.lifecycle),device_id(device),
        rate{root.registry_.framework_.prepare_gate,&core,&exclusive,&root.notifiers_}{}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
struct NativeClockRoot::GmuList {
    int32_t count=0;bool published=false;
    Consumer **acquired=nullptr;ActualClockRateConsumer **rates=nullptr;NativeCcfPrepareNode **lifecycle=nullptr;
    NativeGmuClockEntry *entries=nullptr;NativeCcfBulkSlot *slots=nullptr;
    ActualInitialClockFields initial;ActualCcfBulkFields bulk;
    GmuList(size_t n,IORecursiveLock *startup,const volatile uint64_t *hub,volatile uint32_t *state):
        initial{startup,&count,&entries,n,hub,state},bulk{&count,nullptr,n}{}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
bool NativeClockRoot::createConsumer(NativeClockHardware *hw,const NativeClockFirmwareNode &node,Consumer *&out)
{
    out=nullptr;if(!hw)return true; // Genuine provider NULL: clk_hw_create_clk returns that NULL.
    Core *core=cores_;while(core && (&core->hardware!=hw || hw->core_!=&core->node))core=core->next;
    // Only this root's successfully registered, positively referenced core.
    // Saturation/retirement is not inferred from an arbitrary private counter.
    if(!core || core->references<=0 || core->references==INT32_MAX)return false;
    void *memory=allocate(sizeof(Consumer),alignof(Consumer));if(!memory)return false;
    auto *consumer=new(memory) Consumer(*this,*core,node.full_name);
    core->storage_lifetime.retain();node.lifetime->retain();
    ++core->references;consumer->user.next=core->users;core->users=&consumer->user;
    out=consumer;return true;
}
const ActualInitialClockFields *NativeClockRoot::initialFields() const
{return gmu_list_ && gmu_list_->published?&gmu_list_->initial:nullptr;}
const ActualCcfBulkFields *NativeClockRoot::bulkFields() const
{return gmu_list_ && gmu_list_->published?&gmu_list_->bulk:nullptr;}
ClockConsumerListResult NativeClockRoot::buildGmuList(const NativeClockFirmwareConsumer &input,bool qdss,
    IORecursiveLock *startup,const volatile uint64_t *hub,volatile uint32_t *state,OSObject &fields_owner)
{
    if(!NativeClockFirmwareNamespace::normal() || !startup || !IORecursiveLockHaveLock(startup) ||
       !registry_.framework_.prepare_gate || !registry_.framework_.enable_gate)return {};
    IORecursiveLockLock(registry_.framework_.prepare_gate);
    auto unlock=[&] {const auto r=list_result_;IORecursiveLockUnlock(registry_.framework_.prepare_gate);return r;};
    if(list_attempted_)return unlock();list_attempted_=true;
    auto fail=[&] {
        stopped_=true;
        if(result_.source_return_available && result_.source_return==-12) {
            list_result_.assessment=ClockConsumerListAssessment::NativeAllocationRefused;
            list_result_.source_return_available=true;list_result_.source_return=-12;
        }
        return unlock();
    };
    result_={};
    if(stopped_ || registry_.stopped_ || registry_.pending_ || !input.lifetime ||
       !cell(hub,8) || !cell(state,4))return fail();
    size_t n=0;const NativeClockFirmwareNode *node=nullptr;
    if(input.node_state==ClockPropertyState::Present) {
        node=input.node;if(!node || !node->lifetime || node->clocks_state==ClockPropertyState::Unobserved)return fail();
        if(node->clocks_state==ClockPropertyState::Present)n=node->clock_count;
        if(n>INT32_MAX || (n && !span(node->clocks,n,sizeof(*node->clocks),alignof(NativeClockFirmwareSpecifier))))return fail();
        if(n && !NativeClockFirmwareNamespace::text(node->full_name,node->full_name_extent))return fail();
        const size_t names=n<node->name_count?n:node->name_count;
        if(names && (!span(node->clock_names,names,sizeof(char *),alignof(char *)) ||
           !span(node->name_extents,names,sizeof(size_t),alignof(size_t))))return fail();
        // count_phandle consumes each declared specifier before the get loop.
        // Missing native provenance remains unavailable, never a fake count0.
        for(size_t i=0;i<n;++i) {
            const auto &spec=node->clocks[i];
            if(!spec.provider || !spec.provider->lifetime || spec.argument_count!=spec.provider->clock_cells ||
               (spec.argument_count && !span(spec.arguments,spec.argument_count,4,4)))return fail();
        }
    } else if(input.node_state!=ClockPropertyState::Absent || input.node)return fail();
    input.lifetime->retain();fields_owner.retain();if(node)node->lifetime->retain();
    void *memory=allocate(sizeof(GmuList),alignof(GmuList));if(!memory)return fail();
    gmu_list_=new(memory) GmuList(n,startup,hub,state);auto &list=*gmu_list_;
    if(n) {
        list.acquired=static_cast<Consumer **>(allocate(n*sizeof(Consumer *),alignof(Consumer *)));
        list.rates=static_cast<ActualClockRateConsumer **>(allocate(n*sizeof(ActualClockRateConsumer *),alignof(ActualClockRateConsumer *)));
        list.lifecycle=static_cast<NativeCcfPrepareNode **>(allocate(n*sizeof(NativeCcfPrepareNode *),alignof(NativeCcfPrepareNode *)));
        list.entries=static_cast<NativeGmuClockEntry *>(allocate(n*sizeof(NativeGmuClockEntry),alignof(NativeGmuClockEntry)));
        list.slots=static_cast<NativeCcfBulkSlot *>(allocate(n*sizeof(NativeCcfBulkSlot),alignof(NativeCcfBulkSlot)));
        if(!list.acquired || !list.rates || !list.lifecycle || !list.entries || !list.slots)return fail();
        list.bulk.slots=list.slots;
    }
    for(size_t i=0;i<n;++i) {
        NativeClockRegistrationName id{},owned{};
        if(i<node->name_count)id={node->clock_names[i],node->name_extents[i]};
        // of_property_read_string_index leaves an absent name NULL. A missing
        // extent for an actually supplied string is not silently made absent.
        if((id.bytes && !NativeClockFirmwareNamespace::text(id.bytes,id.extent)) ||
           (!id.bytes && id.extent) || !copyName(id,false,owned))return fail();
        const auto got=firmware_.provider(node->clocks[i]); // Indexed of_clk_get, NO clkdev fallback.
        if(!got.returned)return fail();
        if(got.source_status) {
            list_result_.assessment=ClockConsumerListAssessment::SourceErrorRetained;
            list_result_.source_return_available=true;list_result_.source_return=got.source_status;return fail();
        }
        if(!createConsumer(got.hardware,*node,list.acquired[i]))return fail();
        if(auto *consumer=list.acquired[i]) {list.rates[i]=&consumer->rate;list.lifecycle[i]=consumer->lifecycle;}
        ::new(static_cast<void *>(list.entries+i)) NativeGmuClockEntry(owned.bytes,owned.extent,&list.rates[i],&list.lifecycle[i]);
        ::new(static_cast<void *>(list.slots+i)) NativeCcfBulkSlot(registry_.framework_.prepare_gate,registry_.framework_.enable_gate,&list.lifecycle[i]);
        ++list_result_.entries_returned;
    }
    if(!qdss) {
        const char apb[]="apb_pclk";
        for(size_t i=0;i<n;++i) {
            // Same immutable name bytes were copied above. Read them via the
            // native source metadata; never dereference a source-missing name.
            if(i>=node->name_count || !node->clock_names[i])return fail();
            if(NativeClockFirmwareNamespace::equal(node->clock_names[i],node->name_extents[i],apb,sizeof(apb))) {
                list.rates[i]=nullptr;list.lifecycle[i]=nullptr;break; // First only; acquired consumer stays retained.
            }
        }
    }
    list.count=static_cast<int32_t>(n);list.published=true;
    list_result_.assessment=ClockConsumerListAssessment::ListPublished;
    list_result_.source_return_available=true;list_result_.source_return=static_cast<int32_t>(n);return unlock();
}
// Source devm_clk_bulk_get_all -> of_clk_get(index), not named clk_get or
// SMMU's get/round/set initialization. Retain actual consumer and core counts.
struct NativeClockRoot::IccList {
    Consumer *acquired=nullptr,*nodeClockConsumer=nullptr;NativeCcfPrepareNode *lifecycle=nullptr;
    const NativeClockFirmwareNode *source=nullptr;bool nodeAttempted=false;
    ZornGen7Icc::NativeIccClock *nodeClock=nullptr;
    NativeCcfBulkSlot slot;int32_t count=0;bool published=false;
    ActualCcfBulkFields bulk;
    IccList(IORecursiveLock *prepare,IOSimpleLock *enable):
        slot(prepare,enable,&lifecycle),bulk{&count,&slot,1}{}
    static void *operator new(size_t,void *p) noexcept{return p;}
};
const ActualCcfBulkFields *NativeClockRoot::iccBulkFields() const
{return icc_list_ && icc_list_->published?&icc_list_->bulk:nullptr;}
ClockConsumerListResult NativeClockRoot::buildIccList(const NativeClockFirmwareConsumer &input,
    IORecursiveLock *startup,OSObject &owner)
{
    if(!NativeClockFirmwareNamespace::normal() || !startup || !IORecursiveLockHaveLock(startup) ||
       !registry_.framework_.prepare_gate || !registry_.framework_.enable_gate)return {};
    auto *gate=registry_.framework_.prepare_gate;IORecursiveLockLock(gate);
    auto finish=[&]{const auto r=icc_list_result_;IORecursiveLockUnlock(gate);return r;};
    if(icc_list_attempted_)return finish();icc_list_attempted_=true;
    auto fail=[&]{stopped_=true;return finish();};
    if(stopped_ || registry_.stopped_ || registry_.pending_ || input.node_state!=ClockPropertyState::Present ||
       !input.node || !input.lifetime || !input.node->lifetime)return fail();
    const auto &node=*input.node;
    if(node.clocks_state!=ClockPropertyState::Present || node.clock_count!=1 || node.name_count!=1 ||
       !span(node.clocks,1,sizeof(*node.clocks),alignof(NativeClockFirmwareSpecifier)) ||
       !span(node.clock_names,1,sizeof(char *),alignof(char *)) || !span(node.name_extents,1,sizeof(size_t),alignof(size_t)) ||
       !NativeClockFirmwareNamespace::equal(node.clock_names[0],node.name_extents[0],"gcc_ddrss_ubwcp_clk",sizeof("gcc_ddrss_ubwcp_clk")) ||
       !NativeClockFirmwareNamespace::text(node.full_name,node.full_name_extent))return fail();
    const auto &spec=node.clocks[0];
    if(!spec.provider || !spec.provider->lifetime || spec.provider->clock_cells!=1 || spec.argument_count!=1 ||
       !span(spec.arguments,1,sizeof(uint32_t),alignof(uint32_t)) || spec.arguments[0]!=13)return fail();
    input.lifetime->retain();node.lifetime->retain();spec.provider->lifetime->retain();owner.retain();
    void *memory=allocate(sizeof(IccList),alignof(IccList));if(!memory)return fail();
    icc_list_=new(memory) IccList(gate,registry_.framework_.enable_gate);auto &list=*icc_list_;
    const auto got=firmware_.provider(spec); // Exact indexed positive provider observation.
    if(!got.returned)return fail();
    if(got.source_status){icc_list_result_.assessment=ClockConsumerListAssessment::SourceErrorRetained;
        icc_list_result_.source_return_available=true;icc_list_result_.source_return=got.source_status;return fail();}
    if(!got.hardware || !actualCoreReady(*got.hardware,"gcc_cpuss_ubwcp_clk_src",sizeof("gcc_cpuss_ubwcp_clk_src"),NativeRateOps::MiCodeGccCpussUbwcpRcg2) ||
       !createConsumer(got.hardware,node,list.acquired) || !list.acquired || !list.acquired->lifecycle)return fail();
    list.source=&node;list.lifecycle=list.acquired->lifecycle;list.count=1;list.published=true;
    icc_list_result_.entries_returned=1;icc_list_result_.assessment=ClockConsumerListAssessment::ListPublished;
    icc_list_result_.source_return_available=true;icc_list_result_.source_return=1;return finish();
    // CPU consumer construction only. No rate/get/prepare/enable/QoS/vote invoked.
}
ZornGen7Icc::NativeIccClock *NativeClockRoot::buildIccNodeClock(const NativeClockFirmwareConsumer &input,
    IORecursiveLock *startup,OSObject &owner)
{
    if(!NativeClockFirmwareNamespace::normal() || !startup || !IORecursiveLockHaveLock(startup) ||
       !registry_.framework_.prepare_gate || !registry_.framework_.enable_gate)return nullptr;
    auto *gate=registry_.framework_.prepare_gate;IORecursiveLockLock(gate);
    auto finish=[&](ZornGen7Icc::NativeIccClock *p){IORecursiveLockUnlock(gate);return p;};
    if(stopped_ || registry_.stopped_ || registry_.pending_ || !icc_list_ || !icc_list_->published || icc_list_->nodeAttempted)return finish(nullptr);
    auto &list=*icc_list_;list.nodeAttempted=true;
    auto fail=[&]{stopped_=true;return finish(nullptr);};
    if(input.node!=list.source || !input.lifetime || input.node_state!=ClockPropertyState::Present ||
       !input.node || !input.node->lifetime || input.node->name_count!=1 || !input.node->clock_names || !input.node->name_extents)return fail();
    const NativeClockRegistrationName name{input.node->clock_names[0],input.node->name_extents[0]};
    if(!NativeClockFirmwareNamespace::equal(name.bytes,name.extent,"gcc_ddrss_ubwcp_clk",sizeof("gcc_ddrss_ubwcp_clk")))return fail();
    input.lifetime->retain();owner.retain();
    const auto got=firmware_.lookup(&input,name,-1); // Source qn devm_clk_get, distinct from indexed bulk-get.
    if(!got.returned || got.source_status || !got.hardware ||
       !actualCoreReady(*got.hardware,"gcc_cpuss_ubwcp_clk_src",sizeof("gcc_cpuss_ubwcp_clk_src"),NativeRateOps::MiCodeGccCpussUbwcpRcg2) ||
       !createConsumer(got.hardware,*input.node,list.nodeClockConsumer) || !list.nodeClockConsumer ||
       list.nodeClockConsumer==list.acquired || !list.nodeClockConsumer->lifecycle)return fail();
    void *memory=allocate(sizeof(ZornGen7Icc::NativeIccClock),alignof(ZornGen7Icc::NativeIccClock));if(!memory)return fail();
    list.nodeClock=::new(memory)ZornGen7Icc::NativeIccClock(list.nodeClockConsumer->rate,registry_.framework_,&list.nodeClockConsumer->lifecycle);
    return finish(list.nodeClock); // Actual separate consumer/field binding only; no get-rate/set/enable.
}
// Separate controller acquisition: arm_smmu_init_clocks uses each actual
// clock-name (not GMU indexed lookup/filtering). All acquired consumers and
// partial round/set effects stay owned on first error or unknown lower result.
struct NativeClockRoot::ControllerList {
    int32_t count=0;bool published=false;
    Consumer **acquired=nullptr;NativeCcfPrepareNode **lifecycle=nullptr;
    NativeCcfBulkSlot *slots=nullptr;ActualCcfBulkFields bulk;
    explicit ControllerList(size_t n):bulk{&count,nullptr,n}{}
    static void *operator new(size_t,void *p) noexcept{return p;}
};
const ActualCcfBulkFields *NativeClockRoot::smmuBulkFields() const
{return smmu_list_ && smmu_list_->published?&smmu_list_->bulk:nullptr;}
ControllerClockListResult NativeClockRoot::buildSmmuList(const NativeClockFirmwareConsumer &input,
    IORecursiveLock *startup,OSObject &owner)
{
    if(!NativeClockFirmwareNamespace::normal() || !startup || !IORecursiveLockHaveLock(startup) ||
       !registry_.framework_.prepare_gate || !registry_.framework_.enable_gate)return {};
    IORecursiveLockLock(registry_.framework_.prepare_gate);
    auto finish=[&] {const auto r=smmu_list_result_;IORecursiveLockUnlock(registry_.framework_.prepare_gate);return r;};
    if(smmu_list_attempted_)return finish();smmu_list_attempted_=true;
    auto fail=[&] {
        stopped_=true;
        if(result_.source_return_available && result_.source_return==-12) {
            smmu_list_result_.assessment=ClockConsumerListAssessment::NativeAllocationRefused;
            smmu_list_result_.source_return_available=true;smmu_list_result_.source_return=-12;
        }
        return finish();
    };
    result_={};
    if(stopped_ || registry_.stopped_ || registry_.pending_ ||
       input.node_state!=ClockPropertyState::Present || !input.node || !input.lifetime ||
       !input.node->lifetime || input.node->clocks_state!=ClockPropertyState::Present)return fail();
    const auto &node=*input.node;const size_t n=node.name_count;
    if(n>INT32_MAX || n!=node.clock_count ||
       (n && (!span(node.clock_names,n,sizeof(char *),alignof(char *)) ||
        !span(node.name_extents,n,sizeof(size_t),alignof(size_t)) ||
        !span(node.clocks,n,sizeof(*node.clocks),alignof(NativeClockFirmwareSpecifier)))))return fail();
    input.lifetime->retain();node.lifetime->retain();owner.retain();
    void *memory=allocate(sizeof(ControllerList),alignof(ControllerList));if(!memory)return fail();
    smmu_list_=new(memory) ControllerList(n);auto &list=*smmu_list_;
    if(n) {
        list.acquired=static_cast<Consumer **>(allocate(n*sizeof(Consumer *),alignof(Consumer *)));
        list.lifecycle=static_cast<NativeCcfPrepareNode **>(allocate(n*sizeof(NativeCcfPrepareNode *),alignof(NativeCcfPrepareNode *)));
        list.slots=static_cast<NativeCcfBulkSlot *>(allocate(n*sizeof(NativeCcfBulkSlot),alignof(NativeCcfBulkSlot)));
        if(!list.acquired || !list.lifecycle || !list.slots)return fail();list.bulk.slots=list.slots;
    }
    for(size_t i=0;i<n;++i) {
        const NativeClockRegistrationName id{node.clock_names[i],node.name_extents[i]};
        if(!NativeClockFirmwareNamespace::text(id.bytes,id.extent))return fail();
        const auto got=firmware_.lookup(&input,id,-1);
        if(!got.returned)return fail();
        if(got.source_status) {
            smmu_list_result_.assessment=ClockConsumerListAssessment::SourceErrorRetained;
            smmu_list_result_.source_return_available=true;smmu_list_result_.source_return=got.source_status;return fail();
        }
        if(!createConsumer(got.hardware,node,list.acquired[i]))return fail();
        ++smmu_list_result_.acquired;
        auto *consumer=list.acquired[i];uint64_t rate=0;Core *core=nullptr;
        if(consumer) {
            for(auto *p=cores_;p;p=p->next)if(&p->node==consumer->core){core=p;break;}
            if(!core || core->references<=0 || core->hardware.core_!=consumer->core)return fail();
            // Exact four retained controller clocks have no NOCACHE flag.
            // A different source variant needs real recalc, never cached success.
            if(core->flags&(uint64_t(1)<<6))return fail();
            rate=(!core->num_parents || core->parent)?core->rate:0;
            list.lifecycle[i]=consumer->lifecycle;
        }
        ++smmu_list_result_.rate_queries;
        if(!rate) {
            if(core) {
                smmu_list_result_.round=core->round.roundActual(1000);
                const auto &round=smmu_list_result_.round;
                if(!round.source_return_available)return fail();
                if(round.source_return) {
                    smmu_list_result_.assessment=ClockConsumerListAssessment::SourceErrorRetained;
                    smmu_list_result_.source_return_available=true;smmu_list_result_.source_return=round.source_return;return fail();
                }
                if(round.assessment!=ClockRoundAssessment::SourceReturned || !round.rounded_rate_available)return fail();
                NativeCcfSetRate setter(consumer->rate,registry_.framework_);
                smmu_list_result_.set=setter.setRateActual(round.rounded_rate);
                if(!smmu_list_result_.set.source_return_available)return fail();
                if(smmu_list_result_.set.source_return) {
                    smmu_list_result_.assessment=ClockConsumerListAssessment::SourceErrorRetained;
                    smmu_list_result_.source_return_available=true;smmu_list_result_.source_return=smmu_list_result_.set.source_return;return fail();
                }
                if(smmu_list_result_.set.assessment!=RateApplicationAssessment::SourceReturned)return fail();
            }
            // Genuine NULL clk follows original get/round/set NULL no-op;
            // it is not a manufactured successful provider or rate.
            ++smmu_list_result_.initialized;
        }
        ::new(static_cast<void *>(list.slots+i)) NativeCcfBulkSlot(
            registry_.framework_.prepare_gate,registry_.framework_.enable_gate,&list.lifecycle[i]);
    }
    list.count=static_cast<int32_t>(n);list.published=true;
    smmu_list_result_.assessment=ClockConsumerListAssessment::ListPublished;
    smmu_list_result_.source_return_available=true;smmu_list_result_.source_return=0;return finish();
}
static_assert(sizeof(unsigned long)==8 && sizeof(uint8_t)==1 && sizeof(int32_t)==4,"Actual source LP64/u8 parent-count/ref widths");
}
