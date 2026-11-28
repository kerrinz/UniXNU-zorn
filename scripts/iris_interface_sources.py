"""Project the source GCC VIDEO_AXI0 branch into the actual native CCF graph."""
import json
from pathlib import Path
from iris_clock_sources import replace_once as one


def project(name,t):
    rate='MiCodeGccVideoAxi0Branch2'
    prep='MiCodeGccVideoAxi0Regmap'
    kind='MiCodeD9e81e6VideoAxi0'
    if name=='ZornGen7GccGpuBranch.h':
        return one(t,'MiCodeD9e81e6DdrssGpuAxi\n};','MiCodeD9e81e6DdrssGpuAxi,'+kind+'\n};')
    if name=='ZornGen7GmuAuxClockBranch.cpp':
        t=one(t,'constexpr GmuAuxClockBranchData axi',
            'constexpr GmuAuxClockBranchData video{0x32018u,0,true,false,true,"gcc_video_axi0_clk"};\nconstexpr GmuAuxClockBranchData axi')
        return one(t,'    return nullptr;','    if(source==GccGpuBranchSource::'+kind+')return &video;\n    return nullptr;')
    if name=='ZornGen7NativeClockRound.h':
        return one(t,'MiCodeVideoPll1LucidOle};','MiCodeVideoPll1LucidOle,'+rate+'};')
    if name=='ZornGen7NativeCcfPrepare.h':
        return one(t,'MiCodeVideoPll1LucidOle\n};','MiCodeVideoPll1LucidOle,'+prep+'\n};')
    if name=='ZornGen7NativeClockRecalc.cpp':
        return one(t,'ops_==NativeRateOps::MiCodeGccDdrssGpuAxiAon)',
            'ops_==NativeRateOps::MiCodeGccDdrssGpuAxiAon || ops_==NativeRateOps::'+rate+')')
    if name=='ZornGen7NativeClockCoreStateInit.cpp':
        assert t.count('case NativeRateOps::MiCodeGccDdrssGpuAxiAon:')==2
        t=t.replace('case NativeRateOps::MiCodeGccDdrssGpuAxiAon:',
            'case NativeRateOps::'+rate+':case NativeRateOps::MiCodeGccDdrssGpuAxiAon:')
        return one(t,'ops==NativeRateOps::MiCodeGccDdrssGpuAxiAon;',
            'ops==NativeRateOps::MiCodeGccDdrssGpuAxiAon || ops==NativeRateOps::'+rate+';')
    if name=='ZornGen7NativeCcfPrepare.cpp':
        t=one(t,'source->prepare_vdd?NativePrepareOps::MiCodePineappleCxoBranch2:NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare',
            'binding->source==GccGpuBranchSource::'+kind+'?NativePrepareOps::'+prep+':source->prepare_vdd?NativePrepareOps::MiCodePineappleCxoBranch2:NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare')
        t=one(t,'    case NativePrepareOps::MiCodePineappleCxoBranch2:',
            '    case NativePrepareOps::'+prep+':\n    case NativePrepareOps::MiCodePineappleCxoBranch2:')
        return one(t,'node->ops_==NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare)',
            'node->ops_==NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare || node->ops_==NativePrepareOps::'+prep+')')
    if name=='ZornGen7NativeCcfEnable.cpp':
        return one(t,'    case NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare:',
            '    case NativePrepareOps::'+prep+':\n    case NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare:')
    if name=='ZornGen7NativeCcfDisable.cpp':
        return one(t,'    case NativePrepareOps::MiCodePineappleCxoBranch2:',
            '    case NativePrepareOps::'+prep+':\n    case NativePrepareOps::MiCodePineappleCxoBranch2:')
    if name=='ZornGen7NativeCcfUnprepare.cpp':
        t=one(t,'node.ops_==NativePrepareOps::MiCodePineappleCxoBranch2) {',
            'node.ops_==NativePrepareOps::MiCodePineappleCxoBranch2 || node.ops_==NativePrepareOps::'+prep+') {')
        return one(t,'(node.ops_==NativePrepareOps::MiCodePineappleCxoBranch2 && !node.auxBranch())',
            '((node.ops_==NativePrepareOps::MiCodePineappleCxoBranch2 || node.ops_==NativePrepareOps::'+prep+') && !node.auxBranch())')
    if name=='ZornGen7ClockVddRateChange.cpp':
        return one(t,'ops_==ZornGen7Clock::NativeRateOps::MiCodePineappleCxoBranch2;',
            'ops_==ZornGen7Clock::NativeRateOps::MiCodePineappleCxoBranch2 || ops_==ZornGen7Clock::NativeRateOps::'+rate+';')
    if name=='ZornGen7NativeCcfSetRate.cpp':
        return one(t,'node.round_.ops_==NativeRateOps::MiCodeGccDdrssGpuAxiAon) return true;',
            'node.round_.ops_==NativeRateOps::MiCodeGccDdrssGpuAxiAon || node.round_.ops_==NativeRateOps::'+rate+') return true;')
    if name=='ZornGen7NativeCcfParentMigration.cpp':
        at='    case NativeRateOps::MiCodePineappleCxoBranch2:'
        return one(t,at,'''    case NativeRateOps::MiCodeGccVideoAxi0Branch2: {
        const auto *p=life->atomic_.gcc;
        return life->ops_==NativePrepareOps::MiCodeGccVideoAxi0Regmap && p &&
            p->source==GccGpuBranchSource::MiCodeD9e81e6VideoAxi0 && life->auxBranch() && same(p->controller);
    }
'''+at)
    if name=='ZornGen7NativeClockCoreStateInit.h':
        return one(t,'    friend class NativeClockRegistry;','    friend class NativeClockRegistry;\n    friend class NativeClockRoot;')
    if name=='ZornGen7NativeClockRoot.cpp':
        t=one(t,'switch (ops.rate) {','switch (ops.rate) {\n    case NativeRateOps::'+rate+':return ops.prepare==NativePrepareOps::'+prep+';')
        t=one(t,'init->ops->rate==NativeRateOps::MiCodeGccDdrssGpuAxiAon) {',
            'init->ops->rate==NativeRateOps::MiCodeGccDdrssGpuAxiAon || init->ops->rate==NativeRateOps::'+rate+') {')
        t=one(t,'const bool cxo=init->ops->rate==NativeRateOps::MiCodePineappleCxoBranch2;',
            'const bool video=init->ops->rate==NativeRateOps::'+rate+';const bool cxo=video || init->ops->rate==NativeRateOps::MiCodePineappleCxoBranch2;')
        t=one(t,'if(!source || source->prepare_vdd!=cxo || init->num_parents',
            'if(!source || (video!=(binding->source==GccGpuBranchSource::'+kind+')) || source->prepare_vdd!=cxo || init->num_parents')
        return one(t,'static_assert(sizeof(unsigned long)==8',
            '#include "IrisInterfaceRoot26.inc"\n#include "IrisControllerClockRoot26.inc"\nstatic_assert(sizeof(unsigned long)==8')
    if name=='ZornGen7NativeClockRoot.h':
        marker='    ZornGen7Icc::NativeIccClock *buildIccNodeClock(const NativeClockFirmwareConsumer &,IORecursiveLock *,OSObject &);'
        return one(t,marker,marker+'\n#include "IrisInterfaceRootMethods26.inc"\n#include "IrisControllerClockRootMethods26.inc"')
    if name=='ZornGen7NativeGmuClockGraph.h':
        t=one(t,'namespace ZornGen7Clock {','namespace ZornGen7Rpmh {class NativeCommandDbResourceReader;}\nnamespace ZornGen7Clock {')
        return one(t,'    ZornGen7Rpmh::NativeCommandDbResourceReader *command_db_reader=nullptr;',
            '    ZornGen7Rpmh::NativeCommandDbResourceReader *command_db_reader=nullptr;\n    // Optional actual board-owned GCC video branch; existing graph inputs remain valid.\n    const ActualNativeClockProviderFields *video_axi=nullptr;')
    if name=='ZornGen7NativeClockFirmware.h':
        return one(t,'const NativeClockObservedHardware *,size_t,OSObject &);',
            'const NativeClockObservedHardware *,size_t,OSObject &,const uint32_t *known_null_index=nullptr);')
    if name=='ZornGen7NativeClockFirmware.cpp':
        t=one(t,'const NativeClockObservedHardware *observed;size_t observed_count;',
            'const NativeClockObservedHardware *observed;size_t observed_count;\n    bool has_null_index;uint32_t null_index;')
        t=one(t,'const NativeClockObservedHardware *observed,size_t count,OSObject &lifetime)',
            'const NativeClockObservedHardware *observed,size_t count,OSObject &lifetime,const uint32_t *known_null_index)')
        t=one(t,'if(!observed[i].hardware)return', 'if(!observed[i].hardware || (known_null_index && observed[i].index==*known_null_index))return')
        t=one(t,'record->observed=observed;', 'if(known_null_index){record->null_index=*known_null_index;record->has_null_index=true;}\n    record->observed=observed;')
        return one(t,'for(size_t i=0;i<p->observed_count;++i)', 'if(p->has_null_index && p->null_index==spec.arguments[0])return {true,0,nullptr};\n            for(size_t i=0;i<p->observed_count;++i)')
    if name=='ZornGen7NativeGmuClockGraph.cpp':
        t=one(t,'static_assert(sizeof(source_clocks)',
            'constexpr SourceClock video_axi_source{GmuSourceClock::Count,{"gcc_video_axi0_clk",sizeof("gcc_video_axi0_clk")},1u,188u,NativeRateOps::'+rate+',NativePrepareOps::'+prep+',0u};\nstatic_assert(sizeof(source_clocks)')
        t=one(t,'Clock *clocks[graph_count]{};','Clock *clocks[graph_count]{};Clock *video_axi=nullptr;')
        t=one(t,'rpmh[4]{},gcc[14]{},gpucc[11]{};','rpmh[4]{},gcc[15]{},gpucc[11]{};')
        t=one(t,'        connectParents();','''        if(inputs.video_axi) {
            void *memory=root.allocate(sizeof(Clock),alignof(Clock));
            if(!memory){result.assessment=GmuClockGraphAssessment::NativeAllocationRetained;return;}
            video_axi=new(memory) Clock(video_axi_source,*inputs.video_axi,inputs.controllers[1],inputs.gcc);
            gcc[14]={188u,&video_axi->hardware};++result.hardware_constructed;
        }
        connectParents();''')
        t=one(t,'constexpr size_t counts[]={4,14,11};','const size_t counts[]={4,video_axi?15u:14u,11};')
        t=one(t,'result.namespace_record=root.firmware_.publishObservedProvider(*consumers[i]->node,arrays[i],counts[i],storage);',
            'constexpr uint32_t video_ahb_index=187;\n            result.namespace_record=root.firmware_.publishObservedProvider(*consumers[i]->node,arrays[i],counts[i],storage,(i==1 && video_axi)?&video_ahb_index:nullptr);')
        t=one(t,'        result.cpu_graph_complete=true;', '''        if(video_axi) {
            result.core=root.registerActual(video_axi->hardware,storage);
            if(!result.core.core_initialized){result.assessment=GmuClockGraphAssessment::CoreRetained;return;}
            ++result.cores_registered;
            if(!root.actualCoreReady(video_axi->hardware,video_axi_source.name.bytes,video_axi_source.name.extent,video_axi_source.rate)) {
                result.assessment=GmuClockGraphAssessment::ParentRetained;return;
            }
        }
        result.cpu_graph_complete=true;''')
        return one(t,'    void *memory=allocate(sizeof(SourceGraph)', '''    if(inputs.video_axi) {
        const auto &f=*inputs.video_axi;const auto *binding=f.atomic.gcc;
        if(!binding || binding->source!=GccGpuBranchSource::MiCodeD9e81e6VideoAxi0 ||
           !sameRegion(f.controller,inputs.physical[0]->controller) || !sameRegion(f.controller,binding->controller) ||
           !f.vdd || !f.rate_hooks || !cell(f.vdd->rate_max,8) || *f.vdd->rate_max ||
           f.pll_prepare || f.pll_rate || f.rcg_rate || f.rpmh)return finish();
    }
    void *memory=allocate(sizeof(SourceGraph)''')
    raise ValueError(name)


def stage_interface(repo,original,modified,pin):
    spec=json.loads((repo/'native/ios26-video/INTERFACE-SOURCES.json').read_text())
    for item in spec['native_files']+spec['public_files']:
        path=Path(item['path']);assert pin(path)['sha256']==item['sha256'],path
    canonical=next(Path(x['path']).read_text() for x in spec['native_files'] if x['path'].endswith('ZornGen7NativeGmuClockGraph.h'))
    older=canonical.replace('    // Actual reader/storage lifetime is retained by the caller input owner.\n    ZornGen7Rpmh::NativeCommandDbResourceReader *command_db_reader=nullptr;\n','')
    for name,entries in spec['header_variants'].items():
        for item in entries:
            path=Path(item['path']);assert pin(path)['sha256']==item['sha256'],path
            if name=='ZornGen7NativeGmuClockGraph.h':assert path.read_text() in (canonical,older)
    for item in spec['native_files']:
        path=Path(item['path']);assert not (original/path.name).exists(),path
        (original/path.name).write_bytes(path.read_bytes());(modified/path.name).write_bytes(path.read_bytes())
    names=[Path(p['path']).name for p in spec['native_files']]+[
        'ZornGen7NativeClockRound.h','ZornGen7NativeCcfPrepare.h','ZornGen7NativeClockRecalc.cpp',
        'ZornGen7NativeClockCoreStateInit.cpp','ZornGen7NativeCcfPrepare.cpp','ZornGen7NativeCcfEnable.cpp',
        'ZornGen7NativeCcfDisable.cpp','ZornGen7NativeCcfUnprepare.cpp','ZornGen7NativeCcfParentMigration.cpp',
        'ZornGen7NativeClockRoot.cpp','ZornGen7ClockVddRateChange.cpp','ZornGen7NativeCcfSetRate.cpp']
    for name in names:
        p=modified/name;p.write_text(project(name,p.read_text()))
