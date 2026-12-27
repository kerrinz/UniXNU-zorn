// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornTouchEventService26.h"
#include "hid/IOHIDKeys.h"
#include <IOKit/hid/IOHIDUsageTables.h>
#include <kern/clock.h>

OSDefineMetaClassAndStructors(ZornTouchEventService26, IOHIDEventService);

IOWorkLoop *ZornTouchEventService26::getWorkLoop() const { return frameLoop_; }
OSString *ZornTouchEventService26::getTransport()
{
    return OSString::withCString("SPI");
}
OSString *ZornTouchEventService26::getProduct()
{
    return OSString::withCString("Redmi K80 FT3683 Touchscreen");
}
UInt32 ZornTouchEventService26::getPrimaryUsagePage() { return kHIDPage_Digitizer; }
UInt32 ZornTouchEventService26::getPrimaryUsage() { return kHIDUsage_Dig_TouchScreen; }

bool ZornTouchEventService26::start(IOService *provider)
{
    if (frameLoop_) return false;
    frameLoop_ = IOWorkLoop::workLoop();
    if (!frameLoop_ || !IOHIDEventService::start(provider)) return false;

    // The retained reference base supplies Sweet/Apple software defaults.
    // None is K80 hardware provenance. Do not publish those identities or a
    // guessed physical millimetre size/report interval to the event system.
    removeProperty(kIOHIDManufacturerKey);
    removeProperty(kIOHIDVendorIDKey);
    removeProperty(kIOHIDProductIDKey);
    removeProperty(kIOHIDLocationIDKey);
    removeProperty(kIOHIDReportIntervalKey);
    if (!setProperty("HIDDefaultBehavior", kOSBooleanTrue) ||
        !setProperty("DisplayIntegrated", kOSBooleanTrue) ||
        !setProperty("DigitizerCollectionDispatch", kOSBooleanTrue)) return false;
    __atomic_store_n(&accepting_, true, __ATOMIC_RELEASE);
    // Caller may register only after genuine owner/provider startup succeeds.
    return true;
}

bool ZornTouchEventService26::acceptingFrames() const
{
    return __atomic_load_n(&accepting_, __ATOMIC_ACQUIRE);
}

IOReturn ZornTouchEventService26::submitFrame(const ZornContacts::Frame &frame)
{
    if (!_hidGate) return kIOReturnNotReady;
    // IOCommandGate::runAction is synchronous: the supplied frame is borrowed
    // only until this method returns. The producer must keep it immutable.
    return _hidGate->runAction(&ZornTouchEventService26::submitGated,
                              const_cast<ZornContacts::Frame *>(&frame));
}

IOReturn ZornTouchEventService26::submitGated(OSObject *owner, void *arg,
                                             void *, void *, void *)
{
    auto *self = OSDynamicCast(ZornTouchEventService26, owner);
    auto *frame = static_cast<const ZornContacts::Frame *>(arg);
    if (!self || !frame) return kIOReturnBadArgument;
    if (!self->acceptingFrames()) return kIOReturnNotReady;
    // A client callback may reenter this workloop. Do not let a nested frame
    // replace the previous snapshot while this collection is being dispatched.
    if (self->inFrame_) return kIOReturnBusy;
    self->inFrame_ = true;
    ZornTouchEventBatch26 batch;
    IOReturn status = ZornBuildTouchFrameEvents26(*frame, self->previous_,
        self->edges_, mach_absolute_time(), batch);
    if (!status) {
        for (unsigned i = 0; i < batch.count; ++i) {
            if (!self->acceptingFrames()) { status = kIOReturnAborted; break; }
            self->dispatchEvent(batch.events[i]);
        }
        // A reentrant stop cannot turn a partial two-collection sequence into
        // a committed snapshot. No queue rollback or delivery is promised.
        if (!self->acceptingFrames()) status = kIOReturnAborted;
        if (!status) {
            self->previous_ = *frame;
            self->edges_ = batch.nextEdges;
        }
    }
    self->inFrame_ = false;
    return status;
}

IOReturn ZornTouchEventService26::stopGated(OSObject *owner, void *, void *,
                                           void *, void *)
{
    auto *self = OSDynamicCast(ZornTouchEventService26, owner);
    if (!self) return kIOReturnBadArgument;
    __atomic_store_n(&self->accepting_, false, __ATOMIC_RELEASE);
    return kIOReturnSuccess;
}

void ZornTouchEventService26::stop(IOService *provider)
{
    // Close producer admission even if the workloop gate already refuses.
    __atomic_store_n(&accepting_, false, __ATOMIC_RELEASE);
    if (_hidGate) _hidGate->runAction(&ZornTouchEventService26::stopGated);
    IOHIDEventService::stop(provider);
}

void ZornTouchEventService26::free()
{
    // Base start retained the same loop; it removes/releases its gate and loop
    // in base free. Release only our own reference here, while its hold remains.
    OSSafeReleaseNULL(frameLoop_);
    IOHIDEventService::free();
}
