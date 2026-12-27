// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOService.h>
// Independent actual same-epoch GMU/CX power, enabled GMU clocks, AHB timeout,
// initialized CX timer, security and held-reset/exclusion prerequisite owner.
// SMMU PM/IRQ/stream state or any DT/descriptor/clock count is not this grant.
// Actual callback/code/context and all these resources must survive the load,
// its shadow and every partial failure. No successful/default implementation.
struct ZornGen7GmuLoadAuthority26 {
    void *cookie=nullptr;
    int (*acquireResetHeldFirmwareLoad)(void *,IOService &actualGmu,
        IOService &actualSmmuController)=nullptr;
};
