/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCxGdscProbe.h"
#include "ZornGen7CxGdscSource26.inc"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7CxGdsc {
NativeCxGdscProbe::NativeCxGdscProbe(IORecursiveLock *gate,const ZornGen7RegisterConfig::Region &controller)
    :gate_(gate),controller_(controller){}
bool NativeCxGdscProbe::controlOffset(size_t &at) const
{
    const auto &r=controller_;const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if(!base || (base&3u) || ZornGen7CxGdscSource26::control_word<r.source_word_origin)return false;
    at=size_t(ZornGen7CxGdscSource26::control_word-r.source_word_origin)*4u;
    return at<=r.bytes && 4u<=r.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t NativeCxGdscProbe::readControl(size_t at) const
{const uint32_t value=OSReadLittleInt32(controller_.mapped,at);OSSynchronizeIO();return value;}
void NativeCxGdscProbe::writeControl(size_t at,uint32_t value) const
{OSSynchronizeIO();OSWriteLittleInt32(controller_.mapped,at,value);}
NativeProbeResult NativeCxGdscProbe::initializeWithActualHeldGate(IORecursiveLock *gate)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if(!gate || gate!=gate_ || !IORecursiveLockHaveLock(gate) || (__builtin_arm_rsr64("DAIF")&aif))return {};
    if(attempted_)return result_;attempted_=true;result_.attempted=true;
    size_t at=0;if(!controlOffset(at))return result_;
    // Exact gdsc_probe direct-toggle branch: disable HW trigger and SW
    // override; preserve unrelated bits and apply the actual DT wait field.
    uint32_t control=readControl(at);
    control&=~(ZornGen7CxGdscSource26::hw_control_mask|ZornGen7CxGdscSource26::sw_override_mask);
    control=(control&~ZornGen7CxGdscSource26::clk_wait_mask)|ZornGen7CxGdscSource26::clk_wait_value;
    writeControl(at,control);result_.configuration_store_returned=true;
    // gdsc_init_is_enabled observes software collapse, not PWR_ON or an ACK.
    logical_enabled_=!(readControl(at)&ZornGen7CxGdscSource26::sw_collapse_mask);
    result_.initial_logical_state_observed=true;
    if(logical_enabled_) {
        const uint32_t old=readControl(at);const uint32_t retained=old|ZornGen7CxGdscSource26::retain_ff_mask;
        if(old!=retained)writeControl(at,retained); // regmap_update_bits no-change semantics.
        result_.retain_update_returned=true;
    }
    // Source gdsc_init_hw_ctrl_mode always samples the same control word.
    hw_control_mode_=(readControl(at)&ZornGen7CxGdscSource26::hw_control_mask)!=0;
    result_.initial_hw_control_observed=true;result_.native_prefix_returned=true;return result_;
    // No enable, reset, regulator publication, notifier, retry or unwind.
}
}
