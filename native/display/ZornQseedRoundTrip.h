// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornQseedScanout.h"

namespace ZornQseedRoundTrip {

using ZornQseedScanout::Configuration;
enum Result : uint32_t { NotRun, SnapshotUnavailable, Ready, TransferUncertain, Restored };
enum Field : unsigned { Status, Retain, Forward, Reverse, ForwardUs, ReverseUs, Words };

template <class Port>
bool snapshot(Port &port, const Configuration &target, Configuration &result)
{
    Configuration local{};
    if (!port.lease()) return false;
    for (unsigned pipe = 0; pipe != 2; ++pipe)
        for (unsigned reg = 0; reg != ZornQseedScanout::PipeRegisters; ++reg) {
            auto &entry = local.pipes[pipe][reg];
            entry.offset = target.pipes[pipe][reg].offset;
            if (!port.readMdp(entry.offset, entry.value)) return false;
        }
    if (!port.lease()) return false;
    result = local;
    return true;
}

template <class Port>
bool matches(Port &port, const Configuration &desired)
{
    Configuration observed{};
    if (!snapshot(port, desired, observed)) return false;
    for (unsigned pipe = 0; pipe != 2; ++pipe)
        for (unsigned reg = 0; reg != ZornQseedScanout::PipeRegisters; ++reg)
            if (observed.pipes[pipe][reg].value != desired.pipes[pipe][reg].value) return false;
    return true;
}

// Called under the verified writer lock, after draining inherited auto-refresh.
// The DSI backend invokes the programming callback only inside its quiet CTL
// transaction. Any ambiguous write or completion retains both buffers.
template <class Port, class Transfer, class Dwell>
void run(Port &port, const Configuration &target, Transfer transfer, Dwell dwell,
         uint32_t (&report)[Words])
{
    Configuration original{};
    report[Status] = SnapshotUnavailable;
    if (!snapshot(port, target, original) || !matches(port, original)) return;
    report[Status] = Ready;
    const auto flip = [&](uint32_t to, const Configuration &configuration, Field status, Field elapsed) {
        const auto beforeProgram = [&] {
            report[Retain] = 1;
            for (const auto &pipe : configuration.pipes)
                for (const auto &entry : pipe)
                    if (!port.writeScale(entry.offset, entry.value)) return false;
            return matches(port, configuration);
        };
        return transfer(to, beforeProgram, report[status], report[elapsed]) && matches(port, configuration);
    };
    if (!flip(ZORN_SCANOUT_BACK, target, Forward, ForwardUs)) {
        if (report[Retain]) report[Status] = TransferUncertain;
        return;
    }
    // Forward CTL and DSI completion are verified. Do not touch the buffers
    // while leaving the test image on the panel for optical observation.
    dwell();
    if (!flip(ZORN_SCANOUT_FRONT, original, Reverse, ReverseUs)) {
        report[Status] = TransferUncertain;
        return;
    }
    report[Retain] = 0;
    report[Status] = Restored;
}

} // namespace ZornQseedRoundTrip
