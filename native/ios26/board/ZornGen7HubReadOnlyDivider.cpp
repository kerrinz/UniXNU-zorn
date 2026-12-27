/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HubReadOnlyDivider.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
HubReadOnlyDivider::HubReadOnlyDivider(IORecursiveLock *gate,const ZornGen7RegisterConfig::Region &r,const volatile bool *pm):gate_(gate),gpucc_(r),device_pm_enabled_(pm){}
DividerReadResult HubReadOnlyDivider::readWithActualHeldGate(IORecursiveLock *gate)
{
    last_={};constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if (!gate || gate!=gate_ || (__builtin_arm_rsr64("DAIF")&aif)!=0 || !IORecursiveLockHaveLock(gate)) return last_;
    if (!device_pm_enabled_ || __atomic_load_n(device_pm_enabled_,__ATOMIC_RELAXED)) {last_.assessment=DividerReadAssessment::NeedsActualRegmapDevicePm;return last_;}
    constexpr uint32_t byte=0x942cu;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);const uint32_t word=byte/4u;
    if (!base || (base&3u) || word<gpucc_.source_word_origin) return last_;const size_t at=size_t(word-gpucc_.source_word_origin)*4u;
    if (at>gpucc_.bytes || 4u>gpucc_.bytes-at || base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-3u) return last_;
    const uint32_t value=OSReadLittleInt32(gpucc_.mapped,at);OSSynchronizeIO();
    if (__atomic_load_n(device_pm_enabled_,__ATOMIC_RELAXED)) {last_.assessment=DividerReadAssessment::NeedsActualRegmapDevicePm;return last_;}
    last_.assessment=DividerReadAssessment::ActualReadReturned;last_.source_value_available=true;last_.source_value=value&15u;return last_;
}
}
