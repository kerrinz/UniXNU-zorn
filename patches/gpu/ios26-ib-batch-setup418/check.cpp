// SPDX-License-Identifier: MIT
#include "AdrenoPM4.h"

#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

using IOReturn = int;
constexpr unsigned SubmitIndirectBuffer = 0x3f, SubmitIbWords = 3;
constexpr size_t SubmitMaxIbBytes = 0xfffff * 4, Max = 128;
constexpr int kIOReturnBadArgument = 1;
constexpr unsigned ZornSmmuSparse4KRead = 1;
enum { ZornFailureSubmit261, ZornFailureIbBytes261, ZornFailureDescribe261,
       ZornFailureReject261, ZornFailureBackend261, ZornFailureHandle261, ZornFailureBounds261 };

struct ZornGen7DirectSubmit26Buffer { uint64_t handle, iova; size_t bytes; };
struct Vm {
    static uint64_t addr(uint64_t handle) { return UINT64_C(0xa00000000) + (handle & 65535u) * 4096; }
    static IOReturn describe(uint64_t handle, uint64_t *addrOut, size_t *size, unsigned *flags) {
        if (handle == UINT64_MAX) return kIOReturnBadArgument;
        *addrOut = addr(handle);
        *size = 4096;
        *flags = handle == UINT64_MAX - 1 ? 0 : ZornSmmuSparse4KRead;
        return 0;
    }
};

struct Commands {
    std::array<uint32_t, Max * 4> words{};
    std::array<uint64_t, Max> handles{};
    size_t wordCount = 0, handleCount = 0, comparisons = 0, encodes = 0;
    IOReturn status = 0;
};
struct Setup {
    Vm vm;
    Vm *vm_ = &vm;
    uint64_t scratch_handles_[Max]{};
    uint32_t scratch_words_[Max * 4]{};
    size_t comparisons = 0, encodes = 0;

    IOReturn poison() { return 9; }
    IOReturn zorn_failure_return261(unsigned stage, IOReturn result, unsigned, unsigned field,
                                 unsigned index, unsigned) {
        return result + 32 * int(stage + field * 8 + index * 64);
    }

    bool handleMatches(uint64_t a, uint64_t b) {
#ifdef INSTRUMENT
        ++comparisons;
#endif
        return a == b;
    }

    AdrenoPM4Status encodeIb(uint32_t op, uint32_t words, uint32_t *header) {
#ifdef INSTRUMENT
        ++encodes;
#endif
        return AdrenoPM4Type7(op, words, header);
    }

#define LOAD_RESULT() result.wordCount = word_count; result.handleCount = handle_count; return 0
    __attribute__((noinline)) IOReturn before(const ZornGen7DirectSubmit26Buffer *buffers, size_t count,
                                              Commands &result) {
#include "before.inc"
        LOAD_RESULT();
    }
    __attribute__((noinline)) IOReturn after(const ZornGen7DirectSubmit26Buffer *buffers, size_t count,
                                             Commands &result) {
#include "after.inc"
        LOAD_RESULT();
    }
#undef LOAD_RESULT

    template<auto setup> Commands run(const ZornGen7DirectSubmit26Buffer *buffers, size_t count) {
        comparisons = encodes = 0;
        Commands result;
        result.status = (this->*setup)(buffers, count, result);
        for (size_t i = 0; i < result.handleCount; ++i) result.handles[i] = scratch_handles_[i];
        for (size_t i = 0; i < result.wordCount; ++i) result.words[i] = scratch_words_[i];
        result.comparisons = comparisons;
        result.encodes = encodes;
        return result;
    }
};

static ZornGen7DirectSubmit26Buffer from(uint64_t handle, unsigned offset = 0) {
    return {handle, Vm::addr(handle) + offset, 64};
}

int main() {
    Setup original, optimized;
    auto same = [&](const auto &batch) {
        const auto expected = original.run<&Setup::before>(batch.data(), batch.size());
        const auto actual = optimized.run<&Setup::after>(batch.data(), batch.size());
        assert(expected.status == actual.status && expected.wordCount == actual.wordCount &&
               expected.handleCount == actual.handleCount && expected.words == actual.words &&
               expected.handles == actual.handles);
        if (!expected.status) {
            std::vector<uint64_t> first;
            for (auto ib : batch) {
                bool novel = true;
                for (auto handle : first) novel &= handle != ib.handle;
                if (novel) first.push_back(ib.handle);
            }
            assert(first.size() == actual.handleCount);
            for (size_t i = 0; i < first.size(); ++i) assert(first[i] == actual.handles[i]);
        }
        return std::array<Commands, 2>{expected, actual};
    };
    std::vector<ZornGen7DirectSubmit26Buffer> consecutive, sameBo, colliding;
    for (unsigned i = 0; i < Max; ++i) {
        consecutive.push_back(from(UINT64_C(0xa032f0) + i));
        sameBo.push_back(from(UINT64_C(0x200000011), i * 4));
        colliding.push_back(from(UINT64_C(0xf1230000000000a0) + i * 256));
    }
    const auto unique = same(consecutive), duplicate = same(sameBo), collisions = same(colliding);
    const auto single = same(std::vector{consecutive[0]});
    assert(unique[1].handleCount == Max && duplicate[1].handleCount == 1 &&
           collisions[1].handleCount == Max && single[1].handleCount == 1);
    for (unsigned failing : {0u, 1u, 63u, 127u}) {
        for (auto fault : {from(0), from(UINT64_MAX), from(UINT64_MAX - 1), from(5, 1), from(5, 4096)}) {
            auto invalid = consecutive;
            invalid[failing] = fault;
            assert(same(invalid)[1].status);
        }
    }
    std::mt19937_64 random(418);
    for (unsigned n = 0; n < 4096; ++n) {
        std::vector<ZornGen7DirectSubmit26Buffer> batch;
        const size_t count = 1 + random() % Max;
        const uint64_t seed = random() & 0xffffffff;
        for (size_t i = 0; i < count; ++i)
            batch.push_back(from(1 + seed + (random() & 0x7f) * (n % 2 ? 1 : 256), (random() & 63) * 4));
        same(batch);
    }
#ifdef INSTRUMENT
    assert(unique[0].encodes == Max && unique[1].encodes == 1);
    assert(unique[0].comparisons == Max * (Max - 1) / 2 && unique[1].comparisons == 0);
    assert(duplicate[0].comparisons == duplicate[1].comparisons);
    assert(collisions[0].comparisons == collisions[1].comparisons);
    std::printf("128 consecutive handles: %zu to %zu full comparisons, %zu to %zu PM4 encoder calls\n",
                unique[0].comparisons, unique[1].comparisons, unique[0].encodes, unique[1].encodes);
#else
    auto time = [](auto setup, Setup &owner, const auto &batch) {
        const auto start = std::chrono::steady_clock::now();
        Commands counts;
        for (unsigned i = 0; i < 15000; ++i) {
            assert(!(owner.*setup)(batch.data(), batch.size(), counts));
            assert(counts.wordCount == batch.size() * 4);
        }
        return std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now() - start).count() / 15000;
    };
    for (const auto &batch : {std::vector{consecutive[0]}, consecutive, sameBo, colliding}) {
        const auto before = time(&Setup::before, original, batch);
        const auto after = time(&Setup::after, optimized, batch);
        std::printf("%zu IBs: %.4f us vs %.4f us\n", batch.size(), before, after);
    }
#endif
    std::puts("PASS exact command words, first-use reference order, 4096 varied batches and 20 invalid cases");
}
