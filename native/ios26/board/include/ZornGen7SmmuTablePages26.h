/* SPDX-License-Identifier: MIT */
#pragma once
#include <IOKit/IOLocks.h>
#include <IOKit/IOTypes.h>
#include <libkern/c++/OSObject.h>
#include "sparse/ArmSmmu4KLive.h"
class ZornGen7SmmuDomain26;
// Private actual table storage. The current26 NativeAdrenoMemory class stays
// inside the .cpp; old copied class layouts never cross this boundary.
class ZornGen7SmmuTablePages26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7SmmuTablePages26);
public:
    void free() override;
private:
    friend class ZornGen7SmmuDomain26;
    friend class ZornGen7HostGpuTables26;friend class ZornGen7DirectVm26;
    bool quarantined() const;void quarantine();bool overlaps(uint64_t,size_t) const;
    struct PageHandle {uint64_t physical=0;volatile uint64_t *mapping=nullptr;};
    static IOReturn create(IORecursiveLock &actualGate,OSObject &actualDomainOwner,
        unsigned actualBackingOutputBits,ZornGen7SmmuTablePages26 *&actualPartialOutput);
    IOReturn authorizeNeverInstalledRetirement(OSObject &actualCreator);
    IOReturn retireNeverInstalled(OSObject &actualCreator);
    IOReturn sealForContextUse(OSObject &actualCreator);
    // Only the private host owner may call after actual detached-ASID TLBSYNC.
    IOReturn retireAfterContextUse(OSObject &actualCreator);
    IOReturn retirePages(OSObject &actualCreator,bool neverInstalled);
    IOReturn allocate4K(PageHandle &actualEmptyOutput);
    const ZornSmmuSparse4KTablePages *provider();
    ZornSmmuSparse4KLiveVisibility visibility();
    static int allocate(void *,uint64_t *,volatile uint64_t **);
    static volatile uint64_t *find(void *,uint64_t);
    static int overlaps(void *,uint64_t,uint64_t);
    static int publish(void *,volatile uint64_t *,size_t);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
