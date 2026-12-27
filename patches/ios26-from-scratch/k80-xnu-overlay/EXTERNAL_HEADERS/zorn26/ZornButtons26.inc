// SPDX-License-Identifier: BSD-2-Clause-Patent
// K80 (zorn, SM8650) hardware buttons driver: Power, Volume+, Volume-.
// Publishes Consumer HID keyboard events (Power 0x30, Vol+ 0xE9, Vol- 0xEA)
// via IOHIDEventService (iOS 26.6.2 ABI), and attaches SPMI PMIC Arbiter v7
// PDC pin 1 (GIC SPI 481, INTID 513). Audio gain < 10%, no speaker driver.
#pragma once
#include "ZornButtonsCore26.h"
#include "hid/IOHIDEvent.h"
#include "hid/IOHIDEventService.h"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>

extern "C" kern_return_t gic_v3_spi_attach(uint32_t, bool, void (*)(void *, uint32_t), void *);
extern "C" kern_return_t gic_v3_spi_set_enabled_checked(uint32_t, void *, bool);
extern "C" volatile uint32_t zorn_display_power_state;   // 0=boot, 1=on, 2=off
extern "C" volatile uint64_t zorn_display_power_off_ns;
extern "C" uint32_t zorn_touch_epoch;
extern "C" __attribute__((weak)) void zorn_mpss_log_line(const char *line);

static volatile int32_t zorn_buttons_stats[12];
static volatile uint32_t zorn_buttons_raw_rt = 0;
static volatile uint32_t zorn_buttons_last_mask = 0;
extern "C" volatile int32_t zorn_null_audio_hal_status;

class ZornButtonsEventService26 final : public IOHIDEventService {
    OSDeclareDefaultStructors(ZornButtonsEventService26);
public:
    bool start(IOService *provider) override {
        setProperty("Built-In", true);
        setProperty("HIDDefaultBehavior", true);
        OSArray *pairs = OSArray::withCapacity(1).detach();
        OSDictionary *pair = OSDictionary::withCapacity(2).detach();
        OSNumber *page = OSNumber::withNumber(0x0cu, 32).detach();
        OSNumber *usage = OSNumber::withNumber(0x01u, 32).detach();
        if (pairs && pair && page && usage) {
            pair->setObject("DeviceUsagePage", page);
            pair->setObject("DeviceUsage", usage);
            pairs->setObject(pair);
            setProperty("DeviceUsagePairs", pairs);
        }
        OSSafeReleaseNULL(usage);
        OSSafeReleaseNULL(page);
        OSSafeReleaseNULL(pair);
        OSSafeReleaseNULL(pairs);
        return IOHIDEventService::start(provider);
    }
#ifdef ZORN_SWIPE_BENCH
    // Reserve both events first. Once pressed, release even if a client
    // disconnects or a physical input arrives during the short hold.
    template<class Guard> bool benchLock(Guard allowed) {
        if (!_clientLock || !_clients || !handleIsOpen(nullptr)) return false;
        IOHIDEvent *up = IOHIDEvent::keyboardEvent(mach_absolute_time(), 0x0cu, 0x30u, false, 0);
        if (!up) return false;
        IOHIDEvent *down = IOHIDEvent::keyboardEvent(mach_absolute_time(), 0x0cu, 0x30u, true, 0);
        if (!down || !allowed()) {
            OSSafeReleaseNULL(down);
            up->release();
            return false;
        }
        dispatchEvent(down, 0);
        down->release();
        IOSleep(ZBTN_DEFAULT_HOLD_MS);
        up->setTimeStamp(mach_absolute_time());
        dispatchEvent(up, 0);
        up->release();
        return true;
    }
#endif
    void dispatchButton(uint32_t usage, bool down) {
        IOHIDEvent *ev = IOHIDEvent::keyboardEvent(mach_absolute_time(), 0x0cu, usage, down, 0);
        if (!ev) return;
        dispatchEvent(ev, 0);
        ev->release();
    }
protected:
    OSString *getTransport() override { return OSString::withCString("SPMI").detach(); }
    OSString *getProduct() override { return OSString::withCString("Redmi K80 Hardware Buttons").detach(); }
    UInt32 getPrimaryUsagePage() override { return 0x0cu; }
    UInt32 getPrimaryUsage() override { return 0x01u; }
};
OSDefineMetaClassAndStructors(ZornButtonsEventService26, IOHIDEventService);

namespace zorn_buttons26 {
struct Window { IOMemoryMap *map; volatile uint32_t *va; };
static Window gCore, gCnfg, gObs, gChn, gIntr, gPdc;
static zorn_buttons_hw gHw{};
static ZornButtonsEventService26 *gHid = nullptr;
static volatile uint32_t gEvents = 0;
static volatile uint32_t gFiredLatched = 0;
static uint32_t gScheduled = 0;

static bool mapWindow(Window &w, uint64_t base, uint64_t size) {
    IODeviceMemory *mem = IODeviceMemory::withRange(base, size).detach();
    w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache).detach() : nullptr;
    if (mem) mem->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}

static void fail(int step, int err) {
    zorn_buttons_stats[8] = err;
    zorn_buttons_stats[0] = -step;
}

static void buttonsIrq(void *, uint32_t) {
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
}

static bool publishHid() {
    if (gHid) return true;
    IOService *platform = nullptr;
    for (unsigned i = 0; i < 40 && !platform; ++i) {
        platform = IOService::getPlatform();
        if (!platform) IOSleep(250);
    }
    if (!platform) return false;
    auto *dev = new ZornButtonsEventService26;
    bool ok = dev && dev->init() && dev->attach(platform) && dev->start(platform);
    if (!ok) {
        if (dev) dev->detach(platform);
        OSSafeReleaseNULL(dev);
        return false;
    }
    dev->setName("ZornHardwareButtons26");
    dev->registerService();
    __atomic_store_n(&gHid, dev, __ATOMIC_RELEASE);
    return true;
}

static bool setupHardware() {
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

    kern_return_t kr = KERN_INVALID_NAME;
    for (unsigned tries = 0; tries < 240; ++tries) {
        kr = gic_v3_spi_attach(ZBTN_GIC_INTID, false, buttonsIrq, &gHw);
        if (kr != KERN_INVALID_NAME) break;
        IOSleep(250);
    }
    if (kr != KERN_SUCCESS) {
        zorn_buttons_stats[8] = (int32_t)kr;
        // Continue with 50ms fallback poll even if GIC attach returns non-zero.
        zorn_buttons_stats[0] = 4;
        return true;
    }
    zorn_buttons_stats[0] = 3;
    return true;
}

static void emitMaskDiff(uint32_t oldMask, uint32_t newMask) {
    if (!gHid) return;
    static uint64_t lastPowerDownNs = 0;
    static bool powerDownSuppressed = false;
    static const struct { uint32_t bit; uint32_t usage; } kMap[] = {
        { ZBTN_REPORT_POWER,    0x30u },
        { ZBTN_REPORT_VOL_UP,   0xe9u },
        { ZBTN_REPORT_VOL_DOWN, 0xeau },
    };
    for (unsigned i = 0; i < 3; ++i) {
        const bool was = (oldMask & kMap[i].bit) != 0;
        const bool now = (newMask & kMap[i].bit) != 0;
        if (was != now) {
            if (kMap[i].bit == ZBTN_REPORT_POWER) {
                uint64_t nowNs = 0;
                absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
                if (now) {
                    if (lastPowerDownNs && (nowNs - lastPowerDownNs) < 350000000ull) {
                        powerDownSuppressed = true;
                        continue;
                    }
                    lastPowerDownNs = nowNs;
                    powerDownSuppressed = false;
                } else if (powerDownSuppressed) {
                    powerDownSuppressed = false;
                    continue;
                }
            }
            gHid->dispatchButton(kMap[i].usage, now);
            zorn_buttons_stats[2] = zorn_buttons_stats[2] + 1;
        }
    }
}

static void buttonsThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "zorn-buttons26");
    zorn_buttons_stats[11] = ZBTN_DEFAULT_GAIN_PCT;
    if (!publishHid()) {
        fail(8, -12);
        return;
    }
    if (!setupHardware()) return;
    uint32_t seen = __atomic_load_n(&gEvents, __ATOMIC_ACQUIRE);
    uint32_t last = 0;
    uint32_t lastWakeTouchEpoch = __atomic_load_n(&zorn_touch_epoch, __ATOMIC_ACQUIRE);
    uint64_t lastTapWakeNs = 0;
    uint32_t tapWakeCount = 0;
    for (;;) {
        const uint32_t fired = __atomic_exchange_n(&gFiredLatched, 0u, __ATOMIC_ACQ_REL);
        uint8_t pon_rt = 0, gpio_rt = 0xffu;
        if (gHw.pon_apid >= 0) (void)br_read8(gHw.obs, &gHw.arb, gHw.pon_apid, ZBTN_RT_STS, &pon_rt);
        if (gHw.gpio_apid >= 0) (void)br_read8(gHw.obs, &gHw.arb, gHw.gpio_apid, ZBTN_RT_STS, &gpio_rt);
        __atomic_store_n(&zorn_buttons_raw_rt, ((uint32_t)pon_rt << 8) | gpio_rt, __ATOMIC_RELAXED);
        uint32_t mask = 0;
        if (pon_rt & ZBTN_POWER_BIT) mask |= ZBTN_REPORT_POWER;
        if (pon_rt & ZBTN_RESIN_BIT) mask |= ZBTN_REPORT_VOL_DOWN;
        if (gHw.gpio_apid >= 0 && !(gpio_rt & ZBTN_GPIO_BIT)) mask |= ZBTN_REPORT_VOL_UP;
        if (mask != last) {
            if (mask) __atomic_store_n(&zorn_buttons_last_mask, mask, __ATOMIC_RELAXED);
            emitMaskDiff(last, mask);
            last = mask;
            zorn_buttons_stats[3] = (int32_t)mask;
        } else if (fired && !mask) {
            __atomic_store_n(&zorn_buttons_last_mask, fired, __ATOMIC_RELAXED);
            zorn_buttons_stats[10] = zorn_buttons_stats[10] + 1;
            emitMaskDiff(0u, fired);
            IOSleep(30);
            emitMaskDiff(fired, 0u);
        }
        // Tap-to-Wake when display is powered off via kFBMethodRequestPowerChange(0).
        const uint32_t curTouchEpoch = __atomic_load_n(&zorn_touch_epoch, __ATOMIC_ACQUIRE);
        const uint32_t pwr = __atomic_load_n(&zorn_display_power_state, __ATOMIC_ACQUIRE);
        if (pwr != 2u) {
            lastWakeTouchEpoch = curTouchEpoch;
        } else if (mask == 0u && fired == 0u && curTouchEpoch != lastWakeTouchEpoch) {
            lastWakeTouchEpoch = curTouchEpoch;
            if ((curTouchEpoch & 1u) != 0u) {
                uint64_t nowNs = 0;
                absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
                const uint64_t offNs = __atomic_load_n(&zorn_display_power_off_ns, __ATOMIC_ACQUIRE);
                if (offNs != 0u && nowNs >= offNs + 600000000ULL &&
                    (!lastTapWakeNs || nowNs >= lastTapWakeNs + 1500000000ULL)) {
                    lastTapWakeNs = nowNs;
                    emitMaskDiff(0u, ZBTN_REPORT_POWER);
                    IOSleep(30);
                    emitMaskDiff(ZBTN_REPORT_POWER, 0u);
                    if (++tapWakeCount <= 16u) {
                        char wbuf[96];
                        snprintf(wbuf, sizeof(wbuf), "K80 FBDBG tap-wake #%u epoch=%u",
                                 tapWakeCount, curTouchEpoch);
                        if (zorn_mpss_log_line) zorn_mpss_log_line(wbuf);
                    }
                }
            }
        }
        assert_wait_timeout((event_t)&gEvents, THREAD_UNINT, 50, NSEC_PER_MSEC);
        const uint32_t now = __atomic_load_n(&gEvents, __ATOMIC_ACQUIRE);
        if (now != seen) clear_wait(current_thread(), THREAD_AWAKENED);
        else thread_block(THREAD_CONTINUE_NULL);
        seen = __atomic_load_n(&gEvents, __ATOMIC_ACQUIRE);
    }
}
}  // namespace zorn_buttons26

static void zorn26_buttons_schedule() {
    uint32_t zero = 0;
    if (!__atomic_compare_exchange_n(&zorn_buttons26::gScheduled, &zero, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(zorn_buttons26::buttonsThread, nullptr, &thread) == KERN_SUCCESS && thread != THREAD_NULL)
        thread_deallocate(thread);
    else
        zorn_buttons26::fail(7, -12);
}
