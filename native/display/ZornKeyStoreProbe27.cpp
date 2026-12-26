// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iPadOS 27 (24A446) AppleKeyStoreState board probe.
// Wires official UniXNU drivers/AppleKeyStoreState/NativeKeyStoreEvents.cpp
// with zero dependencies on other device repositories.
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
void native_keyevents_static_init(void) __asm__("__GLOBAL__sub_I_NativeKeyStoreEvents.cpp");
IOService *native_keyevents_allocate(void);

volatile uint32_t native_keyevents_stage;
volatile uint32_t native_keyevents_refused_opens;
volatile int native_keyevents_status = -1;
volatile uint64_t native_keyevents_service;
volatile uint32_t native_aks_opens;
volatile uint32_t native_aks_calls;

void native_keyevents_open_refused(void) {
    __atomic_add_fetch(&native_keyevents_refused_opens, 1u, __ATOMIC_RELAXED);
}

bool native_aks_state_enabled(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 0;
        cached = (PE_parse_boot_argn("aks", &value, sizeof(value)) && value == 1) ? 1 : 0;
    }
    return cached == 1;
}

uint32_t native_aks_lock_state(void) {
    static int cached = -1;
    if (cached < 0) {
        unsigned value = 0;
        if (!PE_parse_boot_argn("aks-sls", &value, sizeof(value)) || value > 7) {
            value = 0;
        }
        cached = static_cast<int>(value);
    }
    return static_cast<uint32_t>(cached);
}

void native_aks_opened(void) {
    const uint32_t count = __atomic_add_fetch(&native_aks_opens, 1u, __ATOMIC_RELAXED);
    if (count == 1u) {
        printf("[ZORN27] aks opened=%u\n", count);
    }
}

void native_aks_call(uint32_t selector, int32_t result) {
    const uint32_t count = __atomic_add_fetch(&native_aks_calls, 1u, __ATOMIC_RELAXED);
    if (count <= 8u || result != 0) {
        printf("[ZORN27] aks call=%u sel=%u rc=0x%x\n", count, selector, static_cast<unsigned>(result));
    }
}

// Optional hooks declared weak_import in NativeKeyStoreEvents.cpp;
// the static arm64e.kernel link requires concrete non-weak definitions
// (avoids weak-def-coalesce chained fixups refused by XnuPrelink).
int native_aks_per_user_not_found(void) {
    return 0;
}

int native_aks_soft_screen_lock(void) {
    return 0;
}

void native_aks_call_detail(uint32_t selector, uint32_t scalar_in_count,
                            uint64_t scalar_in0, int32_t result) {
    (void)selector;
    (void)scalar_in_count;
    (void)scalar_in0;
    (void)result;
}

size_t native_aks_device_id(uint8_t *out, size_t capacity) {
    if (!out || capacity < 8) {
        return 0;
    }
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    OSData *id = chosen ? OSDynamicCast(OSData, chosen->getProperty("unique-chip-id")) : nullptr;
    size_t n = 0;
    if (id && id->getLength() >= 8 && id->getLength() <= capacity) {
        const uint8_t *bytes = static_cast<const uint8_t *>(id->getBytesNoCopy());
        bool nonzero = false;
        for (unsigned i = 0; i < id->getLength(); ++i) {
            out[i] = bytes[i];
            nonzero |= (bytes[i] != 0);
        }
        if (nonzero) {
            n = id->getLength();
        }
    }
    OSSafeReleaseNULL(chosen);
    return n;
}

void zorn_keystore_state_probe27(void) {
    unsigned enabled = 0;
    unsigned original = 0;
    if (!PE_parse_boot_argn("offline-key-events", &enabled, sizeof(enabled)) || enabled != 1 ||
        native_keyevents_stage) {
        return;
    }
    native_keyevents_stage = 1;
    PE_parse_boot_argn("offline-keystore", &original, sizeof(original));
    native_keyevents_status = kIOReturnNotPermitted;

    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (!chosen) {
        native_keyevents_status = kIOReturnNoDevice;
        printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=0x0\n",
               native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
               native_aks_state_enabled() ? 1u : 0u, native_aks_lock_state());
        return;
    }
    OSData *data = OSDynamicCast(OSData, chosen->getProperty("ephemeral-storage"));
    uint32_t ephemeral = 0;
    if (data && data->getLength() == sizeof(ephemeral)) {
        memcpy(&ephemeral, data->getBytesNoCopy(), sizeof(ephemeral));
    }
    OSSafeReleaseNULL(chosen);

    const bool aksEnabled = native_aks_state_enabled();
    if ((ephemeral != 1 && !aksEnabled) || original) {
        printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=0x0\n",
               native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
               aksEnabled ? 1u : 0u, native_aks_lock_state());
        return;
    }

    const OSSymbol *name = OSSymbol::withCString("AppleKeyStore");
    const bool absent = name && !OSMetaClass::getMetaClassWithName(name);
    OSSafeReleaseNULL(name);
    if (!absent) {
        printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=0x0\n",
               native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
               aksEnabled ? 1u : 0u, native_aks_lock_state());
        return;
    }

    IOService *provider = IOService::getResourceService();
    if (!provider) {
        native_keyevents_status = kIOReturnNoDevice;
        printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=0x0\n",
               native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
               aksEnabled ? 1u : 0u, native_aks_lock_state());
        return;
    }

    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        native_keyevents_status = kIOReturnNoMemory;
        printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=0x0\n",
               native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
               aksEnabled ? 1u : 0u, native_aks_lock_state());
        return;
    }

    native_keyevents_static_init();
    native_keyevents_status = OSMetaClass::postModLoad(handle);
    if (native_keyevents_status) {
        printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=0x0\n",
               native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
               aksEnabled ? 1u : 0u, native_aks_lock_state());
        return;
    }

    native_keyevents_stage = 2;
    IOService *service = native_keyevents_allocate();
    const bool initialized = service && service->init();
    const bool attached = initialized && service->attach(provider);
    const bool started = attached && service->start(provider);
    if (!started) {
        if (attached) {
            service->detach(provider);
        }
        OSSafeReleaseNULL(service);
        native_keyevents_status = kIOReturnError;
        printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=0x0\n",
               native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
               aksEnabled ? 1u : 0u, native_aks_lock_state());
        return;
    }

    native_keyevents_service = reinterpret_cast<uintptr_t>(service);
    native_keyevents_status = kIOReturnSuccess;
    native_keyevents_stage = 3;
    printf("[ZORN27] aks stage=%u status=0x%x enabled=%u sls=%u svc=%p\n",
           native_keyevents_stage, static_cast<unsigned>(native_keyevents_status),
           aksEnabled ? 1u : 0u, native_aks_lock_state(), service);
}
}
