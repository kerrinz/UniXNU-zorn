/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef IRIS_GDSC26_H
#define IRIS_GDSC26_H
#include <IOKit/IOTypes.h>
#include <IOKit/IOLocks.h>
#include "../video/IrisGdsc.h"
class IOMemoryMap;

/* Retained member of the eventual board power owner. The owner lends its
 * exact VIDEOCC Device mapping and shared exclusion gate for this member's
 * lifetime. It must acquire the real parent regulator and interface clocks
 * before any operation; map/gate checks do not establish those prerequisites.
 * No mapping is created or freed here, and no startup caller is installed. */
class IrisGdsc26 final {
public:
    enum Domain { Controller, Hardware };
    IrisGdsc26(IOMemoryMap &, IORecursiveLock &, Domain);
    IrisGdsc26(const IrisGdsc26 &)=delete;
    IrisGdsc26 &operator=(const IrisGdsc26 &)=delete;
    IOReturn initialize();
    IOReturn enable();
    IOReturn setHardwareControl(bool);
    IOReturn disableAfterQuiescence();
    bool logicalEnabled() const { return sequence_.logicalEnabled(); }
    bool uncertain() const { return sequence_.uncertain(); }
private:
    IOMemoryMap &map_;
    IORecursiveLock &gate_;
    const Domain domain_;
    struct Bus {
        IrisGdsc26 &owner;
        uint32_t read(unsigned);
        void write(unsigned,uint32_t);
        void delay(unsigned);
    } bus_;
    IrisGdsc::Domain<Bus> sequence_;
    bool admitted() const;
    unsigned offset() const;
    static IOReturn status(int);
};
#endif
