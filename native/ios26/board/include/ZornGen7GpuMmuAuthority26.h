/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// Independent whole-operation grant for global PRR and USER/LPAC startup.
// The real owner excludes every competing global PRR writer/user (including
// secure/foreign users),keeps GPU masters inactive and holds power/security,
// bank/ASID/stream/IRQ lifetimes through later GPU startup. It must authorize
// the actual zero backing and unchanged before snapshot,not infer permission
// from descriptors,matching registers,DT or a CPU lock. Never a default grant.
// Per-access atomic guards remain mandatory. Unknown outcomes retain all.
struct ZornGen7GpuMmuAuthority26 {
    void *cookie=nullptr;
    int (*acquireExclusiveGpuMmuStart)(void *,IOService &actualController,
        IOService &actualUser,IOService &actualLpac,const uint16_t (&actualBanks)[2],
        const uint16_t (&actualAsids)[2],const uint32_t (&actualPrrBefore)[2],
        IOMemoryDescriptor &actualZeroDescriptor,uint64_t actualZeroPhysical)=nullptr;
    // Same reserved USER bank/ASID,only the source CP first-context TCR EPD1
    // restoration and bank-local TLB synchronization. Actual all-master idle
    // and exclusion remain independently required;this is not recovery/reset
    // or permission to accept any other changed register/upper translation.
    int (*authorizePostCpUserRestore)(void *,IOService &actualController,IOService &actualUser,
        uint16_t actualBank,uint16_t actualAsid,uint32_t expectedTcr,uint32_t actualTcr)=nullptr;
};
