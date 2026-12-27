// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornScanoutFlipOwnership348.h"
#include "ZornScanoutTrace348.h"
#include "ZornScanoutPhase349.h"
#include "ZornSustainedScanout400.h"

namespace ZornGopLiveSession348 {
namespace T = ZornScanoutTrace348;

// The helper lock publishes the job and keeps its lifetime across every
// claimed store. The end stays immutable until all participants have joined;
// the atomic cursor only assigns disjoint row ranges within that lifetime.
class RowClaims {
public:
    static constexpr int32_t RowsPerClaim = 128;
    static_assert(__atomic_always_lock_free(sizeof(int32_t), nullptr));

    void reset(int32_t first, int32_t end)
    {
        end_ = end;
        __atomic_store_n(&next_, first, __ATOMIC_RELAXED);
    }

    bool take(int32_t &first, int32_t &last)
    {
        int32_t current = __atomic_load_n(&next_, __ATOMIC_RELAXED);
        while (current < end_) {
            const uint32_t remaining = uint32_t(end_) - uint32_t(current);
            const int32_t stop = remaining < RowsPerClaim ? end_ : current + RowsPerClaim;
            if (__atomic_compare_exchange_n(&next_, &current, stop, false,
                                            __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                first = current;
                last = stop;
                return true;
            }
        }
        return false;
    }

private:
    int32_t next_ = 0, end_ = 0;
};

struct Session {
    uint32_t (&out)[T::Words];
    uint32_t (&phase)[ZornScanoutPhase349::Words];
    void *context;
    bool (*enter)(Session &);
    bool (*transfer)(Session &, uint32_t swap, uint32_t target, uint64_t queued, uint64_t ready,
                     uint32_t &guard, void (*notice)(void *), void *noticeContext);
    void (*restore)(Session &, uint8_t *original, void *writer);
    uint8_t *back = nullptr;
    uint64_t deadline = 0, deadlineUs = 0, traceDeadline = 0;
    ZornSustainedScanout400::Summary sustained{};
    bool sampleAttempt = false;
    bool logical = false, logicalPresented = false;

    bool canDraw(uint64_t now) const
    {
        return sustained.canAttempt(now, deadline) && !buffers.uncertain();
    }

    bool canSample(uint64_t now) const
    {
        return out[T::Attempts] < T::MaxFlips && now < traceDeadline;
    }
    ZornScanoutFlipOwnership348::Ownership buffers{};

    uint8_t *visible(uint8_t *original) const
    {
        return buffers.shown().to == ZORN_SCANOUT_BACK ? back : original;
    }

    uint8_t *writable(uint8_t *original, uint32_t address) const
    {
        return address == ZORN_SCANOUT_BACK ? back : original;
    }
};

// Caller owns the GOP writer lock. The two exact K80 aliases are distinct
// and source remains read-only. Both are uncached; use naturally aligned
// accesses to avoid the implicit zero/unaligned operations of bulk memcpy.
inline void seed(uint8_t *target, const uint8_t *visible)
{
    auto *out = reinterpret_cast<volatile uint64_t *>(target);
    auto *in = reinterpret_cast<const volatile uint64_t *>(visible);
    for (unsigned i = 0; i < ZORN_SCANOUT_BYTES / sizeof(uint64_t); ++i) out[i] = in[i];
}

// As for seed(), the aliases are 64-bit aligned. An odd pixel at either
// end of a span needs an aligned 32-bit access to stay outside the layer.
inline void copySeedPixels(uint8_t *target, const uint8_t *visible, size_t first, size_t end)
{
    if (first == end) return;
    if (first & 1) {
        reinterpret_cast<volatile uint32_t *>(target)[first] =
            reinterpret_cast<const volatile uint32_t *>(visible)[first];
        ++first;
    }
    auto *out = reinterpret_cast<volatile uint64_t *>(target);
    auto *in = reinterpret_cast<const volatile uint64_t *>(visible);
    for (size_t index = first / 2; index < end / 2; ++index) out[index] = in[index];
    if (end & 1 && first < end)
        reinterpret_cast<volatile uint32_t *>(target)[end - 1] =
            reinterpret_cast<const volatile uint32_t *>(visible)[end - 1];
}

// The accepted clipped rectangle will be overwritten by drawRows. Keep
// pixels from the previous scanout only where the first layer will not write.
inline void seedUncovered(uint8_t *target, const uint8_t *visible,
                          uint32_t left, uint32_t top, uint32_t right, uint32_t bottom)
{
    constexpr size_t width = ZORN_SCANOUT_WIDTH;
    static_assert(width % 2 == 0 && width * sizeof(uint32_t) == ZORN_SCANOUT_STRIDE);
    copySeedPixels(target, visible, 0, size_t(top) * width);
    if (left || right != width) {
        for (uint32_t row = top; row < bottom; ++row) {
            const size_t start = size_t(row) * width;
            copySeedPixels(target, visible, start, start + left);
            copySeedPixels(target, visible, start + right, start + width);
        }
    }
    copySeedPixels(target, visible, size_t(bottom) * width, size_t(ZORN_SCANOUT_HEIGHT) * width);
}

inline void record(uint32_t (&out)[T::Words], const ZornScanoutFlipOwnership348::Ownership::Frame &frame)
{
    const unsigned index = out[T::Completed]++;
    auto *row = out + T::Frames + index * T::FrameWords;
    // All observation times are within the independent 300-second boot
    // watchdog. The two internal stages use four-microsecond units.
    row[0] = frame.swap;
    row[1] = uint32_t(frame.queued);
    row[2] = uint32_t(frame.completed);
    const auto copyToProgram = (frame.programmed - frame.ready) / 4;
    const auto programToDone = (frame.completed - frame.programmed) / 4;
    if (copyToProgram >= 0xffff || programToDone >= 0xffff) {
        ++out[T::TimingLost];
        row[3] = UINT32_MAX;
    } else {
        row[3] = uint32_t(copyToProgram) | (uint32_t(programToDone) << 16);
    }
}

} // namespace ZornGopLiveSession348
