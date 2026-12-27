// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "GpuPowerBoard.h"

// Read the board's always-on GCC first. The original pineapple GCC enables
// GPU_CFG_AHB before its GPUCC driver accesses the GPU clock controller.
struct PadA750Clocks {
    int status;
    uint32_t cfg, memnoc, dvm, cx, cxHardware, gx, ahb, smmuVote, gmu;
};
static PadA750Clocks padA750Clocks;
static constexpr uint64_t kPadA750GpuCc = 0x03d90000;
static constexpr uint64_t kPadA750GpuCcBytes = 0x9800;
static constexpr unsigned kPadA750CxControl = 0x9108;
static constexpr unsigned kPadA750CxHardware = 0x9168;

struct PadA750ClockWindows {
    uintptr_t cc, gcc;
};

static uintptr_t padA750ClockRegister(void *cookie, unsigned window, uint32_t offset)
{
    const auto &maps = *static_cast<const PadA750ClockWindows *>(cookie);
    if (window == GPB_WIN_GPUCC && maps.cc && offset <= kPadA750GpuCcBytes - sizeof(uint32_t))
        return maps.cc + offset;
    if (window == GPB_WIN_GCC_GPU && maps.gcc && offset <= 0x1000 - sizeof(uint32_t))
        return maps.gcc + offset;
    return 0;
}

static gpb_io padA750ClockIo(PadA750ClockWindows &windows)
{
    gpb_io io{};
    io.cookie = &windows;
    io.read32 = [](void *cookie, unsigned window, uint32_t offset, uint32_t *value) {
        const uintptr_t address = padA750ClockRegister(cookie, window, offset);
        if (!address)
            return 1;
        *value = read32(address, 0);
        return *value == UINT32_MAX ? 1 : 0;
    };
    io.write32 = [](void *cookie, unsigned window, uint32_t offset, uint32_t value) {
        const uintptr_t address = padA750ClockRegister(cookie, window, offset);
        if (!address)
            return 1;
        write32(address, 0, value);
        return 0;
    };
    io.delay_us = [](void *, unsigned us) { IODelay(us); };
    return io;
}

static OSSharedPtr<IOMemoryMap> padMapA750Mmio(uint64_t physical, uint64_t length, bool writable = false)
{
    OSSharedPtr<IOMemoryDescriptor> descriptor(
        IOMemoryDescriptor::withPhysicalAddress(physical, length,
            writable ? kIODirectionInOut : kIODirectionIn), OSNoRetain);
    const auto options = kIOMapInhibitCache | (writable ? 0 : kIOMapReadOnly);
    return OSSharedPtr<IOMemoryMap>(descriptor ? descriptor->map(options) : nullptr, OSNoRetain);
}

static void padReadA750Clocks()
{
    constexpr uint64_t kGccGpuBranches = 0x00171000;
    constexpr uint32_t kCfgAhbEnable = 1;

    auto gcc = padMapA750Mmio(kGccGpuBranches, 0x1000);
    if (!gcc) {
        __atomic_store_n(&padA750Clocks.status, -1, __ATOMIC_RELEASE);
        return;
    }

    const uintptr_t gccBase = gcc->getVirtualAddress();
    padA750Clocks.cfg = read32(gccBase, 0x04);
    padA750Clocks.memnoc = read32(gccBase, 0x10);
    padA750Clocks.dvm = read32(gccBase, 0x18);
    if (!(padA750Clocks.cfg & kCfgAhbEnable) || padA750Clocks.cfg == UINT32_MAX) {
        __atomic_store_n(&padA750Clocks.status, 2, __ATOMIC_RELEASE);
        return;
    }

    auto cc = padMapA750Mmio(kPadA750GpuCc, kPadA750GpuCcBytes);
    if (!cc) {
        __atomic_store_n(&padA750Clocks.status, -2, __ATOMIC_RELEASE);
        return;
    }
    const uintptr_t ccBase = cc->getVirtualAddress();
    // The captured OPD2404 FDT places CX hardware state at 0x03d99168.
    padA750Clocks.cx = read32(ccBase, kPadA750CxControl);
    padA750Clocks.cxHardware = read32(ccBase, kPadA750CxHardware);
    padA750Clocks.gx = read32(ccBase, 0x905c);
    padA750Clocks.ahb = read32(ccBase, 0x911c);
    padA750Clocks.smmuVote = read32(ccBase, 0x7000);
    padA750Clocks.gmu = read32(ccBase, 0x913c);
    __atomic_store_n(&padA750Clocks.status, 3, __ATOMIC_RELEASE);
}
