// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornVigMediaGeometry.h"

namespace ZornQseedAdmission26 {
namespace G = ZornVigMediaGeometry;
enum Status : uint32_t {
    Waiting = 28, Disabled, NoOwner, Closed, CopyPending, FlushPending,
    ClockLost, ReadFailed, RouteMismatch, Unstable, Ready, WriterBase = 40,
    WriterPending = 43, WriterTimeout = 44
};

constexpr uint32_t EarlyCopyRetry = 1u << 9;
// Present-path diagnostics share the existing qc field. They never grant
// admission and are only useful when the ordinary trace is absent.
constexpr uint32_t PresentUnreadable = 1u << 10;
constexpr uint32_t PresentStopped = 1u << 11;
constexpr uint32_t PresentDeferred = 1u << 12;
constexpr uint32_t PresentIncomplete = 1u << 13;
constexpr uint32_t PresentTerminal = 1u << 14;
constexpr uint32_t PresentStopUncertainEntry = 1u << 15;
constexpr uint32_t PresentStopLiveTarget = 1u << 16;
constexpr uint32_t PresentStopDpu = 1u << 17;
constexpr uint32_t PresentStopSeedBack = 1u << 18;
// Fine-grained causes are observation-only. They do not change the retry,
// ordinary-copy, or native-writer admission decisions.
constexpr uint32_t PresentLeasePending = 1u << 19;
constexpr uint32_t PresentWriterUnavailable = 1u << 20;
constexpr uint32_t PresentSurfaceAcquire = 1u << 21;
constexpr uint32_t PresentLedgerUnreadable = 1u << 22;
constexpr uint32_t PresentNoSurface = 1u << 23;
constexpr uint32_t PresentWriterLockBusy = 1u << 24;
constexpr uint32_t PresentWriterYield = 1u << 25;
enum class Preflight { Accept, Retry, Missing, Closed };
inline Preflight preflight(bool open, bool copied, bool autonomous, unsigned pass)
{
    if (!open) return Preflight::Closed;
    if (copied) return Preflight::Accept;
    return autonomous || pass ? Preflight::Missing : Preflight::Retry;
}

// Only a pending CTL flush can make a route mismatch retryable. Never
// accept that sample. Each attempt must re-read both complete snapshots.
template<class Port>
Status geometry(Port &port, uint32_t (&record)[G::Words])
{
    bool pending = false;
    const auto state = G::sample([&]{ return port.lease(); },
        [&](uint32_t reg, uint32_t &value) {
            if (!port.readMdp(reg, value)) return false;
            if (reg == ZornDpuCommandTransfer339::CtlFlush && value) pending = true;
            return true;
        }, record);
    record[0] = state;
    switch (state) {
    case G::Observed: return Ready;
    case G::Changed: return Unstable;
    case G::ClockUnavailable: return ClockLost;
    case G::RouteChanged: return pending ? FlushPending : RouteMismatch;
    default: return ReadFailed;
    }
}

// Diagnostic only. Admission always uses the original ordinaryCopy474.
// A copy event can report a CPU frame, a partial ledger, or an older fence.
inline uint32_t copyFailure(const uint32_t (&r)[16], uint32_t copied, uint32_t required)
{
    if (copied) return copied < required ? 128u : 0u;
    uint32_t mask = 0;
    if (r[0] != 2 || !r[1] || !r[2] || r[3] != 2 || r[8] != 1) mask |= 2u;
    if (!r[4] || r[5] != r[4] || r[2] > r[4] || r[10] != 1) mask |= 4u;
    if (!r[6] || !r[7]) mask |= 8u;
    if (r[9] != 1 || !r[12] || r[12] - 1 != r[11]) mask |= 16u;
    if (r[13] != 1125 || r[14] != 2436) mask |= 32u;
    if (r[15] < r[2] || r[15] > r[4]) mask |= 64u;
    return mask ? mask : 256u;
}

// Only the second pre-mutation CopyPending retry in the swipe bench
// can wait longer. A burst at 120 Hz consumes 32 observations in 267 ms.
// The caller also clamps this wait to both existing admission deadlines.
struct CopyBudget { unsigned ms, observations; };
inline CopyBudget copyBudget(bool bench, unsigned pending)
{
    return bench && pending == 2 ? CopyBudget{3500, 448} : CopyBudget{500, 32};
}

// A wake signals a copy, not its eligibility. Re-arm before checking the
// snapshot, with one deadline for this entire wait outside the writer lock.
template<class Open, class Watch, class ReadyCopy, class Wait, class Stop>
void awaitCopy(Open open, Watch watch, ReadyCopy ready, Wait wait, Stop stop, unsigned limit = 32)
{
    for (unsigned i = 0; i < limit && open(); ++i) {
        const auto epoch = watch();
        const bool found = ready();
        if (!found && open()) wait(epoch);
        stop();
        if (found) break;
    }
}

// Attempt returns only after releasing the writer lock. Once the callback
// passes preflight it must return Ready even if a subsequent transfer fails.
template<class Window, class Attempt, class Delay>
uint32_t run(Window window, Attempt attempt, Delay delay)
{
    uint32_t first = 0;
    for (uint32_t index = 1;; ++index) {
        if (!window()) return Closed;
        const uint32_t status = attempt(index, first);
        if (index == 1) first = status;
        if (index >= 3 || (status != CopyPending && status != FlushPending &&
                           status != Unstable && status != WriterPending &&
                           status != WriterTimeout)) return status;
        if (!window()) return Closed;
        delay(status);
    }
}
} // namespace ZornQseedAdmission26
