// SPDX-License-Identifier: BSD-2-Clause-Patent
// Execute the actual IOMemoryDescriptor include under a host descriptor/lock
// fixture. No physical mapping or device execution is supplied by this test.
#include <cassert>
#include <cstdint>
#include <mutex>
#include <thread>
#include <cstdio>
#include "../../video/board/ZornIrisResources.h"
using IOReturn = int;
using IOByteCount = uint64_t;
enum { kIOReturnSuccess, kIOReturnNotReady, kIOReturnBadArgument, kIOReturnExclusiveAccess };
static constexpr unsigned kIOMemoryMapperNone = 0;
static constexpr unsigned PAGE_SIZE = 16384;
static unsigned long gPhysBase = 0x100000000, real_phys_size = 0x200000000;
static std::recursive_mutex lock;
static auto *gIOMemoryLock = &lock;
#define LOCK gIOMemoryLock->lock()
#define UNLOCK gIOMemoryLock->unlock()
struct IOMemoryDescriptor {
    uint64_t base = ZORN_IRIS_FIRMWARE_BASE, bytes = ZORN_IRIS_FIRMWARE_BYTES;
    uint64_t segment = ZORN_IRIS_FIRMWARE_BYTES;
    unsigned retained = 0;
    uint64_t getLength() const { return bytes; }
    uint64_t getPhysicalSegment(uint64_t offset, IOByteCount *span, unsigned) const {
        if (offset >= bytes) { *span = 0; return 0; }
        *span = segment < bytes - offset ? segment : bytes - offset;
        return base + offset;
    }
    void retain() { ++retained; }
};
#include "../ZornIrisWindowLease26.inc"

static void fixtureBoot()
{
    zornIrisOwner = nullptr;
    zornIrisForeignSeen = zornIrisSealed = false;
    __atomic_store_n(&zornIrisRawForeignSeen, false, __ATOMIC_RELEASE);
    gIOMemoryLock = &lock; gPhysBase = 0x100000000; real_phys_size = 0x200000000;
}
int main()
{
    IOMemoryDescriptor owner, foreign;
    assert(!zornIrisOverlap(ZORN_IRIS_FIRMWARE_BASE - 16384, 16384));
    assert(!zornIrisOverlap(ZORN_IRIS_FIRMWARE_BASE + ZORN_IRIS_FIRMWARE_BYTES, 16384));
    assert(zornIrisOverlap(UINT64_MAX - 10, 20));
    for (uint64_t base : {UINT64_C(0x80000000), ZORN_IRIS_FIRMWARE_BASE}) {
        fixtureBoot(); gPhysBase = base;
        assert(zorn26_iris_acquire_cpu_window(&owner) == kIOReturnNotReady);
        assert(!owner.retained);
    }
    fixtureBoot(); real_phys_size = 0;
    assert(zorn26_iris_acquire_cpu_window(&owner) == kIOReturnNotReady);
    fixtureBoot(); gPhysBase = UINT64_MAX - 100;
    assert(zorn26_iris_acquire_cpu_window(&owner) == kIOReturnNotReady);
    fixtureBoot(); gIOMemoryLock = nullptr;
    assert(zorn26_iris_acquire_cpu_window(&owner) == kIOReturnNotReady);
    fixtureBoot(); foreign.segment = 16384;
    assert(zorn26_iris_acquire_cpu_window(&foreign) == kIOReturnBadArgument);
    fixtureBoot(); foreign = {}; foreign.base += 16384;
    assert(zorn26_iris_acquire_cpu_window(&foreign) == kIOReturnBadArgument);
    fixtureBoot(); foreign = {};
    assert(zornIrisMapRangeAllowed(&foreign, foreign.base, foreign.bytes));
    assert(zorn26_iris_acquire_cpu_window(&owner) == kIOReturnExclusiveAccess);
    fixtureBoot(); assert(!zorn26_iris_raw_map_allowed(owner.base, owner.bytes));
    assert(zorn26_iris_acquire_cpu_window(&owner) == kIOReturnExclusiveAccess);
    fixtureBoot(); assert(!zorn26_iris_acquire_cpu_window(&owner));
    assert(owner.retained == 1 && zorn26_iris_cpu_window_held(&owner));
    assert(zorn26_iris_acquire_cpu_window(&owner) == kIOReturnExclusiveAccess);
    assert(zornIrisPhysicalMappingAllowed(&owner, 0, owner.bytes));
    assert(!zornIrisPhysicalMappingAllowed(&owner, 1, owner.bytes));
    assert(!zornIrisPhysicalMappingAllowed(&owner, UINT64_MAX, 1));
    assert(!zornIrisMapRangeAllowed(&owner, owner.base - 16384, owner.bytes));
    assert(!zornIrisPhysicalMappingAllowed(&foreign, 0, foreign.bytes));
    /* Locking arbitrates a real host-thread race; it does not emulate XNU. */
    std::thread other([&] {
        for (unsigned i = 0; i < 1000; ++i)
            assert(!zornIrisPhysicalMappingAllowed(&foreign, 0, foreign.bytes));
    });
    assert(!zorn26_iris_seal_cpu_window(&owner)); other.join();
    assert(!zorn26_iris_cpu_window_held(&owner));
    assert(!zornIrisPhysicalMappingAllowed(&owner, 0, owner.bytes));
    assert(zorn26_iris_seal_cpu_window(&owner) == kIOReturnNotReady);
    fixtureBoot(); assert(!zorn26_iris_acquire_cpu_window(&owner));
    assert(!zorn26_iris_raw_map_allowed(owner.base, 16384));
    assert(!zorn26_iris_cpu_window_held(&owner));
    assert(zorn26_iris_seal_cpu_window(&owner) == kIOReturnNotReady);
    assert(!zornIrisPhysicalMappingAllowed(&owner, 0, owner.bytes));
    puts("passed: actual lease range/managed-memory checks, foreign aliases, raw-map refusal, locking and sealed mapping refusal");
}
