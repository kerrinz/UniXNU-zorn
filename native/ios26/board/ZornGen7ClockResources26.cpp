// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7ClockResources26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include "ZornGen7NativeDtEntry26.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSArray.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>

OSDefineMetaClassAndStructors(ZornGen7ClockResources26, OSObject);
namespace {
// Actual cached K80 FDT and MiCode pineapple.dtsi declarations. These are full
// descriptor extents, independent of the earlier GCC read-only 0x170000 view.
constexpr const char *paths[2] = {"gcc", "arm-io/gpucc"};
constexpr uint64_t physical[2] = {0x100000, 0x3d90000};
constexpr size_t bytes[2] = {0x1f4200, 0x9800};
bool normalContext() { return preemption_enabled() && !ml_at_interrupt_context(); }
}
struct ZornGen7ClockResources26::Storage {
    IOService *platform = nullptr;
    IORegistryEntry *root = nullptr;
    OSObject *authorityOwner = nullptr;
    ZornGen7ClockWindowAuthority26 authority;bool nativeOwned=false;
    // A real, private IOKit client for the two clock providers. It is never
    // registered for matching and remains retained with every partial map.
    // IOService's default open arbitration supplies software exclusion only;
    // the separate authority below still owns power/security/PM lifetimes.
    IOService *claimant = nullptr;
    bool claimed[2] = {};
    IORegistryEntry *nodes[2] = {}, *parents[2] = {};
    IOService *providers[2] = {};
    IOPlatformDevice *nubs[2] = {};
    OSObject *properties[2] = {}, *existingProperties[2] = {};
    IOMemoryDescriptor *descriptors[2] = {};
    IOMemoryMap *maps[2] = {};
    ZornGen7RegisterConfig::Region regions[2] = {};
    Result result;
    static void *operator new(size_t, void *p) noexcept { return p; }
};
IOReturn ZornGen7ClockResources26::create(IOService &platform, IORegistryEntry &root,
    OSObject &authorityOwner, const ZornGen7ClockWindowAuthority26 &authority,
    ZornGen7ClockResources26 *&output)
{
    return createImpl(platform,root,authorityOwner,authority,output,false);
}
IOReturn ZornGen7ClockResources26::createNativeOwned(IOService &platform,IORegistryEntry &root,
    OSObject &treeOwner,ZornGen7ClockResources26 *&output)
{
    unsigned enabled=0;
    if(!normalContext() || !PE_parse_boot_argn("zorn26_owned_clocks",&enabled,sizeof(enabled)) || enabled!=1 ||
       IOService::getPlatform()!=&platform || !OSDynamicCast(IODTPlatformExpert,&platform))return kIOReturnNotReady;
    const ZornGen7ClockWindowAuthority26 unusedExternal{};
    return createImpl(platform,root,treeOwner,unusedExternal,output,true);
}
IOReturn ZornGen7ClockResources26::createImpl(IOService &platform,IORegistryEntry &root,
    OSObject &authorityOwner,const ZornGen7ClockWindowAuthority26 &authority,
    ZornGen7ClockResources26 *&output,bool nativeOwned)
{
    if (output || !normalContext() || (!nativeOwned && !authority.authorizeRetainedReadWriteWindow))
        return kIOReturnBadArgument;
    auto *owner = new ZornGen7ClockResources26;
    if (!owner) return kIOReturnNoMemory;
    if (!owner->init()) { owner->release(); return kIOReturnError; }
    owner->retain(); owner->pinned_ = true; output = owner;
    platform.retain(); root.retain(); authorityOwner.retain();
    void *memory = IOMallocZero(sizeof(Storage));
    if (!memory) return kIOReturnNoMemory;
    owner->storage_ = new(memory) Storage;
    auto &s = *owner->storage_;
    s.platform = &platform; s.root = &root; s.authorityOwner = &authorityOwner;
    s.authority = authority;s.nativeOwned=nativeOwned;
    owner->gate_ = IOLockAlloc();
    return owner->gate_ ? kIOReturnSuccess : kIOReturnNoMemory;
}
IOReturn ZornGen7ClockResources26::prepareAndBind(ZornGen7DarwinBoardOwner &clocks)
{
    if (!storage_ || !gate_ || !normalContext()) return kIOReturnNotReady;
    auto &s = *storage_;
    IOLockLock(gate_);
    if (s.result.attempted) { IOLockUnlock(gate_); return kIOReturnNotReady; }
    s.result.attempted = true;
    IOLockUnlock(gate_);
    // Reject an unrelated platform/clock child before transferring any native
    // node or creating a mapping. Binding checks the same identity again.
    if (!clocks.clockResourcePlatformAdmitted(*s.platform)) return kIOReturnNotReady;
    auto *expert = OSDynamicCast(IODTPlatformExpert, s.platform);
    s.claimant = new IOService;
    if (!s.claimant) return kIOReturnNoMemory;
    if (!s.claimant->init()) return kIOReturnError;
    if (!s.claimant->attach(s.platform)) return kIOReturnNotAttached;
    for (unsigned i = 0; i < 2; ++i) {
        s.nodes[i] = IORegistryEntry::fromPath(paths[i], gIODTPlane, nullptr, nullptr, s.root);
        IOLockLock(gate_); s.result.nodeFound[i] = s.nodes[i] != nullptr; IOLockUnlock(gate_);
        if (!s.nodes[i]) return kIOReturnNotFound;
        s.parents[i] = s.nodes[i]->copyParentEntry(gIODTPlane);
        if (!s.parents[i]) return kIOReturnNotReady;
        auto *existing=OSDynamicCast(IOService,s.nodes[i]);
        if(ZornGen7NativeDtEntry26::canPromote(*s.nodes[i]))existing=nullptr;
        // Native mode never borrows a previously published/PM-managed nub.
        // The selected platform must have left the real clock DT entries raw.
        if(s.nativeOwned && existing)return kIOReturnExclusiveAccess;
        if (existing) {
            auto *provider = existing->getProvider();
            if (!provider) return kIOReturnNotReady;
            if (auto *native = OSDynamicCast(IOPlatformDevice, existing)) {
                if (expert && provider == expert) {
                    s.existingProperties[i] = existing->copyProperty(gIODeviceMemoryKey);
                    if (s.existingProperties[i] && !OSDynamicCast(OSArray, s.existingProperties[i]))
                        return kIOReturnBadArgument;
                    if (!s.existingProperties[i]) {
                        const IOReturn raw = native->IOPlatformDevice::getResources();
                        IOLockLock(gate_); s.result.resourceStatus[i] = raw;
                        s.result.resourceReturned[i] = true; IOLockUnlock(gate_);
                        if (raw) return raw;
                    }
                }
            }
            existing->retain(); s.providers[i] = existing;
            IOLockLock(gate_); s.result.reusedProvider[i] = true; IOLockUnlock(gate_);
        } else {
            if (!expert || !ZornGen7NativeDtEntry26::canPromote(*s.nodes[i])) return kIOReturnNotReady;
            s.nubs[i] = new IOPlatformDevice;
            if (!s.nubs[i]) return kIOReturnNoMemory;
            if (!s.nubs[i]->init(s.nodes[i], gIODTPlane)) return kIOReturnError;
            if (!s.nubs[i]->attach(expert)) return kIOReturnError;
            const IOReturn raw = s.nubs[i]->getResources();
            IOLockLock(gate_); s.result.resourceStatus[i] = raw;
            s.result.resourceReturned[i] = true; IOLockUnlock(gate_);
            if (raw) return raw;
            s.providers[i] = s.nubs[i];
        }
        // Only the exact native base classes have the inspected single-owner
        // handleOpen implementation. A subclass can implement shared opening;
        // do not treat such an open as exclusive or seize another client.
        if (s.providers[i]->getMetaClass() != IOPlatformDevice::metaClass &&
            s.providers[i]->getMetaClass() != IOService::metaClass)
            return kIOReturnUnsupported;
        if (s.providers[i] == s.platform ||
            (i && s.providers[i] == s.providers[0])) return kIOReturnBadArgument;
        if (!s.providers[i]->open(s.claimant, 0, nullptr))
            return kIOReturnExclusiveAccess;
        s.claimed[i] = true;
        if (!s.providers[i]->isOpen(s.claimant)) return kIOReturnNotOpen;
        s.properties[i] = s.providers[i]->copyProperty(gIODeviceMemoryKey);
        auto *array = OSDynamicCast(OSArray, s.properties[i]);
        if (!array) return kIOReturnNotReady;
        IOMemoryDescriptor *found = nullptr;
        for (unsigned j = 0; j < array->getCount(); ++j) {
            auto *md = OSDynamicCast(IOMemoryDescriptor, array->getObject(j));
            if (!md || md->getLength() != bytes[i]) continue;
            IOByteCount contiguous = 0;
            if (md->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone) != physical[i] ||
                contiguous < bytes[i]) continue;
            if (found) return kIOReturnBadArgument;
            found = md;
        }
        if (!found) return kIOReturnNotFound;
        found->retain(); s.descriptors[i] = found;
        IOLockLock(gate_); s.result.descriptorFound[i] = true; IOLockUnlock(gate_);
        // Authorization covers retained READ/WRITE use by the real native CCF
        // code. No local state, resource match or CPU lock supplies that right.
        if(!s.nativeOwned) {
            const int grant = s.authority.authorizeRetainedReadWriteWindow(s.authority.cookie,
                *s.providers[i], *found, physical[i], bytes[i]);
            IOLockLock(gate_); s.result.authorityStatus[i] = grant;
            s.result.authorityReturned[i] = true; IOLockUnlock(gate_);
            if (grant) return kIOReturnNotPermitted;
        } else {
            // Source-owned unmanaged lifecycle:exact fresh base nubs,never
            // registered for matching or started by another driver here.
            // No PMinit/PMstop or external grant return is manufactured.
            if(!s.nubs[i] || s.providers[i]!=s.nubs[i] || s.providers[i]->getState()!=0 ||
               s.providers[i]->pm_vars)return kIOReturnNotReady;
        }
        if (!s.providers[i]->isOpen(s.claimant)) return kIOReturnNotOpen;
        s.maps[i] = found->createMappingInTask(kernel_task, 0,
            kIOMapAnywhere | kIOMapInhibitCache, 0, bytes[i]);
        IOLockLock(gate_); s.result.mappingReturned[i] = true; IOLockUnlock(gate_);
        if (!s.maps[i]) return kIOReturnNoMemory;
        const auto va = s.maps[i]->getVirtualAddress();
        if (!va || (va & 7U) || bytes[i] - 1U > UINTPTR_MAX - va ||
            s.maps[i]->getLength() != bytes[i] || s.maps[i]->getPhysicalAddress() != physical[i])
            return kIOReturnNotReady;
        s.regions[i] = {reinterpret_cast<volatile void *>(va), bytes[i], 0};
        IOLockLock(gate_); s.result.viewAccepted[i] = true; IOLockUnlock(gate_);
    }
    for (unsigned i = 0; i < 2; ++i)
        if (!s.claimed[i] || !s.providers[i]->isOpen(s.claimant))
            return kIOReturnNotOpen;
    const IOReturn bound = clocks.bindActualClockResources(*s.platform,*this,*s.providers[0],*s.providers[1],s.regions[0],s.regions[1]);
    IOLockLock(gate_); s.result.bindStatus = bound; s.result.bindReturned = true; IOLockUnlock(gate_);
    return bound;
}
ZornGen7ClockResources26::Result ZornGen7ClockResources26::readResult()
{
    if (!storage_ || !gate_ || !normalContext()) return {};
    IOLockLock(gate_); const Result out = storage_->result; IOLockUnlock(gate_); return out;
}
void ZornGen7ClockResources26::free()
{
    if (pinned_) return;
    if (storage_) { IOFree(storage_, sizeof(Storage)); storage_ = nullptr; }
    OSObject::free();
}
