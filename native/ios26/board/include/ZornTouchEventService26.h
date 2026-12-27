// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "hid/IOHIDEventService.h"
#include "ZornTouchFrameEvent26.h"

// Unselected OS integration candidate. The board owner must retain the service
// for every synchronous submit. The producer observes admission before polling.
// No global publisher, matching personality, sensor I/O or resource owner here.
class ZornTouchEventService26 : public IOHIDEventService {
    OSDeclareDefaultStructors(ZornTouchEventService26);
public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOWorkLoop *getWorkLoop() const override;

    // Success means construction and synchronous dispatch calls returned.
    // The inherited void dispatch API cannot acknowledge client queue admission.
    IOReturn submitFrame(const ZornContacts::Frame &frame);
    bool acceptingFrames() const;
protected:
    OSString *getTransport() override;
    OSString *getProduct() override;
    UInt32 getPrimaryUsagePage() override;
    UInt32 getPrimaryUsage() override;
private:
    IOWorkLoop *frameLoop_ = nullptr;
    ZornContacts::Frame previous_ = {};
    ZornEdgePolicy::Tracker edges_ = {};
    bool accepting_ = false;
    bool inFrame_ = false;
    static IOReturn submitGated(OSObject *, void *, void *, void *, void *);
    static IOReturn stopGated(OSObject *, void *, void *, void *, void *);
};
