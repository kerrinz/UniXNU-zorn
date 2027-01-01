// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn, SM8650) iOS 27 hardware buttons (SPMI PMIC) + FT3683 touch worker.
// Reuses K80 register-level ZornButtonsCore26.h, ZornTouchHandoff.h,
// ZornTouchGpioBus.h, ZornFt3683Wire.h, and ZornTouchContacts.h.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "ZornButtonsCore26.h"
#include "ZornTouchGpioBus.h"
#include "ZornTouchContacts27.h"
#include "ZornTouchGeni27.h"

extern "C" {
int zorn_hid27_send_buttons(uint32_t mask);
int zorn_hid27_send_touch(const uint8_t *report, size_t length);
}

namespace {

static IOMemoryMap *mapMmio(uint64_t pa, uint64_t len) {
    IODeviceMemory *mem = IODeviceMemory::withRange(pa, len);
    if (!mem) return nullptr;
    IOMemoryMap *map = mem->map(kIOMapInhibitCache);
    mem->release();
    if (!map || map->getPhysicalAddress() != pa || map->getLength() < len) {
        OSSafeReleaseNULL(map);
        return nullptr;
    }
    return map;
}

static void buttonsThread(void *, wait_result_t) {
    IOMemoryMap *mCore = mapMmio(ZBTN_CORE_BASE, ZBTN_CORE_SIZE);
    IOMemoryMap *mCnfg = mapMmio(ZBTN_CNFG_BASE, ZBTN_CNFG_SIZE);
    if (!mCore || !mCnfg) {
        printf("[ZORN27] btn map failed core=%d cnfg=%d\n",
               mCore != nullptr, mCnfg != nullptr);
        OSSafeReleaseNULL(mCnfg);
        OSSafeReleaseNULL(mCore);
        thread_terminate(current_thread());
        return;
    }
    struct zorn_buttons_hw hw;
    memset(&hw, 0, sizeof(hw));
    hw.arb.ee = 0u;
    hw.arb.core = reinterpret_cast<volatile uint32_t *>(mCore->getVirtualAddress());
    hw.arb.cnfg = reinterpret_cast<volatile uint32_t *>(mCnfg->getVirtualAddress());
    hw.apids = hw.arb.core[BR_FEATURES / 4u] & BR_FEATURES_APIDS_MASK;
    if (!hw.apids || hw.apids > 1024u) hw.apids = 1024u;
    uint64_t obsLen = ((uint64_t)BR_OBS_APID_STRIDE * hw.apids + 0xfffu) & ~0xfffu;
    IOMemoryMap *mObs = mapMmio(ZBTN_OBSRVR_BASE, obsLen);
    if (!mObs) {
        printf("[ZORN27] btn obs map failed apids=%u len=0x%llx\n",
               hw.apids, static_cast<unsigned long long>(obsLen));
        OSSafeReleaseNULL(mCnfg);
        OSSafeReleaseNULL(mCore);
        thread_terminate(current_thread());
        return;
    }
    hw.obs = reinterpret_cast<volatile uint32_t *>(mObs->getVirtualAddress());
    hw.pon_apid = zorn_buttons_find_apid(&hw, ZBTN_PON_PPID);
    hw.gpio_apid = zorn_buttons_find_apid(&hw, ZBTN_GPIO_PPID);
    printf("[ZORN27] btn ready pon=%d gpio=%d\n", hw.pon_apid, hw.gpio_apid);

    uint32_t lastMask = 0u;
    for (;;) {
        uint32_t mask = zorn_buttons_read_pressed(&hw);
        if (mask != lastMask) {
            int rc = zorn_hid27_send_buttons(mask);
            printf("[ZORN27] btn mask=0x%x rc=0x%x\n", mask, static_cast<unsigned>(rc));
            lastMask = mask;
        }
        IOSleep(20);
    }
}

struct SnapshotReader {
    IOMemoryMap *gpioMaps[6] = {};
    bool initGpio() {
        for (unsigned i = 0; i < 6; ++i) {
            uint32_t pa = 0xf100000u + ZornTouch::pins[i] * 0x1000u;
            gpioMaps[i] = mapMmio(pa, 4096u);
            if (!gpioMaps[i]) return false;
        }
        return true;
    }
    void releaseGpio() {
        for (unsigned i = 0; i < 6; ++i) OSSafeReleaseNULL(gpioMaps[i]);
    }
    bool read(uint32_t address, uint32_t &value) {
        if ((address & 3u) || !ZornTouch::allowed(address)) return false;
        uint32_t page = address & ~0xfffu;
        uint32_t off = address - page;
        for (unsigned i = 0; i < 6; ++i) {
            if (page == 0xf100000u + ZornTouch::pins[i] * 0x1000u) {
                if (!gpioMaps[i]) return false;
                value = *reinterpret_cast<volatile uint32_t *>(gpioMaps[i]->getVirtualAddress() + off);
                __asm__ volatile("dsb sy" ::: "memory");
                return true;
            }
        }
        IOMemoryMap *m = mapMmio(page, 4096u);
        if (!m) return false;
        value = *reinterpret_cast<volatile uint32_t *>(m->getVirtualAddress() + off);
        __asm__ volatile("dsb sy" ::: "memory");
        m->release();
        return true;
    }
};

static void packTouchReport(const ZornContacts::Frame &current,
                            const ZornContacts::Frame &up,
                            uint8_t (&report)[62]) {
    memset(report, 0, sizeof(report));
    report[0] = 0x03u;
    unsigned index = 0u;
    for (unsigned group = 0u; group < 2u; ++group) {
        // Pack lifts (up, 0x02) first, then continuing/new contacts (current, 0x03).
        const ZornContacts::Frame &src = group ? current : up;
        for (unsigned i = 0u; i < src.count && index < 10u; ++i, ++index) {
            const auto &pt = src.points[i];
            uint8_t *slot = report + 1u + index * 6u;
            slot[0] = group ? 0x03u : 0x02u; // 0x03=Tip|Conf (down), 0x02=Conf (up)
            slot[1] = static_cast<uint8_t>((pt.id & 0x7fu) + 1u);
            slot[2] = static_cast<uint8_t>(pt.x & 0xffu);
            slot[3] = static_cast<uint8_t>((pt.x >> 8) & 0xffu);
            slot[4] = static_cast<uint8_t>(pt.y & 0xffu);
            slot[5] = static_cast<uint8_t>((pt.y >> 8) & 0xffu);
        }
    }
    report[61] = static_cast<uint8_t>(index);
}

static void touchThread(void *, wait_result_t) {
    // Let early boot & AppleUserHIDEventDriver settle before touching FT3683 GPIO SPI.
    IOSleep(8000);

    SnapshotReader reader;
    if (!reader.initGpio()) {
        printf("[ZORN27] touch gpio map failed\n");
        reader.releaseGpio();
        thread_terminate(current_thread());
        return;
    }
    ZornTouch::Snapshot snap = {};
    unsigned capRc = ZornTouch::capture(reader, snap);
    if (capRc != 0u) {
        printf("[ZORN27] touch snapshot rc=%u clk0=0x%x\n", capRc, snap.clock[0]);
        reader.releaseGpio();
        thread_terminate(current_thread());
        return;
    }

    auto *bus = static_cast<ZornTouchIdBus *>(IOMallocData(sizeof(ZornTouchIdBus)));
    auto *pkt = static_cast<ZornFt::MatrixFrameResult *>(IOMallocData(sizeof(ZornFt::MatrixFrameResult)));
    auto *det = static_cast<ZornContacts::Detector *>(IOMallocData(sizeof(ZornContacts::Detector)));
    if (!bus || !pkt || !det) {
        printf("[ZORN27] touch alloc failed\n");
        if (det) IOFreeData(det, sizeof(*det));
        if (pkt) IOFreeData(pkt, sizeof(*pkt));
        if (bus) IOFreeData(bus, sizeof(*bus));
        reader.releaseGpio();
        thread_terminate(current_thread());
        return;
    }
    memset(bus, 0, sizeof(*bus));
    memset(pkt, 0, sizeof(*pkt));
    memset(det, 0, sizeof(*det));

    unsigned prepRc = bus->prepare(snap, reader.gpioMaps);
    reader.releaseGpio();
    if (prepRc != 0u) {
        printf("[ZORN27] touch prepare rc=%u\n", prepRc);
        bus->restore();
        IOFreeData(det, sizeof(*det));
        IOFreeData(pkt, sizeof(*pkt));
        IOFreeData(bus, sizeof(*bus));
        thread_terminate(current_thread());
        return;
    }
    bus->cooperateEvery = 768u;

    unsigned okBase = 0u, readErrs = 0u;
    for (unsigned attempt = 0; attempt < 24u && det->baselines < 8u; ++attempt) {
        unsigned rrc = ZornTouchGeni27::readMatrixFrameAuto(*bus, *pkt);
        if (rrc == 0u && det->add(pkt->raw + 7)) {
            ++okBase;
        } else {
            ++readErrs;
        }
        IOSleep(15);
    }
    if (det->baselines >= 4u) {
        zorn27_touch_arm_irq(bus->pins[5]); // GPIO 162 FT3683 hardware INT
    }
    printf("[ZORN27] touch ready base=%u err=%u mode=%u mhz=0x%x irq_st=0x%x spi_rc=0x%x\n",
           okBase, readErrs,
           zorn_touch27_perf[3], zorn_touch27_perf[4],
           zorn_touch27_perf[5], zorn_touch27_spi_diag[0]);
    if (det->baselines < 4u) {
        bus->restore();
        IOFreeData(det, sizeof(*det));
        IOFreeData(pkt, sizeof(*pkt));
        IOFreeData(bus, sizeof(*bus));
        thread_terminate(current_thread());
        return;
    }

    ZornContacts::Frame prev = {};
    uint32_t downLogs = 0u;
    uint8_t report[62];
    for (;;) {
        uint32_t seqBefore = zorn27_touch_irq_seq();
        unsigned rrc = ZornTouchGeni27::readMatrixFrameAuto(*bus, *pkt);
        if (rrc == 0u) {
            ZornContacts::Frame frame = {};
            if (det->decode(pkt->raw + 7, frame)) {
                ZornContacts::Frame up = {};
                for (unsigned i = 0u; i < prev.count; ++i) {
                    bool stillDown = false;
                    for (unsigned j = 0u; j < frame.count; ++j) {
                        if (frame.points[j].id == prev.points[i].id) { stillDown = true; break; }
                    }
                    if (!stillDown && up.count < 10u) up.points[up.count++] = prev.points[i];
                }
                if (frame.count > 0u || up.count > 0u) {
                    packTouchReport(frame, up, report);
                    int hrc = zorn_hid27_send_touch(report, sizeof(report));
                    if (frame.count > 0u && prev.count == 0u && downLogs < 20u) {
                        printf("[ZORN27] touch down n=%u x=%u y=%u rc=0x%x\n",
                               frame.count, frame.points[0].x, frame.points[0].y,
                               static_cast<unsigned>(hrc));
                        ++downLogs;
                    } else if (frame.count == 0u && up.count > 0u && downLogs <= 20u) {
                        printf("[ZORN27] touch up n=%u rc=0x%x\n",
                               up.count, static_cast<unsigned>(hrc));
                    }
                    prev = frame;
                }
            }
        }
        zorn27_touch_wait_frame(seqBefore, prev.count > 0u ? 1u : 0u, 20u);
    }
}

} // namespace

extern "C" void zorn_input_worker27_start(void) {
    unsigned buttons = 1u, touch = 0u;
    PE_parse_boot_argn("zorn-buttons", &buttons, sizeof(buttons));
    PE_parse_boot_argn("zorn-touch", &touch, sizeof(touch));

    if (buttons == 1u) {
        thread_t th = THREAD_NULL;
        if (kernel_thread_start(buttonsThread, nullptr, &th) == KERN_SUCCESS) {
            thread_deallocate(th);
        }
    }
    if (touch == 1u) {
        thread_t th = THREAD_NULL;
        if (kernel_thread_start(touchThread, nullptr, &th) == KERN_SUCCESS) {
            thread_deallocate(th);
        }
    }
}
