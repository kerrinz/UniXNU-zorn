// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include "ZornK80ManualProbe444.h"

namespace M = ZornK80ManualProbe444;
namespace D = M::Cmd;
namespace P = M::Cadence;
namespace A = P::Auto;

struct Port {
    uint32_t config = P::Inherited, vsync = P::ExternalTe | 0x102;
    uint32_t ctl = 0, dsi = 0, flush = 0, start = 0, frames = 200;
    uint64_t micros = 0, started = 0;
    unsigned commands = 0, sourceWrites = 0;
    bool noCompletion = false, noFrameAdvance = false, refuseRestore = false, irqOwned = false;

    bool lease() const { return true; }
    uint64_t nowUs() const { return micros; }
    void delayMs(unsigned ms)
    {
        micros += ms * 1000;
        if (start && micros - started >= 8000 && !noCompletion) {
            start = flush = 0; ctl = D::CtlDone; dsi = D::DsiDone;
            if (!noFrameAdvance) ++frames;
        }
    }
    bool readMdp(uint32_t offset, uint32_t &value) const
    {
        switch (offset) {
        case 0: value = 0xa0000000; break;
        case D::CtlTop: value = 1u << 17; break;
        case D::CtlIntfActive: value = 2; break;
        case D::CtlFetchActive: value = 0x30000; break;
        case D::CtlStart: value = start; break;
        case D::CtlFlush: value = flush; break;
        case D::Vig0Source: case D::Vig1Source: value = ZORN_SCANOUT_FRONT; break;
        case D::Vig0Stride: case D::Vig1Stride: value = ZORN_SCANOUT_STRIDE; break;
        case D::Interrupt2Enable: value = irqOwned ? D::CtlDone : 0; break;
        case D::Interrupt2Status: value = ctl; break;
        default: return false;
        }
        return true;
    }
    bool writeMdp(uint32_t offset, uint32_t value)
    {
        switch (offset) {
        case D::Vig0Source: case D::Vig1Source:
            assert(config == P::Manual && value == ZORN_SCANOUT_FRONT);
            ++sourceWrites;
            break;
        case D::CtlFlush: assert(config == P::Manual && value == D::VigFlush); flush = value; break;
        case D::CtlStart:
            assert(config == P::Manual && flush == D::VigFlush && value == 1 && !start);
            assert(vsync & P::ExternalTe);
            start = value; started = micros; ++commands; break;
        case D::Interrupt2Clear: assert(value == D::CtlDone); ctl = 0; break;
        default: return false;
        }
        return true;
    }
    bool readIntf(uint32_t offset, uint32_t &value) const
    {
        switch (offset) {
        case P::TearSyncVsync: value = vsync; break;
        case D::AutoRefreshConfig: value = config; break;
        case D::AutoRefreshStatus: case A::WriteLine: case D::UnderrunCount: value = 0; break;
        case D::InterfaceFrames: value = frames; break;
        default: return false;
        }
        return true;
    }
    bool writeIntf(uint32_t offset, uint32_t value)
    {
        if (offset == P::TearSyncVsync) { vsync = value; return true; }
        if (offset != D::AutoRefreshConfig || start) return false;
        if (refuseRestore && value == P::Inherited) return false;
        assert(value == P::Inherited || value == P::Manual);
        config = value; return true;
    }
    bool readTear(uint32_t offset, uint32_t &value) const { value = 0; return offset == A::TearEnable; }
    bool readDsi(uint32_t offset, uint32_t &value) const
    {
        switch (offset) {
        case 0: value = 0x20080000; break;
        case 4: value = 0x1f5; break;
        case 0xa8: value = 0x1f1f; break;
        case D::DsiInterrupt: value = dsi; break;
        case A::DsiStatus: value = start ? A::DsiCmdMdpBusy : 0; break;
        default: return false;
        }
        return true;
    }
    bool writeDsi(uint32_t offset, uint32_t value)
    {
        if (offset != D::DsiInterrupt || value != D::DsiDone) return false;
        dsi = 0; return true;
    }
};

M::Report run(Port &p)
{
    return M::run(p, ZORN_SCANOUT_FRONT, ZORN_SCANOUT_STRIDE);
}

int main()
{
    Port clean;
    assert(P::change(clean, P::Inherited, P::Manual).state == P::State::NotQualified);
    const auto ok = run(clean);
    assert(ok.enter == P::State::Applied && ok.restore == P::State::Applied && !ok.retained);
    assert(ok.command[D::FrameDelta] == 1 && ok.command[D::Status] == D::TransferObserved);
    assert(clean.commands == 1 && clean.sourceWrites == 2 && clean.config == P::Inherited);

    Port owned;
    owned.irqOwned = true;
    const auto unavailable = run(owned);
    assert(unavailable.command[D::Status] == D::ExistingActivity && unavailable.restore == P::State::Applied);
    assert(!unavailable.retained && !owned.commands && !owned.sourceWrites);

    Port inFlight;
    inFlight.noCompletion = true;
    const auto bounded = run(inFlight);
    assert(bounded.retained && bounded.command[D::Status] == D::Timeout && inFlight.config == P::Manual);
    assert(inFlight.commands == 1 && inFlight.micros <= 54000);

    Port ambiguous;
    ambiguous.noFrameAdvance = true;
    const auto noFrame = run(ambiguous);
    assert(noFrame.retained && !noFrame.command[D::FrameDelta] && ambiguous.config == P::Manual);

    Port noRestore;
    noRestore.refuseRestore = true;
    const auto retained = run(noRestore);
    assert(retained.retained && retained.command[D::Status] == D::TransferObserved);
    assert(retained.restore != P::State::Applied && noRestore.commands == 1);
    std::puts("PASS manual CTL_START, DSI/frame confirmation, refusal, bounded timeout, and retained resources");
}
