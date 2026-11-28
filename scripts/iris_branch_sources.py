"""Reuse native branch2 for the eight source VIDEOCC branches, with real HALT modes."""
import json
from pathlib import Path
from iris_clock_sources import replace_once as one

ROWS=(('Mvs0','mvs0',0x80b8,True,'Mvs0'),('Mvs0Shift','mvs0_shift',0x8128,True,'Xo'),
      ('Mvs0c','mvs0c',0x8064,False,'Mvs0c'),('Mvs0cShift','mvs0c_shift',0x812c,True,'Xo'),
      ('Mvs1','mvs1',0x80e0,True,'Mvs1'),('Mvs1Shift','mvs1_shift',0x8130,True,'Xo'),
      ('Mvs1c','mvs1c',0x8090,False,'Mvs1c'),('Mvs1cShift','mvs1c_shift',0x8134,True,'Xo'))
def identity(k):return 'MiCodeD9e81e6Video'+k+'Branch'
def project(name,t):
    rate='MiCodeVideoBranch2';prep='MiCodeVideoBranch2Regmap'
    if name=='ZornGen7GccGpuBranch.h':
        t=one(t,'MiCodeD9e81e6VideoAxi0\n};','MiCodeD9e81e6VideoAxi0,'+','.join(identity(r[0]) for r in ROWS)+'\n};')
        t=one(t,'bool voted;','bool voted;\n    bool plain_halt=false; // Ordinary HALT polls on enable AND disable; old false-voted entries use DELAY.')
        t=one(t,'const SmmuClockBranchData *smmuClockBranchData(GccGpuBranchSource);',
            'const SmmuClockBranchData *smmuClockBranchData(GccGpuBranchSource);\nconst SmmuClockBranchData *videoClockBranchData(GccGpuBranchSource);\nconst char *videoClockBranchName(GccGpuBranchSource);')
        return one(t,'GccBranchResult disableUnderActualHeldGate();','GccBranchResult disableUnderActualHeldGate();\n    GccBranchResult disableUnderActualHeldGate(const volatile uint64_t *actual_core_rate);')
    if name=='ZornGen7GccGpuBranch.cpp':
        tables=''.join('constexpr SmmuClockBranchData video_'+label+'{'+hex(byte)+'u,'+('2u' if voted else '0u')+',set_rate_parent,1,'+str(voted).lower()+','+str(not voted).lower()+'};\n' for _,label,byte,voted,_ in ROWS)
        t=one(t,'constexpr SmmuClockBranchData gpu_memnoc',tables+'constexpr SmmuClockBranchData gpu_memnoc')
        helpers='const SmmuClockBranchData *videoClockBranchData(GccGpuBranchSource source) {\n    switch(source){\n'+''.join('    case GccGpuBranchSource::'+identity(k)+':return &video_'+label+';\n' for k,label,*_ in ROWS)+'    default:return nullptr;\n    }\n}\n'
        helpers+='const char *videoClockBranchName(GccGpuBranchSource source) {\n    switch(source){\n'+''.join('    case GccGpuBranchSource::'+identity(k)+':return "video_cc_'+label+'_clk";\n' for k,label,*_ in ROWS)+'    default:return nullptr;\n    }\n}\n'
        t=one(t,'GccGpuBranch::GccGpuBranch(',helpers+'\nGccGpuBranch::GccGpuBranch(')
        t=one(t,'GccBranchResult GccGpuBranch::disableUnderActualHeldGate() {return run(false,nullptr);}',
            'GccBranchResult GccGpuBranch::disableUnderActualHeldGate() {return run(false,nullptr);}\nGccBranchResult GccGpuBranch::disableUnderActualHeldGate(const volatile uint64_t *rate) {return run(false,rate);}')
        t=one(t,'const auto *data=smmuClockBranchData(source_);','const auto *data=smmuClockBranchData(source_);if(!data)data=videoClockBranchData(source_);')
        t=one(t,'if (!data || !data->voted || !enable)', 'if (!data || (!data->voted && !data->plain_halt) || (data->voted && !enable))')
        t=one(t,'if (!(status&(1u<<31)) || status==(2u<<28)) break;',
            'if (enable?(!(status&(1u<<31)) || status==(2u<<28)):bool(status&(1u<<31))) break;')
        return one(t,'result_.source_return_available=true;\n                    result_.source_return=-16;',
            'result_.source_return_available=enable;\n                    result_.source_return=-16;\n                    result_.source_void_returned=!enable; // Source void wrapper ignores wait error; assessment still records timeout.')
    if name=='ZornGen7NativeClockRound.h':
        return one(t,'MiCodeVideoMvs1cReadOnlyDiv};','MiCodeVideoMvs1cReadOnlyDiv,'+rate+'};')
    if name=='ZornGen7NativeCcfPrepare.h':
        t=one(t,'MiCodeVideoMvs1cDivNoPrepare\n};','MiCodeVideoMvs1cDivNoPrepare,'+prep+'\n};')
        return one(t,'bool auxBranch() const;','bool auxBranch() const;\n    bool videoBranch(bool require_parent) const;')
    if name=='ZornGen7NativeCcfPrepare.cpp':
        helper='''bool NativeCcfPrepareNode::videoBranch(bool require_parent) const
{
    auto cell=[](const volatile void *p,size_t width){const uintptr_t a=reinterpret_cast<uintptr_t>(p);return a && !(a&(width-1u)) && a<=UINTPTR_MAX-(width-1u);};
    const auto *b=atomic_.gcc;const auto *s=b?videoClockBranchData(b->source):nullptr;const auto &f=fields_;
    if(ops_!=NativePrepareOps::MiCodeVideoBranch2Regmap || !s || !vdd_ || !cell(vdd_->rate_max,8) || *vdd_->rate_max ||
       !cell(f.parent,8) || !cell(f.num_parents,1) || *f.num_parents!=1 || !cell(f.flags,8) || *f.flags!=s->flags)return false;
    const auto *p=*f.parent;if(!p)return !require_parent;
    switch(b->source){
'''+''.join('    case GccGpuBranchSource::'+identity(k)+':return p->ops_==NativePrepareOps::'+('MiCodeVideoXoRcg2Regmap' if parent=='Xo' else 'MiCodeVideo'+parent+'DivNoPrepare')+';\n' for k,_,_,_,parent in ROWS)+'''    default:return false;
    }
}
'''
        t=one(t,'bool NativeCcfPrepareNode::auxBranch() const',helper+'bool NativeCcfPrepareNode::auxBranch() const')
        t=one(t,'    case NativePrepareOps::MiCodeGpuSmmuBranch2: {','    case NativePrepareOps::'+prep+':\n    case NativePrepareOps::MiCodeGpuSmmuBranch2: {')
        return one(t,'if (!cell(f.parent,8) || ((node->ops_', 'if (!cell(f.parent,8) || (node->ops_==NativePrepareOps::'+prep+' && !node->videoBranch(true)) || ((node->ops_')
    if name=='ZornGen7NativeCcfEnable.cpp':
        at='    case NativePrepareOps::MiCodeGpuSmmuBranch2: {'
        t=one(t,at,'''    case NativePrepareOps::MiCodeVideoBranch2Regmap: {
        if(!node.videoBranch(true))break;const auto *p=binding.gcc;
        GccGpuBranch fresh(p->controller,p->source);result_.gcc=fresh.enableUnderActualHeldGate(node.fields_.actual_current_rate);
        if(!result_.gcc.source_return_available){result_.assessment=CcfEnableAssessment::NativeCallbackUnavailable;return {};}
        return {true,result_.gcc.source_return};
    }
'''+at)
        return one(t,'if (!cell(f.parent,8) || (node->ops_', 'if (!cell(f.parent,8) || (node->ops_==NativePrepareOps::'+prep+' && !node->videoBranch(true)) || (node->ops_')
    if name=='ZornGen7NativeCcfDisable.cpp':
        at='    case NativePrepareOps::MiCodeGpuSmmuBranch2: {'
        return one(t,at,'''    case NativePrepareOps::MiCodeVideoBranch2Regmap: {
        if(!node.videoBranch(true))break;const auto *p=binding.gcc;
        GccGpuBranch fresh(p->controller,p->source);result_.gcc=fresh.disableUnderActualHeldGate(node.fields_.actual_current_rate);
        // A returned source void does not prove HALT. Preserve parent power on timeout.
        if(!result_.gcc.source_void_returned || result_.gcc.assessment==GccBranchAssessment::ActualHaltNotCleared)break;
        return true;
    }
'''+at)
    if name=='ZornGen7NativeCcfUnprepare.cpp':
        t=one(t,'if (nativeLucidPrepare(node.ops_) ||','if (node.ops_==NativePrepareOps::'+prep+' || nativeLucidPrepare(node.ops_) ||')
        return one(t,'if ((node.ops_==NativePrepareOps::MiCodeGpuSmmuBranch2',
            'if ((node.ops_==NativePrepareOps::'+prep+' && !node.videoBranch(true)) || (node.ops_==NativePrepareOps::MiCodeGpuSmmuBranch2')
    if name=='ZornGen7NativeClockRecalc.cpp':
        return one(t,'ops_==NativeRateOps::MiCodeGpuSmmuBranch2 ||','ops_==NativeRateOps::'+rate+' || ops_==NativeRateOps::MiCodeGpuSmmuBranch2 ||')
    if name=='ZornGen7ClockVddRateChange.cpp':
        return one(t,'const bool no_vdd_table_branch=','const bool no_vdd_table_branch=ops_==ZornGen7Clock::NativeRateOps::'+rate+' || ')
    if name=='ZornGen7NativeCcfSetRate.cpp':
        t=one(t,'node->round_.ops_==NativeRateOps::MiCodeGpuSmmuBranch2 ||','node->round_.ops_==NativeRateOps::'+rate+' || node->round_.ops_==NativeRateOps::MiCodeGpuSmmuBranch2 ||')
        return one(t,'node.round_.ops_==NativeRateOps::MiCodeGpuSmmuBranch2 ||','node.round_.ops_==NativeRateOps::'+rate+' || node.round_.ops_==NativeRateOps::MiCodeGpuSmmuBranch2 ||')
    if name=='ZornGen7NativeClockCoreStateInit.cpp':
        t=one(t,'    case NativeRateOps::MiCodeGpuSmmuBranch2: {', '''    case NativeRateOps::MiCodeVideoBranch2: {
        auto *life=node.topology_.lifecycle;if(!life->videoBranch(false))return false;
        byte=videoClockBranchData(life->atomic_.gcc->source)->byte;break;
    }
    case NativeRateOps::MiCodeGpuSmmuBranch2: {''')
        return one(t,'case NativeRateOps::MiCodeGpuSmmuBranch2:case', 'case NativeRateOps::'+rate+':case NativeRateOps::MiCodeGpuSmmuBranch2:case')
    if name=='ZornGen7NativeCcfParentMigration.cpp':
        at='    case NativeRateOps::MiCodeGpuSmmuBranch2:'
        return one(t,at,'''    case NativeRateOps::MiCodeVideoBranch2: {
        const auto *p=life->atomic_.gcc;
        return p && life->videoBranch(false) && same(p->controller);
    }
'''+at)
    if name=='ZornGen7NativeClockRoot.cpp':
        t=one(t,'switch (ops.rate) {','switch (ops.rate) {\n    case NativeRateOps::'+rate+':return ops.prepare==NativePrepareOps::'+prep+';')
        at='    if (init->ops->rate==NativeRateOps::MiCodeGpuSmmuBranch2) {'
        return one(t,at,'''    if(init->ops->rate==NativeRateOps::MiCodeVideoBranch2) {
        const auto &p=*init->provider;const auto *b=p.atomic.gcc;const auto *s=b?videoClockBranchData(b->source):nullptr;
        const auto *expected=b?videoClockBranchName(b->source):nullptr;
        if(!s || !expected || init->flags!=s->flags || init->num_parents!=1 || init->parent_hws_capacity!=1 ||
           !span(init->parent_hws,1,8,8) || !init->parent_hws[0] || init->parent_names || init->parent_data ||
           !p.vdd || !p.rate_hooks || !cell(p.vdd->rate_max,8) || *p.vdd->rate_max ||
           p.pll_prepare || p.pll_rate || p.rcg_rate || p.rpmh || p.divider || p.atomic.pll || p.atomic.rcg || p.atomic.branch ||
           b->controller.mapped!=p.controller.mapped || b->controller.bytes!=p.controller.bytes ||
           b->controller.source_word_origin!=p.controller.source_word_origin){fail();return;}
        size_t i=0;for(;;++i){if(i>=name.extent || name.bytes[i]!=expected[i]){fail();return;}if(!expected[i])break;}
        if(i+1u!=name.extent){fail();return;}
    }
'''+at)
    return t

def stage_branches(repo,original,modified,pin):
    spec=json.loads((repo/'native/ios26-video/BRANCH-SOURCES.json').read_text())
    binding = next(Path(entry['path']) for entry in spec['public_files']
                   if Path(entry['path']).name == 'qcom,videocc-pineapple.h')
    if (repo / 'native/ios26-video' / binding.name).read_bytes() != binding.read_bytes():
        raise ValueError('VIDEOCC binding differs from pinned K80 header')
    for entry in spec['native_files']+spec['public_files']:
        p=Path(entry['path']);assert pin(p)['sha256']==entry['sha256'],p
    for entry in spec['native_files']:
        p=Path(entry['path']);assert not (original/p.name).exists(),p
        for d in (original,modified):(d/p.name).write_bytes(p.read_bytes())
    for p in modified.iterdir():p.write_text(project(p.name,p.read_text()))
