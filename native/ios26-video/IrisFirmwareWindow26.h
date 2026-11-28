/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef IRIS_FIRMWARE_WINDOW26_H
#define IRIS_FIRMWARE_WINDOW26_H
#include <IOKit/IOTypes.h>
#include "../video/IrisFirmwareImage.h"
class IOMemoryDescriptor;
class IOMemoryMap;

/* One retained board-owner member. Caller must establish the VPU's real
 * inactive/power state before calling open; a CPU lease is not that proof.
 * No destructor cleanup: the fixed reserved region is never VM-owned RAM.
 * Keep this member and descriptor through authentication/runtime/uncertainty.
 * This initial one-shot loader does not implement shutdown/reload yet. */
class IrisFirmwareWindow26 final {
    IOMemoryDescriptor *descriptor_ = nullptr;
    IOMemoryMap *map_ = nullptr;
    bool attempted_ = false, opened_ = false, copyAttempted_ = false, sealed_ = false;
public:
    IrisFirmwareWindow26() = default;
    IrisFirmwareWindow26(const IrisFirmwareWindow26 &) = delete;
    IrisFirmwareWindow26 &operator=(const IrisFirmwareWindow26 &) = delete;
    IOReturn open();
    /* After successful PAS_INIT_IMAGE and relocatable MEM_SETUP. Stops all
     * CPU access before the caller can issue AUTH_AND_RESET. No readback after
     * authentication, no retry after partial copy/unmap/lease failure. */
    IOReturn copyAndSeal(const IrisFirmwareImage &image);
    bool sealed() const { return sealed_; }
};
#endif
