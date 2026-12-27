// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchRunPolicy26.h"
#include "ZornFt3683Source26.h"
#include <IOKit/IOLib.h>
#include <libkern/c++/OSObject.h>
#include <kern/thread.h>

// Uninstalled acquisition entry, not an IOService publisher or GPIO owner.
// actualBusStorage must own the bus and every borrowed mapping, and exclude
// all other users/restore until producerFinished. The actual controller ID,
// handoff and preparation must already be qualified by that board owner.
// The initialized HID service is retained. The private host starts it only
// after real calibration, before allowing thread creation.
class ZornFt3683Worker26 final : public OSObject {
    OSDeclareDefaultStructors(ZornFt3683Worker26);
public:
    enum class Phase { Created, Queued, Calibrating, BaselineReady, Polling, Finished };
    enum class End { None, Requested, FrameLimit, BaselineInsufficient,
                     BusUnavailable, ConsecutiveBadLimit, SourceContract, ServiceStopped };
    struct Status {
        Phase phase = Phase::Created;
        End end = End::None;
        bool baselineAttempted = false;
        bool continuous = false; // explicit selected mode,not a thread ACK
        bool startAttempted = false, threadCreateReturned = false;
        kern_return_t threadCreateStatus = KERN_FAILURE; // valid only above
        bool workerEntered = false, stopRequested = false;
        // No further source/HID I/O after this publication. NOT thread-exit,
        // hardware-idle, bus-restored, DMA-drained or service-stop proof.
        bool producerFinished = false;
        unsigned baselineAttempts = 0, acceptedBaselines = 0;
        uint32_t framesRead = 0;
        unsigned consecutiveBad = 0;
        bool lastSourceValid = false;
        ZornFt3683Source26::Result lastSource = {};
        bool contactReleaseReturned = false;
        IOReturn contactReleaseStatus = kIOReturnNotReady; // valid only above
    };

    static IOReturn create(OSObject &actualBusStorage, ZornTouchIdBus &actualBus,
                          ZornTouchEventService26 &actualInitializedService,
                          ZornFt3683Worker26 *&output);
    // Explicit existing pacing mode 0/1, and a nonzero caller-owned read budget.
    // No bootarg, default deadline, global installation, or implicit retry.
    // Return is admission only; readStatus holds the real thread-create result.
    IOReturn start(unsigned pacingMode, uint32_t frameReadLimit);
    IOReturn startContinuous(unsigned existingPacingMode);
    void requestStop();
    Status readStatus();
    void free() override;
private:
    IOReturn startMode(unsigned,ZornTouchRunPolicy26);
    friend class ZornTouchHost26;
    void calibrateBeforeServiceStart();
    void markServiceStarted();
    bool serviceReady_ = false;
    IOLock *lock_ = nullptr;
    OSObject *busStorage_ = nullptr;
    ZornTouchIdBus *bus_ = nullptr;
    ZornTouchEventService26 *service_ = nullptr;
    ZornFt3683Source26 source_;
    Status status_;
    unsigned pollMs_ = 0;
    ZornTouchRunPolicy26 runPolicy_{false,0};
    static void continuation(void *, wait_result_t);
    void run();
    bool stopRequested();
    void publishSource(const ZornFt3683Source26::Result &);
    void releaseContacts();
    void finish(End);
};
