// SPDX-License-Identifier: BSD-2-Clause-Patent
// V57AP 24A446 deferred registration, following UniXNU-fuxi UsbProbe.
#include <IOKit/IOLib.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/OSKextLib.h>
#include <kern/thread.h>
#include <mach/kmod.h>
#include "ZornUsbMode27.h"

extern kmod_info_t g_kernel_kmod_info;
extern "C" {
void qcom_dwc3_static_init(void) __asm__("__GLOBAL__sub_I_QcomDwc3.cpp");
bool qcom_dwc3_bring_up(void);
void qcom_dwc3_publish(void);
extern volatile uint32_t native_usb_stats[54];
}

namespace {
void probe() {
    IOSleep(3500);
    if (!qcom_dwc3_bring_up()) return;
    const OSReturn xdci = OSKextLoadKextWithIdentifier("com.apple.driver.AppleUSBXDCI");
    native_usb_stats[21] = xdci;
    if (xdci != kOSReturnSuccess) { native_usb_stats[0] = -10; return; }
    const OSReturn mux = OSKextLoadKextWithIdentifier("com.apple.driver.AppleUSBDeviceMux");
    native_usb_stats[22] = mux;
    if (mux != kOSReturnSuccess) { native_usb_stats[0] = -18; return; }

    const OSSymbol *name = OSSymbol::withCString("AppleUSBXDCI");
    const OSMetaClass *meta = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    if (name) name->release();
    if (!meta || meta->getClassSize() != 0x2650) { native_usb_stats[0] = -11; return; }
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) { native_usb_stats[0] = -19; return; }
    qcom_dwc3_static_init();
    if (OSMetaClass::postModLoad(handle)) { native_usb_stats[0] = -20; return; }
    qcom_dwc3_publish();
}

void worker(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "zorn-usb-init");
    probe();
    thread_terminate(current_thread());
}
}

extern "C" void zorn_usb_probe27(void) {
    static unsigned started;
    if (!zorn_usb_native() || __atomic_exchange_n(&started, 1u, __ATOMIC_ACQ_REL)) return;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS)
        thread_deallocate(thread);
    else
        native_usb_stats[0] = -21;
}
