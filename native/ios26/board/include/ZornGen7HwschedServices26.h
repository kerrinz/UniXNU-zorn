/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSObject.h>
class ZornGen7HwschedHfi26;class ZornGen7HwschedBuffers26;
// Actual native debug service;source START allocation/counter/runtime services
// remain absent until their genuine backend/lifetimes are connected.
class ZornGen7HwschedServices26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7HwschedServices26);
public:
    void free() override;
private:
    friend class ZornGen7HwschedHfi26;
    static IOReturn createAndBind(ZornGen7HwschedHfi26 &,ZornGen7HwschedBuffers26 &,IORecursiveLock &,
        ZornGen7HwschedServices26 *&actualPartialOutput);
    static int actualDebug(OSObject &,const uint32_t *actualFrame,size_t actualWords);
    int processActualDebug(const uint32_t *,size_t);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
