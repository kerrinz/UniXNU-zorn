// SPDX-License-Identifier: BSD-2-Clause-Patent
// Minimal IONetworkStack + IONetworkStackUserClient service for configd's InterfaceNamer.
// Even after IOKit is quiet (busy == 0), configd's InterfaceNamer waits for IOServiceMatching("IONetworkStack"),
// opens a user client on it, and only then publishes the IOKit-quiet notification to SCDynamicStore.
// Without IONetworkStack, callers of _SCNetworkInterfaceCopyAllWithPreferences (notably Settings/Preferences
// on its main thread via PSSystemConfigurationDynamicStoreEthernetWatcher) block in __wait_for_IOKit_to_quiesce.
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSSerialize.h>
#include <mach/kmod.h>

extern kmod_info_t g_kernel_kmod_info;
extern "C" void fuxi_netstack_static_init(void) __asm__("__GLOBAL__sub_I_NetworkStackProbe.cpp");
extern "C" volatile int fuxi_netstack_state = 0;
extern "C" volatile uint32_t fuxi_netstack_opens = 0, fuxi_netstack_props = 0;

class IONetworkStackUserClient : public IOUserClient {
    OSDeclareDefaultStructors(IONetworkStackUserClient)
public:
    IOReturn setProperties(OSObject *properties) APPLE_KEXT_OVERRIDE {
        const uint32_t n = __atomic_fetch_add(&fuxi_netstack_props, 1, __ATOMIC_RELAXED);
        if (n < 8) {
            char text[200] = "?";
            if (OSSerialize *s = OSSerialize::withCapacity(512)) {
                if (properties && properties->serialize(s)) strlcpy(text, s->text(), sizeof(text));
                s->release();
            }
            printf("fuxi-netstack: setProperties #%u: %s\n", n + 1, text);
        }
        return kIOReturnSuccess;
    }
    IOReturn clientClose() APPLE_KEXT_OVERRIDE {
        terminate();
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(IONetworkStackUserClient, IOUserClient)

class IONetworkStack : public IOService {
    OSDeclareDefaultStructors(IONetworkStack)
public:
    using IOService::newUserClient;
    IOReturn newUserClient(task_t task, void *security, UInt32 type, OSDictionary *, IOUserClient **handler) APPLE_KEXT_OVERRIDE {
        IONetworkStackUserClient *client = OSTypeAlloc(IONetworkStackUserClient);
        if (!client || !client->initWithTask(task, security, type)) {
            OSSafeReleaseNULL(client);
            return kIOReturnNoMemory;
        }
        if (!client->attach(this)) {
            client->release();
            return kIOReturnError;
        }
        if (!client->start(this)) {
            client->detach(this);
            client->release();
            return kIOReturnError;
        }
        const uint32_t n = __atomic_fetch_add(&fuxi_netstack_opens, 1, __ATOMIC_RELAXED) + 1;
        printf("fuxi-netstack: IONetworkStack opened #%u (type %u)\n", n, (unsigned)type);
        *handler = client;
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(IONetworkStack, IOService)

extern "C" void fuxi_network_stack_probe(void) {
    if (fuxi_netstack_state == 1) return;
    static const char *const kNames[2] = {"IONetworkStack", "IONetworkStackUserClient"};
    for (const char *name : kNames) {
        const OSSymbol *sym = OSSymbol::withCString(name);
        const bool exists = sym && OSMetaClass::getMetaClassWithName(sym);
        OSSafeReleaseNULL(sym);
        if (exists) {
            fuxi_netstack_state = 2;
            printf("fuxi-netstack: %s already registered\n", name);
            return;
        }
    }
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) { fuxi_netstack_state = -1; return; }
    fuxi_netstack_static_init();
    if (OSMetaClass::postModLoad(handle)) { fuxi_netstack_state = -2; return; }
    IOService *platform = IOService::getPlatform();
    IONetworkStack *stack = OSTypeAlloc(IONetworkStack);
    if (!platform || !stack || !stack->init()) {
        OSSafeReleaseNULL(stack);
        fuxi_netstack_state = -3;
        return;
    }
    if (!stack->attach(platform)) {
        stack->release();
        fuxi_netstack_state = -4;
        return;
    }
    stack->setName("IONetworkStack");
    if (!stack->start(platform)) {
        stack->detach(platform);
        stack->release();
        fuxi_netstack_state = -5;
        return;
    }
    stack->registerService();
    stack->release();
    fuxi_netstack_state = 1;
    printf("fuxi-netstack: IONetworkStack registered\n");
}
