// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornDpuCommandTransfer339.h"
#include "ZornDpuHandoff321.h"
#include "ZornScanoutHandoff345.h"

namespace ZornVigMediaGeometry {

// Pineapple qcom,sde-sspp-off and qcom,sde-vig-qseed-off. The SSPP and
// QSEED3 fields below follow MiCode sde_hw_sspp.c and dpu_hw_util.c.
inline constexpr uint32_t Qseed = 0xa00;
inline constexpr uint32_t Register[] = {
    0x00, 0x08, 0x0c, 0x10, 0x14, 0x24, 0x30, 0x34, 0x38, 0x170,
    Qseed + 0x00, Qseed + 0x04, Qseed + 0x10, Qseed + 0x14,
    Qseed + 0x20, Qseed + 0x40, Qseed + 0x48,
};
enum PipeField : unsigned {
    SourceSize, SourceOrigin, DestinationSize, DestinationOrigin, Address, Stride,
    Format, Unpack, Operation, MultiRect, ScalerVersion, ScalerMode,
    PhaseStepX, PhaseStepY, Preload, ScalerSourceSize, ScalerDestinationSize, PipeWords,
};
static_assert(PipeWords == sizeof(Register) / sizeof(*Register));
static_assert(ZornDpuHandoff321::PipeOffsets[1] + Register[PipeWords - 1] < ZornDpuHandoff321::ReadExtent);

enum State : uint32_t { NotRun, ClockUnavailable, ReadUnavailable, RouteChanged, Changed, Observed };
enum : unsigned { Words = 1 + 2 * PipeWords };
inline constexpr char Prefix[] = ",vg475=";
inline constexpr unsigned EncodedBytes = 4 * ((Words * sizeof(uint32_t) + 2) / 3);

// The board owner holds the display resource lease. Check clocks and the
// inherited DSI0 route around each read. Never acknowledge or write MMIO.
template<class CheckClock, class Read>
State sample(CheckClock checkClock, Read read, uint32_t (&out)[Words])
{
    namespace Cmd = ZornDpuCommandTransfer339;
    auto route = [&]() -> State {
        uint32_t ctl = 0, intf = 0, fetch = 0, flush = 0;
        if (!checkClock()) return ClockUnavailable;
        if (!read(Cmd::CtlTop, ctl) || !read(Cmd::CtlIntfActive, intf) ||
            !read(Cmd::CtlFetchActive, fetch) || !read(Cmd::CtlFlush, flush)) return ReadUnavailable;
        return (ctl & (1u << 17)) && intf == 2 && fetch == 0x30000 && !flush ? Observed : RouteChanged;
    };

    uint32_t snapshots[2][Words - 1]{};
    for (auto &snapshot : snapshots) {
        const auto start = route();
        if (start != Observed) return start;
        for (unsigned pipe = 0; pipe != 2; ++pipe) {
            auto *values = snapshot + pipe * PipeWords;
            const auto base = ZornDpuHandoff321::PipeOffsets[pipe];
            for (unsigned reg = 0; reg != PipeWords; ++reg)
                if (!read(base + Register[reg], values[reg])) return ReadUnavailable;
            if (values[Address] != ZORN_SCANOUT_FRONT ||
                (values[Stride] & 0xffff) != ZORN_SCANOUT_STRIDE) return RouteChanged;
        }
        const auto end = route();
        if (end != Observed) return end;
    }
    for (unsigned field = 0; field != Words - 1; ++field)
        if (snapshots[0][field] != snapshots[1][field]) return Changed;
    for (unsigned field = 0; field != Words - 1; ++field)
        out[field + 1] = snapshots[1][field];
    return Observed;
}

} // namespace ZornVigMediaGeometry
