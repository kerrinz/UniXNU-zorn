/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7PdcRsc.h"
#include <libkern/OSByteOrder.h>
namespace ZornGen7PdcRsc {
namespace {
struct SourceStore { uint32_t word,value; };
// Actual gen7_load_pdc_ucode, then gen7_load_rsc_ucode non-Gen7.2 branch.
constexpr SourceStore pdc_program[]={{0x1148,0},{0x1140,0x80000001}};
constexpr SourceStore rscc_program[]={
    {0x4,1u<<24}, {0xb,1},
    {0xe,0}, {0xd,0}, {0x10,0}, {0xf,0}, {0x12,0x80000000}, {0x11,0},
    {0x100,0}, {0x8,0x4520}, {0x9,0x4510}, {0xa,0x4514},
    {0x180,0xeaaae5a0}, {0x181,0xe1a1ebab}, {0x182,0xa2e0a581},
    {0x183,0xecac82e2}, {0x184,0x0020edad}
};
constexpr uint64_t loaded_mask=uint64_t(1)<<5;
bool fits(const ZornGen7RegisterConfig::Region &r,uint32_t word)
{
    const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if (!base || (base&3u) || word<r.source_word_origin) return false;
    const size_t at=size_t(word-r.source_word_origin)*4u;
    return at<=r.bytes && 4u<=r.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3;
}
void store(const ZornGen7RegisterConfig::Region &r,const SourceStore &s)
{OSWriteLittleInt32(r.mapped,size_t(s.word-r.source_word_origin)*4u,s.value);}
}
Program::Program(const Inputs &inputs):inputs_(inputs){}
Result Program::run()
{
    if (attempted_) return result_;
    attempted_=true;
    const uintptr_t flags=reinterpret_cast<uintptr_t>(inputs_.actual_shared_gmu_flags);
    if (inputs_.source!=SourceVariant::PinnedGen7_9xNon2xRscc || !flags ||
        (flags&7u) || flags>UINTPTR_MAX-7) return result_;
    if (__atomic_load_n(inputs_.actual_shared_gmu_flags,__ATOMIC_RELAXED)&loaded_mask) {
        result_.assessment=Assessment::AlreadyMarkedInActualSharedState;
        return result_;
    }
    for (const auto &s:pdc_program) if (!fits(inputs_.pdc,s.word)) return result_;
    for (const auto &s:rscc_program) if (!fits(inputs_.rscc,s.word)) return result_;
    for (const auto &s:pdc_program) {store(inputs_.pdc,s);++result_.register_stores_returned;}
    for (const auto &s:rscc_program) {store(inputs_.rscc,s);++result_.register_stores_returned;}
    (void)__atomic_fetch_or(inputs_.actual_shared_gmu_flags,loaded_mask,__ATOMIC_RELAXED);
    result_.assessment=Assessment::StoresReturnedAndSoftwareMarked;
    return result_;
}
CheckedResult CheckedProgram::run()
{
    if(attempted_)return result_;attempted_=true;
    const uintptr_t flags=reinterpret_cast<uintptr_t>(inputs_.actual_shared_gmu_flags);
    if(inputs_.source!=SourceVariant::PinnedGen7_9xNon2xRscc || !flags || (flags&7u) ||
       flags>UINTPTR_MAX-7 || !inputs_.io.cookie || !inputs_.io.valid || !inputs_.io.write)return result_;
    if(__atomic_load_n(inputs_.actual_shared_gmu_flags,__ATOMIC_RELAXED)&loaded_mask){
        result_.assessment=CheckedAssessment::AlreadyMarkedInActualSharedState;return result_;
    }
    for(const auto &s:pdc_program)if(!inputs_.io.valid(inputs_.io.cookie,Region::Pdc,s.word))return result_;
    for(const auto &s:rscc_program)if(!inputs_.io.valid(inputs_.io.cookie,Region::Rscc,s.word))return result_;
    auto write=[&](Region region,const SourceStore &s){
        result_.native_return_available=false;
        result_.native_return=inputs_.io.write(inputs_.io.cookie,region,s.word,s.value);
        result_.native_return_available=true;
        if(result_.native_return){result_.assessment=CheckedAssessment::NativeAccessFailed;return false;}
        ++result_.register_stores_returned;return true;
    };
    for(const auto &s:pdc_program)if(!write(Region::Pdc,s))return result_;
    for(const auto &s:rscc_program)if(!write(Region::Rscc,s))return result_;
    (void)__atomic_fetch_or(inputs_.actual_shared_gmu_flags,loaded_mask,__ATOMIC_RELAXED);
    result_.assessment=CheckedAssessment::StoresReturnedAndSoftwareMarked;return result_;
}
static_assert(sizeof(uint64_t)==sizeof(unsigned long) && sizeof(size_t)==8, "Actual LP64 GMU flags/source API");
static_assert(__atomic_always_lock_free(8,nullptr), "No lock/provider helper substituted for actual shared bitop");
static_assert(sizeof(pdc_program)/sizeof(SourceStore)==2 && sizeof(rscc_program)/sizeof(SourceStore)==17, "Pinned source stores");
}
