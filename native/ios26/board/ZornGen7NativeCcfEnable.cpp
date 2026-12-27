/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCcfEnable.h"
namespace ZornGen7Clock {
NativeCcfEnable::NativeCcfEnable(IOSimpleLock *lock,NativeCcfPrepareNode *const *root):lock_(lock),root_(root){}
bool NativeCcfEnable::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
NativeCcfEnable::Step NativeCcfEnable::callback(NativeCcfPrepareNode &node)
{
    const auto &binding=node.atomic_;
    switch (node.ops_) {
    case NativePrepareOps::MiCodePineappleXoPadRpmh:
    case NativePrepareOps::MiCodePineappleXoPadAoRpmh:
    case NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare:return {true,0}; // Source has no atomic enable/disable callbacks.

    case NativePrepareOps::MiCodePineapplePll0LucidOle:
    case NativePrepareOps::MiCodePineapplePll1LucidOle: {
        const auto *p=binding.pll;
        if (!node.pll_ || !p || node.pll_->atomic!=p || p->source!=(node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle?PllEnableSource::MiCodeD9e81e6PineapplePll0:PllEnableSource::MiCodeD9e81e6PineapplePll1) ||
            p->flags!=node.pll_->fields.flags || !cell(p->flags,1)) break;
        if (__atomic_load_n(p->flags,__ATOMIC_RELAXED)&(1u<<6)) return {true,0}; // Exact original public enable bypass,not missing provider success.
        GmuPll1Enable fresh(p->controller,p->vote,p->source);result_.pll=fresh.runUnderActualHeldEnableGate();
        if (!result_.pll.source_return_available) {result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.pll.source_return};
    }
    case NativePrepareOps::MiCodeGccFixedLucidOleAoVdd:
    case NativePrepareOps::MiCodeGccFixedGpll0Vdd: {
        const auto *p=binding.pll;if (!p || (node.ops_==NativePrepareOps::MiCodeGccFixedLucidOleAoVdd?!gccAoFixedPll(p->source):p->source!=PllEnableSource::MiCodeD9e81e6GccFixedGpll0) || !cell(p->flags,1)) break;
        if (__atomic_load_n(p->flags,__ATOMIC_RELAXED)&(1u<<6)) return {true,0};
        GmuPll1Enable fresh(p->controller,p->vote,p->source);result_.pll=fresh.runUnderActualHeldEnableGate();
        if (!result_.pll.source_return_available) {result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.pll.source_return};
    }
    case NativePrepareOps::MiCodePineappleGmuRcg2Vdd:
    case NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd:
    case NativePrepareOps::MiCodePineappleHubRcg2Vdd: {
        const auto *p=binding.rcg;
        if (!p || p->source!=(nativeRcgPrepareSource(node.ops_))) break;
        GmuRcg2Enable fresh(p->controller,p->state,p->source);result_.rcg=fresh.runUnderActualHeldEnableGate();
        if (!result_.rcg.source_return_available) {result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.rcg.source_return};
    }
    case NativePrepareOps::MiCodePineappleCxGmuAonNoPrepare:
    case NativePrepareOps::MiCodePineappleHubAonNoPrepare:
    case NativePrepareOps::MiCodePineappleHubIntNoPrepare: {
        const auto *p=binding.branch;
        if (!p || p->source!=(node.ops_==NativePrepareOps::MiCodePineappleHubAonNoPrepare?BranchSource::MiCodeD9e81e6PineappleHubAon:node.ops_==NativePrepareOps::MiCodePineappleHubIntNoPrepare?BranchSource::MiCodeD9e81e6PineappleHubCxInt:BranchSource::MiCodeD9e81e6PineappleCxGmu) ||
            !node.fields_.actual_current_rate || p->rate!=node.fields_.actual_current_rate || !cell(node.fields_.num_parents,1)) break;
        if (__atomic_load_n(node.fields_.num_parents,__ATOMIC_RELAXED) && (!cell(node.fields_.parent,8) || !*node.fields_.parent)) break;
        GmuBranchEnable fresh(p->controller,p->rate,p->source);result_.branch=fresh.runUnderActualHeldEnableGate();
        if (!result_.branch.source_return_available) {result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.branch.source_return};
    }
    case NativePrepareOps::MiCodePineappleCxoBranch2:
    case NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare: {
        if(!node.auxBranch())break;const auto *p=binding.gcc;
        GmuAuxClockBranch fresh(p->controller,p->source,node.fields_.actual_current_rate);result_.gcc=fresh.run(true);
        if(!result_.gcc.source_return_available){result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.gcc.source_return};
    }
    case NativePrepareOps::MiCodeGpuSmmuBranch2: {
        const auto *p=binding.gcc;
        GccGpuBranch fresh(p->controller,p->source);
        result_.gcc=fresh.enableUnderActualHeldGate(node.fields_.actual_current_rate);
        if (!result_.gcc.source_return_available) {
            result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;
            return {};
        }
        return {true,result_.gcc.source_return};
    }
    case NativePrepareOps::MiCodeGccGpuGpll0MainVdd:
    case NativePrepareOps::MiCodeGccGpuGpll0DivVdd: {
        const auto *p=binding.gcc;const auto source=node.ops_==NativePrepareOps::MiCodeGccGpuGpll0MainVdd?GccGpuBranchSource::MiCodeD9e81e6Gpll0Main:GccGpuBranchSource::MiCodeD9e81e6Gpll0Div;
        if (!p || p->source!=source) break;
        GccGpuBranch fresh(p->controller,p->source);result_.gcc=fresh.enableUnderActualHeldGate();
        if (!result_.gcc.source_return_available) {result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.gcc.source_return};
    }
    case NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare:
    case NativePrepareOps::MiCodePineappleHubDivNoPrepare:
    case NativePrepareOps::MiCodeRegisteredFixedRateNoPrepare:return {true,0}; // Exact source NULL enable callback only.
    case NativePrepareOps::Unknown:break;
    }
    result_.assessment=CcfEnableAssessment::NeedsActualEnableOperation;return {};
}
static_assert(__is_trivially_destructible(GmuPll1Enable) && __is_trivially_destructible(GmuRcg2Enable) && __is_trivially_destructible(GmuBranchEnable) && __is_trivially_destructible(GccGpuBranch),"Synchronous stack leaves perform no destructor/resource cleanup");
NativeCcfEnable::Step NativeCcfEnable::enableNode(NativeCcfPrepareNode *node)
{
    if (!node) return {true,0}; // Observed genuine NULL parent/root,not missing cell.
    const auto &f=node->fields_;
    if (!cell(f.prepare_count,4)) return {};
    if (__atomic_load_n(f.prepare_count,__ATOMIC_RELAXED)==0) return {true,-108}; // Exact pinned ESHUTDOWN.
    if (node->enabling_ || !cell(f.enable_count,4)) return {};
    node->enabling_=true;auto finish=[&](Step step) {node->enabling_=false;return step;};
    const uint32_t count=__atomic_load_n(f.enable_count,__ATOMIC_RELAXED);
    if (count==0) {
        if (!cell(f.parent,8) || (node->ops_==NativePrepareOps::MiCodeGpuSmmuBranch2 && !node->smmuBranch(true))) return finish({});
        const Step parent=enableNode(*f.parent);if (!parent.available || parent.raw) return finish(parent);
        const Step own=callback(*node);if (!own.available || own.raw) return finish(own); // Retain parent,not Linux disable cleanup.
    }
    __atomic_store_n(f.enable_count,count+1u,__ATOMIC_RELAXED);return finish({true,0});
}
CcfEnableResult NativeCcfEnable::enableActual()
{
    if (attempted_) return result_;attempted_=true;
    if (!lock_ || !cell(root_,8)) return result_;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);
    const Step step=enableNode(*root_);
    if (step.available) {result_.assessment=CcfEnableAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=step.raw;}
    const CcfEnableResult saved=result_;IOSimpleLockUnlockEnableInterrupt(lock_,prior);return saved;
}
static_assert(sizeof(unsigned int)==4,"Actual source u32 enable count width");
}
