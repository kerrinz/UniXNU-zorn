// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornGen7PreparedRuntime26.h"
class ZornGen7PlatformMmioInputs26;

// Private native callback context only. Actual owner/code/cookie lifetime,
// source-qualified widths and current-epoch access authorization must exist
// independently. No guard implementation or successful lease is supplied.
// Actual callbacks preserve normal caller context and frozen descriptor/map
// topology. Their owner serializes controller use; MMIO mutation reentry is
// rejected locally. Retaining an OSObject cannot establish these conditions.
// A different private type deliberately rejects the earlier pre-only guard
// signature. No FhrOps, client or wire signature changes. Real source policies
// can inspect candidate writes BEFORE admission and returned reads AFTER the
// native primitive, without inventing values or performing a second MMIO read.
#include "ZornGen7OperationGuard26.h"
#include "ZornGen7RegisterMaps26.h"

// UNSELECTED offline source candidate. Every method below contains genuine
// native operations and is NOT authorized for target execution by its build.
// Call order: create -> bindActualSemanticOps + capturePlatformInputs
// -> prepareMappings -> attempt. Both captures precede any mapping.
// Bind calls original fhr_init before any mapping, so missing semantic ops
// cannot be hidden by non-null forwarding wrappers or trigger a CPU mapping.
// It does not supply a boot caller, bin/clock/stop policy, AOSS mapping,
// or semantic prepare_claim/prerequisite/stage_guard/stopped implementation.
class ZornGen7MmioCallbacks26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7MmioCallbacks26);
public:
    enum class Phase { Unavailable, Retained, RuntimeCreate, Borrow,
                       Borrowed, SemanticInput, SemanticRejected,
                       SemanticBinding, SemanticsBound, PlatformCapture, Mapping,
                       DescriptorRejected, MapGuardRejected, MapUnavailable,
                       MapViewRejected, Bound, Running, Returned };
    struct Result {
        Phase phase = Phase::Unavailable;
        bool runtimeCreateReturned = false;
        IOReturn runtimeCreateStatus = kIOReturnNotReady;
        bool borrowAcquired = false, semanticAttempted = false;
        bool semanticInputCaptured = false, semanticBindReturned = false;
        bool semanticsBound = false, mappingAttempted = false;
        bool ownedCpuOpsBound = false;
        bool platformCaptureAttempted = false, platformInputsCaptured = false;
        bool shapeRead[6] = {}, mapGuardReturned[6] = {};
        int mapGuardStatus[6] = {}; // Only valid with mapGuardReturned.
        bool mapCallReturned[6] = {}, mapObjectReturned[6] = {};
        bool mapViewAccepted[6] = {};
        // createMappingInTask returns a pointer, not a lower errno.
        // No physical/virtual addresses are published by this result.
        bool mapsReady = false, attemptAdmitted = false;
        bool attemptReturned = false;
        bool lastAccessGuardReturned = false;
        int lastAccessGuardStatus = 0; // Raw guard value, not device errno.
        bool lastAccessPrimitiveReturned = false;
        bool lastAccessObserverReturned = false;
        int lastAccessObserverStatus = 0; // Valid only when returned is true.
        ZornGen7PreparedRuntime26::Result runtime = {};
    };
    static IOReturn create(ZornGen7InactiveOwner26 &actualParent,
                           OSObject &actualGuardAndSemanticCodeOwner,
                           const ZornGen7OperationGuard26 &immutableGuard,
                           ZornGen7MmioCallbacks26 *&actualPartialOutput);
    static IOReturn createWithMappings(ZornGen7InactiveOwner26 &actualParent,
        OSObject &actualSemanticStorageAndCodeOwner,ZornGen7RegisterMaps26 &actualSameParentMaps,
        ZornGen7MmioCallbacks26 *&actualPartialOutput);
    // Actual owner must own these immutable functions/cookie and serialize
    // all native uses. MMIO fields must be null: this class implements them.
    // Other missing pointers stay null for original fhr_init to reject.
    Result bindActualSemanticOps(const FhrOps &actualImmutableNonMmioOps);
    // Explicit CPU-services route only: sha256/barrier/delay_us must be NULL
    // in actualRemainingOps. All other mandatory callbacks remain actual and
    // unmodified; original fhr_init still rejects them if absent. No implicit
    // fallback is added to bindActualSemanticOps.
    Result bindWithOwnedCpuOps(const FhrOps &actualRemainingOps);
    Result capturePlatformInputs(ZornGen7PlatformMmioInputs26 &actualInputs);
    Result prepareMappings(); // One attempt; no automatic unmap/release/retry.
    Result attempt(); // Original retained-on-failure attempt, outside gate.
    Result readResult(); // Completed snapshots, never an extra FHR query.
    void free() override;
private:
    static IOReturn createInternal(ZornGen7InactiveOwner26 &,OSObject &,
        const ZornGen7OperationGuard26 *,ZornGen7RegisterMaps26 *,ZornGen7MmioCallbacks26 *&);
    struct Storage;
    Storage *storage_ = nullptr;
    IOLock *gate_ = nullptr;
    ZornGen7InactiveOwner26 *parent_ = nullptr;
    OSObject *codeOwner_ = nullptr;
    bool pinned_ = false;
    Result bindSemanticOps(const FhrOps &, bool ownedCpuOps);
    bool cpuCallbackAdmitted(); // Synchronous CPU lifetime, NOT hardware lease.
    static int ownedCpuHash(void *, const uint8_t *, size_t, uint8_t *);
    static int ownedCpuBarrier(void *);
    static int ownedCpuDelay(void *, unsigned);
    int access(uint32_t, unsigned widthBytes, bool write, uint64_t &value);
    static int read32(void *, uint32_t, uint32_t *);
    static int read64(void *, uint32_t, uint64_t *);
    static int write32(void *, uint32_t, uint32_t);
    static int write64(void *, uint32_t, uint64_t);
    static int sha256(void *, const uint8_t *, size_t, uint8_t *);
    static int prepareClaim(void *);
    static int barrier(void *);
    static int delay(void *, unsigned);
    static int prerequisite(void *);
    static int publishGraph(void *);
    static int checkpoint(void *, unsigned);
    static int stopped(void *);
    static int stageGuard(void *, unsigned);
    static int publishRecord(void *);
    static int afterPrepare(void *);
    static int retainLive(void *);
};
