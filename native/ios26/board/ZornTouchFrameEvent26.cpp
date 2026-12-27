// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornTouchFrameEvent26.h"
#include "ZornTouchRollover26.h"
#include "ZornHidParentLead310.h"
#include <libkern/c++/OSArray.h>

static_assert(ZornEdgePolicy::TouchChanged == kIOHIDDigitizerEventTouch);
static_assert(ZornEdgePolicy::FromEdgeTip == kIOHIDDigitizerEventFromEdgeTip);

void ZornTouchEventBatch26::clear()
{
    for (auto &event : events) {
        if (event) event->release();
        event = nullptr;
    }
    count = 0;
    nextEdges = {};
}

ZornTouchEventBatch26::~ZornTouchEventBatch26() { clear(); }

static bool validFrame(const ZornContacts::Frame &frame)
{
    if (frame.count > 10) return false;
    uint32_t ids = 0;
    for (unsigned i = 0; i < frame.count; ++i) {
        const auto &p = frame.points[i];
        if (p.id >= 20 || p.x > 32767 || p.y > 32767 || (ids & (1U << p.id)))
            return false;
        ids |= 1U << p.id;
    }
    return true;
}

static const ZornContacts::Contact *find(const ZornContacts::Frame &frame, unsigned id)
{
    for (unsigned i = 0; i < frame.count; ++i)
        if (frame.points[i].id == id) return &frame.points[i];
    return nullptr;
}

using ZornHidParentLead310::normalized;

static IOReturn collection(const ZornContacts::Frame &active,
    const ZornContacts::Frame &lifted, const ZornContacts::Frame &previous,
    uint64_t timestamp, ZornEdgePolicy::Tracker &edges, IOHIDEvent **output)
{
    *output = nullptr;
    IOHIDEvent *parent = IOHIDEvent::digitizerEvent(timestamp, 0,
        kIOHIDDigitizerTransducerTypeHand, false, 0, 0, 0);
    if (!parent) return kIOReturnNoMemory;
    // collection() is called only with contacts. All-lift reports keep the
    // released item's location instead of moving the Hand to the origin.
    const auto &lead = active.count ? active.points[0] : lifted.points[0];
    parent->setFixedValue(kIOHIDEventFieldDigitizerX, normalized(lead.x));
    parent->setFixedValue(kIOHIDEventFieldDigitizerY, normalized(lead.y));
    parent->setIntegerValue(kIOHIDEventFieldIsBuiltIn, true);
    parent->setIntegerValue(kIOHIDEventFieldDigitizerCollection, true);
    parent->setIntegerValue(kIOHIDEventFieldDigitizerIsDisplayIntegrated, true);
    uint32_t combined = 0;
    unsigned appended = 0;
    // Active contacts followed by explicit lifts: the original report order.
    for (unsigned group = 0; group < 2; ++group) {
        const auto &frame = group ? lifted : active;
        const bool down = group == 0;
        for (unsigned i = 0; i < frame.count; ++i) {
            const auto &p = frame.points[i];
            const auto *old = find(previous, p.id);
            const IOFixed x = normalized(p.x), y = normalized(p.y);
            uint32_t mask = 0;
            if (!down || !old) mask |= kIOHIDDigitizerEventTouch | kIOHIDDigitizerEventRange;
            if (down && !old) mask |= kIOHIDDigitizerEventIdentity;
            if (down && old && (p.x != old->x || p.y != old->y))
                mask |= kIOHIDDigitizerEventPosition;
            if (edges.mark(p.id, mask, down, x, y))
                mask |= kIOHIDDigitizerEventFromEdgeTip;
            // Reserve Hand identity zero; retain the original FT slot index.
            const uint32_t identity = uint32_t(p.id) + 2U;
            IOHIDEvent *child = IOHIDEvent::digitizerEvent(timestamp, identity,
                kIOHIDDigitizerTransducerTypeFinger, down, down ? 1 : 0, x, y);
            if (!child) { parent->release(); return kIOReturnNoMemory; }
            child->setIntegerValue(kIOHIDEventFieldDigitizerIndex, p.id);
            child->setIntegerValue(kIOHIDEventFieldDigitizerIdentity, static_cast<SInt32>(identity));
            child->setIntegerValue(kIOHIDEventFieldDigitizerTouch, down);
            child->setIntegerValue(kIOHIDEventFieldDigitizerIsDisplayIntegrated, true);
            child->setIntegerValue(kIOHIDEventFieldDigitizerEventMask, static_cast<SInt32>(mask));
            parent->appendChild(child);
            OSArray *children = parent->getChildren();
            const bool retained = children && children->getCount() == appended + 1 &&
                                  children->getObject(appended) == child;
            child->release();
            if (!retained) { parent->release(); return kIOReturnNoMemory; }
            ++appended;
            combined |= mask;
        }
    }
    parent->setIntegerValue(kIOHIDEventFieldDigitizerRange, active.count != 0);
    parent->setIntegerValue(kIOHIDEventFieldDigitizerTouch, active.count != 0);
    parent->setIntegerValue(kIOHIDEventFieldDigitizerButtonMask, active.count ? 1 : 0);
    parent->setIntegerValue(kIOHIDEventFieldDigitizerEventMask, static_cast<SInt32>(combined));
    parent->setIntegerValue(kIOHIDEventFieldDigitizerChildEventMask, static_cast<SInt32>(combined));
    *output = parent;
    return kIOReturnSuccess;
}

IOReturn ZornBuildTouchFrameEvents26(const ZornContacts::Frame &current,
    const ZornContacts::Frame &previous, const ZornEdgePolicy::Tracker &edges,
    uint64_t timestamp, ZornTouchEventBatch26 &out)
{
    // Preserve an existing owned batch until its caller has explicitly released it.
    if (out.count || out.events[0] || out.events[1]) return kIOReturnBusy;
    if (!validFrame(current) || !validFrame(previous)) return kIOReturnBadArgument;
    out.nextEdges = edges;
    ZornContacts::Frame lifted = {};
    for (unsigned i = 0; i < previous.count; ++i)
        if (!find(current, previous.points[i].id))
            lifted.points[lifted.count++] = previous.points[i];
    ZornContacts::Frame continuing = {};
    const ZornContacts::Frame *base = &previous;
    if (current.count + lifted.count > 10) {
        // Retire only identities actually absent from the current frame.
        // Continuing contacts stay down in both bounded collections;the
        // second collection introduces only the genuinely new identities.
        continuing = ZornTouchRollover26::continuing(current, previous);
        const IOReturn status = collection(continuing, lifted, previous, timestamp,
                                          out.nextEdges, &out.events[0]);
        if (status) { out.clear(); return status; }
        out.count = 1;
        lifted = {};
        base = &continuing;
    }
    if (current.count || lifted.count) {
        const IOReturn status = collection(current, lifted, *base, timestamp,
                                          out.nextEdges, &out.events[out.count]);
        if (status) { out.clear(); return status; }
        ++out.count;
    }
    return kIOReturnSuccess;
}
