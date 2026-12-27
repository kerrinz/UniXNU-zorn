// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
class ZornGen7HostRing26;class IOUserClient;
struct ZornGen7DirectRuntimeAuthority26 {
    void *cookie=nullptr;
    // Actual current powered GPU/GMU/SMMU/security/IRQ/memory window,excludes
    // foreign CP/stream/table mutations. Covers metadata attach,subsequent
    // owned-table transactions and existing own-route fault containment only
    // while the real caller establishes all-master quiescence. No reset/free.
    int (*acquireNativeRuntime)(void *,IOService &actualController,IOService &actualUser,
        IOService &actualLpac,ZornGen7HostRing26 &actualCompletedBootstrap)=nullptr;
    // Separate current kernel-task execution window:actual powered GPU/GMU,
    // authenticated CP,IRQ/MMU and ALL-master/table/CPU exclusion for this
    // real owned image descriptor. Metadata attachment alone grants no task.
    int (*acquireKernelTask)(void *,IOService &actualGpu,IOMemoryDescriptor &actualGpuRegisters,
        IOService &actualGmu,IOMemoryDescriptor &actualGmuRegisters,IOMemoryDescriptor &actualImage)=nullptr;
    int (*checkHeldKernelTask)(void *,IOMemoryDescriptor &actualImage,unsigned actualPhase)=nullptr;
    int (*authorizeKernelTaskRelease)(void *,IOService &actualGpu,IOMemoryDescriptor &actualImage)=nullptr;
    // One separate actual kernel IOUserClient execution session. First
    // image's released OOB does not grant it. Hold actual power/security,
    // IRQ/native-MMU and all-master exclusion for each table transaction;
    // CPU locks/descriptors never establish this permission themselves.
    int (*acquireKernelClient)(void *,IOUserClient &,IOService &actualGpu,IOMemoryDescriptor &actualGpuRegisters,
        IOService &actualGmu,IOMemoryDescriptor &actualGmuRegisters)=nullptr;
    int (*checkHeldKernelClient)(void *,IOUserClient &,unsigned actualPhase)=nullptr;
    int (*authorizeKernelClientRelease)(void *,IOUserClient &)=nullptr;
};
