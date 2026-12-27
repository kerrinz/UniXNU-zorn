/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCcfDisable.h"
namespace ZornGen7Clock {
NativeCcfDisable::NativeCcfDisable(IOSimpleLock *lock,NativeCcfPrepareNode *const *root):lock_(lock),root_(root){}
bool NativeCcfDisable::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeCcfDisable::callback(NativeCcfPrepareNode &node)
{
    const auto &binding=node.atomic_;
    switch (node.ops_) {
    case NativePrepareOps::MiCodePineappleXoPadRpmh:
    case NativePrepareOps::MiCodePineappleXoPadAoRpmh:
    case NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare:return true; // Source has no atomic enable/disable callbacks.

    case NativePrepareOps::MiCodePineapplePll0LucidOle:
    case NativePrepareOps::MiCodePineapplePll1LucidOle:
    case NativePrepareOps::MiCodeGccFixedLucidOleAoVdd:
    case NativePrepareOps::MiCodeGccFixedGpll0Vdd: {
        const auto *p=binding.pll;const bool pll0=node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle;const bool gpu=pll0 || node.ops_==NativePrepareOps::MiCodePineapplePll1LucidOle;
        if (!p || (node.ops_==NativePrepareOps::MiCodeGccFixedLucidOleAoVdd?!gccAoFixedPll(p->source):p->source!=(pll0?PllEnableSource::MiCodeD9e81e6PineapplePll0:gpu?PllEnableSource::MiCodeD9e81e6PineapplePll1:PllEnableSource::MiCodeD9e81e6GccFixedGpll0)) || !cell(p->flags,1)) break;
        if (gpu && (!node.pll_ || node.pll_->atomic!=p || p->flags!=node.pll_->fields.flags)) break;
        GmuPll1Disable fresh(p->controller,p->vote,p->flags,p->source);result_.pll=fresh.disableUnderActualHeldEnableGate();
        if (!result_.pll.source_void_returned) break;return true;
    }
    case NativePrepareOps::MiCodePineappleGmuRcg2Vdd:
    case NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd:
    case NativePrepareOps::MiCodePineappleHubRcg2Vdd: {
        const auto *p=binding.rcg;
        if (!p || p->source!=(nativeRcgPrepareSource(node.ops_))) break;
        GmuRcg2Disable fresh(p->controller,p->state,p->source);result_.rcg=fresh.disableUnderActualHeldEnableGate();
        if (!result_.rcg.source_void_returned) break;return true;
    }
    case NativePrepareOps::MiCodePineappleCxoBranch2: {
        if(!node.auxBranch())break;const auto *p=binding.gcc;
        GmuAuxClockBranch fresh(p->controller,p->source,node.fields_.actual_current_rate);result_.gcc=fresh.run(false);
        if(!result_.gcc.source_void_returned)break;return true;
    }
    case NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare:return node.auxBranch(); // Source has no disable callback.
    case NativePrepareOps::MiCodeGpuSmmuBranch2: {
        if (!node.smmuBranch(true)) break;
        const auto *p=binding.gcc;
        GccGpuBranch fresh(p->controller,p->source);
        result_.gcc=fresh.disableUnderActualHeldGate();
        if (!result_.gcc.source_void_returned) break;
        return true;
    }
    case NativePrepareOps::MiCodeGccGpuGpll0MainVdd:
    case NativePrepareOps::MiCodeGccGpuGpll0DivVdd: {
        const auto *p=binding.gcc;const auto source=node.ops_==NativePrepareOps::MiCodeGccGpuGpll0MainVdd?GccGpuBranchSource::MiCodeD9e81e6Gpll0Main:GccGpuBranchSource::MiCodeD9e81e6Gpll0Div;
        if (!p || p->source!=source) break;
        GccGpuBranch fresh(p->controller,p->source);result_.gcc=fresh.disableUnderActualHeldGate();
        if (!result_.gcc.source_void_returned) break;return true;
    }
    case NativePrepareOps::MiCodePineappleCxGmuAonNoPrepare:
    case NativePrepareOps::MiCodeRegisteredFixedRateNoPrepare:
    case NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare:
    case NativePrepareOps::MiCodePineappleHubDivNoPrepare:
    case NativePrepareOps::MiCodePineappleHubAonNoPrepare:
    case NativePrepareOps::MiCodePineappleHubIntNoPrepare:return true;
    case NativePrepareOps::Unknown:break;
    }
    result_.assessment=CcfDisableAssessment::NativeCallbackUnavailable;return false;
}
static_assert(__is_trivially_destructible(GmuPll1Disable) && __is_trivially_destructible(GmuRcg2Disable) && __is_trivially_destructible(GccGpuBranch),"No destructor performs normal disable or failed-operation cleanup");
bool NativeCcfDisable::disableNode(NativeCcfPrepareNode *node)
{
    if (!node) return true;if (node->disabling_ || !cell(node->fields_.enable_count,4)) return false;node->disabling_=true;
    auto done=[&](bool value) {node->disabling_=false;return value;};const auto &f=node->fields_;const uint32_t count=__atomic_load_n(f.enable_count,__ATOMIC_RELAXED);
    if (!count) return done(true);if (count==1) {if (!cell(f.flags,8)) return done(false);if (__atomic_load_n(f.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<11)) return done(true);}
    const uint32_t next=count-1u;__atomic_store_n(f.enable_count,next,__ATOMIC_RELAXED);if (next) return done(true);
    if (!callback(*node) || !cell(f.parent,8)) return done(false);return done(disableNode(*f.parent));
}
CcfDisableResult NativeCcfDisable::disableActual()
{
    if (attempted_) return {};attempted_=true;if (!lock_ || !cell(root_,8)) return result_;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);const bool complete=disableNode(*root_);
    if (complete) {result_.assessment=CcfDisableAssessment::SourceVoidReturned;result_.source_void_returned=true;}
    const CcfDisableResult saved=result_;IOSimpleLockUnlockEnableInterrupt(lock_,prior);return saved;
}
}
