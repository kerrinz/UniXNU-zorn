/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCcfPrepare.h"
namespace ZornGen7Clock {
NativeCcfPrepareNode::NativeCcfPrepareNode(const ActualCcfPrepareFields &fields,NativePrepareOps ops,
    const ActualPllPrepareBinding *pll,const ZornGen7Rpmh::ActualClockVddFields *vdd,const ActualNativeAtomicBindings &atomic,const ActualRpmhXoBinding *rpmh):
    fields_(fields),ops_(ops),pll_(pll),vdd_(vdd),atomic_(atomic),rpmh_(rpmh){}
bool NativeCcfPrepareNode::smmuBranch(bool require_parent) const
{
    auto cell=[](const volatile void *p,size_t width) {
        const uintptr_t at=reinterpret_cast<uintptr_t>(p);
        return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);
    };
    const auto *binding=atomic_.gcc;
    const auto *source=binding?smmuClockBranchData(binding->source):nullptr;
    const auto &f=fields_;
    if (ops_!=NativePrepareOps::MiCodeGpuSmmuBranch2 || !source ||
        !vdd_ || !cell(vdd_->rate_max,8) || *vdd_->rate_max ||
        !cell(f.parent,8) || !cell(f.num_parents,1) || !cell(f.flags,8) ||
        __atomic_load_n(f.num_parents,__ATOMIC_RELAXED)!=source->parent_count ||
        __atomic_load_n(f.flags,__ATOMIC_RELAXED)!=source->flags) return false;
    const auto *parent=*f.parent;
    if (!source->parent_count) return !parent;
    return parent?parent->ops_==NativePrepareOps::MiCodePineappleHubDivNoPrepare:!require_parent;
}
bool NativeCcfPrepareNode::auxBranch() const
{
    const auto *binding=atomic_.gcc;const auto *source=binding?gmuAuxClockBranchData(binding->source):nullptr;
    auto cell=[](const volatile void *p,size_t width) {const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);};
    if(!source || ops_!=(source->prepare_vdd?NativePrepareOps::MiCodePineappleCxoBranch2:NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare) ||
       !cell(fields_.parent,8) || *fields_.parent || !cell(fields_.num_parents,1) || *fields_.num_parents ||
       !cell(fields_.flags,8) || *fields_.flags!=source->flags)return false;
    return source->prepare_vdd?(vdd_ && cell(vdd_->rate_max,8) && !*vdd_->rate_max):vdd_==nullptr;
}
NativeCcfPrepare::NativeCcfPrepare(IORecursiveLock *gate,NativeCcfPrepareNode *const *root):gate_(gate),root_(root){}
bool NativeCcfPrepare::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
NativeCcfPrepare::Step NativeCcfPrepare::callback(NativeCcfPrepareNode &node)
{
    switch (node.ops_) {
    case NativePrepareOps::MiCodePineappleXoPadRpmh:
    case NativePrepareOps::MiCodePineappleXoPadAoRpmh: {
        const auto *binding=node.rpmh_;
        if(!binding || !binding->pair || binding->active_only!=(node.ops_==NativePrepareOps::MiCodePineappleXoPadAoRpmh))break;
        const auto step=binding->pair->changeWithActualHeldGate(gate_,binding->active_only,true);
        if(!step.source_return_available){result_.assessment=CcfPrepareAssessment::NativeCallbackUnavailable;return {};}
        return {true,step.source_return};
    }
    case NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare:return {true,0}; // Exact NULL provider prepare.

    case NativePrepareOps::MiCodePineapplePll0LucidOle:
    case NativePrepareOps::MiCodePineapplePll1LucidOle: {
        const auto *binding=node.pll_;const auto *p=node.atomic_.pll;const auto *v=node.vdd_;
        if (!binding || !p || binding->atomic!=p || p->source!=(node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle?PllEnableSource::MiCodeD9e81e6PineapplePll0:PllEnableSource::MiCodeD9e81e6PineapplePll1) ||
            binding->fields.flags!=p->flags || !v || v->ccf_prepare_lock!=gate_ ||
            !node.fields_.actual_current_rate || v->actual_current_ccf_rate!=node.fields_.actual_current_rate) break;
        GmuPll1Prepare fresh(p->controller,p->vote,binding->fields,*v,p->source);
        result_.pll=fresh.prepareWithActualHeldGate(gate_);
        if (!result_.pll.source_return_available) {result_.assessment=CcfPrepareAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.pll.source_return};
    }
    case NativePrepareOps::MiCodePineappleGmuRcg2Vdd:
    case NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd:
    case NativePrepareOps::MiCodePineappleHubRcg2Vdd:
    case NativePrepareOps::MiCodeGccGpuGpll0MainVdd:
    case NativePrepareOps::MiCodeGccGpuGpll0DivVdd:
    case NativePrepareOps::MiCodeGccFixedLucidOleAoVdd:
    case NativePrepareOps::MiCodeGccFixedGpll0Vdd:
    case NativePrepareOps::MiCodePineappleCxoBranch2:
    case NativePrepareOps::MiCodeGpuSmmuBranch2: {
        const auto *v=node.vdd_;
        if (!v || v->ccf_prepare_lock!=gate_ || !node.fields_.actual_current_rate || v->actual_current_ccf_rate!=node.fields_.actual_current_rate) break;
        ZornGen7Rpmh::ClockVddPrepare fresh(*v);result_.vdd=fresh.prepareWithActualHeldGate(gate_);
        if (!result_.vdd.forward_return_available) {result_.assessment=CcfPrepareAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.vdd.forward_return};
    }
    case NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare:
        if(!node.auxBranch())break;return {true,0}; // Exact NULL prepare callback.
    case NativePrepareOps::MiCodePineappleCxGmuAonNoPrepare:
    case NativePrepareOps::MiCodeRegisteredFixedRateNoPrepare:
    case NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare:
    case NativePrepareOps::MiCodePineappleHubDivNoPrepare:
    case NativePrepareOps::MiCodePineappleHubAonNoPrepare:
    case NativePrepareOps::MiCodePineappleHubIntNoPrepare:
        return {true,0}; // Exact registered source ops has no prepare,NOT unknown provider success.
    case NativePrepareOps::Unknown:break;
    }
    result_.assessment=CcfPrepareAssessment::NeedsActualPrepareOperation;return {};
}
static_assert(__is_trivially_destructible(GmuPll1Prepare) && __is_trivially_destructible(ZornGen7Rpmh::ClockVddPrepare),"Only synchronous wrappers end at call return;actual rail IRQ requests remain persistently owned");
bool NativeCcfPrepare::protectNode(NativeCcfPrepareNode *node)
{
    if (!node) return true;
    if (node->protecting_ || !cell(node->fields_.protect_count,4)) return false;
    node->protecting_=true;const auto &f=node->fields_;
    const uint32_t count=__atomic_load_n(f.protect_count,__ATOMIC_RELAXED);
    if (count==0) {
        if (!cell(f.parent,8) || !protectNode(*f.parent)) {node->protecting_=false;return false;}
    }
    __atomic_store_n(f.protect_count,count+1u,__ATOMIC_RELAXED);node->protecting_=false;return true;
}
NativeCcfPrepare::Step NativeCcfPrepare::prepareNode(NativeCcfPrepareNode *node)
{
    if (!node) return {true,0}; // Observed source NULL parent/root,not a missing cell.
    if (node->visiting_ || !cell(node->fields_.prepare_count,4)) return {};
    node->visiting_=true;const auto &f=node->fields_;
    auto finish=[&](Step step) {node->visiting_=false;return step;};
    const uint32_t count=__atomic_load_n(f.prepare_count,__ATOMIC_RELAXED);
    if (count==0) {
        if (!cell(f.rpm_enabled,1)) return finish({});
        if (__atomic_load_n(f.rpm_enabled,__ATOMIC_RELAXED)) {
            result_.assessment=CcfPrepareAssessment::NeedsActualRuntimePm;return finish({});
        }
        if (!cell(f.parent,8) || ((node->ops_==NativePrepareOps::MiCodeGpuSmmuBranch2 && !node->smmuBranch(true)) ||
            ((node->ops_==NativePrepareOps::MiCodePineappleCxoBranch2 || node->ops_==NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare) && !node->auxBranch()))) return finish({});
        const Step parent=prepareNode(*f.parent);if (!parent.available || parent.raw) return finish(parent);
        const Step own=callback(*node);if (!own.available || own.raw) return finish(own);
    }
    __atomic_store_n(f.prepare_count,count+1u,__ATOMIC_RELAXED); // Original u32 reference charge,not prepared HW proof.
    if (!cell(f.flags,8)) return finish({});
    if ((__atomic_load_n(f.flags,__ATOMIC_RELAXED)&1u) && !protectNode(node)) return finish({}); // Exact CLK_SET_RATE_GATE bit0.
    return finish({true,0});
}
CcfPrepareResult NativeCcfPrepare::prepareActual()
{
    if (attempted_) return result_;attempted_=true;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=CcfPrepareAssessment::IrqContextUnavailable;return result_;}
    if (!gate_ || !cell(root_,8)) return result_;
    IORecursiveLockLock(gate_);const Step step=prepareNode(*root_);
    if (step.available) {result_.assessment=CcfPrepareAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=step.raw;}
    const CcfPrepareResult saved=result_;IORecursiveLockUnlock(gate_);return saved;
}
static_assert(sizeof(unsigned int)==4 && sizeof(unsigned long)==8,"Actual source LP64 CCF widths");
}
