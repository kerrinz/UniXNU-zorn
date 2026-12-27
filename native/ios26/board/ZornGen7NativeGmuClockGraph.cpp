/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeGmuClockGraph.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Clock {
namespace {
constexpr size_t graph_count=static_cast<size_t>(GmuSourceClock::Count);
struct SourceClock {
    GmuSourceClock id;NativeClockRegistrationName name;uint8_t controller;
    uint32_t index;NativeRateOps rate;NativePrepareOps prepare;uint64_t flags;
};
// Exact d9e81e6 Pineapple source names, binding indices, flags and ops. This
// subset never fabricates the other controllers' peripheral clocks or slots.
constexpr SourceClock source_clocks[]={
    {GmuSourceClock::BiTcxo,{"bi_tcxo",sizeof("bi_tcxo")},0u,0u,NativeRateOps::MiCodePineappleBiTcxoFactor,NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare,0u},
    {GmuSourceClock::BiTcxoAo,{"bi_tcxo_ao",sizeof("bi_tcxo_ao")},0u,1u,NativeRateOps::MiCodePineappleBiTcxoFactor,NativePrepareOps::MiCodePineappleBiTcxoFactorNoPrepare,0u},
    {GmuSourceClock::XoPad,{"xo_pad",sizeof("xo_pad")},0u,27u,NativeRateOps::MiCodePineappleXoPadRpmh,NativePrepareOps::MiCodePineappleXoPadRpmh,0u},
    {GmuSourceClock::XoPadAo,{"xo_pad_ao",sizeof("xo_pad_ao")},0u,28u,NativeRateOps::MiCodePineappleXoPadRpmh,NativePrepareOps::MiCodePineappleXoPadAoRpmh,0u},
    {GmuSourceClock::GccDdrssAxi,{"gcc_ddrss_gpu_axi_clk",sizeof("gcc_ddrss_gpu_axi_clk")},1u,14u,NativeRateOps::MiCodeGccDdrssGpuAxiAon,NativePrepareOps::MiCodeGccDdrssGpuAxiAonNoPrepare,0u},
    {GmuSourceClock::GccPll0,{"gcc_gpll0",sizeof("gcc_gpll0")},1u,26u,NativeRateOps::MiCodeGccFixedGpll0,NativePrepareOps::MiCodeGccFixedGpll0Vdd,0u},
    {GmuSourceClock::GccPll0Even,{"gcc_gpll0_out_even",sizeof("gcc_gpll0_out_even")},1u,27u,NativeRateOps::MiCodeGccGpll0PostDiv,NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare,0u},
    {GmuSourceClock::GccGpllMain,{"gcc_gpu_gpll0_clk_src",sizeof("gcc_gpu_gpll0_clk_src")},1u,35u,NativeRateOps::MiCodeGccGpuGpll0Main,NativePrepareOps::MiCodeGccGpuGpll0MainVdd,4u},
    {GmuSourceClock::GccGpllDiv,{"gcc_gpu_gpll0_div_clk_src",sizeof("gcc_gpu_gpll0_div_clk_src")},1u,36u,NativeRateOps::MiCodeGccGpuGpll0Div,NativePrepareOps::MiCodeGccGpuGpll0DivVdd,4u},
    {GmuSourceClock::GccMemnoc,{"gcc_gpu_memnoc_gfx_clk",sizeof("gcc_gpu_memnoc_gfx_clk")},1u,37u,NativeRateOps::MiCodeGpuSmmuBranch2,NativePrepareOps::MiCodeGpuSmmuBranch2,16384u},
    {GmuSourceClock::GccSnoc,{"gcc_gpu_snoc_dvm_gfx_clk",sizeof("gcc_gpu_snoc_dvm_gfx_clk")},1u,38u,NativeRateOps::MiCodeGpuSmmuBranch2,NativePrepareOps::MiCodeGpuSmmuBranch2,16384u},
    {GmuSourceClock::GpuAhb,{"gpu_cc_ahb_clk",sizeof("gpu_cc_ahb_clk")},2u,0u,NativeRateOps::MiCodeGpuSmmuBranch2,NativePrepareOps::MiCodeGpuSmmuBranch2,4u},
    {GmuSourceClock::GpuCxGmu,{"gpu_cc_cx_gmu_clk",sizeof("gpu_cc_cx_gmu_clk")},2u,4u,NativeRateOps::MiCodePineappleCxGmuAon,NativePrepareOps::MiCodePineappleCxGmuAonNoPrepare,16388u},
    {GmuSourceClock::GpuCxo,{"gpu_cc_cxo_clk",sizeof("gpu_cc_cxo_clk")},2u,6u,NativeRateOps::MiCodePineappleCxoBranch2,NativePrepareOps::MiCodePineappleCxoBranch2,16384u},
    {GmuSourceClock::GpuGmuRcg,{"gpu_cc_gmu_clk_src",sizeof("gpu_cc_gmu_clk_src")},2u,11u,NativeRateOps::MiCodePineappleGmuRcg2,NativePrepareOps::MiCodePineappleGmuRcg2Vdd,4u},
    {GmuSourceClock::GpuHlos1,{"gpu_cc_hlos1_vote_gpu_smmu_clk",sizeof("gpu_cc_hlos1_vote_gpu_smmu_clk")},2u,18u,NativeRateOps::MiCodeGpuSmmuBranch2,NativePrepareOps::MiCodeGpuSmmuBranch2,0u},
    {GmuSourceClock::GpuHubAon,{"gpu_cc_hub_aon_clk",sizeof("gpu_cc_hub_aon_clk")},2u,19u,NativeRateOps::MiCodePineappleHubAon,NativePrepareOps::MiCodePineappleHubAonNoPrepare,4u},
    {GmuSourceClock::GpuHubRcg,{"gpu_cc_hub_clk_src",sizeof("gpu_cc_hub_clk_src")},2u,20u,NativeRateOps::MiCodePineappleHubRcg2,NativePrepareOps::MiCodePineappleHubRcg2Vdd,4u},
    {GmuSourceClock::GpuHubInt,{"gpu_cc_hub_cx_int_clk",sizeof("gpu_cc_hub_cx_int_clk")},2u,21u,NativeRateOps::MiCodePineappleHubCxInt,NativePrepareOps::MiCodePineappleHubIntNoPrepare,16388u},
    {GmuSourceClock::GpuHubDiv,{"gpu_cc_hub_div_clk_src",sizeof("gpu_cc_hub_div_clk_src")},2u,22u,NativeRateOps::MiCodePineappleHubReadOnlyDiv,NativePrepareOps::MiCodePineappleHubDivNoPrepare,4u},
    {GmuSourceClock::GpuPll0,{"gpu_cc_pll0",sizeof("gpu_cc_pll0")},2u,24u,NativeRateOps::MiCodePineapplePll0LucidOle,NativePrepareOps::MiCodePineapplePll0LucidOle,0u},
    {GmuSourceClock::GpuPll1,{"gpu_cc_pll1",sizeof("gpu_cc_pll1")},2u,25u,NativeRateOps::MiCodePineapplePll1LucidOle,NativePrepareOps::MiCodePineapplePll1LucidOle,0u},
    {GmuSourceClock::GccCpussUbwcp,{"gcc_cpuss_ubwcp_clk_src",sizeof("gcc_cpuss_ubwcp_clk_src")},1u,13u,NativeRateOps::MiCodeGccCpussUbwcpRcg2,NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd,4u},
    {GmuSourceClock::GccPll0Ao,{"gcc_gpll0_ao",sizeof("gcc_gpll0_ao")},1u,191u,NativeRateOps::MiCodeGccFixedGpll0Ao,NativePrepareOps::MiCodeGccFixedLucidOleAoVdd,0u},
    {GmuSourceClock::GccPll0EvenAo,{"gcc_gpll0_out_even_ao",sizeof("gcc_gpll0_out_even_ao")},1u,192u,NativeRateOps::MiCodeGccGpll0PostDiv,NativePrepareOps::MiCodeGccGpll0PostDivNoPrepare,0u},
    {GmuSourceClock::GccPll1Ao,{"gcc_gpll1_ao",sizeof("gcc_gpll1_ao")},1u,193u,NativeRateOps::MiCodeGccFixedGpll1Ao,NativePrepareOps::MiCodeGccFixedLucidOleAoVdd,0u},
    {GmuSourceClock::GccPll3Ao,{"gcc_gpll3_ao",sizeof("gcc_gpll3_ao")},1u,194u,NativeRateOps::MiCodeGccFixedGpll3Ao,NativePrepareOps::MiCodeGccFixedLucidOleAoVdd,0u},
    {GmuSourceClock::GccPll4Ao,{"gcc_gpll4_ao",sizeof("gcc_gpll4_ao")},1u,195u,NativeRateOps::MiCodeGccFixedGpll4Ao,NativePrepareOps::MiCodeGccFixedLucidOleAoVdd,0u},
    {GmuSourceClock::GccPll6Ao,{"gcc_gpll6_ao",sizeof("gcc_gpll6_ao")},1u,196u,NativeRateOps::MiCodeGccFixedGpll6Ao,NativePrepareOps::MiCodeGccFixedLucidOleAoVdd,0u},
};
static_assert(sizeof(source_clocks)/sizeof(source_clocks[0])==graph_count);
constexpr size_t slot(GmuSourceClock value){return static_cast<size_t>(value);}
bool text(const char *p,size_t bytes)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    if(!at || !bytes || bytes-1u>UINTPTR_MAX-at)return false;
    for(size_t i=0;i<bytes;++i)if(!p[i])return true;return false;
}
bool sameRegion(const ZornGen7RegisterConfig::Region &a,const ZornGen7RegisterConfig::Region &b)
{return a.mapped==b.mapped && a.bytes==b.bytes && a.source_word_origin==b.source_word_origin;}
bool physicalSource(GmuSourceClock id,const ActualNativeClockProviderFields &f)
{
    auto gcc=[&](GccGpuBranchSource expected) {return f.atomic.gcc && f.atomic.gcc->source==expected && sameRegion(f.controller,f.atomic.gcc->controller);};
    auto branch=[&](BranchSource expected) {return f.atomic.branch && f.atomic.branch->source==expected && sameRegion(f.controller,f.atomic.branch->controller);};
    auto pll=[&](PllEnableSource expected) {return f.atomic.pll && f.atomic.pll->source==expected && sameRegion(f.controller,f.atomic.pll->controller);};
    auto rcg=[&](RcgSource expected) {return f.atomic.rcg && f.atomic.rcg->source==expected && sameRegion(f.controller,f.atomic.rcg->controller);};
    switch(id) {
    case GmuSourceClock::GccDdrssAxi:return gcc(GccGpuBranchSource::MiCodeD9e81e6DdrssGpuAxi);
    case GmuSourceClock::GccPll0:return pll(PllEnableSource::MiCodeD9e81e6GccFixedGpll0);
    case GmuSourceClock::GccPll0Ao:return pll(PllEnableSource::MiCodeD9e81e6GccFixedGpll0Ao);
    case GmuSourceClock::GccPll1Ao:return pll(PllEnableSource::MiCodeD9e81e6GccFixedGpll1Ao);
    case GmuSourceClock::GccPll3Ao:return pll(PllEnableSource::MiCodeD9e81e6GccFixedGpll3Ao);
    case GmuSourceClock::GccPll4Ao:return pll(PllEnableSource::MiCodeD9e81e6GccFixedGpll4Ao);
    case GmuSourceClock::GccPll6Ao:return pll(PllEnableSource::MiCodeD9e81e6GccFixedGpll6Ao);
    case GmuSourceClock::GccCpussUbwcp:return rcg(RcgSource::MiCodeD9e81e6GccCpussUbwcp);
    case GmuSourceClock::GccPll0EvenAo:return true; // Same source postdivider, AO parent is distinct.
    case GmuSourceClock::GccPll0Even:return true; // Source postdivider has no atomic enable callback.
    case GmuSourceClock::GccGpllMain:return gcc(GccGpuBranchSource::MiCodeD9e81e6Gpll0Main);
    case GmuSourceClock::GccGpllDiv:return gcc(GccGpuBranchSource::MiCodeD9e81e6Gpll0Div);
    case GmuSourceClock::GccMemnoc:return gcc(GccGpuBranchSource::MiCodeD9e81e6GpuMemnoc);
    case GmuSourceClock::GccSnoc:return gcc(GccGpuBranchSource::MiCodeD9e81e6GpuSnocDvm);
    case GmuSourceClock::GpuAhb:return gcc(GccGpuBranchSource::MiCodeD9e81e6GpuAhb);
    case GmuSourceClock::GpuCxGmu:return branch(BranchSource::MiCodeD9e81e6PineappleCxGmu);
    case GmuSourceClock::GpuCxo:return gcc(GccGpuBranchSource::MiCodeD9e81e6GpuCxo);
    case GmuSourceClock::GpuGmuRcg:return rcg(RcgSource::MiCodeD9e81e6PineappleGmu);
    case GmuSourceClock::GpuHlos1:return gcc(GccGpuBranchSource::MiCodeD9e81e6Hlos1SmmuVote);
    case GmuSourceClock::GpuHubAon:return branch(BranchSource::MiCodeD9e81e6PineappleHubAon);
    case GmuSourceClock::GpuHubRcg:return rcg(RcgSource::MiCodeD9e81e6PineappleHub);
    case GmuSourceClock::GpuHubInt:return branch(BranchSource::MiCodeD9e81e6PineappleHubCxInt);
    case GmuSourceClock::GpuHubDiv:return f.divider!=nullptr; // Real read-only divider, not a supplied rate.
    case GmuSourceClock::GpuPll0:return pll(PllEnableSource::MiCodeD9e81e6PineapplePll0);
    case GmuSourceClock::GpuPll1:return pll(PllEnableSource::MiCodeD9e81e6PineapplePll1);
    case GmuSourceClock::BiTcxo:case GmuSourceClock::BiTcxoAo:case GmuSourceClock::XoPad:case GmuSourceClock::XoPadAo:case GmuSourceClock::Count:return false;
    }
    return false;
}
bool consumer(const NativeClockFirmwareConsumer &c,const char *path,size_t n)
{
    if(!c.lifetime || c.node_state!=ClockPropertyState::Present || !c.node || !c.node->lifetime ||
       c.node->clock_cells!=1 || !text(c.device_id,c.device_id_extent) ||
       !text(c.node->full_name,c.node->full_name_extent) || c.node->full_name_extent<n)return false;
    for(size_t i=0;i<n;++i)if(c.node->full_name[i]!=path[i])return false;return true;
}
}
struct NativeClockRoot::SourceGraph {
    struct Clock {
        ActualNativeClockProviderFields provider;
        NativeClockSourceOps ops;
        NativeClockSourceParent data[7]{};NativeClockHardware *hws[1]{};
        ActualNativeClockInitData init;NativeClockHardware hardware;
        Clock(const SourceClock &source,const ActualNativeClockProviderFields &fields,
            const ActualGmuClockControllerMetadata &metadata,const NativeClockFirmwareConsumer &fw):
          provider(fields),ops{source.rate,source.prepare},
          init{source.name,&ops,source.flags,0,nullptr,0,nullptr,0,nullptr,0,
            metadata.runtime_pm_enabled,metadata.provider_has_sync_state,&provider,&fw},hardware(&init){}
        void direct(NativeClockHardware &hw) {
            hws[0]=&hw;init.num_parents=1;init.parent_hws=hws;init.parent_hws_capacity=1;
        }
        void parents(size_t count) {
            init.num_parents=static_cast<uint8_t>(count);init.parent_data=data;init.parent_data_capacity=count;
        }
        static void *operator new(size_t,void *p) noexcept {return p;}
    };
    const ActualNativeGmuClockGraphInputs inputs;OSObject &storage;
    Clock *clocks[graph_count]{};
    NativeClockObservedHardware rpmh[4]{},gcc[14]{},gpucc[11]{};
    IOLock *rpmh_clock_mutex=nullptr;ZornGen7Rpmh::NativeRpmhXoPair *xo=nullptr;
    ActualRpmhXoBinding pair_bindings[2]{};GmuClockGraphResult result{};
    SourceGraph(const ActualNativeGmuClockGraphInputs &in,OSObject &owner):inputs(in),storage(owner){}
    static void *operator new(size_t,void *p) noexcept {return p;}
    Clock &clock(GmuSourceClock id){return *clocks[slot(id)];}
    void parentData(GmuSourceClock id,size_t at,GmuSourceClock parent) {
        clock(id).data[at]={&clock(parent).hardware,{},{},0};
    }
    template<size_t N> void firmwareParent(GmuSourceClock id,size_t at,const char (&name)[N]) {
        clock(id).data[at]={nullptr,{name,N},{},0};
    }
    template<size_t N,size_t M> void firmwareGlobal(GmuSourceClock id,const char (&fw)[N],const char (&global)[M]) {
        clock(id).parents(1);clock(id).data[0]={nullptr,{fw,N},{global,M},0};
    }
    void connectParents() {
        firmwareGlobal(GmuSourceClock::BiTcxo,"xo_pad","xo_pad");
        firmwareGlobal(GmuSourceClock::BiTcxoAo,"xo_pad_ao","xo_pad_ao");
        firmwareGlobal(GmuSourceClock::XoPad,"xo","xo_board");
        firmwareGlobal(GmuSourceClock::XoPadAo,"xo","xo_board");
        const GmuSourceClock pll_parents[]={GmuSourceClock::GccPll0,GmuSourceClock::GpuPll0,GmuSourceClock::GpuPll1};
        for(auto id:pll_parents) {
            clock(id).parents(1);firmwareParent(id,0,"bi_tcxo");
        }
        clock(GmuSourceClock::GccPll0Even).direct(clock(GmuSourceClock::GccPll0).hardware);
        clock(GmuSourceClock::GccGpllMain).direct(clock(GmuSourceClock::GccPll0).hardware);
        clock(GmuSourceClock::GccGpllDiv).direct(clock(GmuSourceClock::GccPll0Even).hardware);
        clock(GmuSourceClock::GpuAhb).direct(clock(GmuSourceClock::GpuHubDiv).hardware);
        clock(GmuSourceClock::GpuCxGmu).direct(clock(GmuSourceClock::GpuGmuRcg).hardware);
        clock(GmuSourceClock::GpuHubAon).direct(clock(GmuSourceClock::GpuHubRcg).hardware);
        clock(GmuSourceClock::GpuHubInt).direct(clock(GmuSourceClock::GpuHubRcg).hardware);
        clock(GmuSourceClock::GpuHubDiv).direct(clock(GmuSourceClock::GpuHubRcg).hardware);
        const GmuSourceClock ao_plls[]={GmuSourceClock::GccPll0Ao,GmuSourceClock::GccPll1Ao,GmuSourceClock::GccPll3Ao,GmuSourceClock::GccPll4Ao,GmuSourceClock::GccPll6Ao};
        for(auto id:ao_plls){clock(id).parents(1);firmwareParent(id,0,"bi_tcxo_ao");}
        clock(GmuSourceClock::GccPll0EvenAo).direct(clock(GmuSourceClock::GccPll0Ao).hardware);
        const auto cpuss=GmuSourceClock::GccCpussUbwcp;clock(cpuss).parents(7);
        firmwareParent(cpuss,0,"bi_tcxo_ao");parentData(cpuss,1,GmuSourceClock::GccPll0Ao);
        parentData(cpuss,2,GmuSourceClock::GccPll6Ao);parentData(cpuss,3,GmuSourceClock::GccPll3Ao);
        parentData(cpuss,4,GmuSourceClock::GccPll1Ao);parentData(cpuss,5,GmuSourceClock::GccPll4Ao);
        parentData(cpuss,6,GmuSourceClock::GccPll0EvenAo);
        const auto gmu=GmuSourceClock::GpuGmuRcg;clock(gmu).parents(5);
        firmwareParent(gmu,0,"bi_tcxo");parentData(gmu,1,GmuSourceClock::GpuPll0);parentData(gmu,2,GmuSourceClock::GpuPll1);
        firmwareParent(gmu,3,"gpll0_out_main");firmwareParent(gmu,4,"gpll0_out_main_div");
        const auto hub=GmuSourceClock::GpuHubRcg;clock(hub).parents(4);
        firmwareParent(hub,0,"bi_tcxo");parentData(hub,1,GmuSourceClock::GpuPll1);
        firmwareParent(hub,2,"gpll0_out_main");firmwareParent(hub,3,"gpll0_out_main_div");
    }
    void construct(NativeClockRoot &root,IORecursiveLock *prepare) {
        // Retain real immutable node/property lifetimes before copying any init
        // borrow or making a provider/core callback. Physical fields' complete
        // dependency owner was already pinned by BoardOwner before this call.
        inputs.rpmh.lifetime->retain();inputs.gcc.lifetime->retain();inputs.gpucc.lifetime->retain();
        inputs.rpmh.node->lifetime->retain();inputs.gcc.node->lifetime->retain();inputs.gpucc.node->lifetime->retain();
        rpmh_clock_mutex=IOLockAlloc();
        if(!rpmh_clock_mutex){result.assessment=GmuClockGraphAssessment::NativeAllocationRetained;return;}
        void *pair=root.allocate(sizeof(ZornGen7Rpmh::NativeRpmhXoPair),alignof(ZornGen7Rpmh::NativeRpmhXoPair));
        if(!pair){result.assessment=GmuClockGraphAssessment::NativeAllocationRetained;return;}
        xo=inputs.command_db_reader ?
            ::new(pair) ZornGen7Rpmh::NativeRpmhXoPair(*inputs.command_db_reader,prepare,rpmh_clock_mutex,inputs.rpmh_cache,inputs.rpmh_reservation) :
            ::new(pair) ZornGen7Rpmh::NativeRpmhXoPair(inputs.command_db,prepare,rpmh_clock_mutex,inputs.rpmh_cache,inputs.rpmh_reservation);
        result.command_db=xo->bindActualCommandDb();
        if(result.command_db.assessment!=ZornGen7Rpmh::XoClockBindingAssessment::SourceResourceBound) {
            result.assessment=GmuClockGraphAssessment::CommandDbRetained;return;
        }
        pair_bindings[0]={xo,false};pair_bindings[1]={xo,true};
        const NativeClockFirmwareConsumer *consumers[]={&inputs.rpmh,&inputs.gcc,&inputs.gpucc};
        size_t observed[3]={};
        for(size_t i=0;i<graph_count;++i) {
            const auto &spec=source_clocks[i];ActualNativeClockProviderFields fields{};
            if(i>=4)fields=*inputs.physical[i-4];
            else if(i>=2)fields.rpmh=&pair_bindings[i-2]; // Exact non-MMIO RPMh source, not a missing map replaced by zero.
            void *memory=root.allocate(sizeof(Clock),alignof(Clock));
            if(!memory){result.assessment=GmuClockGraphAssessment::NativeAllocationRetained;return;}
            clocks[i]=new(memory) Clock(spec,fields,inputs.controllers[spec.controller],*consumers[spec.controller]);
            ++result.hardware_constructed;
            const size_t at=observed[spec.controller]++;
            auto &entry=spec.controller==0?rpmh[at]:spec.controller==1?gcc[at]:gpucc[at];entry={spec.index,&clocks[i]->hardware};
        }
        connectParents();
        const NativeClockObservedHardware *arrays[]={rpmh,gcc,gpucc};constexpr size_t counts[]={4,14,11};
        // These are private positive HW records before registration, exactly so
        // real unregistered parent cores remain NULL/uncached. Unknown slots
        // stop lookup as unobserved, never a NULL-success or guessed errno.
        for(size_t i=0;i<3;++i) {
            result.namespace_record=root.firmware_.publishObservedProvider(*consumers[i]->node,arrays[i],counts[i],storage);
            if(result.namespace_record!=ClockNamespaceAssessment::RecordPublished) {
                result.assessment=GmuClockGraphAssessment::NamespaceRetained;return;
            }
            ++result.namespace_records;
        }
        for(size_t i=0;i<graph_count;++i) {
            result.core=root.registerActual(clocks[i]->hardware,storage);
            if(!result.core.core_initialized){result.assessment=GmuClockGraphAssessment::CoreRetained;return;}
            ++result.cores_registered;
        }
        for(size_t i=0;i<graph_count;++i) {
            const auto &spec=source_clocks[i];
            if(!root.actualCoreReady(clocks[i]->hardware,spec.name.bytes,spec.name.extent,spec.rate)) {
                result.assessment=GmuClockGraphAssessment::ParentRetained;return;
            }
        }
        result.cpu_graph_complete=true;result.assessment=GmuClockGraphAssessment::GraphRegistered;
        // No aggregate Linux probe return, physical startup success, provider
        // service or component/runtime selection is manufactured here.
    }
};
GmuClockGraphResult NativeClockRoot::materializeGmuGraph(const ActualNativeGmuClockGraphInputs &inputs,OSObject &storage)
{
    if(!NativeClockFirmwareNamespace::normal() || !registry_.framework_.prepare_gate || !registry_.framework_.enable_gate)return {};
    auto *gate=registry_.framework_.prepare_gate;IORecursiveLockLock(gate);
    if(stopped_ || registry_.stopped_ || registry_.pending_ || graph_attempted_ || list_attempted_) {IORecursiveLockUnlock(gate);return {};}
    graph_attempted_=true;GmuClockGraphResult result{};
    auto finish=[&] {if(!result.cpu_graph_complete)stopped_=true;IORecursiveLockUnlock(gate);return result;};
    bool controller_paths=false;
    switch(inputs.node_layout) {
    case ClockControllerNodeLayout::LinuxSource:
        controller_paths=consumer(inputs.gcc,"/soc/clock-controller@100000",sizeof("/soc/clock-controller@100000")) &&
            consumer(inputs.gpucc,"/soc/clock-controller@3d90000",sizeof("/soc/clock-controller@3d90000"));
        break;
    case ClockControllerNodeLayout::ZornNative26:
        // Exact emitted native layout and XNU MakeReferenceTable unit format.
        // Native node ownership/properties were validated before this frame;
        // selecting this layout changes no lookup, resource or access rights.
        controller_paths=consumer(inputs.gcc,"/gcc@100000",sizeof("/gcc@100000")) &&
            consumer(inputs.gpucc,"/arm-io/gpucc@2D90000",sizeof("/arm-io/gpucc@2D90000"));
        break;
    default:return finish();
    }
    if(!controller_paths ||
       !consumer(inputs.rpmh,"/soc/rsc@17a00000/drv@2/clock-controller",sizeof("/soc/rsc@17a00000/drv@2/clock-controller")) ||
       !actualCoreReady(inputs.registered_xo_board,"xo_board",sizeof("xo_board"),NativeRateOps::MiCodeRegisteredFixedRate))return finish();
    for(size_t i=0;i<3;++i)if(!cell(inputs.controllers[i].runtime_pm_enabled,1) || !cell(inputs.controllers[i].provider_has_sync_state,1))return finish();
    if(!inputs.physical[0] || !inputs.physical[7])return finish();
    for(size_t i=0;i<25;++i) {
        const auto *fields=inputs.physical[i];const auto &spec=source_clocks[i+4];
        if(!fields || !physicalSource(spec.id,*fields))return finish();
        const auto &controller=*inputs.physical[spec.controller==1?0:7];
        if(!sameRegion(fields->controller,controller.controller))return finish();
    }
    void *memory=allocate(sizeof(SourceGraph),alignof(SourceGraph));
    if(!memory){result.assessment=GmuClockGraphAssessment::NativeAllocationRetained;return finish();}
    source_graph_=new(memory) SourceGraph(inputs,storage);source_graph_->construct(*this,gate);result=source_graph_->result;return finish();
}
}
