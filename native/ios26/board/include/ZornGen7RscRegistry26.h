/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7RscProvider26.h"
#include "ZornGen7RscProbe26.h"
// Genuine uninstalled source composition. The candidate explicitly selects
// native masked GIC registration after the independent cold-controller grant;
// the legacy IRQ callback argument remains source-ABI compatible but unused.
// No service matching/start is installed here. Each output must be null before
// the single attempt and retains partial results after failure.
IOReturn ZornGen7PrepareRscFromRegistry26(ZornGen7InactiveOwner26 &,IOService &actualPlatform,
    IORegistryEntry &actualRoot,IOWorkLoop &,OSObject &actualStableTreeAndAuthorityOwner,
    const ZornGen7RscIrqAuthority26 &,const ZornGen7RscColdAuthority26 &,
    ZornGen7RscProvider26 *&,ZornGen7RscProbe26 *&);
