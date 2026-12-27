// SPDX-License-Identifier: GPL-2.0-only
#include "ZornGen7SmmuProgramIo26.h"
#include <IOKit/IOReturn.h>
namespace {
bool complete(const ArmSmmu4KIo &io)
{return io.cookie && io.register_bytes && io.read32 && io.read64 && io.write32 && io.write64 && io.barrier;}
}
bool ZornGen7SmmuProgramIo26::bind(const ArmSmmu4KIo &global,const ArmSmmu4KIo &context,
    size_t gr1,size_t cb,unsigned bank,uint32_t id0,uint32_t id1,uint32_t id2,const volatile uint32_t &faultLatch)
{
    if(bound_ || io_.cookie || !complete(global) || !complete(context) || bank>255 ||
       gr1>global.register_bytes || global.register_bytes-gr1<0x804u+bank*4u ||
       cb>global.register_bytes || context.register_bytes>global.register_bytes-cb ||
       context.register_bytes<0x7f8 || (gr1&3u) || (cb&7u))return false;
    global_=global;context_=context;gr1_=gr1;context_offset_=cb;bank_=bank;
    ids_[0]=id0;ids_[1]=id1;ids_[2]=id2;fault_latch_=&faultLatch;
    // Explicit callback construction across the two incompatible kit types;
    // no struct/layout/function-pointer reinterpretation is used.
    io_={this,global.register_bytes,read32,read64,write32,write64,barrier};
    bound_=true;return true;
}
ZornGen7SmmuProgramIo26::Route ZornGen7SmmuProgramIo26::route(
    size_t at,unsigned width,bool write,size_t &relative) const
{
    if(!bound_ || !fault_latch_ || __atomic_load_n(fault_latch_,__ATOMIC_ACQUIRE) || (width!=4 && width!=8) || (at&(width-1)) ||
       at>global_.register_bytes || width>global_.register_bytes-at)return Route::Denied;
    relative=at;
    if(width==4) {
        if(!write && (at==0x20 || at==0x24 || at==0x28))return Route::Global;
        if(at==gr1_+bank_*4u || at==gr1_+0x800u+bank_*4u)return Route::Global;
    }
    if(at<context_offset_ || at-context_offset_>context_.register_bytes ||
       width>context_.register_bytes-(at-context_offset_))return Route::Denied;
    relative=at-context_offset_;
    // Exact register/width/direction operations consumed by the private
    // SMMUv2 programming/TLB primitive. SMR, S2CR, ACTLR, global reset and
    // every other context are excluded. The lower real atomic guard still
    // checks actual per-access bank/epoch/security rights and observations.
    if(width==8) {
        if(relative==0x20 || relative==0x28 || (write && relative==0x620))return Route::Context;
    } else if(write) {
        switch(relative) {
            case 0:case 0x10:case 0x30:case 0x38:case 0x3c:case 0x58:
            case 0x610:case 0x618:case 0x7f0:return Route::Context;
        }
    } else {
        switch(relative) {
            case 0:case 0x10:case 0x30:case 0x38:case 0x3c:case 0x58:
            case 0x7f4:return Route::Context;
        }
    }
    return Route::Denied;
}
int ZornGen7SmmuProgramIo26::read32(void *cookie,size_t at,uint32_t *out)
{
    if(!cookie || !out)return kIOReturnBadArgument;
    auto &s=*static_cast<ZornGen7SmmuProgramIo26 *>(cookie);size_t relative=0;
    const auto r=s.route(at,4,false,relative);if(r==Route::Denied)return kIOReturnNotPermitted;
    const auto &io=r==Route::Global?s.global_:s.context_;uint32_t value=0;
    const int raw=io.read32(io.cookie,relative,&value);if(raw)return raw;
    if(r==Route::Global && (at==0x20 || at==0x24 || at==0x28) && value!=s.ids_[(at-0x20)/4])
        return kIOReturnNotReady; // Software epoch/layout mismatch, not a raw device status.
    *out=value;return raw;
}
int ZornGen7SmmuProgramIo26::read64(void *cookie,size_t at,uint64_t *out)
{
    if(!cookie || !out)return kIOReturnBadArgument;
    auto &s=*static_cast<ZornGen7SmmuProgramIo26 *>(cookie);size_t relative=0;
    const auto r=s.route(at,8,false,relative);if(r!=Route::Context)return kIOReturnNotPermitted;
    uint64_t value=0;const int raw=s.context_.read64(s.context_.cookie,relative,&value);
    if(!raw)*out=value;return raw;
}
int ZornGen7SmmuProgramIo26::write32(void *cookie,size_t at,uint32_t value)
{
    if(!cookie)return kIOReturnBadArgument;
    auto &s=*static_cast<ZornGen7SmmuProgramIo26 *>(cookie);size_t relative=0;
    const auto r=s.route(at,4,true,relative);if(r==Route::Denied)return kIOReturnNotPermitted;
    const auto &io=r==Route::Global?s.global_:s.context_;
    return io.write32(io.cookie,relative,value);
}
int ZornGen7SmmuProgramIo26::write64(void *cookie,size_t at,uint64_t value)
{
    if(!cookie)return kIOReturnBadArgument;
    auto &s=*static_cast<ZornGen7SmmuProgramIo26 *>(cookie);size_t relative=0;
    const auto r=s.route(at,8,true,relative);if(r!=Route::Context)return kIOReturnNotPermitted;
    return s.context_.write64(s.context_.cookie,relative,value);
}
int ZornGen7SmmuProgramIo26::barrier(void *cookie)
{
    if(!cookie)return kIOReturnBadArgument;
    auto &s=*static_cast<ZornGen7SmmuProgramIo26 *>(cookie);
    if(!s.bound_ || !s.fault_latch_ || __atomic_load_n(s.fault_latch_,__ATOMIC_ACQUIRE))return kIOReturnNotReady;
    return s.global_.barrier(s.global_.cookie);
}
