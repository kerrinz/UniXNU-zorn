// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchEventService26.h"
#include "ZornTouchGpioBus.h"
#include "ZornTouchContacts.h"

// Synchronous sensor-to-event integration, not a GPIO owner or publisher.
// The board owner serializes this object and its prepared bus, retains the
// service across each call, and stops/drains acquisition before service stop.
// Keep this state in the owner's persistent storage, not on a kernel stack.
class ZornFt3683Source26 final {
public:
    enum class Outcome {
        BusNotPrepared,
        BaselineFull,
        BaselineAccepted,
        BaselineRejected,
        NotCalibrated,
        TransportError,
        DecodeRejected,
        DispatchReturned
    };
    struct Result {
        Outcome outcome;
        // Only the member selected by outcome is meaningful. A skipped call
        // has no synthetic transport result, dispatch result or delivery ACK.
        union {
            unsigned transportError; // TransportError only: original wire rc
            IOReturn dispatchStatus;  // DispatchReturned only: actual submit rc
        } detail;
    };

    ZornFt3683Source26() = default;
    ZornFt3683Source26(const ZornFt3683Source26 &) = delete;
    ZornFt3683Source26 &operator=(const ZornFt3683Source26 &) = delete;

    // One retained matrix-read operation per call. The unchanged wire reader
    // retains its original CRC check and bounded three-attempt behavior.
    Result collectBaseline(ZornTouchIdBus &bus);
    Result readAndSubmit(ZornTouchIdBus &bus, ZornTouchEventService26 &service);
    // Original worker's empty-contact report followed by detector reset.
    // This releases contacts only; it is not a bus/service stop operation.
    IOReturn releaseAndReset(ZornTouchEventService26 &service);

private:
    ZornContacts::Detector detector_ = {};
    ZornFt::MatrixFrameResult packet_ = {};
    static bool prepared(const ZornTouchIdBus &bus);
    bool read(ZornTouchIdBus &bus, Result &failure);
};
