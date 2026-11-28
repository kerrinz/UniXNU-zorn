/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisDividerClock26.h"
namespace {
using namespace ZornGen7Clock;
constexpr ReadOnlyDividerSource videoDividerSources26[]={ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs0,
    ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs0c,ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs1,ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs1c};
constexpr NativeClockSourceOps videoDividerOps26[]={
    {NativeRateOps::MiCodeVideoMvs0ReadOnlyDiv,NativePrepareOps::MiCodeVideoMvs0DivNoPrepare},
    {NativeRateOps::MiCodeVideoMvs0cReadOnlyDiv,NativePrepareOps::MiCodeVideoMvs0cDivNoPrepare},
    {NativeRateOps::MiCodeVideoMvs1ReadOnlyDiv,NativePrepareOps::MiCodeVideoMvs1DivNoPrepare},
    {NativeRateOps::MiCodeVideoMvs1cReadOnlyDiv,NativePrepareOps::MiCodeVideoMvs1cDivNoPrepare}};
}
IrisDividerClock26::IrisDividerClock26(unsigned index,ZornGen7RegisterConfig::Region region,IORecursiveLock &gate,
    ZornGen7Clock::NativeClockHardware &parent,const ZornGen7Clock::NativeClockFirmwareConsumer &consumer,
    const volatile bool &pm,const volatile bool &sync):divider_(&gate,region,&pm,videoDividerSources26[index]),parents_{&parent}
{
    const char *name=readOnlyDividerName(videoDividerSources26[index]);size_t extent=0;while(name[extent])++extent;
    provider_.controller=region;provider_.divider=&divider_;
    init_.name={name,extent+1};init_.ops=&videoDividerOps26[index];init_.flags=1u<<2;init_.num_parents=1;
    init_.parent_hws=parents_;init_.parent_hws_capacity=1;init_.provider=&provider_;init_.firmware_consumer=&consumer;
    init_.runtime_pm_enabled=&pm;init_.provider_has_sync_state=&sync;
}
