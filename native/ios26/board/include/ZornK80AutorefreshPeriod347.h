// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornDpuAutoRefreshTransfer340.h"
#include "ZornScanoutHandoff345.h"

namespace ZornK80AutorefreshPeriod347 {

namespace Auto = ZornDpuAutoRefreshTransfer340;
namespace Cmd = Auto::Cmd;
constexpr uint32_t Enabled = 1u << 31, ExternalTe = 1u << 20;
constexpr uint32_t TearSyncVsync = 0x288;
constexpr uint32_t Inherited = Enabled | 60, Comparison = Auto::LiveAutoConfig;
constexpr uint32_t Manual = Inherited & ~Enabled;
constexpr bool cadenceWriteValue(uint32_t value)
{
    const uint32_t enabled = value | Enabled;
    return enabled == Inherited || Auto::liveMode(Auto::Mode(enabled));
}
constexpr bool liveConfig(uint32_t value)
{
    return Auto::liveMode(Auto::Mode(value));
}
constexpr unsigned DrainPolls = 25, DrainPollMs = 2;

enum class State { NotQualified, StartChanged, TeDetached, Disabled, Drained, TeRestored, Applied };
struct Report {
    State state = State::NotQualified;
    uint32_t savedVsync = 0, lastBusy = 0, lastLine = 0, lastCounter = 0;
    unsigned polls = 0;
    bool keepResources = false;
};

// The actual present owner must have made BOTH buffers immutable and checked
// that both VIG pipes address the active buffer. Port writes are restricted to
// INTF1 TE config and autorefresh, with the live display lease held.
template<class Port>
Report change(Port &port, uint32_t from, uint32_t to, bool manual = false)
{
    Report out;
    uint32_t config = 0, dsi = 0, te = 0;
    const bool legal = (from == Inherited && liveConfig(to)) ||
                       (liveConfig(from) && to == Inherited) || (manual &&
                       ((from == Manual && (to == Inherited || to == Comparison)) ||
                        (to == Manual && (from == Inherited || from == Comparison))));
    if (!legal || !port.lease() || !port.readIntf(TearSyncVsync, out.savedVsync) ||
        !(out.savedVsync & ExternalTe) || !port.readIntf(Cmd::AutoRefreshConfig, config) ||
        config != from || !port.readTear(Auto::TearEnable, te) || (te & Auto::TearDoneMask) ||
        !port.readDsi(Cmd::DsiInterrupt, dsi) || (dsi & (Cmd::DsiDoneEnabled | Cmd::DsiError))) return out;

    auto writeVerify = [&](uint32_t off, uint32_t value) {
        uint32_t readback = 0;
        return port.lease() && port.writeIntf(off, value) && port.readIntf(off, readback) && readback == value;
    };
    const uint32_t detached = out.savedVsync & ~ExternalTe;
    out.keepResources = true;
    out.state = State::StartChanged;
    if (!writeVerify(TearSyncVsync, detached)) return out;
    out.state = State::TeDetached;
    if (!writeVerify(Cmd::AutoRefreshConfig, from & ~Enabled)) return out;
    out.state = State::Disabled;

    // The vendor command encoder detaches external TE before disabling auto
    // refresh. Check the DSI command MDP engine, INTF autorefresh and its
    // write-line interval. Require two consecutive quiet, identical counters
    // before the next input is armed. Never touch the debug-bus or write ptr.
    bool previousQuiet = false;
    const uint64_t start = port.nowUs();
    uint64_t last = start;
    while (out.polls < DrainPolls) {
        port.delayMs(DrainPollMs);
        ++out.polls;
        const uint64_t now = port.nowUs();
        uint32_t verifyTe = 0, dsiStatus = 0;
        const uint32_t previous = out.lastCounter;
        if (now <= last || now - start > 50000 || !port.lease() ||
            !port.readIntf(TearSyncVsync, verifyTe) || verifyTe != detached ||
            !port.readIntf(Cmd::AutoRefreshConfig, config) || config != (from & ~Enabled) ||
            !port.readIntf(Cmd::AutoRefreshStatus, out.lastBusy) ||
            !port.readIntf(Auto::WriteLine, out.lastLine) ||
            !port.readIntf(Cmd::InterfaceFrames, out.lastCounter) ||
            !port.readDsi(Auto::DsiStatus, dsiStatus) ||
            !port.readDsi(Cmd::DsiInterrupt, dsi) || (dsi & (Cmd::DsiDoneEnabled | Cmd::DsiError))) return out;
        last = now;
        const bool quiet = !out.lastBusy && !(dsiStatus & Auto::DsiCmdMdpBusy) &&
                           (!out.lastLine || out.lastLine >= ZORN_SCANOUT_HEIGHT);
        if (quiet && previousQuiet && previous == out.lastCounter) {
            out.state = State::Drained;
            break;
        }
        previousQuiet = quiet;
    }
    if (out.state != State::Drained) return out;
    if (!writeVerify(TearSyncVsync, out.savedVsync)) return out;
    out.state = State::TeRestored;
    if (!writeVerify(Cmd::AutoRefreshConfig, to)) return out;
    out.state = State::Applied;
    // This completed MMIO step alone cannot authorize dropping the owner.
    // A caller must observe fresh DSI completion and eventually restore the
    // retained mode or intentionally keep owning the live scanout.
    return out;
}

} // namespace ZornK80AutorefreshPeriod347
