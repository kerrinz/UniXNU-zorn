// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornK80AutorefreshPeriod347.h"
#include "ZornScanoutFlipOwnership348.h"

namespace ZornK80ManualLive445 {
namespace Cadence = ZornK80AutorefreshPeriod347;
namespace Cmd = ZornDpuCommandTransfer339;
using ZornScanoutFlipOwnership348::Ownership;

// The writer lock excludes both software drawing and every other flip.
// The new front becomes owned only after the controller and DSI retire.
template<class Port>
bool present(Port &port, Ownership &buffers, uint64_t sequence, uint32_t swap,
             uint32_t target, uint64_t queued, uint64_t ready, uint64_t deadline,
             uint32_t (&report)[Cmd::Words], Cmd::Notice notice = nullptr, void *context = nullptr)
{
    if (!buffers.stage(sequence, swap, target, queued, ready)) return false;
    const uint32_t source = target == ZORN_SCANOUT_FRONT ? ZORN_SCANOUT_BACK : ZORN_SCANOUT_FRONT;
    Cmd::Timing timing{};
    Cmd::run(port, source, ZORN_SCANOUT_STRIDE, report,
             {target, Cadence::Manual, deadline, &timing, notice, context});
    if (timing.deadlineBeforeProgram) {
        buffers.rejectBeforeProgram(sequence);
        return false;
    }
    if (report[Cmd::Status] != Cmd::TransferObserved || report[Cmd::Retain] ||
        !buffers.program(sequence, timing.programmed)) {
        buffers.markUncertain();
        return false;
    }
    return buffers.complete(sequence, timing.pipe0, timing.pipe1, report[Cmd::FrameDelta],
                            report[Cmd::DsiUs] != 0, timing.completed);
}
}
