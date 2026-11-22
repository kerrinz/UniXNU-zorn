// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include "ZornK80ManualLive445.h"

namespace M = ZornK80ManualLive445;
namespace C = M::Cmd;
namespace P = M::Cadence;
constexpr auto Front = ZORN_SCANOUT_FRONT;
constexpr auto Back = ZORN_SCANOUT_BACK;

struct Port {
    uint64_t micros = 1000, started = 0;
    uint32_t pipe0 = Front, pipe1 = Front, flush = 0, start = 0;
    uint32_t ctl = 0, dsi = 0, frames = UINT32_MAX, config = P::Manual;
    uint32_t writes = 0, commands = 0, frameAdvance = 1;
    bool neverComplete = false, ackStuck = false, wrongLatch = false;

    bool lease() const { return true; }
    uint64_t nowUs() const { return micros; }
    void delayMs(unsigned ms)
    {
        micros += ms * 1000;
        if (!start || micros - started < 8000 || neverComplete) return;
        start = flush = 0;
        ctl = C::CtlDone;
        dsi = C::DsiDone;
        frames += frameAdvance;
        if (wrongLatch) pipe1 = pipe0 == Front ? Back : Front;
    }
    bool readMdp(uint32_t offset, uint32_t &value) const
    {
        switch (offset) {
        case 0: value = 0xa0000000; break;
        case C::CtlTop: value = 1u << 17; break;
        case C::CtlIntfActive: value = 2; break;
        case C::CtlFetchActive: value = 0x30000; break;
        case C::CtlStart: value = start; break;
        case C::CtlFlush: value = flush; break;
        case C::Vig0Source: value = pipe0; break;
        case C::Vig1Source: value = pipe1; break;
        case C::Vig0Stride: case C::Vig1Stride: value = ZORN_SCANOUT_STRIDE; break;
        case C::Interrupt2Enable: value = 0; break;
        case C::Interrupt2Status: value = ctl; break;
        default: return false;
        }
        return true;
    }
    bool writeMdp(uint32_t offset, uint32_t value)
    {
        assert(config == P::Manual);
        ++writes;
        switch (offset) {
        case C::Vig0Source: case C::Vig1Source:
            assert(!start && (value == Front || value == Back));
            (offset == C::Vig0Source ? pipe0 : pipe1) = value;
            break;
        case C::CtlFlush: assert(value == C::VigFlush); flush = value; break;
        case C::CtlStart:
            assert(value == 1 && !start && flush == C::VigFlush && pipe0 == pipe1);
            start = value;
            started = micros;
            ++commands;
            break;
        case C::Interrupt2Clear: assert(value == C::CtlDone); if (!ackStuck) ctl = 0; break;
        default: return false;
        }
        return true;
    }
    bool readIntf(uint32_t offset, uint32_t &value) const
    {
        switch (offset) {
        case C::AutoRefreshConfig: value = config; break;
        case C::AutoRefreshStatus: case C::UnderrunCount: value = 0; break;
        case C::InterfaceFrames: value = frames; break;
        default: return false;
        }
        return true;
    }
    bool readDsi(uint32_t offset, uint32_t &value) const
    {
        switch (offset) {
        case 0: value = 0x20080000; break;
        case 4: value = 0x1f5; break;
        case 0xa8: value = 0x1f1f; break;
        case C::DsiInterrupt: value = dsi; break;
        case C::DsiHostStatus: value = start ? C::DsiMdpBusy : 0; break;
        default: return false;
        }
        return true;
    }
    bool writeDsi(uint32_t offset, uint32_t value)
    {
        assert(offset == C::DsiInterrupt && value == C::DsiDone);
        ++writes;
        dsi = 0;
        return true;
    }
};

struct Pending {
    Port &port;
    M::Ownership &buffers;
    uint64_t previous;
    unsigned notices = 0;
    static void inspect(void *context)
    {
        auto &p = *static_cast<Pending *>(context);
        assert(p.port.start && !p.port.ctl && !p.port.dsi);
        assert(!p.buffers.writableAddress() && p.buffers.shown().sequence == p.previous);
        ++p.notices;
    }
};

void retained(Port &port, uint32_t status)
{
    M::Ownership buffers;
    uint32_t result[C::Words]{};
    Pending pending{port, buffers, 0};
    assert(!M::present(port, buffers, 1, 1, Back, 1, 1, 100000, result, Pending::inspect, &pending));
    assert(result[C::Status] == status && result[C::Retain]);
    assert(port.commands == 1 && pending.notices == 1 && port.micros <= 51000);
    assert(buffers.uncertain() && !buffers.writableAddress() && !buffers.originalRestored());
    const auto writes = port.writes;
    assert(!M::present(port, buffers, 2, 2, Front, 1, 1, 0, result));
    assert(port.writes == writes);
}

int main()
{
    Port port;
    M::Ownership buffers;
    uint32_t missed[C::Words]{}, first[C::Words]{}, second[C::Words]{};
    assert(!M::present(port, buffers, 1, 1, Back, 1, 1, port.micros, missed));
    assert(missed[C::Status] == C::ArmFailed && !port.writes && buffers.originalRestored());
    Pending pending{port, buffers, 0};
    assert(M::present(port, buffers, 2, UINT32_MAX, Back, 1, 1, 100000, first, Pending::inspect, &pending));
    assert(port.frames == 0 && buffers.writableAddress() == Front && pending.notices == 1);
    assert(buffers.shown().sequence == 2 && buffers.shown().to == Back && first[C::FrameDelta] == 1);
    pending.previous = 2;
    const auto ready = port.nowUs();
    assert(M::present(port, buffers, 3, 0, Front, ready, ready, 0, second, Pending::inspect, &pending));
    assert(buffers.originalRestored() && buffers.writableAddress() == Back && pending.notices == 2);
    assert(port.frames == 1 && port.commands == 2 && buffers.shown().swap == 0);

    Port timedOut, noAdvance, unlatched, lostAck;
    timedOut.neverComplete = true;
    retained(timedOut, C::Timeout);
    noAdvance.frameAdvance = 0;
    retained(noAdvance, C::ObservationLost);
    unlatched.wrongLatch = true;
    retained(unlatched, C::ObservationLost);
    lostAck.ackStuck = true;
    retained(lostAck, C::ObservationLost);

    Port stale;
    stale.pipe1 = Back;
    M::Ownership unknown;
    uint32_t rejected[C::Words]{};
    assert(!M::present(stale, unknown, 1, 1, Back, 1, 1, 0, rejected));
    assert(rejected[C::Status] == C::WrongTopology && !stale.writes);
    assert(unknown.uncertain() && !unknown.writableAddress());
    std::puts("PASS manual double-buffer completion, restore, wraps, deadline, and retained buffers");
}
