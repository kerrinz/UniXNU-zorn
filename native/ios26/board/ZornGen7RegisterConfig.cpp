/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RegisterConfig.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7RegisterConfig {
namespace {
// Exact logical WORD indices from retained gen7_reg.h, never physical addresses.
constexpr uint32_t falnext=0x1f8f1, fal=0x1f8f0, init=0x1f81c, boot=0x1f801;
constexpr uint32_t hfiaddr=0x1f985, hfiinfo=0x1f984, fence=0x23b11, cm3cfg=0x1f82d;
constexpr uint32_t gbif=0x3c45, vrb=0x1f9d0, logptr=0x1f9ce, rev=0x1f9cf, log=0x1f9cd;
constexpr uint32_t bus=0x1f40f, icache=0x1f400, dcache=0x1f401, bcl=0x1f841;
bool known(KnownState state) { return state==KnownState::No || state==KnownState::Yes; }
size_t offset(const Region &region, uint32_t word)
{
    return size_t(word-region.source_word_origin)*sizeof(uint32_t);
}
bool fits(const Region &region, uint32_t word)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(region.mapped);
    if (!at || (at&3u) || word<region.source_word_origin)
        return false;
    const size_t off=offset(region,word);
    return off<=region.bytes && region.bytes-off>=4 &&
        at<=UINTPTR_MAX-off && at+off<=UINTPTR_MAX-3;
}
const Region &region(const Inputs &in,uint32_t word){return word==gbif?in.gpu:in.gmu;}
bool rawValid(void *cookie,uint32_t word){const auto &in=*static_cast<const Inputs *>(cookie);return fits(region(in,word),word);}
int rawRead(void *cookie,uint32_t word,uint32_t *out){const auto &in=*static_cast<const Inputs *>(cookie);const auto &r=region(in,word);
    const uint32_t value=OSReadLittleInt32(r.mapped,offset(r,word));OSSynchronizeIO();*out=value;return 0;}
int rawWrite(void *cookie,uint32_t word,uint32_t value){const auto &in=*static_cast<const Inputs *>(cookie);const auto &r=region(in,word);
    OSSynchronizeIO();OSWriteLittleInt32(r.mapped,offset(r,word),value);return 0;}
int rawClear(void *cookie){const auto &in=*static_cast<const Inputs *>(cookie);
    __atomic_store_n(in.shared_cm3_fault,0,__ATOMIC_RELAXED);return 0;}
}
CheckedResult ConfigureChecked(const Parameters &in,const CheckedAccess &io)
{
    CheckedResult result;result.source.assessment=Assessment::UnsupportedLayout;
    if(in.source_layout!=SourceLayout::Gen7Log64KiB || in.actual_log_backing_bytes!=uint64_t(65536))return result;
    result.source.assessment=Assessment::InputUnavailable;
    if(!known(in.vrb_present) || !known(in.bcl_enabled) || !io.cookie || !io.validWord ||
       !io.read32 || !io.write32 || !io.clearSharedCm3Fault)return result;
    constexpr uint32_t required[]={falnext,fal,init,boot,hfiaddr,hfiinfo,fence,
        cm3cfg,gbif,logptr,rev,log,bus,icache,dcache};
    for(uint32_t word:required)if(!io.validWord(io.cookie,word))return result;
    if((in.vrb_present==KnownState::Yes && !io.validWord(io.cookie,vrb)) ||
       (in.bcl_enabled==KnownState::Yes && !io.validWord(io.cookie,bcl)))return result;
    auto returned=[&](int raw){result.access_status_available=true;result.last_access_status=raw;return raw==0;};
    if(!returned(io.clearSharedCm3Fault(io.cookie)))return result;
    result.source.shared_fault_cleared=1;
    auto store=[&](uint32_t word,uint32_t value){
        if(!returned(io.write32(io.cookie,word,value)))return false;
        ++result.source.register_stores_returned;return true;
    };
    if(!store(falnext,1) || !store(fal,1) || !store(init,0) || !store(boot,2) ||
       !store(hfiaddr,in.hfi_table_gmu_address) || !store(hfiinfo,1) ||
       !store(fence,(uint32_t(1)<<31)|(uint32_t(0x32)<<18)|0x8a0u) ||
       !store(cm3cfg,0x4052) || !store(gbif,0))return result;
    if(in.vrb_present==KnownState::Yes && !store(vrb,in.vrb_gmu_address))return result;
    if(!store(logptr,in.retained_log_wptr))return result;
    const uint32_t gmu_revision=((in.source_gpurev>>16)&255u)<<24 |
        ((in.source_gpurev>>8)&255u)<<16 | (in.source_gpurev&255u)<<8;
    if(!store(rev,gmu_revision))return result;
    const uint32_t encoded_log=(in.log_gmu_address&0xfffff000u) |
        ((uint32_t(in.actual_log_backing_bytes/4096u)-1u)&255u);
    if(!store(log,encoded_log) || !store(bus,1) || !store(icache,1) || !store(dcache,1))return result;
    if(in.bcl_enabled==KnownState::Yes) {
        uint32_t current=0;if(!returned(io.read32(io.cookie,bcl,&current)))return result;
        if(!store(bcl,(current&0xffu)|0x19171300u))return result;
    }
    result.source.assessment=Assessment::StoresReturned;return result;
}
Result Configure(const Inputs &in)
{
    Result refused{Assessment::UnsupportedLayout,0,0};
    if(in.source_layout!=SourceLayout::Gen7Log64KiB || in.actual_log_backing_bytes!=uint64_t(65536))return refused;
    refused.assessment=Assessment::InputUnavailable;
    const uintptr_t fault=reinterpret_cast<uintptr_t>(in.shared_cm3_fault);
    if(!fault || (fault&3u) || fault>UINTPTR_MAX-3)return refused;
    const Parameters parameters{in.hfi_table_gmu_address,in.vrb_gmu_address,in.log_gmu_address,
        in.retained_log_wptr,in.source_gpurev,in.actual_log_backing_bytes,in.vrb_present,in.bcl_enabled,in.source_layout};
    const CheckedAccess io{const_cast<Inputs *>(&in),rawValid,rawRead,rawWrite,rawClear};
    return ConfigureChecked(parameters,io).source;
}
static_assert(sizeof(size_t)==8 && sizeof(int32_t)==4,"Actual Darwin LP64 source widths");
}
