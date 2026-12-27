// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iOS/iPadOS 27 (24A446) IOHIDDevice late registration probe.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSKext.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
kern_return_t OSKextLoadKextWithIdentifier(const char *identifier);
void zorn_hid_input27_static_init(void) __asm__("__GLOBAL__sub_I_ZornHidInput27.cpp");
IOService *zorn_hid_input27_allocate(void);
void zorn_input_worker27_start(void);

volatile uint32_t zorn_hid27_stage;
volatile int zorn_hid27_family_status = -1;
volatile int zorn_hid27_event_status = -1;
volatile uint32_t zorn_hid27_resource_found;
volatile uint32_t zorn_hid27_device_size;
volatile int zorn_hid27_meta_status = -1;
volatile uint32_t zorn_hid27_started;
volatile uint64_t zorn_hid27_device;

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
                zorn_hid27_meta_status = OSMetaClass::postModLoad(handle);
                if (zorn_hid27_meta_status == 0) {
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
