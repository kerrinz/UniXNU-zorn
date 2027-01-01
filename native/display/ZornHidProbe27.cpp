// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iOS/iPadOS 27 (24A446) IOHIDDevice late registration probe.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOPlatformExpert.h>
#include <kern/thread.h>
#include <libkern/c++/OSIterator.h>
#include <libkern/c++/OSKext.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
kern_return_t OSKextLoadKextWithIdentifier(const char *identifier);
void zorn_hid_input27_static_init(void) __asm__("__GLOBAL__sub_I_ZornHidInput27.cpp");
void zorn_spu_static_init(void) __asm__("__GLOBAL__sub_I_ZornSpuClient.cpp");
IOService *zorn_hid_input27_allocate(void);
bool zorn_hid27_start_motion(IOService *resource);
void zorn_hid27_install_edge(IORegistryEntry *driver);
extern volatile uint32_t zorn_touch27_edge_install[3];
void zorn_input_worker27_start(void);

volatile uint32_t zorn_hid27_stage;
volatile int zorn_hid27_family_status = -1;
volatile int zorn_hid27_event_status = -1;
volatile uint32_t zorn_hid27_resource_found;
volatile uint32_t zorn_hid27_device_size;
volatile int zorn_hid27_meta_status = -1;
volatile uint32_t zorn_hid27_started;
volatile uint64_t zorn_hid27_device;


static void publishSensorProductNodes() {
    IORegistryEntry *product = IORegistryEntry::fromPath("/product", gIODTPlane);
    if (!product) return;
    const char *names[] = {"accel", "gyro"};
    const uint32_t usages[] = {3, 9};
    for (unsigned i = 0; i < 2; ++i) {
        if (product->childFromPath(names[i], gIODTPlane)) continue;
        IORegistryEntry *node = OSTypeAlloc(IORegistryEntry);
        if (!node || !node->init()) { OSSafeReleaseNULL(node); continue; }
        node->setName(names[i], gIODTPlane);
        node->setProperty("device_type", names[i]);
        node->setProperty("device-usage-page", 0xff00u, 32);
        node->setProperty("device-usage", usages[i], 32);
        node->setProperty("transport", "ADSP");
        node->attachToParent(product, gIODTPlane);
        node->release();
    }
    product->release();
}

static IORegistryEntry *findEventDriver(IORegistryEntry *parent, unsigned depth) {
    if (!parent || !depth) return nullptr;
    OSIterator *it = parent->getChildIterator(gIOServicePlane);
    if (!it) return nullptr;
    IORegistryEntry *found = nullptr;
    while (OSObject *child = it->getNextObject()) {
        IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, child);
        if (!entry) continue;
        if (entry->metaCast("IOHIDEventDriver") || entry->metaCast("AppleUserHIDEventService")) {
            found = entry;
            break;
        }
        if ((found = findEventDriver(entry, depth - 1))) break;
    }
    it->release();
    return found;
}

static bool hasDigitizerPair(IORegistryEntry *driver) {
    OSObject *pageValue = driver->copyProperty("PrimaryUsagePage");
    OSObject *usageValue = driver->copyProperty("PrimaryUsage");
    OSObject *builtInValue = driver->copyProperty("Built-In");
    OSNumber *page = OSDynamicCast(OSNumber, pageValue);
    OSNumber *usage = OSDynamicCast(OSNumber, usageValue);
    bool paired = page && usage &&
                  page->unsigned32BitValue() == 0x0d &&
                  usage->unsigned32BitValue() == 4 &&
                  builtInValue == kOSBooleanTrue;
    OSSafeReleaseNULL(builtInValue);
    OSSafeReleaseNULL(usageValue);
    OSSafeReleaseNULL(pageValue);
    return paired;
}

static void publishDigitizer(IORegistryEntry *driver) {
    driver->setProperty("Built-In", kOSBooleanTrue);
    driver->setProperty("DisplayIntegrated", kOSBooleanTrue);
    driver->setProperty("PrimaryUsagePage", static_cast<unsigned long long>(0x0d), 32);
    driver->setProperty("PrimaryUsage", static_cast<unsigned long long>(4), 32);
    if (IORegistryEntry *interface = driver->getParentEntry(gIOServicePlane)) {
        interface->setProperty("Built-In", kOSBooleanTrue);
        interface->setProperty("DisplayIntegrated", kOSBooleanTrue);
        interface->setProperty("PrimaryUsagePage", static_cast<unsigned long long>(0x0d), 32);
        interface->setProperty("PrimaryUsage", static_cast<unsigned long long>(4), 32);
    }
}

static void digitizerPairGuard(void *context, wait_result_t) {
    IORegistryEntry *device = static_cast<IORegistryEntry *>(context);
    unsigned stopAt = 180000;
    bool edgeLogged = false;
    for (unsigned ms = 0; ms < stopAt; ms += 2) {
        if (IORegistryEntry *driver = findEventDriver(device, 4)) {
            if (device->getProperty("Built-In") && !hasDigitizerPair(driver)) {
                publishDigitizer(driver);
                printf("[ZORN27] hid digitizer (0x0d,4) published on %s at +%u ms\n",
                       driver->getMetaClass()->getClassName(), ms);
            }
            if (!edgeLogged) {
                zorn_hid27_install_edge(driver);
                uint32_t outcome = __atomic_load_n(&zorn_touch27_edge_install[0], __ATOMIC_ACQUIRE);
                if (outcome != 0u) {
                    printf("[ZORN27] hid edge inst=%u/%u bad=%u cls=%s at +%u ms\n",
                           outcome,
                           zorn_touch27_edge_install[1],
                           zorn_touch27_edge_install[2],
                           driver->getMetaClass()->getClassName(),
                           ms);
                    edgeLogged = true;
                }
            }
            IOService *service = OSDynamicCast(IOService, driver);
            if (stopAt == 180000 && service && (service->getState() & kIOServiceRegisteredState) && ms + 10000 < stopAt) {
                stopAt = ms + 10000;
            }
        }
        IOSleep(2);
    }
    thread_terminate(current_thread());
}

void zorn_hid_probe27(void) {
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("offline-hid-input", &enabled, sizeof(enabled)) || enabled != 1) {
        return;
    }
    if (zorn_hid27_stage) {
        return;
    }
    zorn_hid27_stage = 1;

    zorn_hid27_family_status = OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDFamily");
    if (zorn_hid27_family_status == 0) {
        zorn_hid27_event_status = OSKext::loadKextWithIdentifier(
            "com.apple.iokit.IOHIDEventDriver", true, false,
            kOSKextExcludeNone, kOSKextExcludeNone, nullptr);
    }

    zorn_hid27_stage = 2;
    const OSSymbol *classSym = OSSymbol::withCString("IOHIDDevice");
    const OSMetaClass *meta = classSym ? OSMetaClass::getMetaClassWithName(classSym) : nullptr;
    OSSafeReleaseNULL(classSym);
    if (meta) {
        zorn_hid27_device_size = meta->getClassSize();
    }

    if (zorn_hid27_family_status == 0) {
        OSDictionary *match = IOService::serviceMatching("IOHIDResource");
        IOService *resource = match ? IOService::waitForMatchingService(match, 5000000000ULL) : nullptr;
        zorn_hid27_resource_found = (resource != nullptr) ? 1u : 0u;
        OSSafeReleaseNULL(match);

        if (resource && zorn_hid27_device_size == 0xd0u) {
            void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
            if (handle) {
                zorn_hid_input27_static_init();
                zorn_spu_static_init();
                zorn_hid27_meta_status = OSMetaClass::postModLoad(handle);
                if (zorn_hid27_meta_status == 0) {
                    unsigned sensors = 0;
                    if (PE_parse_boot_argn("sensors", &sensors, sizeof(sensors)) && sensors == 1) {
                        if (zorn_hid27_start_motion(resource)) publishSensorProductNodes();
                    }
                    IOService *device = zorn_hid_input27_allocate();
                    bool attached = false;
                    bool started = false;
                    if (device && device->metaCast("IOHIDDevice") && device->init()) {
                        attached = device->attach(resource);
                        if (attached) {
                            started = device->start(resource);
                        }
                    }
                    if (started) {
                        device->setName("ZornHidInput27");
                        device->registerService();
                        zorn_hid27_device = reinterpret_cast<uintptr_t>(device);
                        zorn_hid27_started = 1u;
                        thread_t guard = THREAD_NULL;
                        if (kernel_thread_start(digitizerPairGuard, device, &guard) == KERN_SUCCESS) {
                            thread_deallocate(guard);
                        }
                        zorn_input_worker27_start();
                    } else {
                        if (attached) {
                            device->detach(resource);
                        }
                        OSSafeReleaseNULL(device);
                    }
                }
            }
        }
        OSSafeReleaseNULL(resource);
    }

    zorn_hid27_stage = 3;
    printf("[ZORN27] hid fam=0x%x evt=0x%x res=%u dev_sz=%u meta=0x%x started=%u dev=0x%llx\n",
           static_cast<unsigned>(zorn_hid27_family_status),
           static_cast<unsigned>(zorn_hid27_event_status),
           zorn_hid27_resource_found,
           zorn_hid27_device_size,
           static_cast<unsigned>(zorn_hid27_meta_status),
           zorn_hid27_started,
           static_cast<unsigned long long>(zorn_hid27_device));
}
}
