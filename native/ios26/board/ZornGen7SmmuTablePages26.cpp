/* SPDX-License-Identifier: MIT */
#include "ZornGen7SmmuTablePages26.h"
// This exact include resolves the current26 native implementation used by the
// full reference kernel, not the old same-named component/native headers.
#include "Adreno740/NativeAdrenoMemory.h"
#include <IOKit/IOLib.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
OSDefineMetaClassAndStructors(ZornGen7SmmuTablePages26,OSObject)
namespace {
bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}
bool supportedWidth(unsigned bits)
{return bits==32 || bits==36 || bits==40 || bits==42 || bits==44 || bits==48;}
struct Page {
    Page *next=nullptr;
    Page *physicalNext=nullptr, *mappingNext=nullptr;
    NativeAdrenoMemory memory;
    uint64_t physical=0;uintptr_t mapping=0;size_t owned_bytes=0;
    bool published=false,held=false;
    static void *operator new(size_t,void *p) noexcept{return p;}
};
bool overlap(uint64_t a,uint64_t bytes,uint64_t b,uint64_t other)
{return a<b+other && b<a+bytes;}
}
struct ZornGen7SmmuTablePages26::Storage {
    IORecursiveLock &gate;const unsigned output_bits;
    OSObject *creator=nullptr,*neverInstalledCreator=nullptr;
    Page *pages=nullptr;bool stopped=false,busy=false;size_t count=0;
    ZornSmmuSparse4KTablePages provider{};IOReturn last_native=kIOReturnNotReady;
    // Each owned allocation is aligned to its 4 KiB or 16 KiB size.
    // All its bytes therefore belong to the same 16 KiB bucket key.
    enum : unsigned { BucketCount = 128 };
    Page *physicalBuckets[BucketCount]{}, *mappingBuckets[BucketCount]{};
    static unsigned bucket(uint64_t key) {
        return unsigned((key ^ (key >> 7) ^ (key >> 14)) & (BucketCount - 1));
    }
    void indexPage(Page *page) {
        auto &physical = physicalBuckets[bucket(page->physical >> 14)];
        auto &mapping = mappingBuckets[bucket(page->mapping >> 14)];
        page->physicalNext = physical;
        page->mappingNext = mapping;
        physical = mapping = page;
    }
    bool overlapsOwned(uint64_t physical, uint64_t bytes) const {
        // Caller validated the nonempty, nonwrapping half-open range.
        const uint64_t first = physical >> 14;
        const uint64_t last = (physical + bytes - 1) >> 14;
        if (last - first < 4) {
            for (uint64_t key = first; key <= last; ++key)
                for (auto *p = physicalBuckets[bucket(key)]; p; p = p->physicalNext)
                    if (overlap(physical, bytes, p->physical, p->owned_bytes)) return true;
            return false;
        }
        for (auto *p = pages; p; p = p->next)
            if (p->owned_bytes && overlap(physical, bytes, p->physical, p->owned_bytes)) return true;
        return false;
    }
    Storage(IORecursiveLock &g,unsigned bits):gate(g),output_bits(bits){}
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7SmmuTablePages26::create(IORecursiveLock &gate,OSObject &domain,
    unsigned bits,ZornGen7SmmuTablePages26 *&out)
{
    if(out || !normal() || !IORecursiveLockHaveLock(&gate) || !supportedWidth(bits))return kIOReturnBadArgument;
    auto *owner=new ZornGen7SmmuTablePages26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;domain.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage(gate,bits);
    owner->storage_->creator=&domain;owner->storage_->provider={owner,allocate,find,overlaps};return kIOReturnSuccess;
}
IOReturn ZornGen7SmmuTablePages26::allocate4K(PageHandle &out)
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate) ||
       out.physical || out.mapping)return kIOReturnNotReady;
    auto &s=*storage_;if(s.stopped || s.busy || s.count==SIZE_MAX)return kIOReturnNotReady;
    s.busy=true;
    auto fail=[&](IOReturn raw){s.last_native=raw;s.stopped=true;s.busy=false;return raw;};
    void *memory=IOMallocZero(sizeof(Page));if(!memory)return fail(kIOReturnNoMemory);
    auto *page=new(memory) Page;page->next=s.pages;s.pages=page;
    // Link the actual owner BEFORE allocation and retain the state returned by
    // the current native allocator, including quarantine. No owner unwind/replay.
    const size_t budget=NativeAdrenoMemory::backingBudget(4096);
    if(!budget)return fail(kIOReturnUnsupported);
    IOReturn raw=page->memory.allocate(4096,s.output_bits,true,budget,false);
    if(raw!=kIOReturnSuccess)return fail(raw);
    auto &m=page->memory;
    if(m.quarantined() || m.imported() || m.pooled() || m.readOnly() || m.writeCombined() ||
       m.deviceReferences() || !m.descriptor() || !m.mapping() || m.bytes()!=4096 ||
       m.spanCount()!=1 || !m.spans() || m.spans()[0].offset || m.spans()[0].bytes!=4096 ||
       m.ownedSpanCount()!=1 || !m.ownedSpans() || m.ownedSpans()[0].offset ||
       m.ownedSpans()[0].bytes!=m.ownedBytes() || m.ownedBytes()!=budget ||
       (m.cpuPageBytes()!=4096 && m.cpuPageBytes()!=16384) || m.ownedBytes()!=m.cpuPageBytes())
        return fail(kIOReturnUnsupported);
    const uint64_t physical=m.spans()[0].physical;
    const uintptr_t mapping=reinterpret_cast<uintptr_t>(m.mapping());
    const uint64_t limit=UINT64_C(1)<<s.output_bits;
    if(!physical || physical!=m.ownedSpans()[0].physical ||
       ((physical|mapping)&(m.cpuPageBytes()-1u)) || physical>=limit ||
       m.ownedBytes()>limit-physical || mapping>UINTPTR_MAX-m.ownedBytes())return fail(kIOReturnBadArgument);
    // Exclusion covers each complete native CPU page, including 16K padding.
    // No second table/owner silently borrows that padding or a clipped alias.
    for(auto *other=page->next;other;other=other->next)
        if(other->owned_bytes && (overlap(physical,m.ownedBytes(),other->physical,other->owned_bytes) ||
           overlap(mapping,m.ownedBytes(),other->mapping,other->owned_bytes)))return fail(kIOReturnBadArgument);
    page->physical=physical;page->mapping=mapping;page->owned_bytes=m.ownedBytes();
    s.indexPage(page);
    // NativeAdrenoMemory performs real zeroing and whole-CPU-page publication;
    // the returned logical table is 4K, the retained backing is the actual ABI.
    raw=m.publishForDevice(0,4096,false);if(raw!=kIOReturnSuccess)return fail(raw);
    page->published=true;
    raw=m.holdForDevice();if(raw!=kIOReturnSuccess)return fail(raw);
    page->held=true;++s.count;s.busy=false;s.last_native=raw;
    out.physical=physical;out.mapping=static_cast<volatile uint64_t *>(m.mapping());
    return kIOReturnSuccess;
}
const ZornSmmuSparse4KTablePages *ZornGen7SmmuTablePages26::provider()
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate) ||
       storage_->stopped || storage_->busy || !storage_->count)return nullptr;
    return &storage_->provider;
}
ZornSmmuSparse4KLiveVisibility ZornGen7SmmuTablePages26::visibility()
{return provider()?ZornSmmuSparse4KLiveVisibility{this,publish}:ZornSmmuSparse4KLiveVisibility{};}
int ZornGen7SmmuTablePages26::allocate(void *cookie,uint64_t *physical,volatile uint64_t **mapping)
{
    if(!cookie || !physical || !mapping)return 1;
    auto *owner=static_cast<ZornGen7SmmuTablePages26 *>(cookie);PageHandle page{};
    const auto raw=owner->allocate4K(page);if(raw!=kIOReturnSuccess)return 1;
    *physical=page.physical;*mapping=page.mapping;return 0;
}
volatile uint64_t *ZornGen7SmmuTablePages26::find(void *cookie,uint64_t physical)
{
    if(!cookie)return nullptr;auto *owner=static_cast<ZornGen7SmmuTablePages26 *>(cookie);
    if(!owner->provider())return nullptr;
    for(auto *p=owner->storage_->physicalBuckets[Storage::bucket(physical >> 14)];p;p=p->physicalNext)
        if(p->held && p->published && p->physical==physical)return reinterpret_cast<volatile uint64_t *>(p->mapping);
    return nullptr;
}
int ZornGen7SmmuTablePages26::overlaps(void *cookie,uint64_t physical,uint64_t bytes)
{
    if(!cookie)return 1;auto *owner=static_cast<ZornGen7SmmuTablePages26 *>(cookie);
    if(!owner->provider() || physical>UINT64_MAX-bytes)return 1;
    if(!bytes)return 0;
    return owner->storage_->overlapsOwned(physical,bytes);
}
int ZornGen7SmmuTablePages26::publish(void *cookie,volatile uint64_t *mapping,size_t bytes)
{
    if(!cookie || !mapping || bytes!=4096)return 1;
    auto *owner=static_cast<ZornGen7SmmuTablePages26 *>(cookie);if(!owner->provider())return 1;
    auto &s=*owner->storage_;
    for(auto *p=s.mappingBuckets[Storage::bucket(reinterpret_cast<uintptr_t>(mapping) >> 14)];p;p=p->mappingNext)if(p->held && p->published && p->mapping==reinterpret_cast<uintptr_t>(mapping)) {
        s.busy=true;const auto raw=p->memory.publishForDevice(0,4096,false);
        s.busy=false;s.last_native=raw;if(raw!=kIOReturnSuccess)s.stopped=true;
        return raw==kIOReturnSuccess?0:1;
    }
    return 1;
}
void ZornGen7SmmuTablePages26::free(){if(pinned_)return;OSObject::free();}

bool ZornGen7SmmuTablePages26::quarantined() const
{return !storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate) || storage_->stopped;}
void ZornGen7SmmuTablePages26::quarantine()
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate))return;auto &s=*storage_;s.stopped=true;
    for(auto *p=s.pages;p;p=p->next)p->memory.quarantine();
}
bool ZornGen7SmmuTablePages26::overlaps(uint64_t physical,size_t bytes) const
{
    if(quarantined() || physical>UINT64_MAX-bytes)return true;if(!bytes)return false;
    return storage_->overlapsOwned(physical,bytes);
}

// Only the private process-table factory calls authorization,before root
// allocation. Its interface exports no root or activation operation. This
// token must never be used for a table that has escaped to hardware.
IOReturn ZornGen7SmmuTablePages26::authorizeNeverInstalledRetirement(OSObject &creator)
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate))return kIOReturnNotReady;
    auto &s=*storage_;
    if(s.creator!=&creator || s.pages || s.count || s.stopped || s.busy || s.neverInstalledCreator)
        return kIOReturnNotReady;
    s.neverInstalledCreator=&creator;return kIOReturnSuccess;
}
IOReturn ZornGen7SmmuTablePages26::retireNeverInstalled(OSObject &creator)
{return retirePages(creator,true);}
IOReturn ZornGen7SmmuTablePages26::sealForContextUse(OSObject &creator)
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate))return kIOReturnNotReady;
    auto &s=*storage_;
    if(s.creator!=&creator || s.neverInstalledCreator!=&creator || s.stopped || s.busy)
        return kIOReturnNotReady;
    s.neverInstalledCreator=nullptr;return kIOReturnSuccess;
}
IOReturn ZornGen7SmmuTablePages26::retireAfterContextUse(OSObject &creator)
{return retirePages(creator,false);}
IOReturn ZornGen7SmmuTablePages26::retirePages(OSObject &creator,bool neverInstalled)
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate))return kIOReturnNotReady;
    auto &s=*storage_;
    if(s.creator!=&creator || s.stopped || s.busy ||
       (neverInstalled?s.neverInstalledCreator!=&creator:s.neverInstalledCreator!=nullptr))
        return kIOReturnNotReady;
    for(auto *p=s.pages;p;p=p->next)
        if(!p->held || !p->published || p->memory.quarantined() || p->memory.deviceReferences()!=1)
            return kIOReturnNotReady;
    // Revoke every provider callback before the first hold/descriptor retires.
    // A partial retirement is terminal and cannot replay through this token.
    s.stopped=true;s.busy=true;s.neverInstalledCreator=nullptr;
    for(auto *p=s.pages;p;p=p->next){
        auto raw=p->memory.retireAfterQuiescence();
        if(raw){p->memory.quarantine();s.last_native=raw;return raw;}
        p->held=false;raw=p->memory.release();
        if(raw){p->memory.quarantine();s.last_native=raw;return raw;}
    }
    while(s.pages){auto *p=s.pages;s.pages=p->next;p->~Page();IOFree(p,sizeof(Page));}
    auto *owner=s.creator;storage_=nullptr;s.~Storage();IOFree(&s,sizeof(Storage));
    owner->release();pinned_=false;release(); // drop the owner's self-pin;caller still holds its reference
    return kIOReturnSuccess;
}
