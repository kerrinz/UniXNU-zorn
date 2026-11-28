/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef IRIS_PLL_CONFIGURATION26_H
#define IRIS_PLL_CONFIGURATION26_H
#include <IOKit/IOTypes.h>
#include <IOKit/IOLocks.h>
#include "../clock/LucidOleConfigure.h"
class IOMemoryMap;
// Concrete configuration entry for the VIDEOCC owner. The caller must hold
// real runtime power/interface clocks and this exclusion gate for the entire
// operation. Mapping checks alone do not establish those prerequisites.
// Returned positive source1 is exposed, not converted into initialization0.
class IrisPllConfiguration26 final {
public:
    IrisPllConfiguration26(IOMemoryMap &, IORecursiveLock &, unsigned index);
    IrisPllConfiguration26(const IrisPllConfiguration26 &)=delete;
    IrisPllConfiguration26 &operator=(const IrisPllConfiguration26 &)=delete;
    ZornLucidOle::ConfigureResult configure();
    // Called on PLL0's configuration object only after both PLL configurations
    // returned. The actual board owner enforces ordering and holds the lease.
    ZornLucidOle::ConfigureResult keepControllerClocksEnabled();
private:
    IOMemoryMap &map_; IORecursiveLock &gate_; const unsigned index_;
    bool attempted_=false,fixup_attempted_=false;
    ZornLucidOle::ConfigureResult result_{};
    bool admitted() const;
    struct Bus {
        IrisPllConfiguration26 &owner;
        bool fits(uint32_t) const;
        uint32_t read(uint32_t);
        void write(uint32_t,uint32_t);
        void update(uint32_t,uint32_t,uint32_t);
        void barrier();
    } bus_;
};
#endif
