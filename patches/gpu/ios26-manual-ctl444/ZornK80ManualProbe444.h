// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornK80AutorefreshPeriod347.h"
#include "ZornDpuCommandTransfer339.h"

namespace ZornK80ManualProbe444 {
namespace Cadence = ZornK80AutorefreshPeriod347;
namespace Cmd = ZornDpuCommandTransfer339;

struct Report {
    Cadence::State enter{}, restore{};
    uint32_t command[Cmd::Words]{};
    bool retained = false;
};

// The caller owns the writer lock, actual DSI/MDP clocks and unchanged
// K80 display translation. Keep both VIGs pointed at the original GOP.
template<class Port>
Report run(Port &port, uint32_t address, uint32_t stride)
{
    Report result{};
    const auto entry = Cadence::change(port, Cadence::Inherited, Cadence::Manual, true);
    result.enter = entry.state;
    result.retained = entry.keepResources;
    if (entry.state != Cadence::State::Applied) return result;

    Cmd::run(port, address, stride, result.command);
    if (result.command[Cmd::Retain] || (result.command[Cmd::Sequence] &&
        (result.command[Cmd::Status] != Cmd::TransferObserved || result.command[Cmd::FrameDelta] != 1)))
        return result;

    const auto restore = Cadence::change(port, Cadence::Manual, Cadence::Inherited, true);
    result.restore = restore.state;
    result.retained = restore.state != Cadence::State::Applied;
    return result;
}
}
