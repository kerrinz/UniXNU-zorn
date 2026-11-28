// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside IOMemoryDescriptor.cpp. Reuse the K80 ZAP lease mechanism
// with an independent video reservation and the existing gIOMemoryLock.
#include "ZornIrisResources.h"
static IOMemoryDescriptor *zornIrisOwner;
static bool zornIrisForeignSeen, zornIrisRawForeignSeen, zornIrisSealed;

static bool zornIrisOverlap(uint64_t base, uint64_t bytes)
{
    return bytes && (base > UINT64_MAX - bytes ||
        (base < ZORN_IRIS_FIRMWARE_BASE + ZORN_IRIS_FIRMWARE_BYTES &&
         ZORN_IRIS_FIRMWARE_BASE < base + bytes));
}
extern "C" bool zorn26_iris_raw_map_allowed(uint64_t base, uint64_t bytes)
{
    if (!zornIrisOverlap(base, bytes)) return true;
    __atomic_store_n(&zornIrisRawForeignSeen, true, __ATOMIC_RELEASE);
    return false;
}
static bool zornIrisOutsideManaged()
{
    const uint64_t base = gPhysBase, bytes = real_phys_size;
    return PAGE_SIZE == 16384 && bytes && base <= UINT64_MAX - bytes &&
        (base + bytes <= ZORN_IRIS_FIRMWARE_BASE ||
         base >= ZORN_IRIS_FIRMWARE_BASE + ZORN_IRIS_FIRMWARE_BYTES);
}
static bool zornIrisMapRangeAllowed(IOMemoryDescriptor *descriptor, uint64_t base, uint64_t bytes)
{
    if (!zornIrisOverlap(base, bytes)) return true;
    LOCK;
    bool allowed = true;
    if (!zornIrisOwner) zornIrisForeignSeen = true;
    else allowed = descriptor == zornIrisOwner && !zornIrisSealed &&
        !__atomic_load_n(&zornIrisRawForeignSeen, __ATOMIC_ACQUIRE) &&
        base >= ZORN_IRIS_FIRMWARE_BASE && bytes <= ZORN_IRIS_FIRMWARE_BYTES &&
        base - ZORN_IRIS_FIRMWARE_BASE <= ZORN_IRIS_FIRMWARE_BYTES - bytes;
    UNLOCK;
    return allowed;
}
static bool zornIrisPhysicalMappingAllowed(IOMemoryDescriptor *descriptor, uint64_t offset, uint64_t bytes)
{
    if (offset > descriptor->getLength() || bytes > descriptor->getLength() - offset) return false;
    while (bytes) {
        IOByteCount span = 0;
        const uint64_t physical = descriptor->getPhysicalSegment(offset, &span, kIOMemoryMapperNone);
        if (!physical || !span) return false;
        if (span > bytes) span = bytes;
        if (!zornIrisMapRangeAllowed(descriptor, physical, span)) return false;
        offset += span; bytes -= span;
    }
    return true;
}
extern "C" IOReturn zorn26_iris_acquire_cpu_window(IOMemoryDescriptor *descriptor)
{
    if (!gIOMemoryLock || !descriptor || descriptor->getLength() != ZORN_IRIS_FIRMWARE_BYTES ||
        !zornIrisOutsideManaged()) return kIOReturnNotReady;
    IOByteCount span = 0;
    if (descriptor->getPhysicalSegment(0, &span, kIOMemoryMapperNone) != ZORN_IRIS_FIRMWARE_BASE ||
        span < ZORN_IRIS_FIRMWARE_BYTES) return kIOReturnBadArgument;
    LOCK;
    const bool ready = !zornIrisOwner && !zornIrisForeignSeen &&
        !__atomic_load_n(&zornIrisRawForeignSeen, __ATOMIC_ACQUIRE);
    if (ready) { descriptor->retain(); zornIrisOwner = descriptor; }
    UNLOCK;
    return ready ? kIOReturnSuccess : kIOReturnExclusiveAccess;
}
extern "C" bool zorn26_iris_cpu_window_held(IOMemoryDescriptor *descriptor)
{
    if (!gIOMemoryLock || !descriptor || !zornIrisOutsideManaged()) return false;
    LOCK;
    const bool held = zornIrisOwner == descriptor && !zornIrisForeignSeen && !zornIrisSealed &&
        !__atomic_load_n(&zornIrisRawForeignSeen, __ATOMIC_ACQUIRE);
    UNLOCK;
    return held;
}
extern "C" IOReturn zorn26_iris_seal_cpu_window(IOMemoryDescriptor *descriptor)
{
    if (!gIOMemoryLock || !descriptor || !zornIrisOutsideManaged()) return kIOReturnNotReady;
    LOCK;
    const bool ready = zornIrisOwner == descriptor && !zornIrisForeignSeen && !zornIrisSealed &&
        !__atomic_load_n(&zornIrisRawForeignSeen, __ATOMIC_ACQUIRE);
    if (ready) zornIrisSealed = true;
    UNLOCK;
    return ready ? kIOReturnSuccess : kIOReturnNotReady;
}
