/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOLocks.h>
#include <stdint.h>
#include <IOKit/IOMemoryDescriptor.h>
class ZornGen7DarwinBoardOwner;

// The VIDC consumer's four named lines on zorn. The board owns both maps.
// Calls require the startup and clock-prepare locks, powered controllers, and
// a VPU lifecycle step that permits reset. Binding performs no MMIO.
class IrisVidcReset26 final {
    friend class ZornGen7DarwinBoardOwner;
    enum class Line { Axi, Xo, Mvs0c, Mvs0 };
    bool bind(volatile void *gcc, size_t gccBytes, uint32_t wordOrigin,
        IOMemoryMap &video, IORecursiveLock &startup, IORecursiveLock &prepare, IOSimpleLock &enable);
    bool acquireXo(const OSObject &owner);
    bool releaseXo(const OSObject &owner);
    bool set(Line line, bool asserted, const OSObject *xoOwner = nullptr);
    bool pulse(Line line, const OSObject *xoOwner = nullptr);
    bool locked() const;
    bool xoNeedsDeassert_ = false;
    const OSObject *xoOwner_ = nullptr;
    volatile void *gcc_ = nullptr;
    volatile void *video_ = nullptr;
    IORecursiveLock *startup_ = nullptr;
    IORecursiveLock *prepare_ = nullptr;
    IOSimpleLock *enable_ = nullptr;
};
