// SPDX-License-Identifier: BSD-2-Clause-Patent
// Device-only cable handling. The first battery sample can precede publication.
static int gVbus = -1;
static int gApplied = -1;
static IOLock *gCableLock;
static QcomDwc3Xdci *gController;

static void applyCable() {
    IOLock *lock = __atomic_load_n(&gCableLock, __ATOMIC_SEQ_CST);
    if (!lock) return;
    IOLockLock(lock);
    // Match the upstream device role only after a positive PMIC sample.
    const bool online = __atomic_load_n(&gVbus, __ATOMIC_SEQ_CST) > 0;
    if (online != gApplied) {
        gApplied = online;
        gDeviceStackAllowed = online;
        qcom_dwc3_host_tracker_set_role(&gUsbHostTracker, online);
        IOService *resources = IOService::getResourceService();
        if (online) resources->setProperty("AppleUSBCableType", "USBHost");
        else resources->removeProperty("AppleUSBCableType");
        native_usb_stats[20] = gController->cable(online);
    }
    IOLockUnlock(lock);
}

extern "C" void qcom_dwc3_vbus(int online) {
    if (!zorn_usb_native() || (online != 0 && online != 1)) return;
    if (__atomic_exchange_n(&gVbus, online, __ATOMIC_SEQ_CST) == online) return;
    native_usb_stats[35] = ((native_usb_stats[35] + 1u) & 0xffffu) | (unsigned(online) << 16);
    applyCable();
}

extern "C" void qcom_dwc3_publish(void) {
    if (!zorn_usb_native()) return;
    IOLock *lock = IOLockAlloc();
    if (!lock) { stage(-17); return; }
    do {
#include "ZornUsbPublish27.inc"
        QcomDwc3Nub::route(nub);
        __atomic_store_n(&gCableLock, lock, __ATOMIC_SEQ_CST);
        applyCable();
        stage(12);
        return;
    } while (false);
    IOLockFree(lock);
}
