// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornUfsPreparation26.h"
#include "ZornUfsRootHook26.h"
#include "ZornHfsRoot26.h"

// Private offline candidate, never installed in a boot/runtime component.
// Actual caller must hold exclusive UFS/controller/DMA/SMMU resource rights
// and exclude all external transport users, including the legacy initializer.
// Retaining an OSObject and reserving this source's state do not grant those
// rights. Call only on a normal preemptible kernel thread after authorization.
// Trace is synchronous, must return, and must not use the UFS transport or
// invoke a mutating owner/root operation recursively. No sink is selected here.
class ZornUfsOwner26 final : public OSObject {
    OSDeclareDefaultStructors(ZornUfsOwner26);
public:
    enum class Phase { Unavailable, Retained, ReservationRefused,
        ExistingTransport, Preparing, PreparationFailed, Prepared,
        RootConstruction, RootConstructionFailed, RootBinding,
        RootRegistered, RootRefused };
    struct Status {
        Phase phase = Phase::Unavailable;
        bool preparationAttempted = false;
        bool initializerReturned = false;
        bool initializerSucceeded = false;
        const char *originalFailureReason = nullptr;
        ZornUfsCore26::PreparationObservation preparation;
        bool rootAttempted = false;
        bool rootCreateReturned = false;
        IOReturn rootCreateResult = kIOReturnNotReady; // valid only above
        bool rootBindReturned = false;
        // Snapshot returned by bind, not an assertion of current I/O health.
        ZornHfsRoot26::Status root; // valid only after rootBindReturned
    };
    static IOReturn create(OSObject &actualExclusivePlatformOwner,
                           OSObject &actualTraceContextOwner,
                           ZornUfsCore26::Trace actualSynchronousTrace,
                           ZornUfsOwner26 *&output);
    // Same pinned owner lifetime as prepare/bind. Store explicit immutable
    // caller inputs once for the private unselected IOFindBSDRoot hook.
    // true means only CPU-side input staging, never authorization or a device.
    // The real caller must establish all original resource/provenance/slot
    // exclusion prerequisites before a future root lookup may invoke this.
    bool stageRoot(int actualReservedMdevIndex,
                   uint64_t actualAuthorizedByteStart,
                   uint64_t actualAuthorizedBytes);
    Status prepare();
    // Caller supplies real immutable installed-image provenance and excludes
    // every competing mdev publication/removal, as required by the binder.
    Status bindRoot(int actualReservedMdevIndex,
                    uint64_t actualAuthorizedByteStart,
                    uint64_t actualAuthorizedBytes);
    Status readStatus();
    void free() override;
private:
    friend void zorn_ufs_root_attach26(int);
    bool stagingAttempted_ = false, stagingPublished_ = false;
    int stagedIndex_ = -1; // invalid until an actual caller stages inputs
    uint64_t stagedStart_ = 0, stagedBytes_ = 0;
    IOLock *gate_ = nullptr;
    OSObject *platformOwner_ = nullptr;
    OSObject *traceOwner_ = nullptr;
    ZornUfsCore26::Trace trace_ = nullptr;
    ZornHfsRoot26 *root_ = nullptr;
    Status status_;
};
