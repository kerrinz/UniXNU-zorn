// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>
#include "ZornScanoutHandoff345.h"

namespace ZornDpuCommandTransfer339 {

// Recovery FDT and MiCode display 3f527f3e: sde_hw_ctl.c, sde_hwio.h,
// sde_hw_intf.c, dsi_ctrl_reg.h and dsi_ctrl_hw_cmn.c.
enum : uint32_t {
    Interrupt2Enable = 0x1008, Interrupt2Status = 0x100c, Interrupt2Clear = 0x102c,
    CtlTop = 0x16014, CtlFlush = 0x16018, CtlStart = 0x1601c,
    CtlIntfActive = 0x160f4, CtlFetchActive = 0x160fc,
    Vig0Source = 0x5014, Vig1Source = 0x7014, Vig0Stride = 0x5024, Vig1Stride = 0x7024,
    AutoRefreshConfig = 0x2b4, AutoRefreshStatus = 0x2c0, UnderrunCount = 0x268, InterfaceFrames = 0xac,
    DsiInterrupt = 0x110, DsiDone = 1u << 8, DsiDoneEnabled = 1u << 9, DsiError = 1u << 24,
    DsiEnableMask = 0xa222aa02, CtlDone = 1, VigFlush = 3,
};
enum Result : uint32_t {
    NotRun, RouteUnavailable, GopBusy, LeaseUnavailable, ReadUnavailable,
    ExistingActivity, WrongTopology, AutoRefreshActive, ArmFailed,
    ProgramUncertain, ObservationLost, Timeout, TransferObserved,
};
enum Field : unsigned {
    Status, Sequence, Retain, StartMs, LatchUs, CtlUs, DsiUs, Polls, FrameDelta,
    InitialAutoConfig, InitialAutoStatus, InitialCtlEnable, InitialCtlStatus,
    InitialDsi, LastDsi, DpuVersion, DsiVersion, PixelClock, ByteClock, ByteIntfClock,
    EscapeClock, InitialCtlStart, InitialCtlFlush, DsiControl, DsiClockControl, BusyUs, BusyReadFailed, TearPhase499, Words,
};

inline constexpr uint32_t DeadlineUs = 50000;
constexpr uint32_t DsiHostStatus = 0x08;
constexpr uint32_t DsiMdpBusy = 1u << 2;
constexpr uint32_t TearReadCounter499 = 0x298;

enum class TearPhase : uint32_t { Unknown, BeforeBusy, AfterBusy, NoAdvance, Ambiguous };
inline TearPhase tearPhase499(uint32_t before, uint32_t busy, uint32_t done)
{
    const auto advanceAtBusy = uint16_t((busy >> 16) - (before >> 16));
    const auto advanceAtDone = uint16_t((done >> 16) - (before >> 16));
    if (advanceAtBusy > 1 || advanceAtDone > 1 || advanceAtBusy > advanceAtDone)
        return TearPhase::Ambiguous;
    if (advanceAtBusy) return TearPhase::BeforeBusy;
    return advanceAtDone ? TearPhase::AfterBusy : TearPhase::NoAdvance;
}

struct Timing {
    uint64_t programmed = 0, completed = 0;
    uint32_t pipe0 = 0, pipe1 = 0;
    bool deadlineBeforeProgram = false;
};
using Notice = void (*)(void *);
struct Options {
    uint32_t target = 0, requiredConfig = 0;
    uint64_t deadline = 0;
    Timing *timing = nullptr;
    Notice notice = nullptr;
    void *noticeContext = nullptr;
};

// The caller holds the checked display lease and the framebuffer writer
// lock. Same-address programming leaves the inherited DMA route intact. Clear
// only the two owned completion bits, and keep resources on ambiguous return.
template <typename Port>
void run(Port &port, uint32_t address, uint32_t stride, uint32_t (&out)[Words], Options options = {})
{
    out[Status] = LeaseUnavailable;
    auto deadlineReached = [&](uint64_t now) {
        if (!options.deadline || now < options.deadline) return false;
        if (options.timing) options.timing->deadlineBeforeProgram = true;
        out[Status] = ArmFailed;
        return true;
    };
    if (deadlineReached(port.nowUs())) return;
    const bool flip = options.target != 0;
    const bool validPair = !flip ? address == ZORN_SCANOUT_FRONT :
        (address == ZORN_SCANOUT_FRONT && options.target == ZORN_SCANOUT_BACK) ||
        (address == ZORN_SCANOUT_BACK && options.target == ZORN_SCANOUT_FRONT);
    if (!port.lease()) return;
    uint32_t ctl = 0, active = 0, fetch = 0, addr0 = 0, addr1 = 0, stride0 = 0, stride1 = 0;
    uint32_t underruns = 0, frames = 0;
    out[Status] = ReadUnavailable;
    if (!port.readMdp(0, out[DpuVersion]) || !port.readMdp(CtlTop, ctl) ||
        !port.readMdp(CtlIntfActive, active) || !port.readMdp(CtlFetchActive, fetch) ||
        !port.readMdp(CtlFlush, out[InitialCtlFlush]) || !port.readMdp(CtlStart, out[InitialCtlStart]) ||
        !port.readMdp(Vig0Source, addr0) || !port.readMdp(Vig1Source, addr1) ||
        !port.readMdp(Vig0Stride, stride0) || !port.readMdp(Vig1Stride, stride1) ||
        !port.readMdp(Interrupt2Enable, out[InitialCtlEnable]) || !port.readMdp(Interrupt2Status, out[InitialCtlStatus]) ||
        !port.readIntf(AutoRefreshConfig, out[InitialAutoConfig]) || !port.readIntf(AutoRefreshStatus, out[InitialAutoStatus]) ||
        !port.readIntf(UnderrunCount, underruns) || !port.readIntf(InterfaceFrames, frames) ||
        !port.readDsi(0, out[DsiVersion]) || !port.readDsi(4, out[DsiControl]) ||
        !port.readDsi(0xa8, out[DsiClockControl]) || !port.readDsi(DsiInterrupt, out[InitialDsi])) return;
    if (out[DpuVersion] >> 16 != 0xa000 || !(ctl & (1u << 17)) || active != 2 || fetch != 0x30000 ||
        !validPair || stride != ZORN_SCANOUT_STRIDE || addr0 != address || addr1 != address ||
        (stride0 & 0xffff) != stride || (stride1 & 0xffff) != stride || out[DsiVersion] != 0x20080000 ||
        out[DsiControl] != 0x1f5 || (out[DsiClockControl] & 0x1f1f) != 0x1f1f) {
        out[Status] = WrongTopology;
        return;
    }
    if (out[InitialCtlStart] || out[InitialCtlFlush] || (out[InitialCtlEnable] & CtlDone) ||
        (out[InitialDsi] & (DsiDoneEnabled | DsiError))) {
        out[Status] = ExistingActivity;
        return;
    }
    if ((out[InitialAutoConfig] >> 31) || out[InitialAutoStatus] ||
        (flip && out[InitialAutoConfig] != options.requiredConfig)) {
        out[Status] = AutoRefreshActive;
        return;
    }

    out[Status] = ArmFailed;
    uint32_t ctlStatus = 0, start = 0, flush = 0, currentFrames = 0;
    const auto dsiEnables = out[InitialDsi] & DsiEnableMask;
    if (!port.lease() ||
        ((out[InitialCtlStatus] & CtlDone) && !port.writeMdp(Interrupt2Clear, CtlDone)) ||
        ((out[InitialDsi] & DsiDone) && !port.writeDsi(DsiInterrupt, dsiEnables | DsiDone)) ||
        !port.readMdp(Interrupt2Status, ctlStatus) || (ctlStatus & CtlDone) ||
        !port.readMdp(CtlStart, start) || start || !port.readMdp(CtlFlush, flush) || flush ||
        !port.readIntf(InterfaceFrames, currentFrames) || currentFrames != frames ||
        !port.readDsi(DsiInterrupt, out[LastDsi]) || (out[LastDsi] & (DsiDone | DsiError)) ||
        (out[LastDsi] & DsiEnableMask) != dsiEnables || !port.lease()) return;

    if (flip) {
        uint32_t busy = 0, config = 0;
        if (!port.readDsi(DsiHostStatus, busy) || (busy & DsiMdpBusy) ||
            !port.readIntf(AutoRefreshConfig, config) || config != options.requiredConfig) return;
    }
    uint32_t tearBefore = 0, tearAtBusy = 0;
    const bool tearBeforeValid = flip && options.timing && port.readIntf(TearReadCounter499, tearBefore);
    bool tearAtBusyValid = false;
    const uint64_t startUs = port.nowUs();
    if (deadlineReached(startUs)) return;
    out[Status] = ProgramUncertain;
    out[Sequence] = out[Retain] = 1;
    out[StartMs] = uint32_t(startUs / 1000);
    if (options.timing) options.timing->programmed = startUs;
    const uint32_t target = flip ? options.target : address;
    if (!port.writeMdp(Vig0Source, target) || !port.writeMdp(Vig1Source, target) ||
        !port.writeMdp(CtlFlush, VigFlush) || !port.writeMdp(CtlStart, 1)) return;
    if (options.notice) options.notice(options.noticeContext);

    out[Status] = Timeout;
    while (out[Polls] < 50 && port.nowUs() - startUs < DeadlineUs) {
        ++out[Polls];
        uint32_t currentUnderruns = 0;
        if (!port.lease() || !port.readMdp(CtlFlush, flush) || !port.readMdp(Interrupt2Status, ctlStatus) ||
            !port.readIntf(UnderrunCount, currentUnderruns) || currentUnderruns != underruns ||
            !port.readDsi(DsiInterrupt, out[LastDsi]) || (out[LastDsi] & DsiError) ||
            (out[LastDsi] & DsiEnableMask) != dsiEnables) {
            out[Status] = ObservationLost;
            return;
        }
        const uint64_t elapsed = port.nowUs() - startUs;
        if (elapsed >= DeadlineUs) return;
        // One-based elapsed encoding reserves zero for an unobserved event.
        if (!flush && !out[LatchUs]) out[LatchUs] = uint32_t(elapsed + 1);
        if ((ctlStatus & CtlDone) && !out[CtlUs]) out[CtlUs] = uint32_t(elapsed + 1);
        if ((out[LastDsi] & DsiDone) && !out[DsiUs]) out[DsiUs] = uint32_t(elapsed + 1);
        // DSI_STATUS bit 2 is the vendor's command-mode MDP busy indication.
        // A failed diagnostic read neither authorizes nor blocks retirement.
        if (flip && options.timing && !out[BusyUs] && !out[BusyReadFailed] &&
            !(out[LastDsi] & DsiDone)) {
            uint32_t status = 0;
            if (!port.readDsi(DsiHostStatus, status)) {
                out[BusyReadFailed] = 1;
            } else if (status & DsiMdpBusy) {
                const auto observed = port.nowUs() - startUs;
                if (observed < DeadlineUs) {
                    out[BusyUs] = uint32_t(observed + 1);
                    if (tearBeforeValid)
                        tearAtBusyValid = port.readIntf(TearReadCounter499, tearAtBusy);
                }
            }
        }
        if (!flush && (ctlStatus & CtlDone) && (out[LastDsi] & DsiDone)) {
            uint32_t config = 0, autoStatus = 0;
            out[Status] = ObservationLost;
            if (!port.readMdp(CtlStart, start) || start || !port.readIntf(AutoRefreshConfig, config) ||
                (config >> 31) || !port.readIntf(AutoRefreshStatus, autoStatus) || autoStatus ||
                !port.readIntf(InterfaceFrames, currentFrames) || !port.lease()) return;
            out[FrameDelta] = currentFrames - frames;
            uint32_t busy = 0;
            if (flip && (out[FrameDelta] != 1 || config != options.requiredConfig ||
                !port.readMdp(Vig0Source, addr0) || addr0 != target ||
                !port.readMdp(Vig1Source, addr1) || addr1 != target ||
                !port.readDsi(DsiHostStatus, busy))) return;
            if (flip && (busy & DsiMdpBusy)) {
                port.delayMs(1);
                continue;
            }
            uint32_t tearAtDone = 0;
            if (tearAtBusyValid && port.readIntf(TearReadCounter499, tearAtDone))
                out[TearPhase499] = uint32_t(tearPhase499(tearBefore, tearAtBusy, tearAtDone));
            if (!port.writeMdp(Interrupt2Clear, CtlDone) || !port.writeDsi(DsiInterrupt, dsiEnables | DsiDone)) return;
            if (flip && (!port.readMdp(Interrupt2Status, ctlStatus) || (ctlStatus & CtlDone) ||
                !port.readDsi(DsiInterrupt, out[LastDsi]) || (out[LastDsi] & (DsiDone | DsiError)) ||
                (out[LastDsi] & DsiEnableMask) != dsiEnables || !port.lease())) return;
            if (options.timing) {
                options.timing->pipe0 = addr0;
                options.timing->pipe1 = addr1;
                options.timing->completed = port.nowUs();
            }
            out[Retain] = 0;
            out[Status] = TransferObserved;
            return;
        }
        port.delayMs(1);
    }
}

} // namespace ZornDpuCommandTransfer339
