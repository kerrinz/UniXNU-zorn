// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iOS/iPadOS 27 (24A446) IOHIDDevice subclass.
// Compiled against pinned public Apple OSS IOHIDFamily headers and bound
// to the exact original 24A446 IOHIDDevice vtable/PAC diversities.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <libkern/c++/OSString.h>

// Combined Consumer Control (power/volume) + 10-contact Digitizer descriptor.
#define ZORN27_FINGER_DESC                                                                        \
    0x09, 0x22, 0xa1, 0x02, 0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81,     \
        0x02, 0x09, 0x47, 0x81, 0x02, 0x75, 0x06, 0x95, 0x01, 0x81, 0x03, 0x09, 0x51, 0x75, 0x08, \
        0x95, 0x01, 0x15, 0x00, 0x26, 0xff, 0x00, 0x81, 0x02, 0x05, 0x01, 0x09, 0x30, 0x15, 0x00, \
        0x26, 0xff, 0x7f, 0x75, 0x10, 0x95, 0x01, 0x81, 0x02, 0x09, 0x31, 0x81, 0x02, 0x05, 0x0d, \
        0xc0,

static const uint8_t kZorn27ReportDescriptor[] = {
    0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x03,
    ZORN27_FINGER_DESC ZORN27_FINGER_DESC ZORN27_FINGER_DESC ZORN27_FINGER_DESC ZORN27_FINGER_DESC
    ZORN27_FINGER_DESC ZORN27_FINGER_DESC ZORN27_FINGER_DESC ZORN27_FINGER_DESC ZORN27_FINGER_DESC
    0x09, 0x54, 0x75, 0x08, 0x95, 0x01, 0x15, 0x00, 0x26, 0xff, 0x00, 0x81, 0x02, 0xc0,
};

class ZornHidInput27 : public IOHIDDevice {
    OSDeclareDefaultStructors(ZornHidInput27)
    IOWorkLoop *loop = nullptr;

public:
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("SPI"); }
    OSString *newProductString() const override { return OSString::withCString("Redmi K80 HID Input"); }

    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) {
            return kIOReturnBadArgument;
        }
        *out = IOBufferMemoryDescriptor::withBytes(
            kZorn27ReportDescriptor, sizeof(kZorn27ReportDescriptor), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }

    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        if (!loop) {
            return false;
        }
        if (!setProperty("HIDDefaultBehavior", true) ||
            !setProperty("Built-In", true) ||
            !setProperty("DisplayIntegrated", true)) {
            return false;
        }
        return IOHIDDevice::start(provider);
    }

    void stop(IOService *provider) override {
        IOHIDDevice::stop(provider);
    }

    void free() override {
        OSSafeReleaseNULL(loop);
        IOHIDDevice::free();
    }
};

OSDefineMetaClassAndStructors(ZornHidInput27, IOHIDDevice)

extern "C" IOService *zorn_hid_input27_allocate(void) {
    return new ZornHidInput27;
}
