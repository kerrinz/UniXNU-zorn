"""Extend actual native RCG operations with exact pineapple-v2 video sources."""
import json
from pathlib import Path
from iris_clock_sources import replace_once as one

KINDS=('Ahb','Mvs0','Mvs1','Sleep','Xo')
def rate(kind):return 'MiCodeVideo'+kind+'Rcg2'
def prep(kind):return 'MiCodeVideo'+kind+'Rcg2Regmap'
def identity(kind):return 'MiCodeD9e81e6Video'+kind


def project(name,t):
    if name=='ZornGen7Rcg2Source.h':
        t=one(t,'MiCodeD9e81e6GccCpussUbwcp};','MiCodeD9e81e6GccCpussUbwcp,'+','.join(identity(k) for k in KINDS)+'};')
        t=one(t,'size_t parent_count;};','size_t parent_count;bool safe_config,hw_control;};')
        for n in ('cpuss','gmu','hub'):
            before=next(line for line in t.splitlines() if line.startswith('constexpr RcgSourceData '+n+'_rcg_data='))
            t=one(t,before,before.replace('};',',true,true};'))
        metadata='''
constexpr RcgRateRow video_ahb_rates[]={{19200000u,0u,1u}};
constexpr RcgRateRow video_mvs0_rates[]={{588000000u,2u,1u},{900000000u,2u,1u},{1140000000u,2u,1u},{1305000000u,2u,1u},{1440000000u,2u,1u},{1600000000u,2u,1u}};
constexpr RcgRateRow video_mvs1_rates[]={{840000000u,3u,1u},{1110000000u,3u,1u},{1350000000u,3u,1u},{1500000000u,3u,1u},{1650000000u,3u,1u}};
constexpr RcgRateRow video_sleep_rates[]={{32000u,1u,1u}};
constexpr RcgParentRow video_xo_parents[]={{0u,0u}},video_mvs0_parents[]={{0u,0u},{2u,1u}},video_mvs1_parents[]={{0u,0u},{3u,1u}},video_sleep_parents[]={{1u,0u}};
constexpr RcgSourceData video_ahb_data={0x8030u,video_ahb_rates,1,video_xo_parents,1,true,true};
constexpr RcgSourceData video_mvs0_data={0x8000u,video_mvs0_rates,6,video_mvs0_parents,2,true,true};
constexpr RcgSourceData video_mvs1_data={0x8018u,video_mvs1_rates,5,video_mvs1_parents,2,true,true};
constexpr RcgSourceData video_sleep_data={0x8138u,video_sleep_rates,1,video_sleep_parents,1,false,false};
constexpr RcgSourceData video_xo_data={0x810cu,video_ahb_rates,1,video_xo_parents,1,false,false};
'''
        t=one(t,'constexpr const RcgSourceData *rcgSourceData',metadata+'constexpr const RcgSourceData *rcgSourceData')
        return one(t,'&cpuss_rcg_data:nullptr;', '&cpuss_rcg_data:'+''.join('s==RcgSource::'+identity(k)+'?&video_'+k.lower()+'_data:' for k in KINDS)+'nullptr;')
    if name=='ZornGen7NativeClockRound.h':
        t=one(t,'MiCodeGccVideoAxi0Branch2};','MiCodeGccVideoAxi0Branch2,'+','.join(rate(k) for k in KINDS)+'};')
        t=one(t,'constexpr bool nativeVideoPll(', 'constexpr bool nativeVideoRcg(NativeRateOps s) {return '+ ' || '.join('s==NativeRateOps::'+rate(k) for k in KINDS)+';}\nconstexpr bool nativeVideoPll(')
        return one(t,'RcgSource::MiCodeD9e81e6GccCpussUbwcp:RcgSource::Unknown;',
            'RcgSource::MiCodeD9e81e6GccCpussUbwcp:'+''.join('\n        s==NativeRateOps::'+rate(k)+'?RcgSource::'+identity(k)+':' for k in KINDS)+'RcgSource::Unknown;')
    if name=='ZornGen7NativeCcfPrepare.h':
        t=one(t,'MiCodeGccVideoAxi0Regmap\n};','MiCodeGccVideoAxi0Regmap,'+','.join(prep(k) for k in KINDS)+'\n};')
        return one(t,'RcgSource::MiCodeD9e81e6GccCpussUbwcp:RcgSource::Unknown;',
            'RcgSource::MiCodeD9e81e6GccCpussUbwcp:'+''.join('\n        s==NativePrepareOps::'+prep(k)+'?RcgSource::'+identity(k)+':' for k in KINDS)+'RcgSource::Unknown;')
    if name=='ZornGen7GmuRcg2.cpp':
        t=one(t,'    if (!prepared) {','    if (source->safe_config && !prepared) {')
        return one(t,'value|=row->pre_div|(parent<<8)|hw_ctrl;','value|=row->pre_div|(parent<<8)|(source->hw_control?hw_ctrl:0u);')
    if name=='ZornGen7GmuRcg2Enable.cpp':
        t=one(t,'    const auto &f=fields_;','''    if(!source->safe_config) {
        result_.assessment=RcgEnableAssessment::SourceForwardEnableReturned;
        result_.source_return_available=true;result_.source_return=0;return result_;
    } // Exact source no-safe-config/no-FORCE path; no MMIO or frequency cells.
    const auto &f=fields_;''')
        return one(t,'value|=row->pre_div|(parent<<8)|hw_ctrl;','value|=row->pre_div|(parent<<8)|(source->hw_control?hw_ctrl:0u);')
    if name=='ZornGen7GmuRcg2Disable.cpp':
        t=one(t,'    const auto &f=fields_;','''    if(!source->safe_config) {
        result_.assessment=RcgDisableAssessment::SourceVoidReturned;result_.source_void_returned=true;return result_;
    } // Source no-safe-config/no-FORCE disable is a real no-op.
    const auto &f=fields_;''')
        return one(t,'value|=1u|hw_ctrl;','value|=1u|(source->hw_control?hw_ctrl:0u);')
    if name=='ZornGen7NativeClockRecalc.cpp':
        a=t.index('    if (!cell(f.prepare_count,4)) return out;');b=t.index('    uint32_t divider;',a)
        old=t[a:b]
        # Preserve the exact old safe-path reads and state updates; source
        # non-safe clocks neither query prepare state nor use the CXO cache.
        t=t[:a]+'    if(source->safe_config) {\n'+old+'    }\n'+t[b:]
        t=one(t,'    if (!src) {','    if (source->safe_config && !src) {')
        old='''    if (!cell(f.rcg_current_frequency,8)) return out;
    if (!__atomic_load_n(f.rcg_current_frequency,__ATOMIC_RELAXED)) {'''
        return one(t,old,'''    if (source->safe_config && !cell(f.rcg_current_frequency,8)) return out;
    if (source->safe_config && !__atomic_load_n(f.rcg_current_frequency,__ATOMIC_RELAXED)) {''')
    if name in ('ZornGen7NativeCcfPrepare.cpp','ZornGen7NativeCcfEnable.cpp','ZornGen7NativeCcfDisable.cpp'):
        before='    case NativePrepareOps::MiCodePineappleGmuRcg2Vdd:'
        return one(t,before,''.join('    case NativePrepareOps::'+prep(k)+':\n' for k in KINDS)+before)
    if name=='ZornGen7NativeCcfUnprepare.cpp':
        before='node.ops_==NativePrepareOps::MiCodePineappleGmuRcg2Vdd'
        return one(t,before,'('+before+' || '+ ' || '.join('node.ops_==NativePrepareOps::'+prep(k) for k in KINDS)+')')
    if name=='ZornGen7ClockVddRateChange.cpp':
        before='ops_!=ZornGen7Clock::NativeRateOps::MiCodePineappleGmuRcg2'
        return one(t,before,'('+before+' && !ZornGen7Clock::nativeVideoRcg(ops_))')
    if name=='ZornGen7NativeClockCoreStateInit.cpp':
        before='case NativeRateOps::MiCodePineappleGmuRcg2:'
        assert t.count(before)==2
        return t.replace(before,''.join('case NativeRateOps::'+rate(k)+':' for k in KINDS)+before)
    if name=='ZornGen7NativeCcfParentMigration.cpp':
        before='    case NativeRateOps::MiCodePineappleGmuRcg2:'
        # Separate mapping preserves the existing GPU type checks verbatim.
        return one(t,before,''.join('    case NativeRateOps::'+rate(k)+':\n' for k in KINDS)+'''    {
        const auto *p=life->atomic_.rcg;
        return p && nativeRcgPrepareSource(life->ops_)==nativeRcgSource(node->round_.ops_) &&
            p->source==nativeRcgSource(node->round_.ops_) && same(p->controller) &&
            p->state.actual_current_frequency==node->recalc_.fields_.rcg_current_frequency;
    }
'''+before)
    if name=='ZornGen7NativeClockRoot.cpp':
        t=one(t,'switch (ops.rate) {','switch (ops.rate) {\n'+''.join('    case NativeRateOps::'+rate(k)+':return ops.prepare==NativePrepareOps::'+prep(k)+';\n' for k in KINDS))
        before='    if(nativeVideoPll(init->ops->rate)) {'
        return one(t,before,'''    if(nativeVideoRcg(init->ops->rate)) {
        const auto &provider=*init->provider;const auto *binding=provider.atomic.rcg;
        const auto *source=rcgSourceData(nativeRcgSource(init->ops->rate));
        if(!source || !binding || binding->source!=nativeRcgSource(init->ops->rate) ||
           init->num_parents!=source->parent_count || init->flags!=(1u<<2) || !provider.rcg_rate || !provider.vdd || !provider.rate_hooks ||
           binding->controller.mapped!=provider.controller.mapped || binding->controller.bytes!=provider.controller.bytes ||
           binding->controller.source_word_origin!=provider.controller.source_word_origin ||
           !cell(provider.rcg_rate->actual_current_frequency,8) || !cell(provider.rcg_rate->actual_configured_frequency,8) ||
           provider.rcg_rate->actual_current_frequency==provider.rcg_rate->actual_configured_frequency) {fail();return;}
        const char *expected=nullptr;
        switch(init->ops->rate) {
'''+''.join('        case NativeRateOps::'+rate(k)+':expected="video_cc_'+k.lower()+'_clk_src";break;\n' for k in KINDS)+'''        default:break;
        }
        if(!expected){fail();return;}
        size_t i=0;for(;;++i){if(i>=name.extent || name.bytes[i]!=expected[i]){fail();return;}if(!expected[i])break;}
        if(i+1u!=name.extent){fail();return;}
    }
'''+before)
    return t


def stage_rcg(repo,original,modified,pin):
    spec=json.loads((repo/'native/ios26-video/RCG-SOURCES.json').read_text())
    for item in spec['native_files']+spec['public_files']:
        path=Path(item['path']);assert pin(path)['sha256']==item['sha256'],path
    for item in spec['native_files']:
        path=Path(item['path']);assert not (original/path.name).exists(),path
        (original/path.name).write_bytes(path.read_bytes());(modified/path.name).write_bytes(path.read_bytes())
    for p in modified.iterdir():
        p.write_text(project(p.name,p.read_text()))
