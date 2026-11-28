// SPDX-License-Identifier: BSD-2-Clause-Patent
// K80 (zorn, SM8650) hardware buttons driver: Power, Volume+, Volume-.
// Publishes HID Report 2 (Consumer: Menu/Power/VolumeIncrement/VolumeDecrement)
// under IOHIDResource using the unmodified IOHIDDevice parser, and attaches
// PDC pin 1 (SPI 481, INTID 513) via K80's GICv3 SPI attach API.
// Audio gain is capped below 10% (no speaker driver adapted).
#include "ZornButtonsCore26.h"
#include "ZornGicSpiObservation26.h"
#include "OriginalHidDeviceABI.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/c++/OSString.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>

extern kmod_info_t g_kernel_kmod_info;
extern "C" kern_return_t gic_v3_spi_set_enabled_checked(uint32_t, void *, bool);
extern "C" void zorn_buttons_hid_static_init(void) __asm__("__GLOBAL__sub_I_ZornButtons26.cpp");
extern "C" {
volatile int32_t zorn_buttons_stats[12];
}

namespace {
// Report 2: Consumer buttons (bit 0 Menu, bit 1 Power, bit 2 Vol+, bit 3 Vol-).
static const uint8_t kButtonsDescriptor[] = {
    0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x02,
    0x05, 0x0c, 0x09, 0x40, 0x09, 0x30, 0x09, 0xe9, 0x09, 0xea,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81, 0x02,
    0x75, 0x04, 0x95, 0x01, 0x81, 0x03, 0xc0
};

class ZornButtonsHid final : public IOHIDDevice {
    OSDeclareDefaultStructors(ZornButtonsHid)
    IOWorkLoop *loop = nullptr;
    static IOReturn sendAction(OSObject *owner, void *data, void *, void *, void *) {
        auto *self = OSDynamicCast(ZornButtonsHid, owner);
        if (!self || !data) return kIOReturnBadArgument;
        const uint32_t mask = *static_cast<const uint32_t *>(data);
        uint8_t report[2] = {2, static_cast<uint8_t>(mask & 0x0fu)};
        IOBufferMemoryDescriptor *mem = IOBufferMemoryDescriptor::withBytes(report, sizeof(report), kIODirectionNone);
        IOReturn rc = mem ? self->IOHIDDevice::handleReport(mem, 0, 0) : kIOReturnNoMemory;
        OSSafeReleaseNULL(mem);
        return rc;
    }
public:
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("SPMI"); }
    OSString *newProductString() const override { return OSString::withCString("Redmi K80 Hardware Buttons"); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) return kIOReturnBadArgument;
        *out = IOBufferMemoryDescriptor::withBytes(kButtonsDescriptor, sizeof(kButtonsDescriptor), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        if (!loop) return false;
        if (!setProperty("HIDDefaultBehavior", true) || !setProperty("Built-In", true)) return false;
        return IOHIDDevice::start(provider);
    }
    void stop(IOService *provider) override { IOHIDDevice::stop(provider); }
    void free() override { OSSafeReleaseNULL(loop); IOHIDDevice::free(); }
    IOReturn sendButtons(uint32_t mask) {
        return loop ? loop->runAction(&ZornButtonsHid::sendAction, this, &mask) : kIOReturnNotReady;
    }
};
OSDefineMetaClassAndStructors(ZornButtonsHid, IOHIDDevice)

struct Window { IOMemoryMap *map; volatile uint32_t *va; };
Window gCore, gCnfg, gObs, gChn, gIntr, gPdc;
zorn_buttons_hw gHw{};
ZornButtonsHid *gHid = nullptr;
volatile uint32_t gEvents = 0;
volatile uint32_t gFiredLatched = 0;

bool mapWindow(Window &w, uint64_t base, uint64_t size) {
    IODeviceMemory *mem = IODeviceMemory::withRange(base, size);
    w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (mem) mem->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}

void fail(int step, int err) {
    zorn_buttons_stats[8] = err;
    zorn_buttons_stats[0] = -step;
}

void buttonsIrq(void *, uint32_t) {
    uint32_t otherCleared = 0;
    int stormMasked = 0;
    uint32_t fired = zorn_buttons_ack_irq(&gHw, &otherCleared, &stormMasked);
    if (otherCleared) zorn_buttons_stats[6] = zorn_buttons_stats[6] + (int32_t)otherCleared;
    if (stormMasked) {
        zorn_buttons_stats[0] = -9;
        return;
    }
    if (!fired && gHw.spurious_streak) {
        zorn_buttons_stats[9] = zorn_buttons_stats[9] + 1;
        return;
    }
    if (fired) __atomic_fetch_or(&gFiredLatched, fired, __ATOMIC_RELEASE);
    zorn_buttons_stats[1] = zorn_buttons_stats[1] + 1;
    __atomic_fetch_add(&gEvents, 1u, __ATOMIC_RELEASE);
    thread_wakeup((event_t)&gEvents);
    gic_v3_spi_set_enabled_checked(ZBTN_GIC_INTID, nullptr, true);
}

bool publishHid() {
    if (gHid) return true;
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) return false;
    zorn_buttons_hid_static_init();
    if (OSMetaClass::postModLoad(handle)) return false;
    OSDictionary *match = IOService::serviceMatching("IOHIDResource");
    IOService *provider = match ? IOService::waitForMatchingService(match, 5000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    auto *dev = provider ? new ZornButtonsHid : nullptr;
    bool ok = dev && dev->init() && dev->attach(provider) && dev->start(provider);
    if (!ok) {
        if (dev && provider) dev->detach(provider);
        OSSafeReleaseNULL(dev);
        OSSafeReleaseNULL(provider);
        return false;
    }
    dev->setName("ZornHardwareButtons26");
    dev->registerService();
    gHid = dev;
    OSSafeReleaseNULL(provider);
    return true;
}

bool setupHardware() {
    gHw.arb.ee = 0;
    if (!mapWindow(gCore, ZBTN_CORE_BASE, ZBTN_CORE_SIZE) ||
        !mapWindow(gCnfg, ZBTN_CNFG_BASE, ZBTN_CNFG_SIZE) ||
        !mapWindow(gIntr, ZBTN_INTR_BASE, ZBTN_INTR_SIZE) ||
        !mapWindow(gPdc, ZBTN_PDC_BASE, ZBTN_PDC_SIZE)) {
        fail(1, -12);
        return false;
    }
    gHw.arb.core = gCore.va;
    gHw.arb.cnfg = gCnfg.va;
    gHw.intr = gIntr.va;
    gHw.pdc = gPdc.va;
    const uint32_t version = gCore.va[0];
    gHw.apids = gCore.va[BR_FEATURES / 4] & BR_FEATURES_APIDS_MASK;
    if (version < BR_VERSION_V7_MIN || version >= BR_VERSION_V8_MIN || !gHw.apids || gHw.apids > 1024u) {
        fail(2, (int)version);
        return false;
    }
    if (!mapWindow(gObs, ZBTN_OBSRVR_BASE, ((uint64_t)BR_OBS_APID_STRIDE * gHw.apids + 0xfffu) & ~0xfffull) ||
        !mapWindow(gChn, ZBTN_CHNLS_BASE, (uint64_t)BR_CHNL_APID_STRIDE * gHw.apids)) {
        fail(3, -12);
        return false;
    }
    gHw.obs = gObs.va;
    gHw.chn = gChn.va;
    zorn_buttons_stats[0] = 1;
    gHw.pon_apid = zorn_buttons_find_apid(&gHw, ZBTN_PON_PPID);
    gHw.gpio_apid = zorn_buttons_find_apid(&gHw, ZBTN_GPIO_PPID);
    zorn_buttons_stats[4] = gHw.pon_apid;
    zorn_buttons_stats[5] = gHw.gpio_apid;
    if (gHw.pon_apid < 0) {
        fail(4, -2);
        return false;
    }
    int rc = zorn_buttons_arm_peripheral(&gHw, gHw.pon_apid, ZBTN_POWER_BIT | ZBTN_RESIN_BIT);
    if (!rc && gHw.gpio_apid >= 0) rc = zorn_buttons_arm_peripheral(&gHw, gHw.gpio_apid, ZBTN_GPIO_BIT);
    if (rc) {
        fail(5, rc);
        return false;
    }
    zorn_buttons_enable_pdc(&gHw);
    zorn_buttons_stats[7] = (int32_t)gHw.pdc_version;
    __asm__ volatile("dsb sy" ::: "memory");
    zorn_buttons_stats[0] = 2;

    ZornGicSpiObservation26 obs{};
    kern_return_t kr = KERN_INVALID_NAME;
    for (unsigned tries = 0; tries < 240; ++tries) {
        kr = gic_v3_spi_attach_masked_observed(ZBTN_GIC_INTID, false, buttonsIrq, nullptr, &obs);
        if (kr != KERN_INVALID_NAME) break;
        IOSleep(250);
    }
    if (kr != KERN_SUCCESS) {
        fail(6, (int)kr);
        return false;
    }
    gic_v3_spi_set_enabled_checked(ZBTN_GIC_INTID, nullptr, true);
    zorn_buttons_stats[0] = 3;
    return true;
}

void buttonsThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "zorn-buttons26");
    if (!publishHid()) {
        fail(8, -12);
        return;
    }
    if (!setupHardware()) return;
    uint32_t holdMs = ZBTN_DEFAULT_HOLD_MS;
    PE_parse_boot_argn("zorn-buttons-hold-ms", &holdMs, sizeof(holdMs));
    uint32_t seen = __atomic_load_n(&gEvents, __ATOMIC_ACQUIRE), last = 0;
    for (;;) {
        const uint32_t fired = __atomic_exchange_n(&gFiredLatched, 0u, __ATOMIC_ACQ_REL);
        const uint32_t mask = zorn_buttons_read_pressed(&gHw);
        if (mask != last) {
            if (last && !(mask & last) && holdMs) IOSleep(holdMs);
            last = mask;
            zorn_buttons_stats[3] = (int32_t)mask;
            if (gHid && gHid->sendButtons(mask) == kIOReturnSuccess)
                zorn_buttons_stats[2] = zorn_buttons_stats[2] + 1;
        } else if (fired && !mask) {
            // Quick tap released before thread woke: emit synthetic hold pulse.
            zorn_buttons_stats[10] = zorn_buttons_stats[10] + 1;
            if (gHid && gHid->sendButtons(fired) == kIOReturnSuccess) {
                IOSleep(holdMs ? holdMs : 30u);
                gHid->sendButtons(0);
                zorn_buttons_stats[2] = zorn_buttons_stats[2] + 2;
            }
        }
        assert_wait((event_t)&gEvents, THREAD_UNINT);
        const uint32_t now = __atomic_load_n(&gEvents, __ATOMIC_ACQUIRE);
        if (now != seen) clear_wait(current_thread(), THREAD_AWAKENED);
        else thread_block(THREAD_CONTINUE_NULL);
        seen = __atomic_load_n(&gEvents, __ATOMIC_ACQUIRE);
    }
}
}  // namespace

extern "C" void zorn_buttons_probe26(void) {
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("zorn-buttons", &enabled, sizeof(enabled)) || enabled != 1 || zorn_buttons_stats[0])
        return;
    zorn_buttons_stats[11] = ZBTN_DEFAULT_GAIN_PCT;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(buttonsThread, nullptr, &thread) == KERN_SUCCESS)
        thread_deallocate(thread);
    else
        fail(7, -12);
}
