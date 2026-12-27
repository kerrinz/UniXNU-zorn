// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
struct ZornGen7ZapAuthority26 {
    void *cookie=nullptr;
    // Actual current epoch,ALL SCM callers/CPU aliases/foreign owners excluded,
    // held OOB/GX/clock/MMU/reset state and real signed-image reservation.
    // The full CPU parent-page window includes neighbors if CPU16K;the DT8K
    // extent alone is NOT authority over these neighbors. No AUTH result here.
    int (*acquireExclusiveZapWindow)(void *,IORegistryEntry &actualRoot,IOService &actualGpu,
        IORegistryEntry &actualScm,IOMemoryDescriptor &actualReservationParent,
        IOMemoryDescriptor &actualMetadata,uint64_t actualParentBase,size_t actualParentBytes)=nullptr;
    // Must not dereference/remap the image after copy ends,including AUTH and
    // failure checks. Zero means the SAME independent window remains held.
    int (*checkHeldZapWindow)(void *,IOService &actualGpu,unsigned actualLoadPhase)=nullptr;
};
