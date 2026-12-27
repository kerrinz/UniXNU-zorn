/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeClockCoreStateInit.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
NativeClockCoreStateInit::NativeClockCoreStateInit(const ActualClockCoreInitState &s,const ActualClockParentFramework &f):state_(s),framework_(f){}
bool NativeClockCoreStateInit::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeClockCoreStateInit::read(const ZornGen7RegisterConfig::Region &r,uint32_t byte,uint32_t &value) const
{
    if (byte&3u) return false;const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if (!base || (base&3u) || word<r.source_word_origin) return false;const size_t at=size_t(word-r.source_word_origin)*4u;
    if (at>r.bytes || 4u>r.bytes-at || base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-3u) return false;
    value=OSReadLittleInt32(r.mapped,at);OSSynchronizeIO();return true;
}
bool NativeClockCoreStateInit::enabled(NativeClockRateNode &node,bool &out)
{
    const auto ops=node.recalc_.ops_;const auto &life=node.topology_.lifecycle->fields_;
    if (ops==NativeRateOps::MiCodePineappleXoPadRpmh || ops==NativeRateOps::MiCodePineappleBiTcxoFactor || ops==NativeRateOps::MiCodeRegisteredFixedRate || ops==NativeRateOps::MiCodePineappleHubReadOnlyDiv || ops==NativeRateOps::MiCodeGccGpll0PostDiv) {
        if (!cell(life.enable_count,4)) return false;out=__atomic_load_n(life.enable_count,__ATOMIC_RELAXED)!=0;return true; // Source no callback BEFORE runtime-PM.
    }
    if (!cell(life.rpm_enabled,1)) return false;
    if (__atomic_load_n(life.rpm_enabled,__ATOMIC_RELAXED)) {result_.assessment=CoreStateInitAssessment::NeedsActualRuntimePm;return false;}
    const auto &map=node.recalc_.fields_.gpucc;uint32_t value,other,byte,mask=1u;
    switch (ops) {
    case NativeRateOps::MiCodePineapplePll0LucidOle:
    case NativeRateOps::MiCodePineapplePll1LucidOle:
    case NativeRateOps::MiCodeGccFixedGpll0Ao:
    case NativeRateOps::MiCodeGccFixedGpll1Ao:
    case NativeRateOps::MiCodeGccFixedGpll3Ao:
    case NativeRateOps::MiCodeGccFixedGpll4Ao:
    case NativeRateOps::MiCodeGccFixedGpll6Ao:
    case NativeRateOps::MiCodeGccFixedGpll0:
        byte=nativePllBase(ops);
        if (!read(map,byte,value) || !read(map,byte+4u,other)) return false;out=(value&1u) && (other&1u);return true;
    case NativeRateOps::MiCodePineappleGmuRcg2:
    case NativeRateOps::MiCodeGccCpussUbwcpRcg2:
    case NativeRateOps::MiCodePineappleHubRcg2: {
        const auto *source=rcgSourceData(nativeRcgSource(ops));
        if (!source || !read(map,source->cmd,value)) return false;out=(value&(1u<<31))==0;return true;
    }
    case NativeRateOps::MiCodePineappleCxGmuAon:byte=0x913cu;break;
    case NativeRateOps::MiCodePineappleHubAon:byte=0x93e8u;break;
    case NativeRateOps::MiCodePineappleHubCxInt:byte=0x9148u;break;
    case NativeRateOps::MiCodeGccGpuGpll0Main:byte=0x52000u;mask=1u<<15;break;
    case NativeRateOps::MiCodeGccGpuGpll0Div:byte=0x52000u;mask=1u<<16;break;
    case NativeRateOps::MiCodePineappleCxoBranch2:
    case NativeRateOps::MiCodeGccDdrssGpuAxiAon: {
        auto *lifecycle=node.topology_.lifecycle;if(!lifecycle->auxBranch())return false;
        const auto *source=gmuAuxClockBranchData(lifecycle->atomic_.gcc->source);byte=source->byte;break;
    }
    case NativeRateOps::MiCodeGpuSmmuBranch2: {
        const auto *binding=node.topology_.lifecycle->atomic_.gcc;
        const auto *source=binding?smmuClockBranchData(binding->source):nullptr;
        if (!source) return false;
        byte=source->byte;
        break;
    }
    case NativeRateOps::MiCodePineappleXoPadRpmh:
    case NativeRateOps::MiCodePineappleBiTcxoFactor:
    case NativeRateOps::MiCodeRegisteredFixedRate:
    case NativeRateOps::MiCodePineappleHubReadOnlyDiv:
    case NativeRateOps::MiCodeGccGpll0PostDiv:
    case NativeRateOps::Unknown:return false;
    }
    if (!read(map,byte,value)) return false;out=(value&mask)!=0;return true; // Exact source branches' noninverted static metadata;not HALT/ready.
}
namespace {
bool sourceMetadataKnown(NativeRateOps ops)
{
    switch (ops) {
    case NativeRateOps::MiCodePineappleGmuRcg2:case NativeRateOps::MiCodePineapplePll0LucidOle:case NativeRateOps::MiCodePineapplePll1LucidOle:
    case NativeRateOps::MiCodePineappleCxGmuAon:case NativeRateOps::MiCodeRegisteredFixedRate:
    case NativeRateOps::MiCodeGccCpussUbwcpRcg2:
    case NativeRateOps::MiCodePineappleHubRcg2:case NativeRateOps::MiCodePineappleHubReadOnlyDiv:
    case NativeRateOps::MiCodePineappleHubAon:case NativeRateOps::MiCodePineappleHubCxInt:
    case NativeRateOps::MiCodeGccGpuGpll0Main:case NativeRateOps::MiCodeGccGpuGpll0Div:
    case NativeRateOps::MiCodeGccFixedGpll0Ao:
    case NativeRateOps::MiCodeGccFixedGpll1Ao:
    case NativeRateOps::MiCodeGccFixedGpll3Ao:
    case NativeRateOps::MiCodeGccFixedGpll4Ao:
    case NativeRateOps::MiCodeGccFixedGpll6Ao:
    case NativeRateOps::MiCodeGccFixedGpll0:case NativeRateOps::MiCodeGccGpll0PostDiv:case NativeRateOps::MiCodeGpuSmmuBranch2:case NativeRateOps::MiCodePineappleCxoBranch2:case NativeRateOps::MiCodeGccDdrssGpuAxiAon:case NativeRateOps::MiCodePineappleXoPadRpmh:case NativeRateOps::MiCodePineappleBiTcxoFactor:return true;
    case NativeRateOps::Unknown:return false;
    }
    return false;
}
}
bool NativeClockCoreStateInit::duty(NativeClockRateNode &node,const DutyPath *path)
{
    if (node.fields_.prepare_gate!=framework_.prepare_gate || node.recalc_.fields_.prepare_gate!=framework_.prepare_gate) return false;
    for (auto *p=path;p;p=p->previous) if (p->core==&node) return false;
    const auto *m=node.metadata_;if (!m || !sourceMetadataKnown(node.recalc_.ops_) || !cell(m->duty_num,4) || !cell(m->duty_den,4)) return false;
    const bool rcg=nativeRcg(node.recalc_.ops_);
    if (!rcg) { // These exact other registered source ops have no get_duty_cycle.
        if (!cell(node.fields_.parent,8)) return false;auto *parent=*node.fields_.parent;
        if (parent) {
            if (!cell(node.fields_.flags,8)) return false;
            if (__atomic_load_n(node.fields_.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<13)) {
                const DutyPath here{&node,path};if (!duty(*parent,&here)) return false;
                const auto *p=parent->metadata_; // Actually computed parent cache,not a supplied provider result.
                __atomic_store_n(m->duty_num,__atomic_load_n(p->duty_num,__ATOMIC_RELAXED),__ATOMIC_RELAXED);
                __atomic_store_n(m->duty_den,__atomic_load_n(p->duty_den,__ATOMIC_RELAXED),__ATOMIC_RELAXED);return true;
            }
        }
    }
    // Exact RCG MND0 callback returns source1/2 BEFORE register consumption;
    // NULL callback/no parent-forward path resets same source metadata ratio.
    // This is not measured waveform,chosen K80 duty or setter/clock rights.
    __atomic_store_n(m->duty_num,1u,__ATOMIC_RELAXED);__atomic_store_n(m->duty_den,2u,__ATOMIC_RELAXED);return true;
}
bool NativeClockCoreStateInit::accuracy(NativeClockRateNode &node)
{
    const auto ops=node.recalc_.ops_;const auto *m=node.metadata_;
    if (!sourceMetadataKnown(ops) || !m || !cell(m->accuracy,8)) return false;
    uint64_t accuracy;
    if (ops==NativeRateOps::MiCodeRegisteredFixedRate) {
        if (!cell(m->fixed_flags,8)) return false;
        if (!(__atomic_load_n(m->fixed_flags,__ATOMIC_RELAXED)&1u)) {
            if (!cell(m->fixed_accuracy,8)) return false;accuracy=__atomic_load_n(m->fixed_accuracy,__ATOMIC_RELAXED);
            __atomic_store_n(m->accuracy,accuracy,__ATOMIC_RELAXED);
            // All exact supported source ops have NULL get_phase:source returns0
            // without writing core->phase. Do NOT reset/fabricate its cached value.
            return true;
        }
    }
    if (!cell(node.fields_.parent,8)) return false;auto *parent=*node.fields_.parent;
    if (parent) {
        const auto *p=parent->metadata_;if (parent->fields_.prepare_gate!=framework_.prepare_gate || !p || !cell(p->accuracy,8)) return false;accuracy=__atomic_load_n(p->accuracy,__ATOMIC_RELAXED);
    } else accuracy=0; // Exact source cached metadata for observed NULL parent,not hardware-perfect accuracy proof.
    __atomic_store_n(m->accuracy,accuracy,__ATOMIC_RELAXED);
    return true; // Accuracy-only subtree refresh never modifies duty/phase.
}
bool NativeClockCoreStateInit::metadata(NativeClockRateNode &node)
{return accuracy(node) && duty(node,nullptr);}
void NativeClockCoreStateInit::lower(const ParentMigrationResult &r)
{result_.lower_return_available=r.lower_return_available;result_.lower_return=r.lower_return;}
bool NativeClockCoreStateInit::holdState(NativeClockRateNode &node,NativeCcfParentMigration &operation)
{
    if (!cell(state_.need_sync,1) || !cell(state_.boot_enabled,1)) return false;
    if (__atomic_load_n(state_.need_sync,__ATOMIC_RELAXED) || !__atomic_load_n(state_.boot_enabled,__ATOMIC_RELAXED)) return true;
    if (!cell(node.topology_.orphan,1)) return false;if (__atomic_load_n(node.topology_.orphan,__ATOMIC_RELAXED)) return true;
    if (!cell(state_.provider_has_sync_state,1)) return false;if (!__atomic_load_n(state_.provider_has_sync_state,__ATOMIC_RELAXED)) return true;
    if (!cell(node.fields_.flags,8)) return false;if (__atomic_load_n(node.fields_.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<14)) return true;
    if (!operation.prepareEnable(&node)) {result_.hold=operation.result_;lower(operation.result_);return false;}
    result_.hold=operation.result_;__atomic_store_n(state_.need_sync,true,__ATOMIC_RELAXED);result_.need_sync_published=true;return true;
}
CoreStateInitResult NativeClockCoreStateInit::initializeActual()
{
    if (attempted_) return {};attempted_=true;constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=CoreStateInitAssessment::IrqContextUnavailable;return result_;}
    if (!framework_.prepare_gate || !framework_.enable_gate || !cell(state_.core,8) || !cell(state_.boot_enabled,1)) return result_;
    IORecursiveLockLock(framework_.prepare_gate);auto finish=[&] {const auto saved=result_;IORecursiveLockUnlock(framework_.prepare_gate);return saved;};
    auto *node=*state_.core;if (!node) return finish();NativeCcfParentMigration operation(framework_);
    if (!operation.view(node) || node->recalc_.fields_.prepare_gate!=framework_.prepare_gate || node->recalc_.ops_==NativeRateOps::Unknown ||
        !cell(node->fields_.req_rate,8) || !cell(node->recalc_.fields_.rpm_enabled,1) || !cell(node->topology_.lifecycle->fields_.rpm_enabled,1) ||
        node->recalc_.fields_.rpm_enabled!=node->topology_.lifecycle->fields_.rpm_enabled) return finish();
    if (__atomic_load_n(node->recalc_.fields_.rpm_enabled,__ATOMIC_RELAXED)) {result_.assessment=CoreStateInitAssessment::NeedsActualRuntimePm;return finish();}
    if (!metadata(*node)) {result_.assessment=CoreStateInitAssessment::MetadataRetained;return finish();}
    auto *parent=*node->fields_.parent;uint64_t parent_cached=0,parent_effective=0;
    if (parent) {
        if (!operation.view(parent) || !cell(parent->fields_.rate,8) || !cell(parent->fields_.num_parents,1) || !cell(parent->fields_.parent,8)) return finish();
        parent_cached=__atomic_load_n(parent->fields_.rate,__ATOMIC_RELAXED);parent_effective=parent_cached;
        if (__atomic_load_n(parent->fields_.num_parents,__ATOMIC_RELAXED) && !*parent->fields_.parent) parent_effective=0; // Source orphan effective-rate rule,not absent provider success.
    }
    const auto ops=node->recalc_.ops_;const bool no_recalc=ops==NativeRateOps::MiCodePineappleCxGmuAon || ops==NativeRateOps::MiCodePineappleHubAon || ops==NativeRateOps::MiCodePineappleHubCxInt || ops==NativeRateOps::MiCodeGccGpuGpll0Main || ops==NativeRateOps::MiCodeGccGpuGpll0Div || ops==NativeRateOps::MiCodeGpuSmmuBranch2 || ops==NativeRateOps::MiCodePineappleCxoBranch2 || ops==NativeRateOps::MiCodeGccDdrssGpuAxiAon;
    if ((nativeRcg(ops)) && node->recalc_.fields_.prepare_count!=node->fields_.prepare_count) return finish();
    result_.recalc=node->recalc_.recalcWithActualHeldGate(framework_.prepare_gate,no_recalc?parent_cached:parent_effective);
    if (!result_.recalc.source_value_available) {result_.assessment=CoreStateInitAssessment::RecalcRetained;return finish();}
    __atomic_store_n(node->fields_.rate,result_.recalc.source_value,__ATOMIC_RELAXED);__atomic_store_n(node->fields_.req_rate,result_.recalc.source_value,__ATOMIC_RELAXED);result_.rate_and_req_published=true;
    bool boot;if (!enabled(*node,boot)) {if (result_.assessment!=CoreStateInitAssessment::NeedsActualRuntimePm) result_.assessment=CoreStateInitAssessment::BootStateRetained;return finish();}
    __atomic_store_n(state_.boot_enabled,boot,__ATOMIC_RELAXED);result_.boot_enabled_published=true;
    if (__atomic_load_n(node->fields_.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<11)) {
        if (!operation.prepareEnable(node)) {result_.critical=operation.result_;lower(operation.result_);result_.assessment=CoreStateInitAssessment::CriticalRetained;return finish();}
        result_.critical=operation.result_;
    }
    if (!holdState(*node,operation)) {result_.assessment=CoreStateInitAssessment::HoldRetained;return finish();}
    result_.assessment=CoreStateInitAssessment::RateBootAndHoldTailReturned;result_.tail_returned=true;return finish(); // NOT whole __clk_core_init or registration0.
}
static_assert(sizeof(unsigned long)==8 && sizeof(unsigned int)==4,"Actual LP64 fixed-clock flags/accuracy and duty widths");
}
