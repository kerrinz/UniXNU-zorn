#pragma once

#include <stdint.h>

struct ZornDragTiming26 {
    static constexpr unsigned Capacity = 1024;
    static constexpr unsigned Tail = (Capacity + 99) / 100;
    uint64_t slots[Capacity];
    uint64_t previousUs;
    uint32_t previousEpoch;
    uint32_t published;
    uint32_t consumed;

    void present(uint64_t nowUs, uint32_t epoch)
    {
        if ((epoch & 1u) && epoch == previousEpoch && nowUs > previousUs && nowUs - previousUs <= UINT32_MAX) {
            const uint32_t sequence = __atomic_load_n(&published, __ATOMIC_RELAXED) + 1u;
            const uint64_t sample = (uint64_t(sequence) << 32) | (nowUs - previousUs);
            __atomic_store_n(&slots[sequence % Capacity], sample, __ATOMIC_RELEASE);
            __atomic_store_n(&published, sequence, __ATOMIC_RELEASE);
        }
        previousEpoch = epoch;
        previousUs = nowUs;
    }

    struct Window {
        uint64_t totalUs, slowUs;
        uint32_t count, slowCount, maxUs, over16, over33, lost, over8;
    };

    uint32_t mark() const { return __atomic_load_n(&published, __ATOMIC_ACQUIRE); }

    Window read()
    {
        const uint32_t end = mark();
        const auto window = range(consumed, end);
        consumed = end;
        return window;
    }

    // Non-consuming view of the same samples. Both cursors may wrap.
    Window range(uint32_t begin, uint32_t end) const
    {
        Window window{};
        uint32_t slowest[Tail]{};
        if (end - begin > Capacity) {
            window.lost = end - begin - Capacity;
            begin = end - Capacity;
        }
        while (begin != end) {
            ++begin;
            const uint64_t sample = __atomic_load_n(&slots[begin % Capacity], __ATOMIC_ACQUIRE);
            if (uint32_t(sample >> 32) != begin) {
                ++window.lost;
                continue;
            }
            const uint32_t gap = uint32_t(sample);
            ++window.count;
            window.totalUs += gap;
            window.over8 += gap > 8333u;
            window.over16 += gap > 16667u;
            window.over33 += gap > 33333u;
            if (gap <= slowest[Tail - 1]) continue;
            unsigned pos = Tail - 1;
            while (pos && gap > slowest[pos - 1]) {
                slowest[pos] = slowest[pos - 1];
                --pos;
            }
            slowest[pos] = gap;
        }
        window.maxUs = slowest[0];
        window.slowCount = (window.count + 99) / 100;
        for (unsigned index = 0; index < window.slowCount; ++index) window.slowUs += slowest[index];
        return window;
    }
};

extern ZornDragTiming26 zornDragTiming26;
