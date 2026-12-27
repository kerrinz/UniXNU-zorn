/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOService.h>
#include <libkern/c++/OSObject.h>
class ZornGen7DarwinBoardOwner;
class ZornGen7InactiveOwner26;
// Owns real native DT entries, private attached services and immutable firmware
// records. It does not publish/match/start services or confer hardware rights.
class __attribute__((visibility("hidden"))) ZornGen7ArcNodes26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7ArcNodes26)
private:
    friend class ZornGen7InactiveOwner26;
    static IOReturn create(IOService &actualPlatform,IORegistryEntry &actualRoot,
        IOService &actualRscProvider,OSObject &actualStableTreeOwner,ZornGen7ArcNodes26 *&);
    IOReturn prepareAndInitialize(ZornGen7DarwinBoardOwner &,const uint8_t (&sourceDigest)[32]);
    struct Storage;
    Storage *storage_=nullptr;
    bool pinned_=false;
protected:
    void free() override;
};
