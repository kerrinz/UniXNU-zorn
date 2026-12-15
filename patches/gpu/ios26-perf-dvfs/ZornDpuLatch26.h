// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornDpuLatch26 {
enum class Result : uint32_t { Confirmed, NoReader, Pending, Fault, Route, Counter, Timeout };
struct Target {
    uint32_t address, stride;
};
struct Sample {
    uint32_t scan, source0, source1, stride0, stride1;
    bool pending, fault;
    bool matches(Target t) const
    {
        return source0 == t.address && source1 == t.address &&
            stride0 == t.stride && stride1 == t.stride;
    }
};

// The writer owns both surfaces for the entire call. Confirm only after
// flush clears AND a subsequent scan boundary, with both pipes read back.
// A failed attempt never grants permission to recycle either mapping.
template<class Port>
Result transfer(Port &port, Target previous, Target target)
{
    const uint64_t start = port.nowUs();
    Sample s{};
    if (!port.sample(s)) return Result::NoReader;
    if (s.fault) return Result::Fault;
    if (s.pending) return Result::Pending;
    if (!s.matches(previous)) return Result::Route;
    if (port.nowUs() - start >= 50000) return Result::Timeout;
    port.program(target);
    bool clear = false;
    const uint32_t initial = s.scan;
    uint32_t prior = initial;
    for (;;) {
        if (port.nowUs() - start >= 50000) return Result::Timeout;
        if (!port.sample(s)) return Result::NoReader;
        if (s.fault) return Result::Fault;
        if (port.nowUs() - start >= 50000) return Result::Timeout;
        // At 120 Hz at most six boundaries can fit inside 50 ms.
        if (uint32_t(s.scan - initial) > 6 || uint32_t(s.scan - prior) > 6)
            return Result::Counter;
        prior = s.scan;
        if (s.pending) {
            if (clear) return Result::Pending;
        } else {
            if (!s.matches(target)) return Result::Route;
            if (s.scan != initial) return Result::Confirmed;
            clear = true;
        }
        port.pause();
    }
}

template<class Port>
Result arm(Port &port, Target previous, Target target, uint32_t &initialScan)
{
    Sample s{};
    if (!port.sample(s)) return Result::NoReader;
    if (s.fault) return Result::Fault;
    if (s.pending) return Result::Pending;
    if (!s.matches(previous)) return Result::Route;
    initialScan = s.scan;
    port.program(target);
    return Result::Confirmed;
}

template<class Port>
Result waitLatched(Port &port, Target target, uint32_t initialScan, bool *waited = nullptr,
                   bool flushOnly = false)
{
    if (waited) *waited = false;
    Sample s{};
    if (!port.sample(s)) return Result::NoReader;
    if (s.fault) return Result::Fault;
    if (!s.pending) {
        if (!s.matches(target)) return Result::Route;
        if (flushOnly || s.scan != initialScan) return Result::Confirmed;
    }
    if (waited) *waited = true;
    const uint64_t start = port.nowUs();
    bool clear = !s.pending;
    uint32_t prior = s.scan;
    for (;;) {
        if (port.nowUs() - start >= 50000) return Result::Timeout;
        port.pause();
        if (port.nowUs() - start >= 50000) return Result::Timeout;
        if (!port.sample(s)) return Result::NoReader;
        if (s.fault) return Result::Fault;
        if (port.nowUs() - start >= 50000) return Result::Timeout;
        // At 120 Hz at most six boundaries can fit inside 50 ms.
        if (uint32_t(s.scan - prior) > 6) return Result::Counter;
        prior = s.scan;
        if (s.pending) {
            if (clear) return Result::Pending;
        } else {
            if (!s.matches(target)) return Result::Route;
            if (flushOnly || s.scan != initialScan) return Result::Confirmed;
            clear = true;
        }
    }
}

template<class Port>
Result probeLatched(Port &port, Target target, uint32_t initialScan, bool flushOnly = false)
{
    Sample s{};
    if (!port.sample(s)) return Result::NoReader;
    if (s.fault) return Result::Fault;
    if (s.pending) return Result::Pending;
    if (!s.matches(target)) return Result::Route;
    if (flushOnly || s.scan != initialScan) return Result::Confirmed;
    return Result::Pending;
}
} // namespace ZornDpuLatch26
