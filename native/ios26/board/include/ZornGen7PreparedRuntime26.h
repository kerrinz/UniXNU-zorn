// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornGen7InactiveOwner26.h"
#include "houji_full_host_runtime.h"
#include <IOKit/IOMemoryDescriptor.h>

// Private same-Darwin-owner references, not a wire/POD reconstruction of a
// graph or an address/lease report. Nothing here supplies hardware rights.
// The callback owner serializes all access. During an active attempt, only
// the original controller's permitted same-thread getter/continuation APIs
// may access controller; no concurrent external FHR mutation is admitted.
struct ZornGen7PreparedObjects26 {
    FhgStorage *graph = nullptr;
    HoujiFullHostNativeMemory *memory = nullptr;
    NativeAdrenoMemory *zero = nullptr;
    FhrStorage *controller = nullptr;
    IOService *providers[2] = {};
    IOMemoryDescriptor *resources[4] = {};
    uint64_t cpuPageBytes = 0; // Actual preparation query, never OS inference.
    // Same platform's real clock owner; its self-pin and the runtime's retain
    // keep all gate/CCF/ARC references alive through synchronous callouts.
    ZornGen7DarwinBoardOwner *clocks = nullptr;
};

// Uninstalled source connection to the original reference controller. Its
// internal geometry/power/stop assumptions are NOT qualified K80 policies.
// A future caller needs actual exclusive hardware handoffs and independently
// approved runtime composition before executing any callback or attempt.
// The callback owner must really own the cookie storage and executable code,
// keep FhrOps/cookie immutable, and exclude external controller mutations.
// Retaining its OSObject cannot establish any of those external conditions.
class ZornGen7PreparedRuntime26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7PreparedRuntime26);
public:
    enum class Phase { Unavailable, Retained, Borrow, Borrowed, Binding,
                       Bound, AttemptAdmission, Running, Returned };
    struct Result {
        Phase phase = Phase::Unavailable;
        bool borrowAttempted = false, borrowAcquired = false;
        bool bindAttempted = false, initReturned = false;
        int initStatus = 0; // Valid only when initReturned.
        bool attemptAdmitted = false, zeroSourceAvailable = false;
        bool runReturned = false;
        int runStatus = 0; // Valid only when runReturned.
        bool lowerCodeValid = false;
        uint32_t lowerCode = 0; // Only after actual FHR_OK, not GPU success.
        bool summaryReturned = false;
        int summaryStatus = 0;
        bool summaryValid = false;
        FhrSummary summary = {};
    };
    // Self-pin and retain actual parent/callback owner before any borrow.
    // All actual partial construction survives error; no cleanup authority.
    static IOReturn create(ZornGen7InactiveOwner26 &actualParent,
                           OSObject &actualCallbackStorageOwner,
                           ZornGen7PreparedRuntime26 *&output);
    Result bind(const FhrOps &actualImmutableOps); // Original fhr_init validation.
    Result attempt(); // At most once; actual fhr_run, callouts outside gate.
    // Identity selects this lifetime context only; it is not a hardware lease.
    // Outputs unchanged on refusal. Successful references are the actual
    // objects, retained through every later result, never supplied PA scalars.
    bool borrowForCallback(OSObject &actualCallbackStorageOwner,
                            ZornGen7PreparedObjects26 &output);
    Result readResult(); // Completed snapshots only, no concurrent live query.
    void free() override;
private:
    struct Storage;
    Storage *storage_ = nullptr;
    IOLock *gate_ = nullptr;
    ZornGen7InactiveOwner26 *parent_ = nullptr;
    OSObject *callbackOwner_ = nullptr;
    bool pinned_ = false;
};
