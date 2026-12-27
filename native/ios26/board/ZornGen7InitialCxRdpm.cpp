/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7InitialCxRdpm.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
InitialCxRdpm::InitialCxRdpm(const ActualInitialCxRdpmFields &fields,uint32_t level):fields_(fields),level_(level){}
bool InitialCxRdpm::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
InitialCxRdpmResult InitialCxRdpm::run()
{
    if (attempted_) return result_;attempted_=true;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=InitialCxRdpmAssessment::IrqContextUnavailable;return result_;}
    const auto &f=fields_;const uintptr_t table=reinterpret_cast<uintptr_t>(f.gmu_frequencies);
    if (!cell(f.gmu_frequencies,4) || size_t(level_)>=f.frequency_array_capacity ||
        size_t(level_)*4u>UINTPTR_MAX-table ||
        table+size_t(level_)*4u>UINTPTR_MAX-3u) return result_;
    const uint32_t frequency=__atomic_load_n(&f.gmu_frequencies[level_],__ATOMIC_RELAXED);
    result_=reportFrequency(f,frequency);return result_;
}
InitialCxRdpmResult InitialCxRdpm::reportFrequency(const ActualInitialCxRdpmFields &f,uint32_t frequency)
{
    InitialCxRdpmResult out{};
    out.actual_frequency_hz=frequency;
    out.actual_frequency_available=true;
    const uint32_t caller_khz=out.actual_frequency_hz/1000u;
    if (!cell(f.rdpm_cx_mapping,8)) return out;
    volatile void *const mapping=*f.rdpm_cx_mapping;
    if (!mapping) {
        out.assessment=InitialCxRdpmAssessment::ObservedNullMappingSourceSkip;
        out.source_step_returned=true;return out;
    }
    if (!cell(f.rdpm_cx_mapping_bytes,8)) return out;
    const uint64_t bytes=__atomic_load_n(f.rdpm_cx_mapping_bytes,__ATOMIC_RELAXED);
    constexpr size_t offset=0xf14u;const uintptr_t base=reinterpret_cast<uintptr_t>(mapping);
    if ((base&3u) || bytes<offset || 4u>bytes-offset || base>UINTPTR_MAX-offset || base+offset>UINTPTR_MAX-3u) return out;
    OSWriteLittleInt32(mapping,offset,caller_khz/1000u); // Actual relaxed store;source helper's SECOND division.
    OSSynchronizeIO(); // Actual source wmb after the store,not fabricated ACK/readback.
    out.assessment=InitialCxRdpmAssessment::NativeStoreReturned;out.source_step_returned=true;return out;
}
InitialCxRdpmResult InitialCxRdpm::reportFromActualGmuScale(const ActualInitialCxRdpmFields &fields,uint32_t frequency,IORecursiveLock *gate)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if (!gate || (__builtin_arm_rsr64("DAIF")&aif)!=0 || !IORecursiveLockHaveLock(gate)) return {};
    return reportFrequency(fields,frequency); // Exact caller's already-read operand;no table reread or supplied setter success.
}
static_assert(sizeof(size_t)==8,"Actual native LP64 indexing width");
}
