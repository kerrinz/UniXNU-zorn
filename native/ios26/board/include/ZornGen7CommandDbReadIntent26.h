// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// Explicit experimental CPU read intent,not a stable-firmware authority.
// Never convert this object to ZornGen7CommandDbReadAuthority26 or treat an
// accepted intent as an observed map/read/power/security/firmware result.
// The old strict stable-WB path stays independent. This object has no mapping,
// read,clock binding,callback-success shim or automatic runtime selection.
class ZornGen7CommandDbReadIntent26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7CommandDbReadIntent26);
public:
    static IOReturn createForExplicitTrial(IOService &actualPlatform,OSObject &actualScopeCodeOwner,
        ZornGen7CommandDbReadIntent26 *&);
    static IOReturn createForCapturedResources(IOService &,OSObject &,ZornGen7CommandDbReadIntent26 *&);
    bool isCapturedResourceIntent() const;
    IOReturn claimOneCpuRead(IOService &actualProvider,IOMemoryDescriptor &,
        uint64_t actualPhysical,size_t actualBytes);
    void free() override;
private:
    static IOReturn createImpl(IOService &,OSObject &,bool,ZornGen7CommandDbReadIntent26 *&);
    struct Storage;Storage *storage_=nullptr;
};
