/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// Genuine whole-operation GPU cold-start window. The real owner excludes
// competing GPU/OOB/mailbox/reset/power mutations,holds actual powered GMU,
// IRQ,security and mapping lifetimes through OOB and the later GPU startup.
// Actual source GPU-MMU start must already be complete for the same real
// graph/domains before OOB. CPU table construction alone is not sufficient.
// These are actual caller obligations,not inferred from a descriptor,CPU lock,
// HFI ACK,resource source or GX status. Per-access MMIO checks remain mandatory.
// Unknown outcomes retain the owner/window;there is no successful default,
// timeout recovery,automatic OOB clear or new hardware grant implementation.
struct ZornGen7GpuStartAuthority26 {
    void *cookie=nullptr;
    int (*acquireExclusiveGpuStart)(void *,IOService &actualGpu,IOMemoryDescriptor &actualGpuResource,
        IOService &actualGmu,IOMemoryDescriptor &actualGmuResource)=nullptr;
};
