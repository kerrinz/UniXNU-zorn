// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iOS/iPadOS 27 (24A446) IOHIDDevice subclass.
// Compiled against pinned public Apple OSS IOHIDFamily headers and bound
// to the exact original 24A446 IOHIDDevice vtable/PAC diversities.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <libkern/c++/OSString.h>

// Combined Consumer Control (power/volume, Report 2) + 10-contact Digitizer (Report 3).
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
    0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x02,
    0x05, 0x0c, 0x09, 0x40, 0x09, 0x30, 0x09, 0xe9, 0x09, 0xea,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81, 0x02,
    0x75, 0x04, 0x95, 0x01, 0x81, 0x03, 0xc0,
};

struct ZornHid27ReportArg {
    const uint8_t *bytes;
    size_t length;
};

class ZornHidInput27 : public IOHIDDevice {
    OSDeclareDefaultStructors(ZornHidInput27)
    IOWorkLoop *loop = nullptr;

    static IOReturn sendReportAction(OSObject *owner, void *a0, void *, void *, void *) {
        auto *self = OSDynamicCast(ZornHidInput27, owner);
        auto *arg = static_cast<const ZornHid27ReportArg *>(a0);
        if (!self || !arg || !arg->bytes || !arg->length) {
            return kIOReturnBadArgument;
        }
        IOBufferMemoryDescriptor *mem = IOBufferMemoryDescriptor::withBytes(
            arg->bytes, arg->length, kIODirectionNone);
        if (!mem) {
            return kIOReturnNoMemory;
        }
        IOReturn rc = self->IOHIDDevice::handleReport(mem, kIOHIDReportTypeInput, 0);
        OSSafeReleaseNULL(mem);
        return rc;
    }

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
            !setProperty("DisplayIntegrated", true) ||
            !setProperty("DigitizerCollectionDispatch", true)) {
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

    IOReturn submitReport(const uint8_t *bytes, size_t length) {
        if (!loop || !bytes || !length) {
            return kIOReturnNotReady;
        }
        ZornHid27ReportArg arg = { bytes, length };
        return loop->runAction(&ZornHidInput27::sendReportAction, this, &arg);
    }
};

OSDefineMetaClassAndStructors(ZornHidInput27, IOHIDDevice)

static ZornHidInput27 *volatile gZornHid27Instance = nullptr;

extern "C" IOService *zorn_hid_input27_allocate(void) {
    ZornHidInput27 *dev = new ZornHidInput27;
    __atomic_store_n(&gZornHid27Instance, dev, __ATOMIC_RELEASE);
    return dev;
}

extern "C" int zorn_hid27_send_buttons(uint32_t mask) {
    ZornHidInput27 *dev = __atomic_load_n(&gZornHid27Instance, __ATOMIC_ACQUIRE);
    if (!dev) return kIOReturnNotReady;
    uint8_t report[2] = { 0x02u, static_cast<uint8_t>(mask & 0x0fu) };
    return dev->submitReport(report, sizeof(report));
}

extern "C" int zorn_hid27_send_touch(const uint8_t *report, size_t length) {
    ZornHidInput27 *dev = __atomic_load_n(&gZornHid27Instance, __ATOMIC_ACQUIRE);
    if (!dev || !report || length != 62u) return kIOReturnBadArgument;
    return dev->submitReport(report, length);
}
