// SPDX-License-Identifier: GPL-2.0-only
#include "ZornGen7AtomicSmmuIo26.h"
#include <IOKit/IOLib.h>
#include <machine/machine_routines.h>
OSDefineMetaClassAndStructors(ZornGen7AtomicSmmuIo26,OSObject)
namespace {
bool irqMasked(){return (__builtin_arm_rsr64("DAIF")&(uint64_t(1)<<7))!=0;}
void order(){__asm__ volatile("dsb sy" ::: "memory");}
// Per-access critical section, not an IRQ-off region spanning allocation,
// grant acquisition or a polling loop. An IRQ caller remains masked on exit.
struct LocalIrqScope {
    const boolean_t prior;
    LocalIrqScope():prior(ml_set_interrupts_enabled(FALSE)){}
    ~LocalIrqScope(){ml_set_interrupts_enabled(prior);}
};
}
struct ZornGen7AtomicSmmuIo26::Storage {
    IOMemoryDescriptor &descriptor;volatile unsigned char *const mapped;
    const uint32_t physical;const size_t bytes;const ZornGen7AtomicSmmuGuard26 guard;
    bool bound=false;volatile bool busy=false;
    Storage(IOMemoryDescriptor &d,volatile unsigned char *v,uint32_t p,size_t n,
        const ZornGen7AtomicSmmuGuard26 &g):descriptor(d),mapped(v),physical(p),bytes(n),guard(g){}
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7AtomicSmmuIo26::create(OSObject &mapOwner,OSObject &guardOwner,
    IOMemoryDescriptor &descriptor,volatile unsigned char *view,uint32_t physical,size_t bytes,
    const ZornGen7AtomicSmmuGuard26 &guard,ZornGen7AtomicSmmuIo26 *&out)
{
    const uintptr_t base=reinterpret_cast<uintptr_t>(view);
    if(out || irqMasked() || !base || (base&7u) || (physical&7u) || !bytes ||
       bytes-1u>UINTPTR_MAX-base || bytes-1u>UINT32_MAX-physical ||
       !guard.admitAtomicAccess || !guard.observeAtomicAccess)return kIOReturnBadArgument;
    auto *owner=new ZornGen7AtomicSmmuIo26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;
    mapOwner.retain();guardOwner.retain();descriptor.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage(descriptor,view,physical,bytes,guard);return kIOReturnSuccess;
}
bool ZornGen7AtomicSmmuIo26::bind(ArmSmmu4KIo &out)
{
    if(!storage_ || irqMasked() || storage_->bound || out.cookie || out.register_bytes ||
       out.read32 || out.read64 || out.write32 || out.write64 || out.barrier)return false;
    storage_->bound=true;out={this,storage_->bytes,read32,read64,write32,write64,barrier};return true;
}
int ZornGen7AtomicSmmuIo26::access(size_t at,unsigned width,bool write,uint64_t &value)
{
    if(!storage_ || (width!=4 && width!=8) || (at&(width-1u)))return 1;
    auto &s=*storage_;
    if(!s.bound || at>s.bytes || width>s.bytes-at)return 1;
    LocalIrqScope irqScope;
    bool expected=false;
    if(!__atomic_compare_exchange_n(&s.busy,&expected,true,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return 1;
    const uint32_t physical=s.physical+uint32_t(at);
    int raw=s.guard.admitAtomicAccess(s.guard.cookie,s.descriptor,physical,width,write,write?value:0);
    if(!raw) {
        order();
        if(width==4) {
            auto *reg=reinterpret_cast<volatile uint32_t *>(s.mapped+at);
            if(write)*reg=uint32_t(value);else value=*reg;
        } else {
            auto *reg=reinterpret_cast<volatile uint64_t *>(s.mapped+at);
            if(write)*reg=value;else value=*reg;
        }
        order();
        raw=s.guard.observeAtomicAccess(s.guard.cookie,s.descriptor,physical,width,write,value);
    }
    __atomic_store_n(&s.busy,false,__ATOMIC_RELEASE);return raw;
}
int ZornGen7AtomicSmmuIo26::read32(void *cookie,size_t at,uint32_t *out)
{
    if(!cookie || !out || (reinterpret_cast<uintptr_t>(out)&3u))return 1;
    uint64_t value=0;const int raw=static_cast<ZornGen7AtomicSmmuIo26 *>(cookie)->access(at,4,false,value);
    if(!raw)*out=uint32_t(value);return raw;
}
int ZornGen7AtomicSmmuIo26::read64(void *cookie,size_t at,uint64_t *out)
{
    if(!cookie || !out || (reinterpret_cast<uintptr_t>(out)&7u))return 1;
    uint64_t value=0;const int raw=static_cast<ZornGen7AtomicSmmuIo26 *>(cookie)->access(at,8,false,value);
    if(!raw)*out=value;return raw;
}
int ZornGen7AtomicSmmuIo26::write32(void *cookie,size_t at,uint32_t value)
{if(!cookie)return 1;uint64_t wide=value;return static_cast<ZornGen7AtomicSmmuIo26 *>(cookie)->access(at,4,true,wide);}
int ZornGen7AtomicSmmuIo26::write64(void *cookie,size_t at,uint64_t value)
{return cookie?static_cast<ZornGen7AtomicSmmuIo26 *>(cookie)->access(at,8,true,value):1;}
int ZornGen7AtomicSmmuIo26::barrier(void *cookie)
{
    if(!cookie)return 1;
    LocalIrqScope irqScope;
    auto *owner=static_cast<ZornGen7AtomicSmmuIo26 *>(cookie);
    if(!owner->storage_ || !owner->storage_->bound ||
       __atomic_load_n(&owner->storage_->busy,__ATOMIC_ACQUIRE))return 1;
    order();return 0;
}
void ZornGen7AtomicSmmuIo26::free(){if(pinned_)return;OSObject::free();}
