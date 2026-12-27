// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchTypes.h"
#include "ZornTouchEdges.h"
#include "IOHIDEvent.h"

// Local source interface, not a user-client or serialized queue ABI.
// Owns real event references until the actual service dispatches/releases them.
// A constructed batch does not promise event queue admission or delivery.
struct ZornTouchEventBatch26 {
    IOHIDEvent *events[2] = {};
    unsigned count = 0;
    ZornEdgePolicy::Tracker nextEdges = {};
    ZornTouchEventBatch26() = default;
    ZornTouchEventBatch26(const ZornTouchEventBatch26 &) = delete;
    ZornTouchEventBatch26 &operator=(const ZornTouchEventBatch26 &) = delete;
    ~ZornTouchEventBatch26();
    void clear();
};

// Caller supplies a genuine clock timestamp and serializes current/previous
// snapshots with dispatch. The existing K80 two-report overflow sequence is
// preserved as two collections. No sensor, clock or HID service is invoked here
// except the actual IOHIDEvent allocation/field APIs when this code is called.
IOReturn ZornBuildTouchFrameEvents26(const ZornContacts::Frame &current,
    const ZornContacts::Frame &previous, const ZornEdgePolicy::Tracker &edges,
    uint64_t timestamp, ZornTouchEventBatch26 &out);
