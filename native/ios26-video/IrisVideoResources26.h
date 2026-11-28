// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
class ZornGen7DarwinBoardOwner;

// Source-owned native DT nubs. Reuses K80 ClockResources26's getResources,
// exclusive base-class open, physical descriptor and uncached mapping path.
// VIDEOCC covers both GDSCs. VIDC uses a distinct, adjacent register window.
class IrisVideoResources26 final : public OSObject {
    OSDeclareDefaultStructors(IrisVideoResources26);
    friend class ZornGen7DarwinBoardOwner;
    static IOReturn create(IOService &,IORegistryEntry &,OSObject &,IrisVideoResources26 *&);
    IOReturn prepare(int32_t *stepOut=nullptr);
    // A successful borrow pins this owner before any consumer can escape.
    bool borrow(IOService &,IOService *(&)[4],IOMemoryMap *&,IOMemoryMap *&);
    // Valid only before borrow; never a DMA shutdown or failure reset.
    IOReturn retireUnused();
    struct Storage;
    Storage *storage_=nullptr;
    IOLock *gate_=nullptr;
    bool pinned_=false;
protected:
    void free() override;
};
