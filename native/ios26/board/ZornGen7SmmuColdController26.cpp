// SPDX-License-Identifier: GPL-2.0-only
#include "ZornGen7SmmuColdController26.h"
namespace ZornGen7SmmuCold26 {
namespace {
bool span(const ArmSmmu4KIo &io,size_t at){return !(at&3u) && at<=io.register_bytes && 4u<=io.register_bytes-at;}
bool stopped(const volatile uint32_t &fault){return __atomic_load_n(&fault,__ATOMIC_ACQUIRE)!=0;}
bool access(const ArmSmmu4KIo &io,size_t at,bool write,uint32_t &value,
    const volatile uint32_t &fault,Result &r)
{
    if(stopped(fault) || !span(io,at))return false;
    r.lastOffset=at;r.lastWrite=write;r.lastValue=write?value:0;r.lastReturned=false;
    r.lastRaw=write?io.write32(io.cookie,at,value):io.read32(io.cookie,at,&value);r.lastReturned=true;
    if(!r.lastRaw && !write)r.lastValue=value;
    return !r.lastRaw && !stopped(fault);
}
bool store(const ArmSmmu4KIo &io,size_t at,uint32_t value,const volatile uint32_t &fault,Result &r)
{return access(io,at,true,value,fault,r);}
bool barrier(const ArmSmmu4KIo &io,const volatile uint32_t &fault,Result &r)
{if(stopped(fault))return false;r.lastReturned=false;r.lastRaw=io.barrier(io.cookie);r.lastReturned=true;return !r.lastRaw && !stopped(fault);}
}
bool ExpectedCr0(const Geometry &g,uint32_t before,uint32_t &out)
{
    if(!(before&1u) || !g.groups || g.groups>256 || !g.banks || g.banks>256)return false;
    // Exact source fault-enable,VMIDPNE/PTM,CLIENTPD/USFCFG,FB/BSU,optional
    // ID-derived VMID16/EXIDS and SHCFG_NSH operations. No address width,ASID
    // or foreign stream assignment is selected by these global field writes.
    uint32_t value=before|UINT32_C(0x36)|(1u<<11)|(1u<<12)|(1u<<10);
    value&=~(1u|(1u<<13)|(3u<<14)|(3u<<22));
    if(g.id[2]&(1u<<15))value|=1u<<31;
    if(g.id[0]&(1u<<8))value|=1u<<3;
    value|=3u<<22;out=value;return true;
}
IOReturn Initialize(const ArmSmmu4KIo &io,const Geometry &g,uint32_t before,
    unsigned budget,const volatile uint32_t &fault,Result &r)
{
    if(r.attempted || !io.cookie || !io.read32 || !io.write32 || !io.barrier || !budget || budget>1048576 ||
       !ExpectedCr0(g,before,r.cr0Expected) || !g.stride || (g.stride&(g.stride-1u)) ||
       g.contextBase>io.register_bytes || g.banks>(io.register_bytes-g.contextBase)/g.stride ||
       g.stride<0x5cu || !span(io,0x74) || !span(io,0xc00u+size_t(g.groups-1u)*4u) ||
       (g.matching && !span(io,0x800u+size_t(g.groups-1u)*4u)))return kIOReturnBadArgument;
    r.attempted=true;r.cr0Before=before;
    // Preserve actual pre-init fields. These are observations under the real
    // grant,not evidence from which a whole-controller lease can be inferred.
    uint32_t current=0;
    for(unsigned i=0;i<3;++i){if(!access(io,0x20u+i*4u,false,current,fault,r))return kIOReturnIOError;if(current!=g.id[i])return kIOReturnNotReady;}
    if(!access(io,0,false,current,fault,r))return kIOReturnIOError;if(current!=before)return kIOReturnNotReady;
    for(unsigned i=0;i<g.groups;++i){
        if(!access(io,0xc00u+size_t(i)*4u,false,r.s2crBefore[i],fault,r) ||
           (g.matching && !access(io,0x800u+size_t(i)*4u,false,r.smrBefore[i],fault,r)))return kIOReturnIOError;
        ++r.snapshotGroups;
    }
    for(unsigned i=0;i<g.banks;++i){const size_t cb=g.contextBase+size_t(i)*g.stride;
        if(!access(io,cb,false,r.sctlrBefore[i],fault,r) || !access(io,cb+0x58u,false,r.fsrBefore[i],fault,r))return kIOReturnIOError;
        ++r.snapshotBanks;
    }
    r.stage=Stage::Observed;
    // Source arm_smmu_device_reset: clear actual old GFSR,then initialize
    // unassigned stream groups and banks. This is initialization,not recovery.
    r.stage=Stage::GlobalFault;
    if(!access(io,0x48,false,r.globalFsrBefore,fault,r) || !store(io,0x48,r.globalFsrBefore,fault,r))return kIOReturnIOError;
    r.stage=Stage::Streams;
    for(unsigned i=0;i<g.groups;++i){
        // Source S2CR_TYPE_FAULT(2),default privcfg/cbndx,SHCFG_NSH(3).
        // EXIDVALID and ordinary SMR.VALID both remain clear.
        if(!store(io,0xc00u+size_t(i)*4u,0x20300u,fault,r) ||
           (g.matching && !store(io,0x800u+size_t(i)*4u,0,fault,r)))return kIOReturnIOError;
        ++r.streamsInitialized;
    }
    r.stage=Stage::Contexts;
    for(unsigned i=0;i<g.banks;++i){const size_t cb=g.contextBase+size_t(i)*g.stride;
        if(!store(io,cb,0,fault,r) || !store(io,cb+0x58u,0xc00001feu,fault,r))return kIOReturnIOError;
        ++r.banksInitialized;
    }
    r.stage=Stage::Invalidation;
    if(!store(io,0x6c,UINT32_MAX,fault,r) || !store(io,0x68,UINT32_MAX,fault,r) || !barrier(io,fault,r))return kIOReturnIOError;
    // Real bounded poll count,not a claim of Linux wall-clock equivalence.
    r.stage=Stage::Synchronization;
    if(!store(io,0x70,UINT32_MAX,fault,r) || !barrier(io,fault,r))return kIOReturnIOError;
    bool synced=false;
    for(unsigned i=0;i<budget;++i){
        if(!access(io,0x74,false,r.syncStatus,fault,r))return kIOReturnIOError;++r.syncReads;
        if(!(r.syncStatus&1u)){synced=true;break;}
    }
    if(!synced)return kIOReturnTimeout;
    // Actual state checks before opening global client access. The vendor
    // qsmmuv500_adreno_impl selected by this K80 DT has no .reset callback.
    for(unsigned i=0;i<g.groups;++i){
        if(!access(io,0xc00u+size_t(i)*4u,false,current,fault,r))return kIOReturnIOError;
        if(current!=0x20300u)return kIOReturnNotReady;
        if(g.matching){if(!access(io,0x800u+size_t(i)*4u,false,current,fault,r))return kIOReturnIOError;if(current)return kIOReturnNotReady;}
    }
    for(unsigned i=0;i<g.banks;++i){const size_t cb=g.contextBase+size_t(i)*g.stride;
        if(!access(io,cb,false,current,fault,r))return kIOReturnIOError;if(current)return kIOReturnNotReady;
        if(!access(io,cb+0x58u,false,current,fault,r))return kIOReturnIOError;if(current&0xc00001feu)return kIOReturnNotReady;
    }
    if(!access(io,0,false,current,fault,r))return kIOReturnIOError;if(current!=before)return kIOReturnNotReady;
    if(!access(io,0x48,false,r.globalFsrAfter,fault,r))return kIOReturnIOError;if(r.globalFsrAfter)return kIOReturnNotReady;
    r.stage=Stage::Enable;
    if(!barrier(io,fault,r) || !store(io,0,r.cr0Expected,fault,r) || !barrier(io,fault,r) ||
       !access(io,0,false,r.cr0Readback,fault,r))return kIOReturnIOError;
    if(r.cr0Readback!=r.cr0Expected)return kIOReturnNotReady;
    r.stage=Stage::Returned;r.complete=true;return kIOReturnSuccess;
}
}
