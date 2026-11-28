// SPDX-License-Identifier: BSD-2-Clause-Patent
// Synthetic IOKit boundary only. Production resource methods are compiled
// verbatim against these failure-injectable services; no hardware proof.
#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <new>
#include <algorithm>
using IOReturn=int;using IOByteCount=uint64_t;using IOOptionBits=unsigned;
enum {kIOReturnSuccess=0,kIOReturnNotReady=1,kIOReturnBadArgument=2,kIOReturnNoMemory=3,
      kIOReturnError=4,kIOReturnNotAttached=5,kIOReturnExclusiveAccess=6,kIOReturnNotOpen=7,kIOReturnNotFound=8};
constexpr int OSNoRetain=0,gIODTPlane=1,gIOServicePlane=2,kIOMemoryMapperNone=0,kernel_task=0;
constexpr unsigned kIOMapAnywhere=1,kIOMapInhibitCache=2,kIOMapCacheMask=6;
constexpr const char *gIODeviceMemoryKey="IODeviceMemory";
enum Failure {None,StorageAllocation,GateAllocation,NubInit,NubAttach,Open,Resources,MemoryType,
    MissingDescriptor,DuplicateDescriptor,MapNull,MapAddress,MapLength,MapCache,MapDescriptor,
    MapZero,MapOverflow,MapPM,Unmap,Close,VidcWrongWindow,VidcMapNull,ClockUnmap,MapAlias};
inline Failure failure=None;
inline unsigned maps=0,unmaps=0,opens=0,closes=0,resources=0,initNubs=0;
inline bool context=true;
inline std::vector<uint64_t> unmappedBases;
inline std::vector<void *> objectAllocations,rawAllocations;
struct OSObject {
    int refs=1;virtual ~OSObject()=default;
    static void *operator new(size_t n){void *p=::operator new(n);objectAllocations.push_back(p);return p;}
    static void operator delete(void *p){::operator delete(p);}
    virtual bool init(){return true;}virtual void free(){}
    void retain(){++refs;}void release(){assert(refs>0);if(!--refs)free();}
};
#define OSDeclareDefaultStructors(C)
#define OSDefineMetaClassAndStructors(C,B)
#define OSDynamicCast(C,p) dynamic_cast<C *>(p)
template<class T> struct OSSharedPtr {
    T *p;OSSharedPtr(T *v,int):p(v){}~OSSharedPtr(){if(p)p->release();}
    T *get()const{return p;}explicit operator bool()const{return p;}
};
struct OSData:OSObject {
    std::vector<uint8_t> bytes;
    unsigned getLength()const{return unsigned(bytes.size());}
    const void *getBytesNoCopy()const{return bytes.data();}
};
constexpr const char *gIOInterruptControllersKey="IOInterruptControllers";
constexpr const char *gIOInterruptSpecifiersKey="IOInterruptSpecifiers";
struct OSArray:OSObject {
    std::vector<OSObject *> objects;
    unsigned getCount()const{return unsigned(objects.size());}
    OSObject *getObject(unsigned n){return objects.at(n);}
};
struct IORegistryEntry;
inline std::map<std::string,IORegistryEntry *> tree;
struct IORegistryEntry:OSObject {
    IORegistryEntry *dtParent=nullptr,*serviceParent=nullptr;
    std::map<std::string,OSData> properties;
    std::map<std::string,OSObject *> resolved;
    OSObject *memory=nullptr;
    IORegistryEntry *copyParentEntry(int plane){auto *p=plane==gIODTPlane?dtParent:serviceParent;if(p)p->retain();return p;}
    OSObject *copyProperty(const char *key){
        if(resolved.count(key)){auto *object=resolved.at(key);object->retain();return object;}
        OSObject *p=std::string(key)==gIODeviceMemoryKey?memory:properties.count(key)?&properties[key]:nullptr;
        if(p)p->retain();return p;
    }
    static IORegistryEntry *fromPath(const char *path,int,void * = nullptr,void * = nullptr,IORegistryEntry * = nullptr) {
        auto it=tree.find(path);if(it==tree.end())return nullptr;it->second->retain();return it->second;
    }
};
struct IOService:IORegistryEntry {
    inline static int type;inline static const void *metaClass=&type;inline static IOService *platform=nullptr;
    IOService *client=nullptr;void *pm_vars=nullptr;unsigned state=0;bool isNub=false;
    virtual const void *getMetaClass()const{return metaClass;}
    static IOService *getPlatform(){return platform;}
    bool init()override{return true;}
    bool init(IORegistryEntry *old,int){
        ++initNubs;if(failure==NubInit)return false;
        properties=old->properties;resolved=old->resolved;dtParent=old->dtParent;old->dtParent=nullptr;
        for(auto &e:tree)if(e.second==old)e.second=this;return true;
    }
    bool attach(IOService *p){if(isNub && failure==NubAttach)return false;serviceParent=p;return true;}
    unsigned getState()const{return state;}
    bool open(IOService *c,unsigned,void *){++opens;if(failure==Open || client)return false;client=c;return true;}
    bool isOpen(IOService *c)const{return client==c;}
    void close(IOService *c,unsigned){++closes;if(failure!=Close && client==c)client=nullptr;}
};
struct IODTPlatformExpert:IOService {};
struct IOMemoryDescriptor;
class IOMemoryMap:public OSObject {
public:
    IOMemoryDescriptor *descriptor;
    uint64_t base,bytes;
    explicit IOMemoryMap(IOMemoryDescriptor *d,uint64_t b=0xaaf0000,uint64_t n=0x10000):descriptor(d),base(b),bytes(n){}
    uintptr_t getVirtualAddress()const{return failure==MapZero?0:failure==MapOverflow?UINTPTR_MAX-7:(base==0xaa00000 && failure!=MapAlias ? 0x300000:0x100000);}
    uint64_t getLength()const{return failure==MapLength?4:bytes;}
    uint64_t getPhysicalAddress()const{return failure==MapAddress?0x100000:base;}
    IOMemoryDescriptor *getMemoryDescriptor(){return failure==MapDescriptor?nullptr:descriptor;}
    unsigned getMapOptions()const{return failure==MapCache?0:kIOMapInhibitCache;}
    IOReturn unmap(){++unmaps;unmappedBases.push_back(base);return (failure==Unmap || (failure==ClockUnmap && base==0xaaf0000))?kIOReturnError:0;}
};
struct IOMemoryDescriptor:OSObject {
    uint64_t base,bytes;
    IOMemoryDescriptor(uint64_t b=0xaaf0000,uint64_t n=0x10000):base(b),bytes(n){}
    uint64_t getLength()const{return bytes;}
    uint64_t getPhysicalSegment(uint64_t,IOByteCount *length,int){*length=bytes;return failure==MissingDescriptor?0x100000:base;}
    IOMemoryMap *createMappingInTask(int,uintptr_t,unsigned options,uint64_t,uint64_t length){
        ++maps;assert(options==(kIOMapAnywhere|kIOMapInhibitCache) && length==bytes);
        if(failure==MapNull || (failure==VidcMapNull && base==0xaa00000))return nullptr;
        if(failure==MapPM)for(auto &e:tree)if(auto *s=dynamic_cast<IOService *>(e.second))s->pm_vars=this;
        return new IOMemoryMap(this,base,bytes);
    }
};
struct IOPlatformDevice:IOService {
    inline static int type;inline static const void *metaClass=&type;
    IOPlatformDevice(){isNub=true;}
    const void *getMetaClass()const override{return metaClass;}
    IOReturn getResources(){
        ++resources;if(failure==Resources)return kIOReturnError;
        if(failure==MemoryType){memory=new OSData;return 0;}
        const auto &reg=properties.at("reg").bytes;assert(reg.size()==16);
        uint64_t base,bytes;std::memcpy(&base,reg.data(),8);std::memcpy(&bytes,reg.data()+8,8);
        if(failure==VidcWrongWindow && base==0xaa00000){base=0xaaf0000;bytes=0x10000;}
        auto *a=new OSArray;memory=a;a->objects.push_back(new IOMemoryDescriptor(base,bytes));
        if(failure==DuplicateDescriptor)a->objects.push_back(new IOMemoryDescriptor(base,bytes));return 0;
    }
};
struct IOLock {bool held=false;};
inline void *rawAllocate(size_t n){void *p=std::calloc(1,n);rawAllocations.push_back(p);return p;}
inline void *IOMallocZero(size_t n){return failure==StorageAllocation?nullptr:rawAllocate(n);}
inline IOLock *IOLockAlloc(){return failure==GateAllocation?nullptr:new(rawAllocate(sizeof(IOLock))) IOLock;}
inline void IOFree(void *p,size_t){auto it=std::find(rawAllocations.begin(),rawAllocations.end(),p);assert(it!=rawAllocations.end());rawAllocations.erase(it);std::free(p);}
inline void IOLockFree(IOLock *p){IOFree(p,sizeof(*p));}
inline void IOLockLock(IOLock *p){assert(p && !p->held);p->held=true;}
inline void IOLockUnlock(IOLock *p){assert(p && p->held);p->held=false;}
inline bool preemption_enabled(){return context;}
inline bool ml_at_interrupt_context(){return !context;}
inline bool ml_get_interrupts_enabled(){return context;}
