#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

constexpr size_t HHR_BYTES = 32768;
constexpr size_t boardRingOffset = 0xc0000;
constexpr unsigned FHG_GPU_POOL_SLOT = 0;

struct NativeAdrenoMemory {
    size_t offset = 0, bytes = 0;
    unsigned calls = 0;
    int status = 0;
    int publishForDevice(size_t begin, size_t length, bool writes) {
        assert(writes);
        offset = begin;
        bytes = length;
        ++calls;
        return status;
    }
};

struct BoardMemory {
    NativeAdrenoMemory pool;
    const NativeAdrenoMemory &bo(unsigned slot) const {
        assert(slot == FHG_GPU_POOL_SLOT);
        return pool;
    }
};

struct Storage {
    alignas(4096) std::array<uint32_t, HHR_BYTES / 4 + 1024> ring{};
    void *ringCpu = ring.data();
    size_t ringOffset = boardRingOffset;
    int publishRaw = 0;
    BoardMemory memory;
};

struct ZornGen7HostRing26 {
    Storage *storage_;
    bool healthy = true, guarded = false;
    unsigned barriers = 0;
    bool bootstrapHealthy() const { return healthy; }
    static bool guard(void *p) { return static_cast<ZornGen7HostRing26 *>(p)->guarded; }
    static int nativePublish(void *, const volatile uint32_t *, size_t);
    static int nativeBarrier(void *);
};

#include "native-publish.inc"

int main() {
    Storage s;
    ZornGen7HostRing26 owner{&s};
    auto &pool = s.memory.pool;
    auto *ring = s.ring.data();
    assert(!owner.nativePublish(&owner, ring, HHR_BYTES));
    assert(pool.calls == 1 && pool.offset == boardRingOffset && pool.bytes == HHR_BYTES);
    assert(owner.barriers == BASELINE);
    assert(!owner.nativeBarrier(&owner));
    assert(owner.barriers == 1u + BASELINE);
    assert(owner.nativePublish(&owner, ring + 1024, 8192));
    assert(owner.nativePublish(&owner, ring, 0));
    assert(owner.nativePublish(&owner, ring, HHR_BYTES + 4096));
    owner.healthy = false;
    assert(owner.nativePublish(&owner, ring, HHR_BYTES));
    owner.healthy = true;
    owner.guarded = true;
    assert(owner.nativePublish(&owner, ring, HHR_BYTES));
    owner.guarded = false;
    assert(pool.calls == 1 && owner.barriers == 1u + BASELINE);
    pool.status = 5;
    assert(owner.nativePublish(&owner, ring, HHR_BYTES) && s.publishRaw == 5);
    assert(pool.calls == 2 && owner.barriers == 2u + BASELINE);
    pool.status = 0;
    assert(!owner.nativePublish(&owner, ring, HHR_BYTES));
    owner.guarded = true;
    assert(owner.nativeBarrier(&owner));
    assert(pool.calls == 3 && owner.barriers == 3u + BASELINE);
}
