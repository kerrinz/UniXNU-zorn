// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornDpuAutoRefreshTransfer340.h"
#include "ZornScanoutFlipOwnership348.h"

namespace ZornScanoutLive348 {
namespace Dpu = ZornDpuAutoRefreshTransfer340;
using ZornScanoutFlipOwnership348::Ownership;

// The caller holds the GOP writer lock and has finished all stores to the
// invisible target. The existing K80 transfer verifies both controller source
// registers, full-frame advance, a fresh DSI completion and its acknowledgement.
template<class Port>
bool present(Port &port, Ownership &buffers, uint64_t seq, uint32_t swap,
             uint32_t target, uint64_t queued, uint64_t ready, uint32_t (&report)[Dpu::Words],
             uint64_t deadline = 0, uint32_t *guard = nullptr, Dpu::IdleWait *wait = nullptr,
             Dpu::Mode mode = Dpu::Mode::Live, Dpu::PendingFlushNotice notice = nullptr,
             void *noticeContext = nullptr, Dpu::CompletionDelay completionDelay = nullptr,
             Dpu::TransferFailure *transferFailure = nullptr,
             const Dpu::TearArmWindow *armWindow = nullptr)
{
    if (transferFailure) *transferFailure = {};
    if (guard) *guard = 0;
    if (wait) *wait = {};
    for (auto &word : report) word = 0;
    if (!Dpu::liveMode(mode) || !buffers.stage(seq, swap, target, queued, ready)) return false;
    const uint32_t current = target == ZORN_SCANOUT_BACK ? ZORN_SCANOUT_FRONT : ZORN_SCANOUT_BACK;
    Dpu::Timing times{};
    auto arm = [&] {
        Dpu::run(port, current, ZORN_SCANOUT_STRIDE, report, target, mode, &times, deadline,
                 notice, noticeContext, completionDelay, armWindow);
    };
    arm();
    // A rejected arm leaves the prepared target invisible. A qualified
    // two-TE arm that raced another tear can try once more under the same
    // deadline, just as when the sampled phase was already too late.
    const bool phaseRetry = times.guard == Dpu::ArmLatePhase ||
        (mode == Dpu::Mode::Live && times.guard == Dpu::ArmEpochChanged);
    if (armWindow && report[Dpu::Status] == Dpu::ArmFailed && !report[Dpu::Sequence] &&
        !report[Dpu::Retain] && phaseRetry &&
        Dpu::waitForTearArmWindow(port, *armWindow, deadline)) {
        for (auto &word : report) word = 0;
        arm();
    }
    if (transferFailure) *transferFailure = times.transferFailure;
    if (guard) *guard = times.guard;
    if (wait) *wait = times.wait;
    if (!report[Dpu::Sequence]) {
        buffers.rejectBeforeProgram(seq);
        return false;
    }
    if (!buffers.program(seq, times.programmed) || report[Dpu::Status] != Dpu::TransferObserved ||
        report[Dpu::Retain]) {
        buffers.markUncertain();
        return false;
    }
    return buffers.complete(seq, times.source0, times.source1, report[Dpu::FrameDelta],
                            report[Dpu::DsiUs] != 0, times.completed);
}

} // namespace ZornScanoutLive348
