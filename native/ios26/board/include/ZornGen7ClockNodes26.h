/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOService.h>
#include <libkern/c++/OSObject.h>
class ZornGen7DarwinBoardOwner;
class ZornGen7InactiveOwner26;
class __attribute__((visibility("hidden"))) ZornGen7ClockNodes26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7ClockNodes26)
private:
    friend class ZornGen7InactiveOwner26;
    static IOReturn create(IOService &,IORegistryEntry &,OSObject &actualStableTreeOwner,ZornGen7ClockNodes26 *&);
    IOReturn prepareAndBind(ZornGen7DarwinBoardOwner &);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
protected:
    void free() override;
};
