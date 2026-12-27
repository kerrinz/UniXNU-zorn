/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// Explicit limited pre-ZAP CP_INIT profile from the retained houji source:
// concurrent binning,DMS and preemption disabled. This is a software choice,
// not an observed fuse/capability or authenticated normal-rendering state.
enum class ZornGen7CpProfile26 : uint32_t {InitialNoDmsBeforeAuthenticatedModeTransition=1};
struct ZornGen7CpStartAuthority26 {
    void *cookie=nullptr;
    // Real owner grants ONLY initial CP setup/CP_INIT and idle observation
    // in the current security state,holds powered GX/OOB/IRQ/MMU and native
    // pool/code lifetimes,keeps reset released and excludes other CP/CPU
    // users. It does NOT assert that ZAP is authenticated or mode exited.
    // Every primitive still requires its actual per-access guard.
    int (*acquireExclusiveCpInitialization)(void *,IOService &actualGpu,IOMemoryDescriptor &actualGpuResource,
        IOService &actualGmu,IOMemoryDescriptor &actualGmuResource,IOMemoryDescriptor &actualPool,
        IOMemoryDescriptor &actualCode,ZornGen7CpProfile26)=nullptr;
};
