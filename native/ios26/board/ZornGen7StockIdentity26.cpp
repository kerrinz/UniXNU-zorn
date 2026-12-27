// SPDX-License-Identifier: GPL-2.0-only
#include "ZornGen7StockIdentity26.h"
#include "ZornGen7StockIdentitySource26.inc"
#include "ZornGen7HostTables26.h"
#include "ZornGen7InactiveOwner26.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeys.h>
#include <kern/task.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <libkern/c++/OSArray.h>
#include <libkern/OSByteOrder.h>
#include <stddef.h>
#include <string.h>
#include "ZornGen7SocInfoPrefix26.inc"
OSDefineMetaClassAndStructors(ZornGen7StockIdentity26,OSObject)
namespace {
IOSimpleLock *appsGate=nullptr;
uint32_t appsLockUncertain=0;
IOSimpleLock *actualAppsGate(){
    auto *gate=__atomic_load_n(&appsGate,__ATOMIC_ACQUIRE);if(gate)return gate;
    auto *fresh=IOSimpleLockAlloc();if(!fresh)return nullptr;IOSimpleLock *expected=nullptr;
    if(__atomic_compare_exchange_n(&appsGate,&expected,fresh,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return fresh;
    IOSimpleLockFree(fresh);return expected; // Unpublished CPU-lock loser only.
}
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
bool within(size_t at,size_t n,size_t start,size_t end){return at>=start && at<=end && n<=end-at;}
// The actual Linux hwspinlock get protects SMEM lookup. Preserve local IRQ
// state across this bounded critical operation;no allocation,log or sleeping
// callback is permitted inside it. Unknown I/O leaves possible lock ownership
// untouched and retained rather than issuing an invented unlock/recovery.
struct LocalIrqScope {const boolean_t previous;LocalIrqScope():previous(ml_set_interrupts_enabled(FALSE)){}~LocalIrqScope(){ml_set_interrupts_enabled(previous);}};
struct AppsScope {
    IOSimpleLock *gate;const bool &possiblyHeld;bool held;
    AppsScope(IOSimpleLock *g,const bool &possible):gate(g),possiblyHeld(possible),held(IOSimpleLockTryLock(g)){}
    ~AppsScope(){if(held){if(possiblyHeld)__atomic_store_n(&appsLockUncertain,1u,__ATOMIC_RELEASE);IOSimpleLockUnlock(gate);}}
};
uint32_t le32(const uint8_t *p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
}
struct ZornGen7StockIdentity26::Storage {
    IOService *providers[3]{};OSObject *properties[3]{};IOMemoryDescriptor *descriptors[3]{};
    IOMemoryMap *maps[3]{};uintptr_t views[3]{};
    IOSimpleLock *apps=nullptr;
    ZornGen7OperationGuard26 mapGuard{};ZornGen7StockAtomicAccess26 atomic{};
    OSObject *codeOwner=nullptr;ZornGen7InactiveOwner26 *boundParent=nullptr;
    bool attempted=false,transportHealthy=true,lockPossiblyHeld=false,lockObservedHeld=false,unlockReturned=false;
    bool ready=false,tablesAttempted=false,tableReturned=false;IOReturn tableRaw=kIOReturnNotReady;
    bool mapGrantReturned[3]{},mapped[3]{};int mapGrantRaw[3]{};
    int lastRaw=0;bool lastReturned=false;unsigned lastRegion=0,lastWidth=0;size_t lastOffset=0;
    bool lastWrite=false;uint32_t lastValue=0;
    uint32_t lockOwner=0,lockPolls=0,fuseWord=0,speedBin=0,smemVersion=0,socFormat=0,feature=0,pcode=0,socCode=0,selectedSuffix=0;
    uint8_t socPrefix[ZornGen7Stock26::socInfoConsumedBytes]{};size_t socBytes=0,scanEntries=0;
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7StockIdentity26::createAndRead(IOService &qfprom,IOService &smem,IOService &tcsr,
    OSObject &owner,const ZornGen7OperationGuard26 &mapGuard,const ZornGen7StockAtomicAccess26 &atomic,
    unsigned budget,ZornGen7StockIdentity26 *&out)
{
    using namespace ZornGen7StockSource26;
    if(out || !normal() || !mapGuard.admitMap || !atomic.admit || !atomic.observe || !budget || budget>1048576)return kIOReturnBadArgument;
    auto *p=new ZornGen7StockIdentity26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnNoMemory;}
    p->retain();p->pinned_=true;out=p;owner.retain();qfprom.retain();smem.retain();tcsr.retain();
    p->gate_=IOLockAlloc();if(!p->gate_)return kIOReturnNoMemory;
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    p->storage_=new(memory)Storage;auto &s=*p->storage_;s.providers[0]=&qfprom;s.providers[1]=&smem;s.providers[2]=&tcsr;
    s.apps=actualAppsGate();if(!s.apps)return kIOReturnNoMemory;
    s.mapGuard=mapGuard;s.atomic=atomic;s.codeOwner=&owner;
    for(unsigned i=0;i<3;++i){
        s.properties[i]=s.providers[i]->copyProperty(gIODeviceMemoryKey);
        auto *array=OSDynamicCast(OSArray,s.properties[i]);if(!array || array->getCount()!=1)return kIOReturnNotReady;
        auto *d=OSDynamicCast(IOMemoryDescriptor,array->getObject(0));if(!d)return kIOReturnNotReady;
        d->retain();s.descriptors[i]=d;IOByteCount contiguous=0;const auto physical=d->getPhysicalSegment(0,&contiguous);
        if(physical!=regions[i].physical || d->getLength()!=regions[i].bytes || contiguous<regions[i].bytes)return kIOReturnBadArgument;
        // Map grant must cover the real no-map reservation and cache-alias
        // compatibility. It is independent of the resource-shape comparison.
        s.mapGrantRaw[i]=s.mapGuard.admitMap(s.mapGuard.cookie,*d,physical,regions[i].bytes);s.mapGrantReturned[i]=true;
        if(s.mapGrantRaw[i])return kIOReturnNotPermitted;
        const IOOptionBits cache=i==1?kIOMapWriteCombineCache:kIOMapInhibitCache;
        s.maps[i]=d->createMappingInTask(kernel_task,0,kIOMapAnywhere|cache|(i==2?0:kIOMapReadOnly),0,regions[i].bytes);
        if(!s.maps[i])return kIOReturnNoMemory;
        const auto view=s.maps[i]->getVirtualAddress();
        if(!view || (view&7u) || regions[i].bytes-1u>UINTPTR_MAX-view || s.maps[i]->getLength()!=regions[i].bytes || s.maps[i]->getPhysicalAddress()!=physical)return kIOReturnNotReady;
        s.views[i]=view;s.mapped[i]=true;
    }
    return p->readActual(budget); // Only real metadata/selection,not applied voltage or HFI.
}
bool ZornGen7StockIdentity26::access(unsigned region,size_t at,unsigned width,bool write,uint32_t &value)
{
    using namespace ZornGen7StockSource26;auto &s=*storage_;
    if(!s.transportHealthy || region>=3 || !s.mapped[region] || (width!=2 && width!=4) || (at&(width-1u)) ||
       at>regions[region].bytes || width>regions[region].bytes-at || (write && (region!=2 || at!=lockOffset || width!=4)))return false;
    s.lastRegion=region;s.lastOffset=at;s.lastWidth=width;s.lastWrite=write;s.lastReturned=false;
    const uint32_t physical=regions[region].physical+uint32_t(at);
    int raw=s.atomic.admit(s.atomic.cookie,*s.descriptors[region],physical,width,write,write?value:0);
    if(!raw){
        if(region==2 && write && value==1)s.lockPossiblyHeld=true;
        OSSynchronizeIO();const auto *view=reinterpret_cast<const volatile void *>(s.views[region]);
        if(write)OSWriteLittleInt32(const_cast<volatile void *>(view),at,value);
        else value=width==4?OSReadLittleInt32(view,at):OSReadLittleInt16(view,at);
        OSSynchronizeIO();raw=s.atomic.observe(s.atomic.cookie,*s.descriptors[region],physical,width,write,value);
    }
    s.lastRaw=raw;s.lastReturned=true;s.lastValue=write?value:(raw?0:value);
    if(raw)s.transportHealthy=false;return !raw;
}
bool ZornGen7StockIdentity26::word(size_t at,uint32_t &value){return access(1,at,4,false,value);}
bool ZornGen7StockIdentity26::half(size_t at,uint32_t &value){return access(1,at,2,false,value);}
bool ZornGen7StockIdentity26::findPartitionItem(size_t start,size_t bytes,size_t cacheline,size_t &item,size_t &itemBytes)
{
    auto &s=*storage_;const size_t end=start+bytes;uint32_t magic=0,hosts=0,declared=0,unc=0,cached=0;
    if(bytes<32 || !within(start,bytes,0,ZornGen7StockSource26::regions[1].bytes) || !word(start,magic) || !word(start+4,hosts) ||
       !word(start+8,declared) || !word(start+12,unc) || !word(start+16,cached))return false;
    if(magic!=0x54525024u || hosts!=0xfffefffeu || declared!=bytes || unc<32 || unc>cached || cached>bytes)return false;
    auto inspect=[&](size_t at,bool isCached,size_t lower,size_t upper,size_t &next)->int{
        uint32_t canary=0,id=0,size=0,pad=0,hpad=0;
        if(!within(at,16,start,end) || !half(at,canary) || !half(at+2,id) || !word(at+4,size) || !half(at+8,pad) || !half(at+10,hpad))return -1;
        ++s.scanEntries;if(canary!=0xa5a5u)return -1;
        size_t data=0;
        if(isCached){if(size>at-start)return -1;data=at-size;}
        else{if(hpad>end-at-16u)return -1;data=at+16u+hpad;}
        if(id==137){
            if(size>=bytes || pad>=size || !within(data,size-pad,lower,upper))return -1;
            item=data;itemBytes=size-pad;return 1;
        }
        if(isCached){const size_t head=(16u+cacheline-1u)&~(cacheline-1u);if(size>at-start || head>at-start-size)return -1;next=at-size-head;if(next>=at)return -1;}
        else{if(size>end-data)return -1;next=data+size;if(next<=at)return -1;}
        return 0;
    };
    const size_t uncEnd=start+unc,cachedEnd=start+cached;
    size_t at=start+32;
    while(at<uncEnd && 16u<uncEnd-at){size_t next=0;const int r=inspect(at,false,at,uncEnd,next);if(r)return r>0;at=next;}
    if(at>uncEnd || cachedEnd==end)return false;
    if(!cacheline || (cacheline&(cacheline-1u)) || cacheline>bytes || 16u>SIZE_MAX-(cacheline-1u))return false;
    const size_t head=(16u+cacheline-1u)&~(cacheline-1u);if(head>bytes)return false;at=end-head;
    if(!within(at,16,cachedEnd,end))return false;
    while(at>cachedEnd){size_t next=0;const int r=inspect(at,true,cachedEnd,at,next);if(r)return r>0;at=next;}
    return false;
}
bool ZornGen7StockIdentity26::findActualSocInfo(size_t &item,size_t &bytes)
{
    auto &s=*storage_;using namespace ZornGen7StockSource26;uint32_t init=0,reserved=0,version=0;
    // Real smem_header:4x16-byte proc_comm,32versions,then initialized/heap.
    if(!word(192,init) || !word(204,reserved) || init!=1 || reserved || !word(64u+7u*4u,version))return false;
    s.smemVersion=version;
    if((version>>16)==11){
        constexpr size_t entry=208u+137u*16u;uint32_t allocated=0,offset=0,size=0,aux=0;
        if(!word(entry,allocated) || !word(entry+4,offset) || !word(entry+8,size) || !word(entry+12,aux) || !allocated)return false;
        if((aux&0xfffffffcu) && (aux&0xfffffffcu)!=regions[1].physical)return false;
        if(!size || !within(offset,size,0,regions[1].bytes))return false;item=offset;bytes=size;return true;
    }
    if((version>>16)!=12)return false;
    const size_t toc=regions[1].bytes-4096u;uint32_t magic=0,tver=0,count=0;
    if(!word(toc,magic) || !word(toc+4,tver) || !word(toc+8,count) || magic!=0x434f5424u || tver!=1 || count>(4096u-32u)/48u)return false;
    // Optional actual SIII entry count,exact source fallback512 when absent.
    const size_t info=toc+32u+size_t(count)*48u;uint32_t infoMagic=0,itemCount=512;
    if(within(info,20,toc,regions[1].bytes)){
        if(!word(info,infoMagic))return false;
        if(infoMagic==0x49494953u && !half(info+16,itemCount))return false;
    }
    if(itemCount<=137)return false;
    for(uint32_t i=0;i<count;++i){
        const size_t e=toc+32u+size_t(i)*48u;uint32_t off=0,size=0,hosts=0,cacheline=0;
        if(!word(e,off) || !word(e+4,size) || !word(e+12,hosts) || !word(e+16,cacheline))return false;
        if(!off || !size || hosts!=0xfffefffeu)continue;
        if(!within(off,size,0,toc))return false;
        return findPartitionItem(off,size,cacheline,item,bytes);
    }
    return false;
}
IOReturn ZornGen7StockIdentity26::readActual(unsigned budget)
{
    using namespace ZornGen7StockSource26;auto &s=*storage_;
    if(!normal() || s.attempted || __atomic_load_n(&appsLockUncertain,__ATOMIC_ACQUIRE))return kIOReturnNotReady;s.attempted=true;
    if(!access(0,fuseWordOffset,4,false,s.fuseWord))return kIOReturnIOError;
    s.speedBin=(s.fuseWord>>fuseShift)&((1u<<fuseBits)-1u);
    bool got=false,released=false;
    for(unsigned i=0;i<budget && !got;++i){
        LocalIrqScope irq;AppsScope apps(s.apps,s.lockPossiblyHeld);if(!apps.held)continue;
        if(__atomic_load_n(&appsLockUncertain,__ATOMIC_ACQUIRE))return kIOReturnNotReady;
        uint32_t owner=1;
        if(!access(2,lockOffset,4,true,owner) || !access(2,lockOffset,4,false,owner))return kIOReturnIOError;
        s.lockOwner=owner;++s.lockPolls;
        if(owner!=1){s.lockPossiblyHeld=false;continue;}
        s.lockObservedHeld=true;size_t off=0,n=0;
        got=findActualSocInfo(off,n);
        if(got){
            if((off&3u) || n<4)got=false;
            else{uint32_t format=0;if(!word(off,format))return kIOReturnIOError;s.socFormat=format;s.socBytes=n;
                const size_t want=format>=16?sizeof(s.socPrefix):4u;
                if(n<want)got=false;
                else for(size_t at=0;at<want;at+=4u){uint32_t value=0;if(!word(off+at,value))return kIOReturnIOError;OSWriteLittleInt32(s.socPrefix,at,value);}
            }
        }
        // Completed lookup,including a known metadata refusal,has the normal
        // source lock-release lifecycle. Unknown transport never reaches it.
        if(!s.transportHealthy)return kIOReturnIOError;
        if(!access(2,lockOffset,4,false,owner))return kIOReturnIOError;s.lockOwner=owner;
        if(owner!=1)return kIOReturnNotReady;
        uint32_t zero=0;if(!access(2,lockOffset,4,true,zero))return kIOReturnIOError;
        s.unlockReturned=true;s.lockPossiblyHeld=false;s.lockObservedHeld=false;released=true;
        break; // Never retry a completed/failed lookup or an uncertain release.
    }
    if(!released)return kIOReturnTimeout;if(!got)return kIOReturnNotReady;
    // Actual socinfo exported getter semantics. Old observed formats normalize
    // their real -EINVAL via the driver's max(...,UNKNOWN);missing data does not.
    if(s.socFormat>=16){
        const uint32_t fc=le32(s.socPrefix+offsetof(ZornGen7Stock26::SocInfoPrefix,feature_code));
        s.feature=(fc>0 && fc<0x101u)?fc:0;
        if(s.feature>=0xf1u && s.feature<0x101u){const uint32_t pc=le32(s.socPrefix+offsetof(ZornGen7Stock26::SocInfoPrefix,pcode));s.pcode=(pc>0 && pc<0x7fffffffu)?pc:0;}
    }
    s.socCode=((s.pcode&0xffffu)<<16)|(s.feature&0xffffu);
    // Exact source child order and its speed/SKU interaction,including the
    // retained final wildcard row. No guessed bin0 or houji OPP is inserted.
    for(const auto &bin:bins){
        bool match=bin.hasSpeed && bin.speed==s.speedBin;const uint32_t speed=bin.hasSpeed?bin.speed:0;
        if(bin.skuCount){if(speed && !match)continue;match=false;for(size_t j=0;j<bin.skuCount;++j)if(!bin.skus[j] || bin.skus[j]==s.socCode){match=true;break;}}
        if(match){s.selectedSuffix=bin.suffix;s.ready=true;return kIOReturnSuccess;}
    }
    return kIOReturnUnsupported;
}
IOReturn ZornGen7StockIdentity26::prepareHostTables(ZornGen7InactiveOwner26 &parent)
{
    if(!storage_ || !normal())return kIOReturnNotReady;auto &s=*storage_;IOLockLock(gate_);
    if(!s.ready || !s.transportHealthy || s.lockPossiblyHeld || s.tablesAttempted){IOLockUnlock(gate_);return kIOReturnNotReady;}
    s.tablesAttempted=true;parent.retain();s.boundParent=&parent;IOLockUnlock(gate_);
    const ZornGen7HostTableSelection26 selection{ZornGen7StockSource26::fdtDigest,s.selectedSuffix,*this};
    const auto raw=parent.prepareHostTables(selection);IOLockLock(gate_);s.tableRaw=raw;s.tableReturned=true;IOLockUnlock(gate_);return raw;
}
void ZornGen7StockIdentity26::free(){if(pinned_)return;OSObject::free();}
