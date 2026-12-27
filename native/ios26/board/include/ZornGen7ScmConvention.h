/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7ScmRegisters.h"
namespace ZornGen7ScmConvention {
enum class Assessment {Unavailable,SoftwareRefused,TransportIncomplete,FirmwareNonzero,Unsupported,Resolved};
struct Result {
    Assessment assessment=Assessment::Unavailable;
    ZornGen7ScmRegisters::Convention convention=ZornGen7ScmRegisters::Convention::Unknown;
    bool frameAvailable[2]{},returned[2]{};
    ZornGen7SmcccArgs frames[2]{};
    ZornGen7ScmRegisters::CallResult calls[2]{};
};
// Actual K80 MiCode INFO self-availability probe, SMC64 then SMC32 only after
// a returned unsupported reply. Strict no-error-retry variant; no SC7180
// forced convention, Legacy fallback, BUSY/WAITQ handling or default budget.
// Caller holds real global SCM epoch/conduit/security grant + normal gate.
// Every SMC itself is unbounded; entry counts are not a wall-clock timeout.
Result Resolve(uint32_t explicitEntryBudgetPerCall);
}
