// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// A genuine whole-operation cold-start grant,acquired in normal thread context.
// It covers stable powered/clocked/security-authorized GMU and exclusive reset
// release,AO reads,barriers,100ms source poll and possible AST work on restoring
// local IRQs. The owner prevents other-CPU power/reset/mapping mutation and
// retains code,context and resources on every uncertain failure. DT,locks,
// allocation or a previously successful load do not establish these rights.
// No sleepable callback is invoked inside the IRQ-off AO sample.
struct ZornGen7GmuStartAuthority26 {
    void *cookie=nullptr;
    int (*acquireColdStartWindow)(void *,IOService &actualGmu,
        IOMemoryDescriptor &actualGmuDescriptor,uint64_t actualPhysical,size_t actualBytes)=nullptr;
    // Independent real queue-consumer exclusion immediately before HFI init.
    // Called with actual retained authority owner and actual buffer owner.
    // FW_INIT_RESULT or empty indices alone are not a quiescence grant.
    int (*acquireHfiQueueReset)(OSObject &actualAuthorityOwner,OSObject &actualBuffers)=nullptr;
};
