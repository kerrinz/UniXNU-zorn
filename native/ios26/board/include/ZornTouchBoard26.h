// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchRunPolicy26.h"
#include "ZornTouchHost26.h"

// Concrete K80 bus preparation -> FT3683 identity -> calibration/HID worker.
// The real board caller owns/excludes GPIO, engine, power and mapping mutation
// for this attempt and its entire producer lifetime. Retaining that caller or
// reading a snapshot never manufactures those rights. No runtime auto-match,
// boot argument, fake bus, regulator vote or successful default is installed.
class ZornTouchBoard26 final : public OSObject {
    OSDeclareDefaultStructors(ZornTouchBoard26);
public:
    enum class Phase { Unavailable, Retained, Capturing, CaptureRefused,
        PreparingBus, BusRefused, Identifying, IdentityReadRefused,
        IdentityMismatch, CreatingHost, HostRefused, StartingHost, HostReturned };
    struct Status {
        Phase phase = Phase::Unavailable;
        bool attempted = false, captureReturned = false;
        ZornTouch::Snapshot capture = {};
        bool preparationReturned = false;
        unsigned preparationRaw = 0; // meaningful only when returned
        unsigned identityReadsReturned = 0;
        uint8_t identity[3] = {};
        ZornFt::ReadResult identityResult[3] = {};
        bool hostCreateReturned = false;
        IOReturn hostCreateRaw = kIOReturnNotReady;
        bool hostStartReturned = false, hostStatusValid = false;
        ZornTouchHost26::Status host;
    };
    static IOReturn create(IOService &actualK80Provider,
        OSObject &actualExclusiveTouchOwner, IOMemoryDescriptor *const (&actualGpio)[6],
        ZornTouchBoard26 *&actualPartialOutput);
    // Normal preemptible thread only. One actual capture/prepare/identity
    // attempt. Existing pacing modes and bounded worker limit stay explicit.
    Status start(unsigned existingPacingMode, uint32_t actualFrameReadLimit);
    Status startContinuous(unsigned existingPacingMode);
    Status readStatus();
    void requestStop(); // cooperative host request, never a GPIO stop proof
    void free() override;
private:
    Status startMode(unsigned,ZornTouchRunPolicy26);
    struct Storage;
    Storage *storage_ = nullptr;
    IOLock *gate_ = nullptr;
    bool pinned_ = false;
};
