// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchRunPolicy26.h"
#include "ZornFt3683Worker26.h"

// Private, uninstalled composition. actualProvider is a real attached board
// provider; actualBusStorage owns a prepared, identity-qualified, exclusively
// reserved K80 bus/mappings. Retention below grants no GPIO/power/stop rights.
// The caller must serialize this one startup and exclude external service stop
// or bus restore until acquisition has really ended. All partial state is kept.
// create/start run on a normal preemptible thread: real APIs below can sleep.
class ZornTouchHost26 final : public OSObject {
    OSDeclareDefaultStructors(ZornTouchHost26);
public:
    enum class Phase { Unavailable, Created, RejectedArguments, ServiceAllocate,
        ServiceInit, WorkerConstruct, Baseline, RequestedStop, ServiceAttach,
        ServiceStart, ServiceRegister, ThreadAttempt };
    struct Status {
        Phase phase = Phase::Unavailable;
        bool attempted = false, stopRequested = false;
        bool serviceAllocated = false;
        bool initReturned = false, initialized = false;
        bool workerConstructReturned = false;
        IOReturn workerConstructStatus = kIOReturnNotReady; // valid only above
        bool attachReturned = false, attached = false;
        bool startReturned = false, started = false;
        // registerService is void/asynchronous. No matched/open/delivery ACK.
        bool registerCallReturned = false;
        bool threadAdmissionReturned = false;
        IOReturn threadAdmissionStatus = kIOReturnNotReady; // valid only above
        bool workerStatusValid = false;
        ZornFt3683Worker26::Status worker = {};
    };
    static IOReturn create(IOService &actualProvider, OSObject &actualBusStorage,
                          ZornTouchIdBus &actualBus, ZornTouchHost26 *&output);
    Status start(unsigned existingPacingMode, uint32_t frameReadLimit);
    Status startContinuous(unsigned existingPacingMode);
    Status readStatus();
    void requestStop(); // cooperative request, never a stop/restore proof
    void free() override;
private:
    Status startMode(unsigned,ZornTouchRunPolicy26);
    IOLock *lock_ = nullptr;
    IOService *provider_ = nullptr;
    OSObject *busStorage_ = nullptr;
    ZornTouchIdBus *bus_ = nullptr;
    ZornTouchEventService26 *service_ = nullptr;
    ZornFt3683Worker26 *worker_ = nullptr;
    Status status_;
    void phase(Phase);
    bool requestedStop();
};
