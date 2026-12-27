// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornFt3683Source26.h"
#include "ZornFt3683Trace313.h"

static ZornFt3683Trace313::Trace physicalTrace313;
#include "ZornTouchGeniDma26.h"

extern "C" bool zorn26_ft3683_trace313(uint32_t (&out)[ZornFt3683Trace313::Count])
{
    return physicalTrace313.snapshot(out);
}

bool ZornFt3683Source26::prepared(const ZornTouchIdBus &bus)
{
    // These are local preparation-state checks, not an ownership lease or a
    // claim that the controller is idle. Only the actual board owner can
    // establish and maintain those conditions.
    if (!bus.changed || bus.failure) return false;
    for (unsigned i = 0; i < 6; ++i)
        if (!bus.maps[i] || !bus.pins[i]) return false;
    return true;
}

bool ZornFt3683Source26::read(ZornTouchIdBus &bus, Result &failure)
{
    if (!prepared(bus)) {
        failure.outcome = Outcome::BusNotPrepared;
        return false;
    }
    const unsigned status = ZornTouchGeni26::readMatrixFrameAuto(bus, packet_);
    if (status) {
        failure.outcome = Outcome::TransportError;
        failure.detail.transportError = status;
        return false;
    }
    return true;
}

ZornFt3683Source26::Result ZornFt3683Source26::collectBaseline(ZornTouchIdBus &bus)
{
    Result result = {};
    if (detector_.baselines >= 8) {
        result.outcome = Outcome::BaselineFull;
        return result;
    }
    if (!read(bus, result)) return result;
    result.outcome = detector_.add(packet_.raw + 7)
        ? Outcome::BaselineAccepted : Outcome::BaselineRejected;
    return result;
}

IOReturn ZornFt3683Source26::releaseAndReset(ZornTouchEventService26 &service)
{
    const ZornContacts::Frame release = {};
    const IOReturn status = service.submitFrame(release);
    if (status == kIOReturnSuccess) {
        detector_.previous = {};
        ZornTouchGeni26::reportContacts(0u);
        physicalTrace313.forceRelease();
    }
    return status;
}

ZornFt3683Source26::Result ZornFt3683Source26::readAndSubmit(
    ZornTouchIdBus &bus, ZornTouchEventService26 &service)
{
    Result result = {};
    // Same minimum as the retained runtime/Detector. No automatic calibration
    // or guessed samples; the caller feeds genuine sensor baseline reads.
    if (detector_.baselines < 4) {
        physicalTrace313.poll(false, nullptr, false);
        result.outcome = Outcome::NotCalibrated;
        return result;
    }
    if (!read(bus, result)) {
        physicalTrace313.poll(false, nullptr, false);
        return result;
    }
    const auto previous = detector_.previous;
    ZornContacts::Frame frame = {};
    if (!detector_.decode(packet_.raw + 7, frame)) {
        physicalTrace313.poll(true, nullptr, false);
        result.outcome = Outcome::DecodeRejected;
        return result;
    }
    result.outcome = Outcome::DispatchReturned;
    result.detail.dispatchStatus = service.submitFrame(frame);
    // An unaccepted frame cannot retire or recycle a still-reported ID.
    // Only contact history is rolled back; sensor baseline updates stay live.
    const bool accepted = result.detail.dispatchStatus == kIOReturnSuccess;
    if (!accepted) detector_.previous = previous;
    else { ZornTouchGeni26::motion(previous, frame); ZornTouchGeni26::reportContacts(frame.count); }
    physicalTrace313.poll(true, &frame, accepted);
    return result;
}
