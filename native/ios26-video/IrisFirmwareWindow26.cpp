// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "IrisFirmwareWindow26.h"
#include "../video/board/ZornIrisResources.h"
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>

extern "C" IOReturn zorn26_iris_acquire_cpu_window(IOMemoryDescriptor *);
extern "C" bool zorn26_iris_cpu_window_held(IOMemoryDescriptor *);
extern "C" IOReturn zorn26_iris_seal_cpu_window(IOMemoryDescriptor *);
static bool normalContext()
{ return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled(); }

IOReturn IrisFirmwareWindow26::open()
{
    if (attempted_ || !normalContext()) return kIOReturnNotReady;
    attempted_ = true;
    descriptor_ = IOMemoryDescriptor::withPhysicalAddress(ZORN_IRIS_FIRMWARE_BASE,
        ZORN_IRIS_FIRMWARE_BYTES, kIODirectionInOut | kIOMemoryMapperNone);
    if (!descriptor_) return kIOReturnNoMemory;
    IOReturn status = zorn26_iris_acquire_cpu_window(descriptor_);
    if (status) { descriptor_->release(); descriptor_ = nullptr; return status; }
    map_ = descriptor_->createMappingInTask(kernel_task, 0,
        kIOMapAnywhere | kIOMapWriteCombineCache, 0, ZORN_IRIS_FIRMWARE_BYTES);
    if (!map_ || !map_->getVirtualAddress() || map_->getPhysicalAddress() != ZORN_IRIS_FIRMWARE_BASE ||
        map_->getLength() != ZORN_IRIS_FIRMWARE_BYTES ||
        map_->getVirtualAddress() > UINTPTR_MAX - ZORN_IRIS_FIRMWARE_BYTES)
        return kIOReturnNotReady;
    opened_ = zorn26_iris_cpu_window_held(descriptor_);
    return opened_ ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn IrisFirmwareWindow26::copyAndSeal(const IrisFirmwareImage &image)
{
    if (!normalContext() || !opened_ || copyAttempted_ || !map_ || sealed_ || !image.ready ||
        image.region_base != ZORN_IRIS_FIRMWARE_BASE || image.region_bytes != ZORN_IRIS_FIRMWARE_BYTES ||
        !zorn26_iris_cpu_window_held(descriptor_)) return kIOReturnNotReady;
    copyAttempted_ = true;
    const int copied = iris_firmware_copy(&image,
        reinterpret_cast<void *>(map_->getVirtualAddress()), ZORN_IRIS_FIRMWARE_BYTES);
    if (copied) return kIOReturnBadArgument;
    /* WC writes are published before removing the sole private CPU mapping. */
    __asm__ volatile("dsb sy" ::: "memory");
    const IOReturn unmapped = map_->unmap();
    if (unmapped) return unmapped;
    map_->release(); map_ = nullptr; opened_ = false;
    const IOReturn status = zorn26_iris_seal_cpu_window(descriptor_);
    if (!status) sealed_ = true;
    return status;
}
