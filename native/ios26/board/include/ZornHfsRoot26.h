// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <libkern/c++/OSObject.h>
#include <IOKit/IOLib.h>
#include <sys/types.h>

// Private, uninstalled source candidate. The real owner must already hold the
// prepared UFS transport, actual authorized immutable window and installed-image
// provenance, and exclude transport teardown. It also serializes all mdev
// registration/removal across slot checking and publication. No field here is
// an ownership grant. create/bind run on a normal preemptible kernel thread.
class ZornHfsRoot26 final : public OSObject {
    OSDeclareDefaultStructors(ZornHfsRoot26);
public:
    enum class Phase { Unavailable, Created, RejectedInput, SlotUnavailable,
        TransportUnavailable, BounceAllocation, HeaderRead, HeaderRejected,
        Publishing, Registered, RegistrationRefused, ReadFailure };
    struct Status {
        Phase phase = Phase::Unavailable;
        bool attempted = false;
        bool slotLookupReturned = false;
        dev_t slotDevice = static_cast<dev_t>(-1); // meaningful only above
        bool headerReadReturned = false;
        IOReturn headerReadStatus = kIOReturnNotReady; // meaningful only above
        bool headerMatched = false;
        bool registrationReturned = false;
        dev_t device = static_cast<dev_t>(-1); // actual mdev result only above
        bool lastDataReadReturned = false;
        IOReturn lastDataReadStatus = kIOReturnNotReady; // meaningful only above
    };
    static IOReturn create(OSObject &actualTransportOwner, ZornHfsRoot26 *&output);
    Status bind(int actualReservedMdevIndex, uint64_t actualAuthorizedByteStart,
                uint64_t actualAuthorizedBytes);
    Status readStatus();
    void free() override;
private:
    IOLock *gate_ = nullptr;
    OSObject *owner_ = nullptr;
    uint8_t *bounce_ = nullptr;
    uint64_t start_ = 0, bytes_ = 0;
    bool ioAdmitted_ = false, failed_ = false;
    Status status_;
    static bool transportHealthy();
    static int transfer(void *, uint64_t, void *, size_t, int);
    static int synchronize(void *);
};
