// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ZornGen7CxTimer.h"
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// A whole-operation grant, acquired in normal thread context BEFORE either
// IRQ-off region. It must establish fresh Gen7.9.x timer eligibility, genuine
// powered exclusive writable CX_MISC and a stable shared raw-counter domain
// required by the actual firmware/epoch. Domain output starts Unknown; source
// metadata, a CNTVCT instruction, a map grant or a source enum cannot grant it.
// This grant covers ALL low/high counter writes, barriers, both IRQ regions
// and Darwin's possible AST work during IRQ restoration. Owner must prevent
// cross-CPU mutation and survive partial failures; no sleepable per-access
// callback is invoked with IRQs masked. Unknown/physical/workaround/MMIO
// domains refuse before counter reads/stores; never substitute a clock API.
// No successful implementation, value, provider, retry or release is supplied.
struct ZornGen7CxTimerAuthority26 {
    void *cookie=nullptr;
    int (*acquireFreshTimerWindow)(void *,IOService &actualGpu,
        IOMemoryDescriptor &actualCxMisc,uint64_t physical,size_t bytes,
        ZornGen7CxTimer::CounterDomain &actualAdmittedCounter)=nullptr;
};
