/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisVidcReset26.h"
#include "../video/board/ZornIrisResources.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>

namespace {
// MiCode gcc-pineapple.c, videocc-pineapple.c; all four use bit 2.
struct ResetLine { bool gcc; uint32_t offset; };
constexpr ResetLine lines[] = {{true,0x32018}, {false,0x8124}, {false,0x8064}, {false,0x80b8}};
constexpr uint32_t resetMask = 1u << 2;
bool normalContext()
{
    return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();
}
}

bool IrisVidcReset26::bind(volatile void *gcc, size_t gccBytes, uint32_t wordOrigin,
    IOMemoryMap &video, IORecursiveLock &startup, IORecursiveLock &prepare, IOSimpleLock &enable)
{
    const uintptr_t gccBase = reinterpret_cast<uintptr_t>(gcc);
    const uintptr_t videoBase = video.getVirtualAddress();
    if (enable_ || !normalContext() || !IORecursiveLockHaveLock(&startup) || !IORecursiveLockHaveLock(&prepare) ||
        !gccBase || (gccBase & 3u) || wordOrigin || gccBytes < 0x3201cu || gccBase > UINTPTR_MAX - 0x3201bu ||
        !videoBase || (videoBase & 3u) || videoBase > UINTPTR_MAX - (ZORN_IRIS_VIDEOCC_BYTES - 1) ||
        video.getLength() != ZORN_IRIS_VIDEOCC_BYTES || video.getPhysicalAddress() != ZORN_IRIS_VIDEOCC_BASE ||
        (video.getMapOptions() & kIOMapCacheMask) != kIOMapInhibitCache)
        return false;
    gcc_ = gcc;
    video_ = reinterpret_cast<volatile void *>(videoBase);
    startup_ = &startup;
    prepare_ = &prepare;
    enable_ = &enable;
    return true;
}

bool IrisVidcReset26::locked() const
{
    return enable_ && normalContext() && IORecursiveLockHaveLock(startup_) && IORecursiveLockHaveLock(prepare_);
}

bool IrisVidcReset26::acquireXo(const OSObject &owner)
{
    if (!locked() || xoOwner_) return false;
    xoOwner_ = &owner;
    return true;
}

bool IrisVidcReset26::releaseXo(const OSObject &owner)
{
    if (!locked() || xoOwner_ != &owner || xoNeedsDeassert_) return false;
    xoOwner_ = nullptr;
    return true;
}

bool IrisVidcReset26::set(Line line, bool asserted, const OSObject *xoOwner)
{
    const auto index = static_cast<unsigned>(line);
    if (index >= sizeof(lines)/sizeof(lines[0]) || !locked() ||
        (line == Line::Xo && (!xoOwner || xoOwner_ != xoOwner)))
        return false;
    const auto &reg = lines[index];
    auto *base = reg.gcc ? gcc_ : video_;
    // Serialize RMW with native CCF enable/disable on this same CBCR.
    const auto irq = IOSimpleLockLockDisableInterrupt(enable_);
    const uint32_t old = OSReadLittleInt32(base, reg.offset);
    OSSynchronizeIO();
    const uint32_t next = asserted ? (old | resetMask) : (old & ~resetMask);
    if (next != old) {
        OSWriteLittleInt32(base, reg.offset, next);
        OSSynchronizeIO();
    }
    const bool applied = (OSReadLittleInt32(base, reg.offset) & resetMask) == (next & resetMask);
    OSSynchronizeIO();
    IOSimpleLockUnlockEnableInterrupt(enable_, irq);
    if (line == Line::Xo) xoNeedsDeassert_ = asserted || !applied;
    return applied;
}

bool IrisVidcReset26::pulse(Line line, const OSObject *xoOwner)
{
    if (!set(line, true, xoOwner)) return false;
    // qcom_reset: all four reset_map entries use the default 1 us pulse.
    IODelay(1);
    return set(line, false, xoOwner);
}
