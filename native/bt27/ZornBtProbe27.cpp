/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <stdarg.h>
#include "qbt.h"
#include "qbt_geni.h"
#include "qbt_transport.h"
#include <kern/sched_prim.h>
#include "ZornWcnPower.h"
#include "SmmuTakeover.h"
#include "ZornBtFirmware27.h"

extern "C" int armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *);
extern "C" int armcpu_spi_share(uint32_t, void (*)(void *), void *);
extern "C" int armcpu_spi_mask(uint32_t, bool);
extern "C" volatile int native_gpu_addon_stage;
extern "C" volatile uint32_t zorn_wifi27_stats[8];
extern "C" {
// stage, errno, RX/TX H4 packets, both files read, HCI ready, baud, owners
volatile int32_t zorn_bt_stats[8] = {};
}
namespace {
constexpr unsigned kIntid = 493, kRx = 27, kBtEnable = 17, kSwCtrl = 18;
constexpr uint32_t kSid = 0x423, kBank = 67;

struct Region {
    IOMemoryMap *map;
    volatile uint32_t *va;
};
struct Bluetooth {
    Region gcc, uart, wrapper, tlmm, smmu;
    IOService *radio;
    IOBufferMemoryDescriptor *dma;
    uint64_t dma_address;
    struct qbt_geni geni;
    struct qbt *core;
    uint64_t rx_sequence;
    uint32_t pending, rx_wake, power_request, started;
    unsigned log;
    uint8_t address[6];
    bool resources, powered, gated, clocked, serial_irq, wake_irq, service;
    unsigned firmwareMask;
} bt;
constexpr uint32_t kBtEnableCfg = (7u << 6) | (1u << 9); // bt-en-pins: 16 mA, no bias, output
constexpr uint32_t kDmaBytes = 32768;
bool map(Region &r, uint64_t base, size_t bytes) {
    if (r.va)
        return true;
    IODeviceMemory *memory = IODeviceMemory::withRange(base, bytes);
    r.map = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (memory)
        memory->release();
    r.va = r.map ? reinterpret_cast<volatile uint32_t *>(r.map->getVirtualAddress()) : nullptr;
    return r.va != nullptr;
}
void barrier() { __asm__ volatile("dsb sy" ::: "memory"); }
uint64_t nowNs(void *) {
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns;
}
void wake(void *) {
    __atomic_store_n(&bt.pending, 1u, __ATOMIC_RELEASE);
    thread_wakeup((event_t)&bt.pending);
}
void waitUntil(void *, uint64_t deadline) {
    if (__atomic_exchange_n(&bt.pending, 0u, __ATOMIC_ACQ_REL))
        return;
    if (deadline == UINT64_MAX)
        assert_wait((event_t)&bt.pending, THREAD_UNINT);
    else {
        uint64_t absolute;
        nanoseconds_to_absolutetime(deadline, &absolute);
        assert_wait_deadline((event_t)&bt.pending, THREAD_UNINT, absolute);
    }
    if (__atomic_exchange_n(&bt.pending, 0u, __ATOMIC_ACQ_REL))
        clear_wait(current_thread(), THREAD_AWAKENED);
    else
        thread_block(THREAD_CONTINUE_NULL);
}
uint32_t urd(void *, uint32_t reg) { return bt.uart.va[reg / 4]; }
void uwr(void *, uint32_t reg, uint32_t value) {
    bt.uart.va[reg / 4] = value;
    barrier();
}
uint32_t grd(void *, uint32_t reg) { return bt.gcc.va[reg / 4]; }
void gwr(void *, uint32_t reg, uint32_t value) {
    bt.gcc.va[reg / 4] = value;
    barrier();
}
void dmaBarrier(void *) { barrier(); }
void dmaSync(void *, const struct qbt_dma_buffer *buffer, size_t bytes, bool device, bool tx) {
    // Match the board's touch path: cached RAM behind the firmware bypass bank.
    if (bytes && (device || !tx)) {
        uint64_t ctr;
        __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
        size_t line = 4u << ((ctr >> 16) & 15);
        uintptr_t at = reinterpret_cast<uintptr_t>(buffer->bytes) & ~(line - 1);
        uintptr_t end = reinterpret_cast<uintptr_t>(buffer->bytes) + bytes;
        for (; at < end; at += line) {
            if (tx)
                __asm__ volatile("dc cvac, %0" ::"r"(at) : "memory");
            else if (device)
                __asm__ volatile("dc civac, %0" ::"r"(at) : "memory");
            else
                __asm__ volatile("dc ivac, %0" ::"r"(at) : "memory");
        }
    }
    barrier();
}
uint32_t srd(void *, uint32_t reg) { return bt.smmu.va[reg / 4]; }
void swr(void *, uint32_t reg, uint32_t value) {
    bt.smmu.va[reg / 4] = value;
    barrier();
}
void irqMask(void *, bool masked) {
    if (bt.serial_irq)
        (void)armcpu_spi_mask(kIntid, masked);
}
void serialIrq(void *) { qbt_geni_irq(&bt.geni); }
void pin(unsigned gpio, uint32_t cfg, int output = -1) {
    if (output >= 0)
        bt.tlmm.va[(gpio * 4096 + 4) / 4] = output ? 2 : 0;
    bt.tlmm.va[gpio * 4096 / 4] = cfg;
    barrier();
}
void rxIrq(void *) {
    volatile uint32_t *r = bt.tlmm.va + kRx * 4096 / 4;
    if (!(r[3] & 1))
        return;
    /* Raw status stays on after the wake is disarmed, so every UART start bit latches it again, and each pin
     * of the shared TLMM summary line calls this handler. Only the armed interrupt is a wake. */
    if (!(r[2] & 1))
        return;
    r[2] &= ~1u;
    r[3] = 0;
    barrier();
    __atomic_store_n(&bt.rx_wake, 1u, __ATOMIC_RELEASE);
    wake(nullptr);
}
void disarmRxWake() {
    bt.tlmm.va[(kRx * 4096 + 8) / 4] &= ~1u;
    bt.tlmm.va[(kRx * 4096 + 12) / 4] = 0;
    pin(kRx, 1u << 2);
}

// GCC WRAP2 core/S_AHB/M_AHB/core_2x are shared. Gate only SE6 for IBS.
bool serialClock(bool enabled) {
    constexpr uint32_t vote = 0x52010, se = 1u << 10;
    uint32_t old = grd(nullptr, vote);
    gwr(nullptr, vote, enabled ? old | 15u | se : old & ~se);
    if (!enabled) {
        bt.clocked = false;
        return !(grd(nullptr, vote) & se);
    }
    static const uint32_t cbcr[] = {0x23294, 0x23290, 0x2328c, 0x232a4, 0x1e754};
    for (auto reg : cbcr) {
        unsigned tries = 1000;
        while (grd(nullptr, reg) & (1u << 31)) {
            if (!--tries)
                return false;
            IODelay(1);
        }
    }
    bt.clocked = true;
    return true;
}

// gcc-pineapple ftbl_gcc_qupv3_wrap2_s6_clk_src, GPLL0 EVEN (300 MHz).
int source(uint32_t baud, uint32_t *hz) {
    uint32_t m, n;
    if (baud == 115200) {
        m = 384;
        n = 15625;
        *hz = 7372800;
    } else if (baud == 3200000) {
        m = 64;
        n = 375;
        *hz = 51200000;
    } else
        return -EINVAL;
    constexpr uint32_t cmd = 0x1e760;
    gwr(nullptr, cmd + 8, m);
    gwr(nullptr, cmd + 12, ~(n - m) & 0xffff);
    gwr(nullptr, cmd + 16, ~n & 0xffff);
    gwr(nullptr, cmd + 4, (grd(nullptr, cmd + 4) & ~0x371fu) | (2u << 12) | (6u << 8) | 1u);
    gwr(nullptr, cmd, grd(nullptr, cmd) | 1u);
    for (unsigned i = 0; i < 1000; i++) {
        if (!(grd(nullptr, cmd) & 1u))
            return 0;
        IODelay(1);
    }
    return -ETIMEDOUT;
}

// DMA completions may split or combine H4 packets. Skip IBS bytes between frames.
struct H4Counter {
    uint8_t header[5];
    unsigned used, need, remaining;
    void feed(const uint8_t *p, size_t n, unsigned index) {
        while (n--) {
            uint8_t b = *p++;
            if (remaining) {
                if (!--remaining)
                    ++zorn_bt_stats[index];
                continue;
            }
            if (!used) {
                static const uint8_t sizes[] = {0, 4, 5, 4, 3, 5};
                if (b < 1 || b > 5)
                    continue;
                need = sizes[b];
            }
            header[used++] = b;
            if (used != need)
                continue;
            remaining = header[need - 1];
            if (need == 5)
                remaining = ((remaining << 8) | header[3]) & (header[0] == 5 ? 0x3fff : 0xffff);
            used = 0;
            if (!remaining)
                ++zorn_bt_stats[index];
        }
    }
} rxCount, txCount;

size_t rxBytes(void *, const uint8_t *bytes, size_t n) {
    size_t used = qbt_receive(bt.core, bytes, n);
    rxCount.feed(bytes, used, 2);
    bt.rx_sequence += used;
    return used;
}
size_t nativeRx(void *, const uint8_t *bytes, size_t n) { return qbt_transport_receive(bytes, (uint32_t)n); }
size_t writeUart(void *, const uint8_t *p, size_t n) {
    size_t sent = qbt_geni_write(&bt.geni, p, n);
    txCount.feed(p, sent, 3);
    return sent;
}
bool drained(void *) { return bt.gated || qbt_geni_drained(&bt.geni); }
int flow(void *, bool enabled) {
    qbt_geni_set_flow(&bt.geni, enabled);
    return 0;
}
void pump(void *) {
    if (__atomic_exchange_n(&bt.rx_wake, 0u, __ATOMIC_ACQ_REL) && bt.powered) {
        qbt_rx_wake(bt.core);
        /* The GPIO consumed the first IBS wake byte while the UART was gated. It counts as received, so a
         * clock stop in progress (quiesce() pumps too) sees it and backs out. */
        const uint8_t wakeByte = 0xfd;
        bt.rx_sequence++;
        (void)qbt_receive(bt.core, &wakeByte, 1);
    }
    if (!bt.gated) {
        if (qbt_geni_service(&bt.geni))
            wake(nullptr);
        if (bt.geni.state == QBT_GENI_FAILED)
            qbt_fail(bt.core, bt.geni.error);
    }
}
int quiesce() {
    uint64_t end = nowNs(nullptr) + 40000000ULL;
    for (;;) {
        int e = qbt_geni_quiesce(&bt.geni);
        if (!e)
            return 0;
        if (e != -EINPROGRESS && e != -EBUSY)
            return e;
        pump(nullptr);
        if (bt.geni.state == QBT_GENI_STOPPED)
            return 0;
        if (nowNs(nullptr) >= end)
            return -ETIMEDOUT;
        uint64_t next = qbt_geni_deadline(&bt.geni);
        if (next > end)
            next = end;
        waitUntil(nullptr, next);
    }
}
int clockVote(void *, bool enabled) {
    if (enabled) {
        if (!bt.gated)
            return 0;
        if (!serialClock(true))
            return -EIO;
        disarmRxWake();
        IODelay(10);
        bt.gated = false;
        return qbt_geni_resume(&bt.geni);
    }
    if (bt.gated)
        return 0;
    uint64_t sequence = bt.rx_sequence;
    int e = quiesce();
    if (e)
        return e;
    if (sequence != bt.rx_sequence || qbt_transport_tx_pending()) {
        qbt_geni_resume(&bt.geni);
        return -EBUSY;
    }
    volatile uint32_t *r = bt.tlmm.va + kRx * 4096 / 4;
    r[2] = 0;
    r[3] = 0;
    pin(kRx, 1u);
    r[2] = (3u << 5) | (2u << 2) | (1u << 4) | 1u;
    barrier();
    if (!(r[1] & 1) || (r[3] & 1)) {
        disarmRxWake();
        qbt_geni_resume(&bt.geni);
        return -EBUSY;
    }
    /* Leave RTS ready so the controller can send its IBS wake indication. */
    uwr(nullptr, 0x2ac, 0x80000001u);
    bt.gated = true;
    if (!serialClock(false)) {
        bt.gated = false;
        disarmRxWake();
        qbt_geni_resume(&bt.geni);
        return -EIO;
    }
    return 0;
}
int setRate(void *, uint32_t baud) {
    int e = quiesce();
    if (e)
        return e;
    uint32_t hz = 0;
    e = source(baud, &hz);
    if (!e)
        e = qbt_geni_set_rate(&bt.geni, baud, hz, 16);
    if (!e)
        e = qbt_geni_resume(&bt.geni);
    return e;
}
void *allocate(void *, size_t n) { return IOMallocData(n); }
void release(void *, void *p, size_t n) { IOFreeData(p, n); }
int firmware(void *, const char *name, const uint8_t **data, size_t *size) {
    uint8_t *bytes = nullptr;
    int e = zorn_bt_firmware_read(name, &bytes, size);
    if (!e) {
        bt.firmwareMask |= !strcmp(name, "qca/hmtbtfw20.tlv") ? 1u : 2u;
        zorn_bt_stats[4] = bt.firmwareMask == 3;
    }
    *data = bytes;
    return -e;
}
void firmwarePut(void *, const uint8_t *data, size_t size) {
    zorn_bt_firmware_release(const_cast<uint8_t *>(data), size);
}
void log(void *, int level, const char *line) {
    if (level <= 3 || bt.log)
        IOLog("[ZORN27] bt: %s\n", line);
}
bool address() {
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    OSData *id = chosen ? OSDynamicCast(OSData, chosen->getProperty("mac-address-bluetooth0")) : nullptr;
    if (!id || id->getLength() != 6) {
        if (chosen)
            chosen->release();
        return false;
    }
    memcpy(bt.address, id->getBytesNoCopy(), 6);
    bool published = false;
    if ((bt.address[0] & 3) == 2) {
        IORegistryEntry *node = IORegistryEntry::fromPath("/arm-io/bluetooth", gIODTPlane);
        OSData *encoding = node ? OSDynamicCast(OSData, node->getProperty("transport-encoding")) : nullptr;
        OSData *speed = node ? OSDynamicCast(OSData, node->getProperty("transport-speed")) : nullptr;
        uint32_t wire = 0, baud = 0;
        if (encoding && encoding->getLength() == 4)
            memcpy(&wire, encoding->getBytesNoCopy(), 4);
        if (speed && speed->getLength() == 4)
            memcpy(&baud, speed->getBytesNoCopy(), 4);
        if (node && wire == 1 && baud == 3200000) {
            published = chosen->setProperty("mac-address-bluetooth0", bt.address, 6) &&
                        node->setProperty("local-mac-address", bt.address, 6);
            if (published && !bt.radio) {
                IOService *radio = new IOService;
                if (radio && radio->init()) {
                    radio->setName("bluetooth");
                    published = radio->setProperty("device_type", "bluetooth") &&
                                radio->setProperty("transport-encoding", encoding) &&
                                radio->setProperty("transport-speed", speed) &&
                                radio->setProperty("local-mac-address", bt.address, 6);
                    IOService *provider = IOService::getPlatform();
                    if (published && provider && radio->attach(provider)) {
                        bt.radio = radio;
                        radio->registerService();
                    } else {
                        published = false;
                        radio->release();
                    }
                } else {
                    published = false;
                    if (radio)
                        radio->release();
                }
            }
        }
        if (node)
            node->release();
    }
    chosen->release();
    return published;
}

// Like K80 touch, use an untranslated 4K SMMU context for contiguous DMA.
// Never repurpose a live mapping, a masked SID, or another device's bank.
int setupDma(uint64_t pa) {
    auto read = [](unsigned offset) { return srd(nullptr, offset); };
    const unsigned banks = read(0x24) & 255u;
    if (banks <= kBank + 1)
        return -ENOTSUP;
    const UfsSmmuPlan plan = planUfsSmmuBank(kSid, pa, kDmaBytes, read, banks - 1 - kBank);
    if (plan.error) {
        IOLog("[ZORN27] bt: SMMU bank=%u rejected: %s\n", kBank, plan.error);
        return -EBUSY;
    }
    unsigned slot = plan.slot;
    const bool reuse = plan.reuse;
    // Leave the first and last free slots to touch/audio and storage/Wi-Fi.
    if (!reuse) {
        const unsigned middle = (read(0x20) & 255u) / 2;
        if (!(read(0x800 + 4 * middle) & 0x80000000u))
            slot = middle;
    }
    unsigned cb = (plan.pages + kBank) * 4096, attr = 0x1000 + 4 * kBank, attr2 = 0x1800 + 4 * kBank;
    if (srd(nullptr, cb) & 1)
        return -EBUSY;
    if (!reuse) {
        swr(nullptr, cb, 0);
        swr(nullptr, attr2, 1);
        swr(nullptr, attr, 0x10000);
    }
    if (srd(nullptr, cb) || srd(nullptr, attr2) != 1 || srd(nullptr, attr) != 0x10000)
        return -EIO;
    unsigned match = 0x800 + 4 * slot, route = 0xc00 + 4 * slot;
    if (!reuse) {
        if (srd(nullptr, match) & 0x80000000u)
            return -EBUSY;
        swr(nullptr, route, kBank);
        if (srd(nullptr, route) != kBank)
            return -EIO;
        swr(nullptr, match, 0x80000000u | kSid);
    }
    if (srd(nullptr, match) != (0x80000000u | kSid) || srd(nullptr, route) != kBank)
        return -EIO;
    IOLog("[ZORN27] bt: DMA sid=%x slot=%u bank=%u\n", kSid, slot, kBank);
    return 0;
}
int resources() {
    if (bt.resources)
        return setupDma(bt.dma_address);
    if (!map(bt.gcc, 0x100000, 0x80000) || !map(bt.uart, 0x00898000, 0x4000) ||
        !map(bt.wrapper, 0x008c0000, 0x2000) || !map(bt.tlmm, 0xf100000, 0x60000) ||
        !map(bt.smmu, 0x15000000, 0xd0000))
        return -ENOMEM;
    const IOOptionBits options = static_cast<IOOptionBits>(kIODirectionInOut) |
                                 static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) |
                                 static_cast<IOOptionBits>(kIOMemoryMapperNone);
    if (!bt.dma)
        bt.dma = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, options, kDmaBytes, 4096);
    if (!bt.dma)
        return -ENOMEM;
    IOByteCount contiguous = 0;
    uint64_t pa = bt.dma->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
    if (!pa || contiguous < kDmaBytes)
        return -EIO;
    int error = setupDma(pa);
    if (error)
        return error;
    bt.dma_address = pa;
    bt.resources = true;
    return 0;
}
int stopEngine() {
    irqMask(nullptr, true);
    uwr(nullptr, 0xe1c, 0);
    if ((urd(nullptr, 0x40) & 0x1001) || (urd(nullptr, 0xe40) & 3)) {
        uwr(nullptr, 0x604, 2);
        uwr(nullptr, 0x634, 2);
        unsigned i = 0;
        for (; i < 1000 && (urd(nullptr, 0x40) & 0x1001); i++)
            IODelay(1);
        if (i == 1000)
            return -ETIMEDOUT;
        uwr(nullptr, 0xc58, 1);
        uwr(nullptr, 0xd58, 1);
        for (i = 0; i < 1000 && (urd(nullptr, 0xe40) & 3); i++)
            IODelay(1);
        if (i == 1000)
            return -ETIMEDOUT;
    }
    uwr(nullptr, 0x618, UINT32_MAX);
    uwr(nullptr, 0x648, UINT32_MAX);
    uwr(nullptr, 0xc44, UINT32_MAX);
    uwr(nullptr, 0xd44, UINT32_MAX);
    bt.geni.state = QBT_GENI_OFF;
    bt.geni.rx_busy = bt.geni.tx_busy = false;
    return 0;
}
int prepareEngine() {
    uint8_t *bytes = static_cast<uint8_t *>(bt.dma->getBytesNoCopy());
    struct qbt_dma_buffer tx = {bytes, bt.dma_address, QBT_GENI_TX_SIZE}, rx[QBT_GENI_RX_COUNT];
    for (unsigned i = 0; i < QBT_GENI_RX_COUNT; i++)
        rx[i] = {bytes + 4096 + i * QBT_GENI_RX_SIZE, bt.dma_address + 4096 + i * QBT_GENI_RX_SIZE,
                 QBT_GENI_RX_SIZE};
    struct qbt_geni_ops ops = {nullptr, urd, uwr, dmaBarrier, dmaSync, nowNs, irqMask, wake, rxBytes};
    int e = qbt_geni_prepare(&bt.geni, &ops, &tx, rx);
    if (e)
        return e;
    zorn_bt_stats[0] = 5;
    uint32_t hz;
    e = source(115200, &hz);
    if (e)
        return e;
    e = qbt_geni_set_rate(&bt.geni, 115200, hz, 16);
    if (e)
        return e;
    return 0;
}
int powerOn() {
    if (bt.powered)
        return 0;
    if (native_gpu_addon_stage < 1)
        return -EAGAIN;
    zorn_bt_stats[4] = 0;
    zorn_bt_stats[5] = 0;
    zorn_bt_stats[0] = 1;
    int e = resources();
    if (e)
        return e;
    zorn_bt_stats[0] = 2;
    e = zorn_wcn_power_get(ZORN_WCN_BT);
    if (e)
        return -e;
    bt.powered = true;
    bt.gated = true;
    zorn_bt_stats[0] = 3;
    /* The controller leaves reset with RTS low: UART function only after it has settled. */
    // Live pineapple pinctrl: 2 mA, CTS floating, RTS down, TX up, RX down until active.
    pin(24, 0);
    pin(25, 1);
    pin(26, 3);
    pin(kRx, 1);
    pin(kSwCtrl, 1u);
    pin(kBtEnable, kBtEnableCfg, 0);
    IOSleep(100);
    gwr(nullptr, 0x52020, grd(nullptr, 0x52020) | 1u);
    for (unsigned i = 0; i < 1000 && !(grd(nullptr, 0) & (1u << 31)); i++)
        IODelay(1);
    if (!(grd(nullptr, 0) & (1u << 31)) || !serialClock(true))
        return -EIO;
    bt.gated = false;
    zorn_bt_stats[0] = 4;
    if (bt.wrapper.va[1] < 0x20050000)
        return -ENOTSUP;
    if (((urd(nullptr, 0x68) >> 8) & 255) != 2)
        return -ENXIO;
    e = stopEngine();
    if (e)
        return e;
    e = prepareEngine();
    if (e)
        return e;
    if (!bt.serial_irq) {
        e = armcpu_spi_attach(kIntid, false, serialIrq, nullptr, nullptr, nullptr);
        if (e)
            return -EIO;
        bt.serial_irq = true;
        irqMask(nullptr, true);
    }
    if (!bt.wake_irq) {
        e = armcpu_spi_share(240, rxIrq, nullptr);
        if (e)
            return -EIO;
        bt.wake_irq = true;
    }
    pin(kBtEnable, kBtEnableCfg, 1);
    IOSleep(60);
    constexpr uint32_t mux = 1u << 2;
    pin(24, mux);
    pin(25, mux | 1u);
    pin(26, mux | 3u);
    disarmRxWake();
    e = qbt_geni_start(&bt.geni);
    if (e)
        return e;
    zorn_bt_stats[0] = 6;
    rxCount = {};
    txCount = {};
    bt.firmwareMask = 0;
    zorn_bt_stats[4] = 0;
    return qbt_boot(bt.core, 3200000, bt.address);
}
int powerOff() {
    if (!bt.powered)
        return 0;
    qbt_set_service(bt.core, false);
    bt.service = false;
    int e = 0;
    if (bt.geni.state != QBT_GENI_OFF) {
        if (bt.gated) {
            int resumed = clockVote(nullptr, true);
            if (!e)
                e = resumed;
        }
        if (bt.clocked) {
            int shutdown = qbt_shutdown(bt.core);
            if (!e)
                e = shutdown;
        }
    }
    if (bt.clocked && bt.geni.state != QBT_GENI_OFF) {
        int stopped = quiesce();
        if (!e)
            e = stopped;
    }
    irqMask(nullptr, true);
    disarmRxWake();
    pin(kBtEnable, kBtEnableCfg, 0);
    IOSleep(100);
    int retired = bt.clocked ? stopEngine() : 0;
    if (!e)
        e = retired;
    if (!retired && bt.clocked)
        bt.gated = serialClock(false);
    pin(kRx, 1u);
    bt.powered = false;
    __atomic_store_n(&bt.rx_wake, 0u, __ATOMIC_RELEASE);
    int released = zorn_wcn_power_put(ZORN_WCN_BT);
    if (!e)
        e = -released;
    return e;
}
int requestPower(void *, bool enabled) {
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&bt.power_request, &expected, enabled ? 1u : 2u, false, __ATOMIC_ACQ_REL,
                                     __ATOMIC_ACQUIRE))
        return EBUSY;
    wake(nullptr);
    return 0;
}
void powerResult(bool enabled, int error) {
    struct qbt_info info;
    qbt_get_info(bt.core, &info);
    zorn_bt_stats[1] = error;
    zorn_bt_stats[5] = enabled && !error && info.state == 2;
    zorn_bt_stats[6] = info.baud;
    zorn_bt_stats[7] = zorn_wcn_power_owners();
    if (!error)
        zorn_bt_stats[0] = enabled ? 7 : 8;
    else if (!enabled)
        zorn_bt_stats[0] = 9;
    qbt_transport_power_result(enabled, error < 0 ? -error : error, info.firmware, info.baud);
    IOLog("[ZORN27] bt: power=%u result=%d baud=%u\n", enabled, error, info.baud);
    if (error && bt.geni.error)
        IOLog("[ZORN27] bt: uart error=%d irq=%x/%x/%x/%x\n", bt.geni.error, bt.geni.fault_irq[0],
              bt.geni.fault_irq[1], bt.geni.fault_irq[2], bt.geni.fault_irq[3]);
}

void fail(int error) {
    zorn_bt_stats[1] = error;
    IOLog("[ZORN27] bt: stage=%d error=%d\n", zorn_bt_stats[0], error);
}
void worker(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "bluetooth");
    struct qbt_platform ops = {nullptr,  allocate,    release,   nowNs,  writeUart, drained,
                               setRate,  flow,        clockVote, pump,   waitUntil, nativeRx,
                               firmware, firmwarePut, log,       nullptr};
    if (!address()) {
        fail(-ENOENT);
        thread_terminate(current_thread());
        return;
    }
    bt.core = qbt_create(&ops);
    if (!bt.core) {
        fail(-ENOMEM);
        thread_terminate(current_thread());
        return;
    }
    struct qbt_transport_ops transport = {nullptr, wake, requestPower};
    int e = qbt_transport_init(&transport);
    if (e) {
        fail(e);
        thread_terminate(current_thread());
        return;
    }
    uint64_t timeout = nowNs(nullptr) + 60000000000ULL;
    while (native_gpu_addon_stage < 1 && nowNs(nullptr) < timeout)
        IOSleep(20);

    /* Wi-Fi settles WLAN_EN and the shared supplies first; its failure stage is negative. */
    unsigned wifi = 0;
    PE_parse_boot_argn("wifi", &wifi, sizeof(wifi));
    if (wifi >= 1) {
        uint64_t end = nowNs(nullptr) + 15000000000ULL;
        while (nowNs(nullptr) < end) {
            int32_t stage = (int32_t)zorn_wifi27_stats[0];
            if (stage < 0 || stage >= 17)
                break;
            waitUntil(nullptr, nowNs(nullptr) + 10000000ULL);
        }
    }
    e = native_gpu_addon_stage < 1 ? -ETIMEDOUT : powerOn();
    if (e)
        (void)powerOff();
    powerResult(true, e);
    uint64_t health = nowNs(nullptr) + 1000000000ULL, closeAt = 0;
    for (;;) {
        uint32_t command = __atomic_exchange_n(&bt.power_request, 0u, __ATOMIC_ACQ_REL);
        if (command) {
            e = command == 1 ? powerOn() : powerOff();
            if (e && command == 1)
                (void)powerOff();
            powerResult(command == 1, e);
        }
        if (bt.powered) {
            pump(nullptr);
            bool active = qbt_transport_active();
            if (active != bt.service) {
                qbt_set_service(bt.core, active);
                bt.service = active;
                closeAt = active ? 0 : nowNs(nullptr) + 500000000ULL;
            }
            uint8_t tx[2048];
            size_t room = qbt_transmit_capacity(bt.core);
            if (room > sizeof(tx))
                room = sizeof(tx);
            if (room) {
                uint32_t n = qbt_transport_tx_take(tx, (uint32_t)room);
                if (n && qbt_transmit(bt.core, tx, n))
                    qbt_fail(bt.core, -EIO);
            }
            qbt_step(bt.core);
            struct qbt_info info;
            qbt_get_info(bt.core, &info);
            if (info.state == 3 || bt.geni.state == QBT_GENI_FAILED ||
                (closeAt && nowNs(nullptr) >= closeAt)) {
                int error = info.state == 3 ? info.error : bt.geni.error;
                (void)powerOff();
                powerResult(false, error);
                closeAt = 0;
            }
        }
        uint64_t t = nowNs(nullptr);
        if (t >= health) {
            zorn_bt_stats[7] = zorn_wcn_power_owners();
            health = t + 1000000000ULL;
        }
        uint64_t deadline = bt.powered ? qbt_deadline(bt.core) : UINT64_MAX;
        uint64_t geni = bt.powered && !bt.gated ? qbt_geni_deadline(&bt.geni) : UINT64_MAX;
        if (geni < deadline)
            deadline = geni;
        if (health < deadline)
            deadline = health;
        if (closeAt && closeAt < deadline)
            deadline = closeAt;
        if (!deadline) {
            thread_yield_to_preemption();
            continue;
        }
        waitUntil(nullptr, deadline);
    }
}

} // namespace
extern "C" void zorn_bt_probe27(void) {
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("bt", &enabled, sizeof(enabled)) || enabled != 1)
        return;
    if (__atomic_exchange_n(&bt.started, 1u, __ATOMIC_ACQ_REL))
        return;
    zorn_bt_stats[0] = 1;
    IOLog("[ZORN27] bt: starting WCN7850 QUP2 SE6\n");
    PE_parse_boot_argn("log-bluetooth", &bt.log, sizeof(bt.log));
    thread_t thread = nullptr;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS)
        thread_deallocate(thread);
    else
        fail(-ENOMEM);
}
