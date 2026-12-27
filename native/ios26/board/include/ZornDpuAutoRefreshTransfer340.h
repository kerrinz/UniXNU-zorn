// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornDpuCommandTransfer339.h"
#include "ZornScanoutHandoff345.h"

namespace ZornDpuAutoRefreshTransfer340 {

namespace Cmd = ZornDpuCommandTransfer339;

// pineapple-sde-common.dtsi and the archived K80 FDT select INTF1 for DSI0.
// MiCode sde_hw_interrupts.c defines the tear bank and its W1C event bits.
enum : uint32_t {
    TearIrqBase = 0x36800, TearEnable = 0, TearStatus = 4, TearClear = 8, TearBytes = 12,
    AutoKickoff = 1, WritePointerIrq = 2, TearDoneMask = AutoKickoff | WritePointerIrq,
    TearCounterInit = 0x294, TearReadCounter = 0x298, WriteLine = 0x2b0, InheritedAutoConfig = 0x8000003c, PendingFlush = 1, WriteAdvanced = 2,
};
enum TransferFailure : uint32_t {
    SampleFailed = 1, UnexpectedFlush, ClockRegressed, PollGap,
    DoneWithoutLatchedKickoff, AutoStatusUnreadable, AutoRefreshBusy,
    FrameCounterUnreadable, LeaseLost, CompletionAckFailed, FrameDeltaMismatch,
    SourceUnreadable, SourceMismatch, FirstSourceWrite, SecondSourceWrite,
    FlushWrite, ProgramSampleFailed, FlushNotPending, EventsAlreadyActive, WriteLineAdvanced,
};
enum Result : uint32_t {
    NotRun, RouteUnavailable, GopBusy, LeaseUnavailable, ReadUnavailable,
    ExistingActivity, WrongTopology, AutoConfigChanged, ArmFailed,
    ProgramUncertain, ObservationLost, Timeout, TransferObserved, PriorDsiNotIdle,
};
enum Field : unsigned {
    Status, Sequence, Retain, StartMs, LatchUs, KickoffUs, DsiUs, Polls, FrameDelta,
    InitialAutoConfig, InitialAutoStatus, InitialTearEnable, InitialTear, InitialDsi,
    LastDsi, LastTear, InitialWriteLine, LastWriteLine, MaxGapUs, InitialInterfaceFrame,
    PixelClock, ByteClock, ByteIntfClock, EscapeClock, Evidence, Words,
};
inline constexpr uint32_t DeadlineUs = 1350000;
inline constexpr uint32_t MaxPolls = 1350;
constexpr uint32_t LiveAutoConfig = 0x80000002;
enum class Mode : uint32_t {
    Inherited = InheritedAutoConfig,
    Live = LiveAutoConfig,
    LiveOneTe = 0x80000001,
};
constexpr bool liveMode(Mode mode)
{
    return mode == Mode::Live || mode == Mode::LiveOneTe;
}
enum Refusal : uint32_t {
    CtlBusy = 1, AutoBusy = 2, TearOwned = 4, DsiOwnedOrError = 8,
    ArmLease = 16, ArmAck = 32, ArmRead = 64, ArmDirty = 128, ArmDeadline = 256,
    ArmTearAdvanced = 512, ArmSamplingGap = 1024, ArmLatePhase = 2048, ArmEpochChanged = 4096,
};
// Bits are interpreted in the context of the result. WrongTopology uses
// these bits; ExistingActivity and ArmFailed retain their refusal masks.
enum TopologyRefusal : uint32_t {
    DpuVersionMismatch = 1, CtlModeMismatch = 2, CtlRouteMismatch = 4,
    BufferPairMismatch = 8, ActiveSourceMismatch = 16, StrideMismatch = 32,
    DsiVersionMismatch = 64, DsiControlMismatch = 128, DsiLaneStateMismatch = 256,
};
// DSI host 2.8 uses the vendor command-mode MDP busy bit at DSI_STATUS.
constexpr uint32_t DsiStatus = 0x08, DsiCmdMdpBusy = 1u << 2;
constexpr uint32_t PriorDsiWaitUs = 16667;
constexpr uint32_t MaxIdlePolls = (PriorDsiWaitUs + 999) / 1000;
constexpr uint32_t ArmSampleBudgetUs = 250;
struct IdleWait {
    uint32_t elapsedUs = 0;
    bool attempted = false, idle = false;
};
struct Timing {
    uint64_t programmed = 0, completed = 0;
    uint32_t source0 = 0, source1 = 0, guard = 0;
    IdleWait wait;
    TransferFailure transferFailure{};
};
inline constexpr uint32_t ObservationGapUs = 50000;
struct TearArmWindow {
    uint32_t initialLine = 0;
    uint32_t safeLines = 0;

    bool permits(uint32_t counter) const
    {
        const uint32_t line = counter & 0xffffu;
        return safeLines && line >= initialLine && line - initialLine < safeLines;
    }
};

// The low half of INTF_TEAR_INT_COUNT_VAL is the current read line.
// A pre-wrap sample gives a lower bound on that period's line advance.
template<class Port>
TearArmWindow measureTearArmWindow(Port &port, uint64_t stopUs)
{
    const uint64_t started = port.nowUs();
    if (started >= stopUs || !port.lease()) return {};
    constexpr uint32_t maxSamples = 48;
    constexpr uint32_t maxWindowUs = maxSamples * 1000;
    uint32_t initial = 0, previous = 0;
    if (!port.readIntf(TearCounterInit, initial) || !initial || initial > 0xffff ||
        !port.readIntf(TearReadCounter, previous)) return {};
    uint32_t minAdvance = UINT32_MAX;
    unsigned edges = 0;
    for (unsigned i = 0; i < maxSamples; ++i) {
        port.delayMs(1);
        const uint64_t now = port.nowUs();
        if (now < started || now - started >= maxWindowUs || now >= stopUs || !port.lease()) return {};
        uint32_t next = 0;
        if (!port.readIntf(TearReadCounter, next)) return {};
        const uint32_t lastLine = previous & 0xffffu, line = next & 0xffffu;
        const uint16_t frameAdvance = uint16_t((next >> 16) - (previous >> 16));
        if (frameAdvance == 1 && line >= initial && lastLine > line) {
            const uint32_t advance = lastLine - initial;
            if (advance < minAdvance) minAdvance = advance;
            if (++edges == 2) {
                // Keep at least the last third of the shorter observed line
                // advance free for TE jitter and the VIG/CTL stores.
                return {initial, minAdvance * 2 / 3};
            }
        } else if (frameAdvance) {
            edges = 0;
            minAdvance = UINT32_MAX;
        }
        previous = next;
    }
    return {};
}

// After a late-phase refusal, wait read-only for a new usable window.
// Busy engines and absent counters never publish write permission here.
template<class Port>
bool waitForTearArmWindow(Port &port, const TearArmWindow &window, uint64_t deadline)
{
    const uint64_t started = port.nowUs();
    constexpr unsigned maxSamples = 12;
    constexpr uint64_t maxWaitUs = maxSamples * 1000;
    for (unsigned i = 0; i < maxSamples; ++i) {
        const uint64_t now = port.nowUs();
        if (now < started || now - started >= maxWaitUs || now >= deadline || !port.lease()) return false;
        uint32_t counter = 0;
        if (!port.readIntf(TearReadCounter, counter)) return false;
        if (window.permits(counter)) {
            uint32_t busy = 0, dsi = 0;
            if (!port.readIntf(Cmd::AutoRefreshStatus, busy) || !port.readDsi(DsiStatus, dsi)) return false;
            if (!busy && !(dsi & DsiCmdMdpBusy)) {
                const uint64_t checked = port.nowUs();
                return checked >= now && checked - started < maxWaitUs && checked < deadline;
            }
        }
        port.delayMs(1);
    }
    return false;
}

using PendingFlushNotice = void (*)(void *);
using CompletionDelay = void (*)(uint32_t us);
constexpr uint32_t LiveDeadlineUs = 100000;
constexpr uint32_t OneTeCompletionIntervalUs = 500;

// Track one same-buffer flush while leaving autorefresh, the panel commands,
// the interrupt enables, and the scanout address unchanged. The caller holds
// the existing display lease and the GOP writer lock.
template <typename Port>
void run(Port &port, uint32_t address, uint32_t stride, uint32_t (&out)[Words], uint32_t target = 0,
         Mode mode = Mode::Inherited, Timing *timing = nullptr, uint64_t deadline = 0,
         PendingFlushNotice notice = nullptr, void *noticeContext = nullptr,
         CompletionDelay completionDelay = nullptr, const TearArmWindow *armWindow = nullptr)
{
    if (timing) *timing = {};
    const uint32_t configExpected = uint32_t(mode);
    out[Status] = AutoConfigChanged;
    const bool live = liveMode(mode);
    if (mode != Mode::Inherited && (!live || !target)) return;
    const uint32_t deadlineUs = live ? LiveDeadlineUs : DeadlineUs;
    const bool qualifiedTwoTe = mode == Mode::Live && armWindow && armWindow->safeLines;
    const bool quickCompletion = completionDelay && (mode == Mode::LiveOneTe || qualifiedTwoTe);
    uint32_t maxPolls = live ? LiveDeadlineUs / 1000 : MaxPolls;
    out[Status] = LeaseUnavailable;
    if (!port.lease()) return;
    uint32_t ctl = 0, active = 0, fetch = 0, addr0 = 0, addr1 = 0, stride0 = 0, stride1 = 0;
    uint32_t underruns = 0, start = 0, flush = 0, dpuVersion = 0, dsiVersion = 0, dsiControl = 0, laneStatus = 0;
    uint32_t dsiActivity = 0;
    out[Status] = ReadUnavailable;
    auto snapshot = [&] {
        return port.readMdp(0, dpuVersion) && port.readMdp(Cmd::CtlTop, ctl) &&
            port.readMdp(Cmd::CtlIntfActive, active) && port.readMdp(Cmd::CtlFetchActive, fetch) &&
            port.readMdp(Cmd::CtlFlush, flush) && port.readMdp(Cmd::CtlStart, start) &&
            port.readMdp(Cmd::Vig0Source, addr0) && port.readMdp(Cmd::Vig1Source, addr1) &&
            port.readMdp(Cmd::Vig0Stride, stride0) && port.readMdp(Cmd::Vig1Stride, stride1) &&
            port.readIntf(Cmd::AutoRefreshConfig, out[InitialAutoConfig]) &&
            port.readIntf(Cmd::AutoRefreshStatus, out[InitialAutoStatus]) &&
            port.readIntf(Cmd::UnderrunCount, underruns) && port.readIntf(Cmd::InterfaceFrames, out[InitialInterfaceFrame]) &&
            port.readTear(TearEnable, out[InitialTearEnable]) && port.readTear(TearStatus, out[InitialTear]) &&
            port.readDsi(0, dsiVersion) && port.readDsi(4, dsiControl) &&
            port.readDsi(0xa8, laneStatus) && port.readDsi(Cmd::DsiInterrupt, out[InitialDsi]) &&
            (!live || port.readDsi(DsiStatus, dsiActivity));
    };
    if (!snapshot()) return;
    // The caller has locked the real GOP writer and made the requested
    // destination immutable and DMA-visible. Only a cross-buffer transition
    // inside the witnessed K80 splash reservation is supported.
    const bool bufferPair = !target ? address == ZORN_SCANOUT_FRONT :
        (address == ZORN_SCANOUT_FRONT && target == ZORN_SCANOUT_BACK) ||
        (address == ZORN_SCANOUT_BACK && target == ZORN_SCANOUT_FRONT);
    auto failures = [&] {
        uint32_t topology = 0;
        if (dpuVersion != 0xa0000000) topology |= DpuVersionMismatch;
        if (!(ctl & (1u << 17))) topology |= CtlModeMismatch;
        if (active != 2 || fetch != 0x30000) topology |= CtlRouteMismatch;
        if (!bufferPair) topology |= BufferPairMismatch;
        if (addr0 != address || addr1 != address) topology |= ActiveSourceMismatch;
        if (stride != ZORN_SCANOUT_STRIDE || (stride0 & 0xffff) != stride || (stride1 & 0xffff) != stride)
            topology |= StrideMismatch;
        if (dsiVersion != 0x20080000) topology |= DsiVersionMismatch;
        if (dsiControl != 0x1f5) topology |= DsiControlMismatch;
        if ((laneStatus & 0x1f1f) != 0x1f1f) topology |= DsiLaneStateMismatch;
        return topology;
    };
    auto transportOwned = [&] {
        return start || flush || (out[InitialTearEnable] & TearDoneMask) ||
            (out[InitialDsi] & (Cmd::DsiDoneEnabled | Cmd::DsiError));
    };
    auto transferBusy = [&] {
        return out[InitialAutoStatus] || (dsiActivity & DsiCmdMdpBusy);
    };
    uint32_t topology = failures();
    // An inherited transfer can remain active after the lanes report stop
    // state. Wait read-only for both the DPU and the DSI command MDP engine.
    if (live && deadline && !(topology & ~DsiLaneStateMismatch) &&
        (topology || transferBusy()) && out[InitialAutoConfig] == configExpected && !transportOwned()) {
        const uint32_t originalUnderruns = underruns, originalTearEnable = out[InitialTearEnable];
        const uint32_t originalDsiEnable = out[InitialDsi] & Cmd::DsiEnableMask;
        const uint64_t since = port.nowUs();
        const uint64_t remaining = deadline > since ? deadline - since : 0;
        const uint64_t limit = since + (remaining < PriorDsiWaitUs ? remaining : PriorDsiWaitUs);
        if (timing) timing->wait.attempted = true;
        bool idle = false;
        uint64_t now = since;
        for (uint32_t n = 0; n < MaxIdlePolls && now < limit; ++n) {
            port.delayMs(1);
            now = port.nowUs();
            if (now < since) break;
            if (timing) timing->wait.elapsedUs = now - since > UINT32_MAX ? UINT32_MAX : uint32_t(now - since);
            if (now >= limit) break;
            out[Status] = LeaseUnavailable;
            if (!port.lease()) return;
            out[Status] = ReadUnavailable;
            if (!snapshot()) return;
            topology = failures();
            if (topology & ~DsiLaneStateMismatch) break;
            if (out[InitialAutoConfig] != configExpected || transportOwned() || underruns != originalUnderruns ||
                out[InitialTearEnable] != originalTearEnable || (out[InitialDsi] & Cmd::DsiEnableMask) != originalDsiEnable)
                break;
            const uint64_t checked = port.nowUs();
            if (checked < now || checked >= limit) break;
            if (timing) timing->wait.elapsedUs = uint32_t(checked - since);
            if (!topology && !transferBusy()) {
                idle = true;
                break;
            }
            now = checked;
        }
        if (idle && port.nowUs() >= deadline) idle = false;
        if (timing) timing->wait.idle = idle;
        if (!idle && !(topology & ~DsiLaneStateMismatch)) {
            out[Status] = PriorDsiNotIdle;
            return;
        }
    }
    if (topology) {
        out[Status] = WrongTopology;
        if (timing) timing->guard = topology;
        return;
    }
    if (out[InitialAutoConfig] != configExpected) {
        out[Status] = AutoConfigChanged;
        return;
    }
    if (start || flush || out[InitialAutoStatus] || (out[InitialTearEnable] & TearDoneMask) ||
        (out[InitialDsi] & (Cmd::DsiDoneEnabled | Cmd::DsiError))) {
        out[Status] = ExistingActivity;
        if (timing) timing->guard = (start || flush ? CtlBusy : 0u) |
            (out[InitialAutoStatus] ? AutoBusy : 0u) |
            ((out[InitialTearEnable] & TearDoneMask) ? TearOwned : 0u) |
            ((out[InitialDsi] & (Cmd::DsiDoneEnabled | Cmd::DsiError)) ? DsiOwnedOrError : 0u);
        return;
    }

    if (live && (dsiActivity & DsiCmdMdpBusy)) {
        out[Status] = PriorDsiNotIdle;
        return;
    }

    const uint32_t initialDsiEnables = out[InitialDsi] & Cmd::DsiEnableMask;
    auto sample = [&] {
        uint32_t enables = 0, config = 0, currentUnderruns = 0;
        return port.lease() &&
            port.readMdp(Cmd::CtlFlush, flush) && port.readMdp(Cmd::CtlStart, start) && !start &&
            port.readIntf(Cmd::AutoRefreshConfig, config) && config == configExpected &&
            port.readIntf(Cmd::UnderrunCount, currentUnderruns) && currentUnderruns == underruns &&
            port.readTear(TearEnable, enables) && enables == out[InitialTearEnable] &&
            port.readTear(TearStatus, out[LastTear]) &&
            port.readIntf(WriteLine, out[LastWriteLine]) &&
            port.readDsi(Cmd::DsiInterrupt, out[LastDsi]) && !(out[LastDsi] & Cmd::DsiError) &&
            (out[LastDsi] & Cmd::DsiEnableMask) == initialDsiEnables;
    };
    auto clean = [&] {
        uint32_t busy = 0;
        return !(out[LastTear] & TearDoneMask) && !(out[LastDsi] & Cmd::DsiDone) &&
            port.readIntf(Cmd::AutoRefreshStatus, busy) && !busy;
    };
    auto acknowledge = [&] {
        const uint32_t tear = out[LastTear] & TearDoneMask;
        return (!tear || port.writeTear(TearClear, tear)) &&
            (!(out[LastDsi] & Cmd::DsiDone) ||
             port.writeDsi(Cmd::DsiInterrupt, initialDsiEnables | Cmd::DsiDone));
    };

    out[Status] = ArmFailed;
    out[LastTear] = out[InitialTear];
    out[LastDsi] = out[InitialDsi];
    // The previous observation may have raced a periodic kickoff. Sample
    // the physical command status before ACK and again before source writes.
    auto wireIdle = [&]() -> uint32_t {
        if (!live) return 0;
        uint32_t autoStatus = 0, activity = 0;
        if (!port.readIntf(Cmd::AutoRefreshStatus, autoStatus) || !port.readDsi(DsiStatus, activity))
            return ArmRead;
        return autoStatus || (activity & DsiCmdMdpBusy) ? ArmDirty : 0u;
    };
    // Capture the 16-bit external-TE frame count before arming. A new
    // edge during ACK/idle sampling belongs to the pre-programming epoch.
    const uint64_t armStart = live ? port.nowUs() : 0;
    uint32_t tearBefore = 0;
    uint32_t beforeAck = !port.lease() ? ArmLease : wireIdle();
    if (!beforeAck && live && !port.readIntf(TearReadCounter, tearBefore)) beforeAck = ArmRead;
    const uint32_t refusal = beforeAck ? beforeAck : !acknowledge() ? ArmAck :
        !sample() ? ArmRead : (flush || !clean()) ? ArmDirty : wireIdle();
    if (refusal) {
        if (timing) timing->guard = refusal;
        return;
    }
    if (live) {
        uint32_t tear = 0, dsi = 0, latestFlush = 0, tearAfter = 0;
        // A completed autonomous scan before this qualified arm cannot
        // count toward the transfer we're about to program. Capture the
        // new baseline inside the epoch guarded by tearBefore/tearAfter.
        if ((qualifiedTwoTe && !port.readIntf(Cmd::InterfaceFrames, out[InitialInterfaceFrame])) ||
            !port.readTear(TearStatus, tear) || !port.readDsi(Cmd::DsiInterrupt, dsi) ||
            !port.readMdp(Cmd::CtlFlush, latestFlush) || !port.readIntf(TearReadCounter, tearAfter)) {
            if (timing) timing->guard = ArmRead;
            return;
        }
        if ((tear & TearDoneMask) || (dsi & (Cmd::DsiDone | Cmd::DsiError)) ||
            (dsi & Cmd::DsiEnableMask) != initialDsiEnables || latestFlush) {
            if (timing) timing->guard = ArmTearAdvanced;
            return;
        }
        if ((tearAfter >> 16) != (tearBefore >> 16)) {
            if (timing) timing->guard = qualifiedTwoTe ? ArmEpochChanged : ArmTearAdvanced;
            return;
        }
        if (armWindow && !armWindow->permits(tearAfter)) {
            if (timing) timing->guard = ArmLatePhase;
            return;
        }
    }
    out[InitialWriteLine] = out[LastWriteLine];

    const uint64_t began = port.nowUs();
    if (live && (began < armStart || began - armStart > ArmSampleBudgetUs)) {
        if (timing) timing->guard = ArmSamplingGap;
        return;
    }
    if (deadline && began >= deadline) {
        if (timing) timing->guard = ArmDeadline;
        return;
    }
    out[Status] = ProgramUncertain;
    out[Sequence] = out[Retain] = 1;
    if (timing) timing->programmed = began;
    out[StartMs] = uint32_t(began / 1000);
    // After the first attempted source store, a refusal retains the two
    // buffers and all controller resources. Never retry unknown scanout.
    auto programFailed = [&](TransferFailure reason) {
        if (timing) timing->transferFailure = reason;
    };
    if (target && !port.writeMdp(Cmd::Vig0Source, target)) {
        programFailed(FirstSourceWrite);
        return;
    }
    if (target && !port.writeMdp(Cmd::Vig1Source, target)) {
        programFailed(SecondSourceWrite);
        return;
    }
    if (!port.writeMdp(Cmd::CtlFlush, Cmd::VigFlush)) {
        programFailed(FlushWrite);
        return;
    }
    if (!sample()) {
        programFailed(ProgramSampleFailed);
        return;
    }
    if (flush != Cmd::VigFlush) {
        programFailed(FlushNotPending);
        return;
    }
    if (!clean()) {
        programFailed(EventsAlreadyActive);
        return;
    }
    if (out[LastWriteLine] != out[InitialWriteLine]) {
        programFailed(WriteLineAdvanced);
        return;
    }
    out[Evidence] = PendingFlush;
    // The flush is confirmed and refusal from here retains both buffers.
    // Admission may queue a successor while we still own the current scanout.
    if (live && notice) notice(noticeContext);

    auto lost = [&](TransferFailure reason) {
        if (timing) timing->transferFailure = reason;
        out[Status] = ObservationLost;
    };
    out[Status] = Timeout;
    uint64_t previous = began;
    bool waitingForIdle = false;
    while (out[Polls] < maxPolls && port.nowUs() - began < deadlineUs) {
        ++out[Polls];
        if (!sample()) {
            lost(SampleFailed);
            return;
        }
        if (flush & ~Cmd::VigFlush) {
            lost(UnexpectedFlush);
            return;
        }
        const uint64_t now = port.nowUs();
        const uint64_t elapsed = now - began;
        if (elapsed >= deadlineUs) return;
        if (now < previous) {
            lost(ClockRegressed);
            return;
        }
        const uint64_t gap = now - previous;
        previous = now;
        if (gap > out[MaxGapUs]) out[MaxGapUs] = uint32_t(gap);
        if (gap > ObservationGapUs) {
            lost(PollGap);
            return;
        }
        const uint32_t observedAt = uint32_t(elapsed + 1);
        if (!flush && !out[LatchUs]) out[LatchUs] = observedAt;
        if (out[LastWriteLine] && out[LastWriteLine] != out[InitialWriteLine] &&
            (out[LastTear] & AutoKickoff)) out[Evidence] |= WriteAdvanced;
        if ((out[LastTear] & TearDoneMask) == TearDoneMask && (out[Evidence] & WriteAdvanced) &&
            !out[KickoffUs]) out[KickoffUs] = observedAt;
        if (waitingForIdle && !(out[LastDsi] & Cmd::DsiDone)) {
            lost(AutoRefreshBusy);
            return;
        }
        if (out[LastDsi] & Cmd::DsiDone) {
            if (flush || !out[LatchUs] || !out[KickoffUs]) {
                lost(DoneWithoutLatchedKickoff);
                return;
            }
            if (!out[DsiUs]) out[DsiUs] = observedAt;
            uint32_t autoStatus = 0, currentFrames = 0, dsiStatus = 0;
            if (!port.readIntf(Cmd::AutoRefreshStatus, autoStatus)) {
                lost(AutoStatusUnreadable);
                return;
            }
            if (qualifiedTwoTe && !port.readDsi(DsiStatus, dsiStatus)) {
                lost(SampleFailed);
                return;
            }
            if (!port.readIntf(Cmd::InterfaceFrames, currentFrames)) {
                lost(FrameCounterUnreadable);
                return;
            }
            if (autoStatus || (dsiStatus & DsiCmdMdpBusy)) {
                if (mode != Mode::Live || !armWindow || !armWindow->safeLines || !target) {
                    lost(AutoRefreshBusy);
                    return;
                }
                // Done is latched before the command engine reports idle.
                // Preserve both slots and do not acknowledge while busy.
                // Multiple advances leave the submitted transfer uncertain.
                out[FrameDelta] = currentFrames - out[InitialInterfaceFrame];
                if (out[FrameDelta] > 1) {
                    lost(FrameDeltaMismatch);
                    return;
                }
                waitingForIdle = true;
                if (timing) timing->transferFailure = AutoRefreshBusy;
                if (quickCompletion) {
                    const uint32_t remaining = deadlineUs - uint32_t(elapsed);
                    completionDelay(remaining < OneTeCompletionIntervalUs ? remaining : OneTeCompletionIntervalUs);
                } else {
                    port.delayMs(1);
                }
                continue;
            }
            if (!port.lease()) {
                lost(LeaseLost);
                return;
            }
            if (!acknowledge()) {
                lost(CompletionAckFailed);
                return;
            }
            out[FrameDelta] = currentFrames - out[InitialInterfaceFrame];
            if (target) {
                if (out[FrameDelta] != 1) {
                    lost(FrameDeltaMismatch);
                    return;
                }
                auto sourceMatches = [&](uint32_t reg, uint32_t &address) {
                    if (!port.readMdp(reg, address)) {
                        lost(SourceUnreadable);
                        return false;
                    }
                    if (address != target) {
                        lost(SourceMismatch);
                        return false;
                    }
                    return true;
                };
                if (!sourceMatches(Cmd::Vig0Source, addr0) || !sourceMatches(Cmd::Vig1Source, addr1)) return;
            }
            if (timing) {
                timing->completed = now;
                timing->source0 = addr0;
                timing->source1 = addr1;
                timing->transferFailure = {};
            }
            out[Retain] = 0;
            out[Status] = TransferObserved;
            return;
        }
        if (quickCompletion && out[LatchUs] && out[KickoffUs]) {
            // Once the latch and both tear events with a write-line advance
            // are owned, observe DSI completion more closely. Keep the
            // existing absolute transfer budget and MMIO/ownership checks.
            if (mode == Mode::LiveOneTe) maxPolls = LiveDeadlineUs / OneTeCompletionIntervalUs;
            const uint32_t remaining = deadlineUs - uint32_t(elapsed);
            completionDelay(remaining < OneTeCompletionIntervalUs ? remaining : OneTeCompletionIntervalUs);
        } else {
            port.delayMs(1);
        }
    }
}

} // namespace ZornDpuAutoRefreshTransfer340
