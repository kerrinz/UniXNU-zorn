#include "NativeAdrenoRing.h"
#include <IOKit/IOLib.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdint>

constexpr size_t ringBytes = 32768;
constexpr uint32_t ringWords = ringBytes / sizeof(uint32_t);
constexpr size_t pageBytes = 4096;
constexpr uint64_t ringIova = 0x800000, fenceIova = 0x9100;

struct Device {
    std::array<uint32_t, ringWords> cpu{}, published{};
    std::array<uint32_t, 16> fence{};
    std::array<size_t, 2> offsets{}, lengths{};
    uint32_t head, tail, readPointer;
    unsigned count = 0, barriers = 0, writes = 0, fail = 0;

    explicit Device(uint32_t start) : head(start), tail(start), readPointer(start) {}
    static int read(void *cookie, uint32_t reg, uint32_t *value) {
        auto &d = *static_cast<Device *>(cookie);
        switch (reg) {
        case 0x800: *value = ringIova; break;
        case 0x804: *value = fenceIova; break;
        case 0xa98: *value = fenceIova + 8; break;
        case 0x802: *value = 12 | (2 << 8); break;
        case 0x806: *value = d.readPointer; break;
        case 0x807: *value = d.tail; break;
        case 0x808: *value = 1; break;
        case 0x801: case 0x805: case 0xa99: *value = 0; break;
        default: assert(false);
        }
        return 0;
    }
    static int write(void *cookie, uint32_t reg, uint32_t value) {
        auto &d = *static_cast<Device *>(cookie);
        assert(reg == 0x807 && d.count && d.barriers == 1 && !d.writes);
        ++d.writes;
        for (uint32_t at = d.head; at != value; at = (at + 1) % ringWords)
            assert(d.published[at] == d.cpu[at]);
        d.tail = value;
        return 0;
    }
    static int barrier(void *cookie) {
        auto &d = *static_cast<Device *>(cookie);
        assert(d.count && !d.barriers && !d.writes);
        ++d.barriers;
        return 0;
    }
    static int publish(void *cookie, const volatile uint32_t *words, size_t bytes) {
        auto &d = *static_cast<Device *>(cookie);
        assert(d.count < 2 && !d.barriers && !d.writes && words >= d.cpu.data());
        size_t offset = (words - d.cpu.data()) * sizeof(*words);
        assert(bytes && !((offset | bytes) & (pageBytes - 1)) && offset + bytes <= ringBytes);
        d.offsets[d.count] = offset;
        d.lengths[d.count++] = bytes;
        if (d.count == d.fail) return 1;
        std::copy_n(d.cpu.begin() + offset / 4, bytes / 4, d.published.begin() + offset / 4);
        return 0;
    }
    static int acquire(void *cookie, volatile uint32_t *words, size_t bytes) {
        auto &d = *static_cast<Device *>(cookie);
        assert(words == d.fence.data() && bytes == sizeof(d.fence));
        return 0;
    }
    void adopt(NativeAdrenoRing &ring) {
        const NativeAdrenoRingIo io{this, write, read, barrier};
        const NativeAdrenoRingCache cache{this, publish, acquire};
        assert(ring.adoptLive(&io, &cache, cpu.data(), ringBytes, ringIova,
            fence.data(), sizeof(fence), fenceIova, head) == kIOReturnSuccess);
    }
};

uint64_t packetDigest = 14695981039346656037ull;
uint64_t diagnosticReads = 0;
uint32_t noteDiagnosticRead(uint32_t word) { ++diagnosticReads; return word; }
uint64_t comparedReads = 0;

static void successful(uint32_t start, size_t words, bool framed, bool reset, bool alias = false) {
    Device d(start);
    NativeAdrenoRing ring;
    d.adopt(ring);
    if (reset) ring.requestContextReset();
    std::array<uint32_t, 512> payload{};
    for (size_t i = 0; i < words; ++i) payload[i] = 0xf1354935 ^ uint32_t(i);
    if (alias) std::copy_n(payload.begin(), words, d.cpu.begin());
    const auto *input = alias ? d.cpu.data() : payload.data();
    const uint64_t before = diagnosticReads;
    uint32_t fence = 0;
    const auto status = framed ? ring.submitFramed(input, words, &fence) : ring.submit(input, words, &fence);
    assert(status == kIOReturnSuccess && fence == 1 && ring.lastSubmitted() == 1);
    const size_t packetWords = words + (framed ? 42 : 7) + (reset ? 26 : 0);
    assert(d.tail == (start + packetWords) % ringWords);
    assert(d.count == 1 && d.offsets[0] == 0 && d.lengths[0] == ringBytes);
    const uint64_t reads = diagnosticReads - before;
    assert(reads == packetWords - (framed && !alias && !BASELINE ? words : 0));
    const volatile uint32_t *log = native_adreno_ring_log[(native_adreno_ring_log_count - 1) & 3];
    assert(log[0] == fence && log[1] == start && log[2] == d.tail && log[3] == packetWords);
    for (size_t i = 0; i < NativeAdrenoRingLogWords; ++i) {
        const uint32_t packet = i < packetWords ? d.published[(start + i) % ringWords] : 0;
        assert(log[4+i] == packet);
        packetDigest = (packetDigest ^ packet) * 1099511628211ull;
    }
    if (framed && !alias) comparedReads += reads;
    assert(ring.wait(fence, nullptr, 0, nullptr) == NativeAdrenoRingFenceTimeout);
    d.fence[1] = fence;  // Host fixture supplies CP observation after the initial timeout.
    assert(ring.wait(fence, nullptr, 0, nullptr) == NativeAdrenoRingFenceComplete);
    assert(!ring.outstanding() && ring.detach() == kIOReturnSuccess);
}

static void failed(unsigned part) {
    Device d(ringWords - 4);
    NativeAdrenoRing ring;
    d.adopt(ring);
    d.fail = part;
    uint32_t words = 1, fence = UINT32_MAX;
    assert(ring.submitFramed(&words, 1, &fence) == kIOReturnIOError);
    assert(d.count == part && !d.barriers && !d.writes && d.tail == d.head);
    assert(!fence && !ring.lastSubmitted() && ring.poisoned());
    assert(ring.submitFramed(&words, 1, &fence) == kIOReturnNotReady);
    assert(ring.detach() == kIOReturnBusy);
}

static void full() {
    Device d(0);
    NativeAdrenoRing ring;
    d.adopt(ring);
    d.readPointer = 1;
    uint32_t words = 1, fence = UINT32_MAX;
    assert(ring.submitFramed(&words, 1, &fence) == kIOReturnNoResources);
    assert(!d.count && !d.barriers && !d.writes && !fence && !ring.poisoned());
}

int main() {
    for (uint32_t start = 0; start < ringWords; ++start) {
        successful(start, 4, true, false);
        successful(start, 64, true, false);
        successful(start, 512, true, true);
    }
    successful(ringWords - 3, 1, false, false);
    successful(0, 1, false, false);
    successful(0, 64, true, false, true);
    successful(ringWords - 8, 64, true, true, true);
    failed(1);
    full();
    std::printf("%llu %llu\n", static_cast<unsigned long long>(packetDigest),
        static_cast<unsigned long long>(comparedReads));
}
