/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisBranchClock26.h"
namespace {
using namespace ZornGen7Clock;
constexpr GccGpuBranchSource videoBranchSources26[]={
    GccGpuBranchSource::MiCodeD9e81e6VideoMvs0Branch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs0ShiftBranch,
    GccGpuBranchSource::MiCodeD9e81e6VideoMvs0cBranch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs0cShiftBranch,
    GccGpuBranchSource::MiCodeD9e81e6VideoMvs1Branch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs1ShiftBranch,
    GccGpuBranchSource::MiCodeD9e81e6VideoMvs1cBranch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs1cShiftBranch};
constexpr NativeClockSourceOps videoBranchOps26{NativeRateOps::MiCodeVideoBranch2,NativePrepareOps::MiCodeVideoBranch2Regmap};
}
IrisBranchClock26::IrisBranchClock26(unsigned index,ZornGen7RegisterConfig::Region region,IORecursiveLock &gate,
    ZornGen7Clock::NativeClockHardware &parent,const ZornGen7Clock::NativeClockFirmwareConsumer &consumer,
    const volatile bool &pm,const volatile bool &sync):parents_{&parent}
{
    const auto source=videoBranchSources26[index];const char *name=videoClockBranchName(source);
    size_t extent=0;while(name[extent])++extent;
    // These descriptors use real regmap prepare/unprepare/PRE/POST callbacks
    // with source-zero VDD data. The CCF core supplies its actual rate/counts.
    vdd_={&gate,nullptr,&rate_max_,0,&rate_count_,&level_,nullptr,0,&class_count_,&primary_};
    hooks_={vdd_,nullptr,nullptr,nullptr,0,&primary_};atomic_={region,source};
    provider_.controller=region;provider_.atomic.gcc=&atomic_;provider_.vdd=&vdd_;provider_.rate_hooks=&hooks_;
    init_.name={name,extent+1};init_.ops=&videoBranchOps26;init_.flags=1u<<2;init_.num_parents=1;
    init_.parent_hws=parents_;init_.parent_hws_capacity=1;init_.provider=&provider_;init_.firmware_consumer=&consumer;
    init_.runtime_pm_enabled=&pm;init_.provider_has_sync_state=&sync;
}
