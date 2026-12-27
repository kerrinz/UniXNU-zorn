// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "ZornScanoutPhase349.h"

struct ZornPresenterOutcome298 {
    bool completed = false;
    bool terminal = false;
    bool copied = false;
    bool readable = false;
    bool waitingOnProducer = false;
    uint32_t record[16]{};
};

// Acquire surface caches and read the source pixels under the same GPU
// presentation lease. The drawing callback may release it after the last
// CPU read; the destructor covers early returns. CPU-only frames keep the
// registry lease across the callback. A successful GPU writer admission
// is handed to runShow, which must release the writer on every return.
template <unsigned Layers, typename Lease, typename Surface, typename Clock, typename Cost,
          typename TryWriterFn, typename UnlockWriterFn, typename AcquireFn, typename LedgerFn,
          typename SurfaceFenceFn,
          typename CounterFn, typename ShowFn>
inline ZornPresenterOutcome298 zorn26_present_frame298(
    uint32_t frameId,
    uint32_t producerFence,
    uint32_t width,
    uint32_t height,
    Surface *const (&surfaces)[Layers],
    uint64_t &leaseObserved,
    Clock &clock,
    Cost &cost,
    TryWriterFn &&tryWriter,
    UnlockWriterFn &&unlockWriter,
    AcquireFn &&acquireSurface,
    LedgerFn &&readLedger,
    SurfaceFenceFn &&readSurfaceFence,
    CounterFn &&readPresentCounter,
    ShowFn &&runShow,
    ZornSwapPhases349 *phase = nullptr)
{
    ZornPresenterOutcome298 out{};
    bool leaseGpu = false;
    uint32_t tail = 0, retired = 0, count = 0, firstSid = 0, firstFence = 0;
    bool ledger = false;
    uint64_t before = 0, after = 0;
    {
        const uint64_t leaseBegan = clock.now();
        cost.attempt();
        Lease lease(producerFence);
        out.readable = lease.ready();
        leaseGpu = lease.gpu();
        out.terminal = lease.failed();
        out.waitingOnProducer = !out.readable && !out.terminal;
        const uint64_t leaseEnded = clock.now();
        cost.measure(Cost::LeaseCall, leaseBegan, leaseEnded, clock);
        cost.measure(Cost::LeaseWall, leaseObserved, leaseEnded, clock);
        leaseObserved = leaseEnded;
        const bool needsWriter = out.readable && leaseGpu;
        const bool hasWriter = needsWriter && tryWriter();
        if (needsWriter && !hasWriter) out.readable = false; // Keep this swap queued.
        const uint64_t acquireBegan = clock.now();
        if (hasWriter) {
            for (unsigned layer = 0; layer < Layers; ++layer) {
                if (surfaces[layer] && !acquireSurface(surfaces[layer])) {
                    out.readable = false;
                    out.terminal = true;
                    break;
                }
            }
        }
        if (hasWriter && !out.readable) unlockWriter();
        const uint64_t acquireEnded = clock.now();
        cost.measure(Cost::Acquire, acquireBegan, acquireEnded, clock);
        if (phase && out.readable) {
            phase->cacheStart = acquireBegan;
            phase->cacheEnd = acquireEnded;
            phase->gpu = leaseGpu;
        }
        if (out.readable) {
            ledger = leaseGpu && readLedger(&tail, &retired);
            for (unsigned i = 0; i < Layers; ++i) {
                if (surfaces[i]) {
                    if (!count) firstSid = surfaces[i]->sid;
                    ++count;
                }
            }
            firstFence = (count && leaseGpu) ? readSurfaceFence(firstSid) : 0;
            before = readPresentCounter();
            const uint64_t showBegan = clock.now();
            runShow(leaseGpu ? &lease : nullptr);
            out.completed = true; // The writer was handed into the actual show attempt.
            cost.measure(Cost::Show, showBegan, clock.now(), clock);
            after = readPresentCounter();
        }
    }
    if (out.readable) {
        out.copied = after > before;
        const uint32_t rec[16] = {
            2u, frameId, producerFence, leaseGpu ? 2u : 1u,
            tail, retired, count, firstSid,
            leaseGpu ? 1u : 0u, out.copied ? 1u : 0u, ledger ? 1u : 0u,
            uint32_t(before), uint32_t(after), width, height, firstFence
        };
        for (unsigned i = 0; i < 16; ++i) out.record[i] = rec[i];
    }
    return out;
}
