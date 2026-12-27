/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7PhysicalClockBindings.h"
namespace ZornGen7Clock {
#include "ZornGen7PhysicalClockSource.inc"
NativeGmuPhysicalClockBindings::Class::Class(IOLock *gate,ZornGen7Rpmh::NativeVddRail &rail):
    levels(ZornGen7PhysicalClockSource::levels),regulators(ZornGen7PhysicalClockSource::regulators),
    current(levels),rails{&rail},
    fields{&levels,&regulators,&current,votes,sizeof(votes)/sizeof(votes[0]),
        ZornGen7PhysicalClockSource::corners,sizeof(ZornGen7PhysicalClockSource::corners)/sizeof(int32_t),rails,1},vote(gate,fields){}
NativeGmuPhysicalClockBindings::NativeGmuPhysicalClockBindings(const ActualGmuPhysicalClockInputs &in,IORecursiveLock *gate):
    prepare_gate_(gate),classes_{{&in.global_vdd_gate,in.gcc_cx},{&in.global_vdd_gate,in.gpu_cx},
        {&in.global_vdd_gate,in.gpu_mx},{&in.global_vdd_gate,in.gpu_mxc}},
    hub_divider_(gate,in.gpucc,in.gpucc_regmap_device_pm),
    probe_configs_{ZornGen7PhysicalClockSource::probe_pll0,ZornGen7PhysicalClockSource::probe_pll1},
    graph_fields_{in.registered_xo_board,{in.device_names[0],in.device_names[1],in.device_names[2]},
        {in.controllers[0],in.controllers[1],in.controllers[2]}, {},in.command_db,in.rpmh_cache,in.rpmh_reservation,in.command_db_reader}
{
    for(size_t i=0;i<25;++i) {
        auto &c=clocks_[i];const auto &source=ZornGen7PhysicalClockSource::clocks[i];
        c.fields.controller=(i<7 || i>=18)?in.gcc:in.gpucc;
        c.rate_max=source.rate_max;c.num_rate_max=c.rate_max?ZornGen7PhysicalClockSource::num_rate_max:0;
        c.num_classes=int32_t(source.class_count);
        for(size_t j=0;j<source.class_count;++j)c.classes[j]=&classes_[source.classes[j]].vote;
        if(source.primary>=0)c.primary=source.primary==4?nullptr:&classes_[source.primary].vote;
        c.vdd={gate,nullptr,&c.rate_max,size_t(c.num_rate_max),&c.num_rate_max,&c.vdd_level,
            c.num_classes?c.classes:nullptr,size_t(c.num_classes),&c.num_classes,&c.primary};
        c.rate_hooks={c.vdd,nullptr,nullptr,c.num_classes?c.classes:nullptr,size_t(c.num_classes),&c.primary};
        c.vote_register=source.vote_register;c.vote_mask=source.vote_mask;
        c.pll={c.fields.controller,{&c.vote_register,&c.vote_mask,&c.inverted},&c.pll_flags,PllEnableSource::Unknown};
        c.pll_prepare={&c.pll,{&c.pll_flags,&c.prepare_config,nullptr}};
        // Actual CCF callers supply the real new-rate/parent-rate/prepare-count
        // directly. Standalone-only input cells stay unavailable; no fake getter.
        c.rcg_rate={nullptr,nullptr,&c.current_frequency,&c.configured_frequency};
        c.rcg={c.fields.controller,{&c.current_frequency,&c.configured_frequency},RcgSource::Unknown};
        c.branch={c.fields.controller,nullptr,BranchSource::Unknown};
        c.gcc={c.fields.controller,GccGpuBranchSource::Unknown};
        graph_fields_.physical[i]=&c.fields;
    }
    auto gcc=[&](size_t index,GccGpuBranchSource source,bool prepare) {
        auto &c=clocks_[index];c.gcc.source=source;c.fields.atomic.gcc=&c.gcc;
        if(prepare){c.fields.vdd=&c.vdd;c.fields.rate_hooks=&c.rate_hooks;}
    };
    auto branch=[&](size_t index,BranchSource source) {
        auto &c=clocks_[index];c.branch.source=source;c.fields.atomic.branch=&c.branch;
    };
    auto rcg=[&](size_t index,RcgSource source) {
        auto &c=clocks_[index];c.rcg.source=source;c.fields.atomic.rcg=&c.rcg;c.fields.rcg_rate=&c.rcg_rate;
        c.fields.vdd=&c.vdd;c.fields.rate_hooks=&c.rate_hooks;
    };
    auto pll=[&](size_t index,PllEnableSource source,bool programmable) {
        auto &c=clocks_[index];c.pll.source=source;c.fields.atomic.pll=&c.pll;
        c.fields.vdd=&c.vdd;c.fields.rate_hooks=&c.rate_hooks;c.fields.pll_min_supported=&c.minimum;
        c.fields.pll_vco=&c.vco;c.fields.num_vco=&c.num_vco;
        if(programmable) {
            c.vco=ZornGen7PhysicalClockSource::vco;c.num_vco=sizeof(ZornGen7PhysicalClockSource::vco)/sizeof(NativePllVcoRange);
            c.fields.vco_capacity=c.num_vco;c.fields.pll_prepare=&c.pll_prepare;c.fields.pll_rate=&c.pll_rate;
        }
        // Pinned OLE configure does not assign pll->config. Its original NULL
        // prepare cell stays NULL, independently of the two real probe configs.
    };
    gcc(0,GccGpuBranchSource::MiCodeD9e81e6DdrssGpuAxi,false);
    pll(1,PllEnableSource::MiCodeD9e81e6GccFixedGpll0,false);
    // GccPll0Even has no atomic enable/prepare or VDD callbacks.
    gcc(3,GccGpuBranchSource::MiCodeD9e81e6Gpll0Main,true);
    gcc(4,GccGpuBranchSource::MiCodeD9e81e6Gpll0Div,true);
    gcc(5,GccGpuBranchSource::MiCodeD9e81e6GpuMemnoc,true);
    gcc(6,GccGpuBranchSource::MiCodeD9e81e6GpuSnocDvm,true);
    gcc(7,GccGpuBranchSource::MiCodeD9e81e6GpuAhb,true);
    branch(8,BranchSource::MiCodeD9e81e6PineappleCxGmu);
    gcc(9,GccGpuBranchSource::MiCodeD9e81e6GpuCxo,true);
    rcg(10,RcgSource::MiCodeD9e81e6PineappleGmu);
    gcc(11,GccGpuBranchSource::MiCodeD9e81e6Hlos1SmmuVote,true);
    branch(12,BranchSource::MiCodeD9e81e6PineappleHubAon);
    rcg(13,RcgSource::MiCodeD9e81e6PineappleHub);
    branch(14,BranchSource::MiCodeD9e81e6PineappleHubCxInt);
    clocks_[15].fields.divider=&hub_divider_;
    pll(16,PllEnableSource::MiCodeD9e81e6PineapplePll0,true);
    pll(17,PllEnableSource::MiCodeD9e81e6PineapplePll1,true);
    rcg(18,RcgSource::MiCodeD9e81e6GccCpussUbwcp);
    pll(19,PllEnableSource::MiCodeD9e81e6GccFixedGpll0Ao,false);
    pll(21,PllEnableSource::MiCodeD9e81e6GccFixedGpll1Ao,false);
    pll(22,PllEnableSource::MiCodeD9e81e6GccFixedGpll3Ao,false);
    pll(23,PllEnableSource::MiCodeD9e81e6GccFixedGpll4Ao,false);
    pll(24,PllEnableSource::MiCodeD9e81e6GccFixedGpll6Ao,false);
    // Slot20 is the AO GPLL0 postdivider; it owns no VDD or enable callback.
}
// Real AO class is created AFTER the original physical fields. Bind before
// registration, under the same native prepare gate; no proxy vote or callback.
bool NativeGmuPhysicalClockBindings::bindAoClass(ZornGen7Rpmh::NativeVddClassVote &ao)
{
    if(!prepare_gate_)return false;IORecursiveLockLock(prepare_gate_);
    if(ao_class_bound_){IORecursiveLockUnlock(prepare_gate_);return false;}
    for(size_t i=18;i<25;++i)if(ZornGen7PhysicalClockSource::clocks[i].primary==4 && clocks_[i].primary) {
        IORecursiveLockUnlock(prepare_gate_);return false;
    }
    for(size_t i=18;i<25;++i)if(ZornGen7PhysicalClockSource::clocks[i].primary==4)clocks_[i].primary=&ao;
    ao_class_bound_=true;IORecursiveLockUnlock(prepare_gate_);return true;
}
static_assert(ZornGen7PhysicalClockSource::levels==10 && ZornGen7PhysicalClockSource::num_rate_max==11);
static_assert(sizeof(ZornGen7PhysicalClockSource::clocks)/sizeof(ZornGen7PhysicalClockSource::clocks[0])==25);
}
