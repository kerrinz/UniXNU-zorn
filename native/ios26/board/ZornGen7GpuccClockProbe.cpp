/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GpuccClockProbe.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
NativeGpuccClockProbe::NativeGpuccClockProbe(IORecursiveLock *gate,NativeGmuPhysicalClockBindings &fields):
    gate_(gate),bindings_(fields),controller_(fields.clocks_[7].fields.controller){}
bool NativeGpuccClockProbe::fits(uint32_t byte) const
{
    if(byte&3u)return false;const uint32_t word=byte/4u;const auto &r=controller_;
    const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if(!base || (base&3u) || word<r.source_word_origin)return false;
    const size_t at=size_t(word-r.source_word_origin)*4u;
    return at<=r.bytes && 4u<=r.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t NativeGpuccClockProbe::read(uint32_t byte) const
{
    const uint32_t value=OSReadLittleInt32(controller_.mapped,size_t(byte/4u-controller_.source_word_origin)*4u);
    OSSynchronizeIO();return value;
}
void NativeGpuccClockProbe::write(uint32_t byte,uint32_t value)
{
    OSSynchronizeIO();OSWriteLittleInt32(controller_.mapped,size_t(byte/4u-controller_.source_word_origin)*4u,value);
}
bool NativeGpuccClockProbe::update(uint32_t byte)
{
    if(!fits(byte))return false;const uint32_t old=read(byte),value=old|1u;
    if(value!=old)write(byte,value);return true; // Actual returned source masked-update/no-change, not a regmap status0.
}
bool NativeGpuccClockProbe::configure(unsigned which)
{
    auto &step=result_.pll[which];auto &clock=bindings_.clocks_[16u+which];step.called=true;
    // Only the source configure body runs here. No VDD/prepare/enable operation
    // is called by this fresh synchronous wrapper; its fields stay owner-held.
    GmuPll1Prepare operation(controller_,clock.pll.vote,clock.pll_prepare.fields,clock.vdd,clock.pll.source);
    step.native_sequence_returned=operation.configureActual(bindings_.probe_configs_[which]);
    step.source_return_available=operation.result_.source_return_available;
    step.source_return=operation.result_.source_return;
    if(step.native_sequence_returned)return true;
    // Original controller probe ignores configure's raw1 for already RUN/ON.
    // Keep that exact observed1; do not turn it into a helper0 or applied config.
    return step.source_return_available && step.source_return==1;
}
GpuccProbeResult NativeGpuccClockProbe::initializeWithActualHeldGate(IORecursiveLock *gate)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if(!gate || gate!=gate_ || !IORecursiveLockHaveLock(gate) || (__builtin_arm_rsr64("DAIF")&aif))return {};
    if(attempted_)return result_;attempted_=true;
    result_.assessment=GpuccProbeAssessment::ConfigurationRetained;
    if(!configure(0) || !configure(1))return result_;
    result_.assessment=GpuccProbeAssessment::GateUpdateRetained;
    if(!update(0x9004u))return result_;result_.cxo_aon_update_returned=true;
    if(!update(0x900cu))return result_;result_.demet_update_returned=true;
    result_.assessment=GpuccProbeAssessment::LimiterStoreRetained;
    if(!fits(0x9534u))return result_;write(0x9534u,0u);result_.limiter_store_returned=true;
    result_.native_prefix_returned=true;result_.assessment=GpuccProbeAssessment::NativePrefixReturned;
    return result_; // CPU/native prefix completion only; no Linux wrapper return, core registration or runtime selection.
}
static_assert(__is_trivially_destructible(GmuPll1Prepare),"Configure wrapper does not publish itself, start requests or clean up hardware in a destructor");
}
