/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCcfUnprepare.h"
namespace ZornGen7Clock {
NativeCcfUnprepare::NativeCcfUnprepare(IORecursiveLock *gate,NativeCcfPrepareNode *const *root):gate_(gate),root_(root){}
bool NativeCcfUnprepare::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeCcfUnprepare::unprotectNode(NativeCcfPrepareNode *node)
{
    if (!node) return true;if (node->protecting_ || !cell(node->fields_.protect_count,4)) return false;node->protecting_=true;
    auto done=[&](bool value) {node->protecting_=false;return value;};const auto &f=node->fields_;const uint32_t count=__atomic_load_n(f.protect_count,__ATOMIC_RELAXED);
    if (!count) return done(true);const uint32_t next=count-1u;__atomic_store_n(f.protect_count,next,__ATOMIC_RELAXED);
    if (next) return done(true);if (!cell(f.parent,8)) return done(false);return done(unprotectNode(*f.parent));
}
bool NativeCcfUnprepare::callback(NativeCcfPrepareNode &node)
{
    if(node.ops_==NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare)return true;
    if(node.ops_==NativePrepareOps::MiCodePineappleXoPadRpmh || node.ops_==NativePrepareOps::MiCodePineappleXoPadAoRpmh) {
        const auto *binding=node.rpmh_;
        if(!binding || !binding->pair || binding->active_only!=(node.ops_==NativePrepareOps::MiCodePineappleXoPadAoRpmh))return false;
        const auto step=binding->pair->changeWithActualHeldGate(gate_,binding->active_only,false);
        // Original clk_rpmh_unprepare is void, including a known send error.
        // The real pair retains that raw error; an unknown outcome is not a returned void callback.
        return step.source_return_available;
    }
    if ((node.ops_==NativePrepareOps::MiCodePineapplePll1LucidOle || node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle)) {
        const auto *p=node.atomic_.pll;
        if (!node.pll_ || !p || node.pll_->atomic!=p || p->source!=(node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle?PllEnableSource::MiCodeD9e81e6PineapplePll0:PllEnableSource::MiCodeD9e81e6PineapplePll1) ||
            p->flags!=node.pll_->fields.flags) {result_.assessment=CcfUnprepareAssessment::NativeCallbackUnavailable;return false;}
        GmuPll1Disable fresh(p->controller,p->vote,p->flags,p->source);result_.pll=fresh.unprepareWithActualHeldGate(gate_);
        if (!result_.pll.source_void_returned) {result_.assessment=CcfUnprepareAssessment::NativeCallbackUnavailable;return false;}
    }
    if ((node.ops_==NativePrepareOps::MiCodePineapplePll1LucidOle || node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle) || node.ops_==NativePrepareOps::MiCodePineappleGmuRcg2Vdd || node.ops_==NativePrepareOps::MiCodePineappleHubRcg2Vdd || node.ops_==NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd || node.ops_==NativePrepareOps::MiCodeGccGpuGpll0MainVdd || node.ops_==NativePrepareOps::MiCodeGccGpuGpll0DivVdd || node.ops_==NativePrepareOps::MiCodeGccFixedGpll0Vdd || node.ops_==NativePrepareOps::MiCodeGccFixedLucidOleAoVdd || node.ops_==NativePrepareOps::MiCodeGpuSmmuBranch2 || node.ops_==NativePrepareOps::MiCodePineappleCxoBranch2) {
        const auto *v=node.vdd_;
        if ((node.ops_==NativePrepareOps::MiCodeGpuSmmuBranch2 && !node.smmuBranch(true)) ||
            (node.ops_==NativePrepareOps::MiCodePineappleCxoBranch2 && !node.auxBranch()) ||
            !v || v->ccf_prepare_lock!=gate_ || !node.fields_.actual_current_rate ||
            v->actual_current_ccf_rate!=node.fields_.actual_current_rate) {result_.assessment=CcfUnprepareAssessment::NativeCallbackUnavailable;return false;}
        ZornGen7Rpmh::ClockVddUnprepare fresh(*v);result_.vdd=fresh.unprepareWithActualHeldGate(gate_);
        if (!result_.vdd.source_void_returned) {result_.assessment=CcfUnprepareAssessment::NativeCallbackUnavailable;return false;}return true;
    }
    if(node.ops_==NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare)return node.auxBranch();
    if (node.ops_==NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare || node.ops_==NativePrepareOps::MiCodePineappleCxGmuAonNoPrepare || node.ops_==NativePrepareOps::MiCodeRegisteredFixedRateNoPrepare || node.ops_==NativePrepareOps::MiCodePineappleHubDivNoPrepare || node.ops_==NativePrepareOps::MiCodePineappleHubAonNoPrepare || node.ops_==NativePrepareOps::MiCodePineappleHubIntNoPrepare) return true;
    result_.assessment=CcfUnprepareAssessment::NativeCallbackUnavailable;return false;
}
static_assert(__is_trivially_destructible(ZornGen7Rpmh::ClockVddUnprepare),"Nonescaping synchronous unprepare wrapper performs no destructor cleanup of persistent native rail requests");
bool NativeCcfUnprepare::unprepareNode(NativeCcfPrepareNode *node)
{
    if (!node) return true;if (node->unpreparing_ || !cell(node->fields_.prepare_count,4)) return false;node->unpreparing_=true;
    auto done=[&](bool value) {node->unpreparing_=false;return value;};const auto &f=node->fields_;const uint32_t count=__atomic_load_n(f.prepare_count,__ATOMIC_RELAXED);
    if (!count) return done(true);if (!cell(f.flags,8)) return done(false);const uint64_t flags=__atomic_load_n(f.flags,__ATOMIC_RELAXED);
    if (count==1 && (flags&(uint64_t(1)<<11))) return done(true);
    if ((flags&1u) && !unprotectNode(node)) return done(false);
    const uint32_t next=count-1u;__atomic_store_n(f.prepare_count,next,__ATOMIC_RELAXED);if (next) return done(true);
    if (!cell(f.enable_count,4)) return done(false);(void)__atomic_load_n(f.enable_count,__ATOMIC_RELAXED); // Original WARN-only,not a new refusal.
    if (!callback(*node) || !cell(f.parent,8) || !unprepareNode(*f.parent)) return done(false);
    if (!cell(f.rpm_enabled,1) || __atomic_load_n(f.rpm_enabled,__ATOMIC_RELAXED)) {result_.assessment=CcfUnprepareAssessment::NeedsActualRuntimePm;return done(false);}
    return done(true); // Actual source rpm_enabled=false PM-put no-op,not physical power evidence.
}
CcfUnprepareResult NativeCcfUnprepare::unprepareActual() {return run(false);}
CcfUnprepareResult NativeCcfUnprepare::unprepareWithActualHeldGate(IORecursiveLock *gate)
{if (!gate || gate!=gate_ || !IORecursiveLockHaveLock(gate)) return {};return run(true);}
CcfUnprepareResult NativeCcfUnprepare::run(bool held)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);if ((__builtin_arm_rsr64("DAIF")&aif)!=0 || attempted_) return {};attempted_=true;
    if (!gate_ || !cell(root_,8)) return result_;if (!held) IORecursiveLockLock(gate_);
    if (unprepareNode(*root_)) {result_.assessment=CcfUnprepareAssessment::SourceVoidReturned;result_.source_void_returned=true;}
    const CcfUnprepareResult saved=result_;if (!held) IORecursiveLockUnlock(gate_);return saved;
}
}
