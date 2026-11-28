"""Extend the real read-only divider path; retain the old GPU source identity."""
import json
from pathlib import Path
from iris_clock_sources import replace_once as one

KINDS=('Mvs0','Mvs0c','Mvs1','Mvs1c')
def rate(k):return 'MiCodeVideo'+k+'ReadOnlyDiv'
def prep(k):return 'MiCodeVideo'+k+'DivNoPrepare'
def identity(k):return 'MiCodeD9e81e6Video'+k


def project(name,t):
    if name=='ZornGen7HubReadOnlyDivider.h':
        t=one(t,'#include "ZornGen7RegisterConfig.h"','#include "ZornGen7RegisterConfig.h"\n#include "ZornNativeReadOnlyDividerSource.h"')
        t=one(t,'const volatile bool *actual_regmap_device_runtime_pm_enabled);',
            'const volatile bool *actual_regmap_device_runtime_pm_enabled,ReadOnlyDividerSource = ReadOnlyDividerSource::MiCodeD9e81e6GpuHub);')
        t=one(t,'friend class NativeClockRound;','friend class NativeClockRoot;friend class NativeClockRound;')
        return one(t,'DividerReadResult last_{};','DividerReadResult last_{};const ReadOnlyDividerSource source_;')
    if name=='ZornGen7HubReadOnlyDivider.cpp':
        t=one(t,'const volatile bool *pm):gate_(gate),gpucc_(r),device_pm_enabled_(pm){}',
            'const volatile bool *pm,ReadOnlyDividerSource source):gate_(gate),gpucc_(r),device_pm_enabled_(pm),source_(source){}')
        return one(t,'constexpr uint32_t byte=0x942cu;',
            'const uint32_t byte=readOnlyDividerByte(source_);if(byte==UINT32_MAX)return last_;')
    if name=='ZornGen7NativeClockRound.h':
        t=one(t,'#include "ZornGen7Rcg2Source.h"','#include "ZornGen7Rcg2Source.h"\n#include "ZornNativeReadOnlyDividerSource.h"')
        t=one(t,'MiCodeVideoXoRcg2};','MiCodeVideoXoRcg2,'+','.join(rate(k) for k in KINDS)+'};')
        helpers='''constexpr ReadOnlyDividerSource nativeDividerSource(NativeRateOps s) {
    switch(s) {
    case NativeRateOps::MiCodePineappleHubReadOnlyDiv:return ReadOnlyDividerSource::MiCodeD9e81e6GpuHub;
'''+''.join('    case NativeRateOps::'+rate(k)+':return ReadOnlyDividerSource::'+identity(k)+';\n' for k in KINDS)+'''    default:return ReadOnlyDividerSource::Unknown;
    }
}
constexpr bool nativeReadOnlyDivider(NativeRateOps s) {return nativeDividerSource(s)!=ReadOnlyDividerSource::Unknown;}
constexpr bool nativeVideoDivider(NativeRateOps s) {return nativeReadOnlyDivider(s) && s!=NativeRateOps::MiCodePineappleHubReadOnlyDiv;}
'''
        return one(t,'constexpr bool nativeVideoRcg(',helpers+'constexpr bool nativeVideoRcg(')
    if name=='ZornGen7NativeCcfPrepare.h':
        return one(t,'MiCodeVideoXoRcg2Regmap\n};','MiCodeVideoXoRcg2Regmap,'+','.join(prep(k) for k in KINDS)+'\n};')
    if name in ('ZornGen7NativeClockRound.cpp','ZornGen7NativeClockRecalc.cpp'):
        old='ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv'
        assert t.count(old)==(2 if name.endswith('Round.cpp') else 1)
        t=t.replace(old,'nativeReadOnlyDivider(ops_)')
        if name.endswith('Recalc.cpp'):
            t=one(t,'if (!fits(0x942cu)) return out;const uint32_t div=(read(0x942cu)&15u)+1u;',
                'const auto byte=readOnlyDividerByte(nativeDividerSource(ops_));\n        if (!fits(byte)) return out;const uint32_t div=(read(byte)&15u)+1u;')
        return t
    if name=='ZornGen7NativeCcfSetRate.cpp':
        for expression,count in [('node->round_.ops_',3),('node.round_.ops_',1)]:
            old=expression+'==NativeRateOps::MiCodePineappleHubReadOnlyDiv';assert t.count(old)==count
            t=t.replace(old,'nativeReadOnlyDivider('+expression+')')
        return one(t,'divider->gate_!=f.prepare_gate ||',
            'divider->gate_!=f.prepare_gate || divider->source_!=nativeDividerSource(node->round_.ops_) ||')
    if name=='ZornGen7NativeClockCoreStateInit.cpp':
        t=one(t,'ops==NativeRateOps::MiCodePineappleHubReadOnlyDiv','nativeReadOnlyDivider(ops)')
        before='case NativeRateOps::MiCodePineappleHubReadOnlyDiv:';assert t.count(before)==2
        return t.replace(before,''.join('case NativeRateOps::'+rate(k)+':' for k in KINDS)+before)
    if name in ('ZornGen7NativeCcfPrepare.cpp','ZornGen7NativeCcfEnable.cpp','ZornGen7NativeCcfDisable.cpp'):
        before='    case NativePrepareOps::MiCodePineappleHubDivNoPrepare:'
        return one(t,before,''.join('    case NativePrepareOps::'+prep(k)+':\n' for k in KINDS)+before)
    if name=='ZornGen7NativeCcfUnprepare.cpp':
        before='node.ops_==NativePrepareOps::MiCodePineappleHubDivNoPrepare'
        return one(t,before,'('+before+' || '+' || '.join('node.ops_==NativePrepareOps::'+prep(k) for k in KINDS)+')')
    if name=='ZornGen7NativeCcfParentMigration.cpp':
        before='    case NativeRateOps::MiCodePineappleHubReadOnlyDiv:'
        return one(t,before,''.join('    case NativeRateOps::'+rate(k)+':return life->ops_==NativePrepareOps::'+prep(k)+';\n' for k in KINDS)+before)
    if name=='ZornGen7NativeClockRoot.cpp':
        t=one(t,'#include "ZornGen7NativeClockRoot.h"','#include "ZornGen7NativeClockRoot.h"\n#include "ZornGen7HubReadOnlyDivider.h"')
        t=one(t,'switch (ops.rate) {','switch (ops.rate) {\n'+''.join('    case NativeRateOps::'+rate(k)+':return ops.prepare==NativePrepareOps::'+prep(k)+';\n' for k in KINDS))
        before='    if(nativeVideoRcg(init->ops->rate)) {'
        return one(t,before,'''    if(nativeVideoDivider(init->ops->rate)) {
        const auto &provider=*init->provider;const auto *divider=provider.divider;
        const auto *expected=readOnlyDividerName(nativeDividerSource(init->ops->rate));
        if(!divider || !expected || divider->source_!=nativeDividerSource(init->ops->rate) ||
           divider->gate_!=registry_.framework_.prepare_gate || !divider->device_pm_enabled_ ||
           divider->gpucc_.mapped!=provider.controller.mapped || divider->gpucc_.bytes!=provider.controller.bytes ||
           divider->gpucc_.source_word_origin!=provider.controller.source_word_origin ||
           init->flags!=(1u<<2) || init->num_parents!=1 || init->parent_hws_capacity!=1 ||
           !init->parent_hws || !init->parent_hws[0] || init->parent_names || init->parent_data ||
           provider.vdd || provider.rate_hooks || provider.pll_prepare || provider.pll_rate || provider.rcg_rate || provider.rpmh ||
           provider.atomic.pll || provider.atomic.rcg || provider.atomic.branch || provider.atomic.gcc) {fail();return;}
        size_t i=0;for(;;++i){if(i>=name.extent || name.bytes[i]!=expected[i]){fail();return;}if(!expected[i])break;}
        if(i+1u!=name.extent){fail();return;}
    }
'''+before)
    return t


def stage_dividers(repo,original,modified,pin):
    spec=json.loads((repo/'native/ios26-video/DIVIDER-SOURCES.json').read_text())
    for item in spec['native_files']+spec['public_files']:
        p=Path(item['path']);assert pin(p)['sha256']==item['sha256'],p
    for item in spec['native_files']:
        p=Path(item['path']);assert not (original/p.name).exists(),p
        (original/p.name).write_bytes(p.read_bytes());(modified/p.name).write_bytes(p.read_bytes())
    for p in modified.iterdir():p.write_text(project(p.name,p.read_text()))
    metadata=repo/'native/clock/ZornNativeReadOnlyDividerSource.h'
    for folder in (original,modified):(folder/metadata.name).write_bytes(metadata.read_bytes())
