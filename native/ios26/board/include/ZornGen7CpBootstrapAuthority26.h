// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
class ZornGen7ZapOwner26;class ZornGen7HostRing26;
struct ZornGen7CpBootstrapAuthority26 {
    void *cookie=nullptr;
    // Actual held OOB/GX/security/MMU/reset/IRQ/exclusive CP and CPU windows
    // for ONLY the fixed authenticated mode-exit,same-root first-context prefix,two initial writebacks and
    // first NativeRing timestamp fence. Not normal user/render/DMA-stop rights.
    // Authenticated owner is real retained state,never a supplied success bit.
    int (*acquireAuthenticatedBootstrap)(void *,IOService &actualGpu,IOMemoryDescriptor &actualGpuResource,
        IOService &actualGmu,IOMemoryDescriptor &actualGmuResource,IOMemoryDescriptor &actualPool,
        IOMemoryDescriptor &actualCode,ZornGen7ZapOwner26 &actualAuthenticatedOwner)=nullptr;
    // Separate true authorization to relinquish ONLY this request's OOB_GPU
    // hold after its actual source bootstrap succeeds. No DMA-stop,clock
    // shutdown,resource retirement or user-render grant is supplied.
    int (*authorizeSuccessfulOobRelease)(void *,IOService &actualGpu,IOService &actualGmu,
        ZornGen7HostRing26 &actualCompletedBootstrap)=nullptr;
};
