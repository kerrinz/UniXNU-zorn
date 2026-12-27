// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSObject.h>
#include "sparse/ArmSmmu4KLive.h"
struct gg_reservation;
class ZornGen7SmmuDomain26;
class ZornGen7GmuIrq26;
class ZornGen7DirectHfi26;
class ZornGen7RegisterMaps26;
class IOWorkLoop;
#include "ZornGen7RegisterConfig.h"
// Actual current26 native log/HFI owner for pinned Gen7 direct-ring startup.
// No legacy NativeAdrenoMemory layout or diagnostic graph backing is adopted.
class ZornGen7BootBuffers26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7BootBuffers26);
public:
    void free() override;
private:
    friend class ZornGen7SmmuDomain26;
    static IOReturn createAndPrepare(IORecursiveLock &,OSObject &actualDomainOwner,
        unsigned actualBackingBits,const gg_reservation *,size_t actualFirmwareCount,
        ZornGen7BootBuffers26 *&actualPartialOutput);
    IOReturn configureCold(ZornGen7GmuIrq26 &,uint32_t actualCoreRevision,
        ZornGen7RegisterConfig::KnownState actualBcl);
    IOReturn prepareReceiver(ZornGen7SmmuDomain26 &,ZornGen7GmuIrq26 &,
        ZornGen7RegisterMaps26 &,IOWorkLoop &,ZornGen7DirectHfi26 *&);
    bool copyPreparedRanges(ZornSmmuSparse4KRange (&actualOutput)[2]) const;
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
