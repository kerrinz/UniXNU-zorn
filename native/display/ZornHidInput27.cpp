// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iOS/iPadOS 27 (24A446) IOHIDDevice subclass.
// Compiled against pinned public Apple OSS IOHIDFamily headers and bound
// to the exact original 24A446 IOHIDDevice vtable/PAC diversities.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSString.h>
#include <string.h>
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif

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

#include <IOKit/IOCatalogue.h>
#include <libkern/c++/OSUnserialize.h>
#include <mach/mach_time.h>
#include "../../drivers/ZornSensors/SensorsHid.h"

extern "C" IOReturn zorn_spu_client_open(IOService *, task_t, void *, UInt32, OSDictionary *, IOUserClient **);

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
    int kind = -1;
    uint8_t feature[9] = {2};

    IOReturn newUserClient(task_t task, void *security, UInt32 type, OSDictionary *props, IOUserClient **handler) override {
        if (kind == SNS_HID_ORIENT && type == SNS_HID_SPU_CLIENT)
            return zorn_spu_client_open(this, task, security, type, props, handler);
        return IOHIDDevice::newUserClient(task, security, type, props, handler);
    }

    IOReturn getReport(IOMemoryDescriptor *r, IOHIDReportType type, IOOptionBits options) override {
        if (kind < 0) return IOHIDDevice::getReport(r, type, options);
        return transfer(r, type, false);
    }

    IOReturn setReport(IOMemoryDescriptor *r, IOHIDReportType type, IOOptionBits options) override {
        if (kind < 0) return IOHIDDevice::setReport(r, type, options);
        return transfer(r, type, true);
    }

    IOReturn transfer(IOMemoryDescriptor *r, IOHIDReportType type, bool write) {
        if (!r || type != kIOHIDReportTypeFeature) return kIOReturnUnsupported;
        if (r->prepare() != kIOReturnSuccess) return kIOReturnError;
        size_t n = r->getLength();
        if (n > sizeof(feature)) n = sizeof(feature);
        size_t done = write ? r->readBytes(0, feature, n) : r->writeBytes(0, feature, n);
        r->complete();
        return done == n ? kIOReturnSuccess : kIOReturnError;
    }
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString(kind >= 0 ? "ADSP" : "SPI"); }
    OSString *newProductString() const override { return OSString::withCString(kind >= 0 ? sns_hid_kind((unsigned)kind)->product : "Redmi K80 HID Input"); }

    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) {
            return kIOReturnBadArgument;
        }
        uint32_t length = sizeof(kZorn27ReportDescriptor);
        auto *bytes = kind >= 0 ? sns_hid_descriptor((unsigned)kind, &length) : kZorn27ReportDescriptor;
        *out = IOBufferMemoryDescriptor::withBytes(bytes, length, kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }

    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        if (!loop) {
            return false;
        }
        if (kind >= 0) {
            if (!setProperty("Built-In", true)) return false;
            if (kind == SNS_PROX) setProperty("Placement", 1u, 32);
            if (sns_hid_kind((unsigned)kind)->page == 0xff0c)
                setProperty("PrimaryVendorUsages", 0xff0c0000u | sns_hid_kind((unsigned)kind)->usage, 32);
            if (kind == SNS_HID_ORIENT) {
                auto *types = OSDictionary::withCapacity(1);
                auto *path = OSString::withCString(SNS_HID_SPU_PLUGIN_PATH);
                bool ok = types && path && types->setObject(SNS_HID_SPU_PLUGIN_TYPE, path)
                          && setProperty("IOCFPlugInTypes", types);
                OSSafeReleaseNULL(types);
                OSSafeReleaseNULL(path);
                if (!ok) return false;
                setProperty("NativeSandboxGrantProcess", "backboardd,locationd");
            }
            return IOHIDDevice::start(provider);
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

// Edge contact wrapper adapted from official UniXNU/ShengHidInput NativeHidInput.cpp
// (BSD-2-Clause-Patent) for 24A446 arm64e IOHIDEventDriver / AppleUserHIDEventService.
// Marks contacts starting near a panel edge with kIOHIDDigitizerEventFromEdgeTip (0x800)
// for their full lifetime so UIKit/SpringBoard recognize Home and edge-pan gestures.
namespace edge {
enum { kSlots = 256, kDispatch = 198, kGetType = 18, kGetInteger = 23, kSetInteger = 24, kGetFixed = 25, kContacts = 256 };
enum : uint32_t { kDigitizer = 11, kX = 0xB0000, kY = 0xB0001, kIndex = 0xB0005, kMask = 0xB0007, kTouch = 0xB0009, kMaskTouch = 2, kFromEdgeTip = 0x800 };
// K80 1440x3200 portrait margins in normalized IOFixed (0..65536): ~72 px X (~3.4 mm), ~128 px Y (~6 mm).
static constexpr int32_t kEdgeX = 72 * 65536 / 1440;
static constexpr int32_t kEdgeY = 128 * 65536 / 3200;
#if __has_feature(ptrauth_calls)
static void (*originalDispatch)(IOService *, OSObject *, IOOptionBits);
#else
static uintptr_t originalDispatch;
#endif
static volatile uint32_t gInstallLock = 0;
static bool fromEdge[kContacts];

extern "C" {
volatile uint32_t zorn_touch27_edge_install[3]; // [0]=outcome(1=class,2=slot,3=ok), [1]=copied, [2]=badSlot
volatile uint32_t zorn_touch27_edge_stats[4];   // [0]=installed, [1]=contacts, [2]=edged, [3]=skipped
}

#if __has_feature(ptrauth_calls)
enum : uint16_t { kDivDispatch = 0x1134, kDivGetType = 0x8758, kDivGetInteger = 0x02c5, kDivSetInteger = 0x130e, kDivGetFixed = 0xf637, kVptrDiscriminator = 0xcda1 };
static void **vtableOf(void *object) {
    return reinterpret_cast<void **>(ptrauth_auth_data(
        *reinterpret_cast<void **>(object),
        ptrauth_key_process_independent_data,
        ptrauth_blend_discriminator(object, kVptrDiscriminator)));
}
template <typename R, typename... A>
static R call(void *object, unsigned slot, uint16_t diversity, A... args) {
    void **entry = vtableOf(object) + slot;
    void *function = ptrauth_auth_and_resign(
        *entry,
        ptrauth_key_function_pointer,
        ptrauth_blend_discriminator(entry, diversity),
        ptrauth_key_function_pointer,
        0);
    return reinterpret_cast<R (*)(void *, A...)>(function)(object, args...);
}
#else
template <typename R, typename... A>
static R call(void *object, unsigned slot, uint16_t, A... args) {
    return reinterpret_cast<R (*)(void *, A...)>((*reinterpret_cast<uintptr_t **>(object))[slot])(object, args...);
}
enum : uint16_t { kDivDispatch = 0, kDivGetType = 0, kDivGetInteger = 0, kDivSetInteger = 0, kDivGetFixed = 0 };
#endif

static bool mark(void *child) {
    if (call<uint32_t, IOOptionBits>(child, kGetType, kDivGetType, 0) != kDigitizer) return false;
    const uint32_t index = static_cast<uint32_t>(call<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kDivGetInteger, kIndex, 0));
    if (index >= kContacts) {
        __atomic_fetch_add(&zorn_touch27_edge_stats[3], 1u, __ATOMIC_RELAXED);
        return false;
    }
    const uint32_t mask = static_cast<uint32_t>(call<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kDivGetInteger, kMask, 0));
    const bool touch = call<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kDivGetInteger, kTouch, 0) != 0;
    if ((mask & kMaskTouch) && touch) {
        const int32_t x = call<int32_t, uint32_t, IOOptionBits>(child, kGetFixed, kDivGetFixed, kX, 0);
        const int32_t y = call<int32_t, uint32_t, IOOptionBits>(child, kGetFixed, kDivGetFixed, kY, 0);
        fromEdge[index] = (x < kEdgeX) || (x > 65536 - kEdgeX) || (y < kEdgeY) || (y > 65536 - kEdgeY);
        __atomic_fetch_add(&zorn_touch27_edge_stats[1], 1u, __ATOMIC_RELAXED);
        if (fromEdge[index]) {
            __atomic_fetch_add(&zorn_touch27_edge_stats[2], 1u, __ATOMIC_RELAXED);
        }
    }
    const bool edged = fromEdge[index];
    if (edged) {
        call<void, uint32_t, int32_t, IOOptionBits>(child, kSetInteger, kDivSetInteger, kMask, static_cast<int32_t>(mask | kFromEdgeTip), 0);
    }
    if (!touch && (mask & kMaskTouch)) {
        fromEdge[index] = false;
    }
    return edged;
}

static void dispatch(IOService *self, OSObject *event, IOOptionBits options) {
    if (event && call<uint32_t, IOOptionBits>(event, kGetType, kDivGetType, 0) == kDigitizer) {
        OSArray *children = *reinterpret_cast<OSArray **>(reinterpret_cast<uint8_t *>(event) + 24);
        if (children && OSDynamicCast(OSArray, children) && children->getCount()) {
            bool any = false;
            for (unsigned i = 0; i < children->getCount(); ++i) {
                OSObject *child = children->getObject(i);
                if (child && child->metaCast("IOHIDEvent")) {
                    any |= mark(child);
                } else {
                    __atomic_fetch_add(&zorn_touch27_edge_stats[3], 1u, __ATOMIC_RELAXED);
                }
            }
            if (any) {
                const uint32_t mask = static_cast<uint32_t>(call<int32_t, uint32_t, IOOptionBits>(event, kGetInteger, kDivGetInteger, kMask, 0));
                call<void, uint32_t, int32_t, IOOptionBits>(event, kSetInteger, kDivSetInteger, kMask, static_cast<int32_t>(mask | kFromEdgeTip), 0);
            }
        } else if (!children) {
            mark(event);
        }
    }
#if __has_feature(ptrauth_calls)
    originalDispatch(self, event, options);
#else
    reinterpret_cast<void (*)(IOService *, OSObject *, IOOptionBits)>(originalDispatch)(self, event, options);
#endif
}

#if __has_feature(ptrauth_calls)
static const uint16_t kSlotDiversity[] = {
    0x3771,0x56b7,0xbaa2,0x3607,0x2e4a,0x3a87,0x89a9,0xfffc,0xfc74,0x5635,0xbe60,0x32e5,
    0x9209,0x4a6a,0xedc5,0x5c68,0x6a10,0x7a2a,0xaf75,0x137e,0x0655,0x43aa,0x12e9,0x4578,
    0x4275,0xff53,0x1814,0x122e,0x13f6,0x1d35,0xacb1,0x7eb0,0x1262,0x82eb,0x164e,0x37a5,
    0xb659,0x6c51,0xa20f,0xb3b6,0x6bcb,0x5a20,0x5062,0x00d7,0x7c85,0x8a26,0x3539,0x688b,
    0x1e60,0x1955,0x0689,0xc256,0xa383,0xf021,0x1f0a,0xb4bb,0x8ffc,0xb5b9,0x8764,0x5d96,
    0x80d9,0x0c9c,0x5d0a,0xcbcc,0x617d,0x848a,0x2312,0x3540,0xc257,0x3025,0x9fc2,0x5038,
    0xc666,0x6cc3,0x550c,0xa19a,0xa51b,0x4577,0x573c,0x1a4e,0x6c3d,0xb049,0xc4b2,0xc90d,
    0x7d59,0x4897,0x3c68,0xb085,0x4529,0x639f,0xccfb,0x55eb,0xe933,0xaec3,0x5ec5,0x5219,
    0xc6b2,0x8a43,0x4a20,0xd9f2,0x981a,0xa27f,0xc4f9,0x6b87,0x60a1,0x7e78,0x36aa,0x86ef,
    0x9be9,0x7318,0x93b7,0x638e,0x61a6,0x9175,0x136b,0xdb58,0x4a31,0x0988,0x5393,0xabe0,
    0x0ad9,0x6c99,0xd52d,0xe213,0x308f,0xd78d,0x3a1d,0xa390,0x240b,0x1b89,0x8d3c,0x2652,
    0x7f14,0x0759,0x63c4,0x800f,0x9cc2,0x02ac,0x785f,0xcc6b,0x82cd,0x808e,0x37ce,0xa4c7,
    0xe8de,0xa343,0x4bc0,0xf8a6,0xac7f,0x7974,0xea1b,0x4b35,0x9eb4,0x595a,0x5b2b,0x699e,
    0x2b52,0xf40e,0x0ddb,0x0f88,0x8700,0x36c3,0x058e,0xf16e,0x3a71,0xda1e,0x10b6,0x8654,
    0x96c3,0x4cb5,0x19b8,0x6518,0x5717,0xd2bf,0x09fa,0xad91,0xd335,0x4902,0xae57,0xaad9,
    0x5299,0xe604,0x8660,0x0189,0xc3de,0x41f6,0x5c1e,0xb54e,0xef25,0x4bdd,0xefa8,0x9835,
    0xae71,0x67cf,0xa85e,0x7b4f,0x4abb,0xc0d0,0x1134,0x7eca,0xf128,0xc748,0xa49a,0xde1d,
    0x90ba,0xea29,0xce88,0xc62d,0x0078,0x0dce,0x454b,0xc58b,0xe23b,0x2684,0xcca1,0xfe11,
    0x69fc,0xaaca,0x6518,0x7547,
};
static constexpr unsigned kDriverSlots = sizeof(kSlotDiversity) / sizeof(kSlotDiversity[0]);
static_assert(kDriverSlots > kDispatch && kDriverSlots <= kSlots, "dispatch slot lies in table");

static void install(IORegistryEntry *driver) {
    if (!driver || __atomic_load_n(&zorn_touch27_edge_install[0], __ATOMIC_ACQUIRE)) return;
    if (__atomic_exchange_n(&gInstallLock, 1u, __ATOMIC_ACQ_REL)) return;
    if (originalDispatch || __atomic_load_n(&zorn_touch27_edge_install[0], __ATOMIC_RELAXED)) {
        __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
        return;
    }
    if (kSlotDiversity[kDispatch] != kDivDispatch) {
        __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
        return;
    }
    const OSMetaClass *meta = driver->getMetaClass();
    const char *name = meta ? meta->getClassName() : nullptr;
    if (!name || (strcmp(name, "IOHIDEventDriver") && strcmp(name, "AppleUserHIDEventService"))) {
        __atomic_store_n(&zorn_touch27_edge_install[0], 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
        return;
    }
    void **table = vtableOf(driver);
    void **copy = static_cast<void **>(IOMallocData(kDriverSlots * sizeof(void *)));
    if (!copy) {
        __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
        return;
    }
    unsigned copied = 0;
    zorn_touch27_edge_install[2] = kSlots;
    for (unsigned i = 0; i < kDriverSlots; ++i) {
        void *entry = table[i];
        void *function = entry ? ptrauth_strip(entry, ptrauth_key_function_pointer) : nullptr;
        if (!entry || ptrauth_sign_unauthenticated(
                function,
                ptrauth_key_function_pointer,
                ptrauth_blend_discriminator(&table[i], kSlotDiversity[i])) != entry) {
            zorn_touch27_edge_install[2] = i;
            copied = 0;
            break;
        }
        if (i == kDispatch) {
            originalDispatch = reinterpret_cast<void (*)(IOService *, OSObject *, IOOptionBits)>(
                ptrauth_sign_unauthenticated(function, ptrauth_key_function_pointer, 0));
            function = ptrauth_strip(reinterpret_cast<void *>(&dispatch), ptrauth_key_function_pointer);
        }
        copy[i] = ptrauth_sign_unauthenticated(
            function,
            ptrauth_key_function_pointer,
            ptrauth_blend_discriminator(&copy[i], kSlotDiversity[i]));
        copied = i + 1;
    }
    zorn_touch27_edge_install[1] = copied;
    if (copied != kDriverSlots || !originalDispatch) {
        originalDispatch = nullptr;
        IOFreeData(copy, kDriverSlots * sizeof(void *));
        __atomic_store_n(&zorn_touch27_edge_install[0], 2u, __ATOMIC_RELEASE);
        __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
        return;
    }
    __asm__ volatile("dmb ish" ::: "memory");
    *reinterpret_cast<void **>(driver) = ptrauth_sign_unauthenticated(
        copy,
        ptrauth_key_process_independent_data,
        ptrauth_blend_discriminator(driver, kVptrDiscriminator));
    __atomic_store_n(&zorn_touch27_edge_stats[0], 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&zorn_touch27_edge_install[0], 3u, __ATOMIC_RELEASE);
    __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
}
#else
static void install(IORegistryEntry *driver) {
    if (!driver || __atomic_load_n(&zorn_touch27_edge_install[0], __ATOMIC_ACQUIRE)) return;
    if (__atomic_exchange_n(&gInstallLock, 1u, __ATOMIC_ACQ_REL)) return;
    if (originalDispatch) {
        __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
        return;
    }
    uintptr_t *table = *reinterpret_cast<uintptr_t **>(driver);
    uintptr_t *copy = static_cast<uintptr_t *>(IOMallocData(kSlots * sizeof(uintptr_t)));
    if (!copy) {
        __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
        return;
    }
    memcpy(copy, table, kSlots * sizeof(uintptr_t));
    originalDispatch = copy[kDispatch];
    copy[kDispatch] = reinterpret_cast<uintptr_t>(&dispatch);
    __asm__ volatile("dmb ish" ::: "memory");
    *reinterpret_cast<uintptr_t **>(driver) = copy;
    zorn_touch27_edge_install[1] = kSlots;
    __atomic_store_n(&zorn_touch27_edge_stats[0], 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&zorn_touch27_edge_install[0], 3u, __ATOMIC_RELEASE);
    __atomic_store_n(&gInstallLock, 0u, __ATOMIC_RELEASE);
}
#endif
} // namespace edge

extern "C" void zorn_hid27_install_edge(IORegistryEntry *driver) {
    edge::install(driver);
}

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

// These devices remain attached for the lifetime of the kernel.
static ZornHidInput27 *sensors[SNS_HID_KINDS];
static unsigned lastOrientation;

static uint64_t orientationMicros() {
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}

static int sendOrientation(ZornHidInput27 *dev, uint8_t bits) {
    uint8_t report[10] = {1, bits};
    uint64_t us = orientationMicros();
    memcpy(report + 2, &us, sizeof(us));
    return dev->submitReport(report, sizeof(report));
}

extern "C" bool zorn_hid27_start_motion(IOService *resource) {
    char *xml = (char *)IOMallocData(16384);
    if (!xml) return false;
    OSObject *object = sns_hid_personalities(SNS_MASK, xml, 16384) ? OSUnserializeXML(xml) : nullptr;
    auto *array = OSDynamicCast(OSArray, object);
    bool added = array && gIOCatalogue->addDrivers(array, true);
    OSSafeReleaseNULL(object);
    IOFreeData(xml, 16384);
    if (!added) return false;
    unsigned mask = 0;
    for (unsigned i = 0; i < SNS_HID_KINDS; ++i) {
        if (!(SNS_MASK & (1u << i))) continue;
        auto *dev = new ZornHidInput27;
        if (!dev) continue;
        dev->kind = (int)i;
        if (dev->init() && dev->attach(resource)) {
            if (dev->start(resource)) {
                dev->registerService();
                __atomic_store_n(&sensors[i], dev, __ATOMIC_RELEASE);
                mask |= 1u << i;
                continue;
            }
            dev->detach(resource);
        }
        dev->release();
    }
    printf("[ZORN27] sns: HID mask=%x\n", mask);
    return (mask & 3) == 3;
}

extern "C" int zorn_hid27_report(unsigned kind, const uint8_t *bytes, unsigned length) {
    if (kind >= SNS_HID_KINDS) return kIOReturnBadArgument;
    auto *dev = __atomic_load_n(&sensors[kind], __ATOMIC_ACQUIRE);
    if (!dev) return kIOReturnNotReady;
    if (kind != SNS_HID_ORIENT) return dev->submitReport(bytes, length);
    if (!bytes || length != 2 || !bytes[1]) return kIOReturnBadArgument;
    int rc = sendOrientation(dev, bytes[1]);
    if (!rc) __atomic_store_n(&lastOrientation, (unsigned)__builtin_ctz(bytes[1]), __ATOMIC_RELEASE);
    return rc;
}

extern "C" void zorn_hid27_reset_orientation(void) {
    __atomic_store_n(&lastOrientation, 0, __ATOMIC_RELEASE);
}

extern "C" int zorn_orientation_last(uint8_t reply[9]) {
    reply[0] = (uint8_t)__atomic_load_n(&lastOrientation, __ATOMIC_ACQUIRE);
    if (!reply[0]) return 0;
    uint64_t us = orientationMicros();
    memcpy(reply + 1, &us, sizeof(us));
    return 1;
}

extern "C" void zorn_orientation_replay(void) {
    auto *dev = __atomic_load_n(&sensors[SNS_HID_ORIENT], __ATOMIC_ACQUIRE);
    if (!dev || !__atomic_load_n(&lastOrientation, __ATOMIC_ACQUIRE)) return;
    sendOrientation(dev, 0); // Force a new rising edge for IOHIDEventDriver.
    unsigned state = __atomic_load_n(&lastOrientation, __ATOMIC_ACQUIRE);
    if (state) sendOrientation(dev, (uint8_t)(1u << state));
}
