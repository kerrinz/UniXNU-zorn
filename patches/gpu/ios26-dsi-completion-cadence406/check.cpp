#include "wire-fixture.inc"
#include <algorithm>

struct ClockedWire : Wire {
    uint64_t programmed = 0;
    uint32_t doneAfterUs = 0;
    unsigned coarse = 0, fine = 0;
    bool missingLatch = false, missingKickoff = false, loseLease = false;
    bool stalled = false, lateFineWake = false;
    static ClockedWire *waiting;

    explicit ClockedWire(uint32_t done) : Wire{Port{Healthy}, Case::Idle}, doneAfterUs(done) {}
    bool lease() const { return !loseLease || !fine; }
    bool writeMdp(uint32_t reg, uint32_t value) {
        if (reg == C::CtlFlush) programmed = time;
        return Wire::writeMdp(reg,value);
    }
    bool readIntf(uint32_t reg, uint32_t &value) {
        if (reg == C::InterfaceFrames) {
            value = 139 + (programmed && time - programmed >= doneAfterUs);
            return true;
        }
        return Wire::readIntf(reg,value);
    }
    void advance(uint32_t us) {
        if (!stalled || !fine) time += us;
        if (!programmed) return;
        const auto elapsed = time - programmed;
        if (elapsed >= 2000) {
            if (!missingLatch) flush = 0;
            if (!missingKickoff) { tear |= T::TearDoneMask; line = 400; }
        }
        if (elapsed >= doneAfterUs) dsi |= C::DsiDone;
    }
    void delayMs(unsigned ms) {
        assert(ms == 1);
        ++coarse;
        if (!programmed) ++polls;
        advance(1000);
    }
    static void delayCompletion(uint32_t us) {
        auto &wire = *waiting;
        assert(wire.programmed && !wire.flush && (wire.tear & T::TearDoneMask) == T::TearDoneMask);
        assert(us > 0 && us <= T::OneTeCompletionIntervalUs);
        assert(wire.time - wire.programmed + us <= T::LiveDeadlineUs);
        ++wire.fine;
        wire.advance(wire.lateFineWake ? 70000 : us);
    }
};
ClockedWire *ClockedWire::waiting = nullptr;

struct Output {
    Ownership buffers;
    uint32_t report[T::Words]{};
    bool shown;
    Output(ClockedWire &wire, T::Mode mode, bool enable) {
        wire.period = uint32_t(mode);
        ClockedWire::waiting = &wire;
        const auto now = wire.nowUs();
        shown = ZornScanoutLive348::present(wire, buffers, 1, 17, ZORN_SCANOUT_BACK,
            now - 200, now - 100, report, now + 200000, nullptr, nullptr, mode, nullptr, nullptr,
            enable ? ClockedWire::delayCompletion : nullptr);
        ClockedWire::waiting = nullptr;
    }
};

int main()
{
    constexpr auto one = T::Mode::LiveOneTe;
    unsigned beforeTotal=0, afterTotal=0, beforeMax=0, afterMax=0;
    for (unsigned offset=0; offset<1000; ++offset) {
        const unsigned done=7000+offset;
        ClockedWire slow(done), quick(done);
        Output before(slow,one,false), after(quick,one,true);
        assert(before.shown && after.shown && !slow.fine && quick.fine && quick.coarse==2);
        assert(before.report[T::LatchUs]==after.report[T::LatchUs] && before.report[T::KickoffUs]==2001 &&
            after.report[T::KickoffUs]==2001 && before.report[T::FrameDelta]==1 && after.report[T::FrameDelta]==1);
        assert(!after.report[T::Retain] && !after.buffers.uncertain() && after.buffers.writableAddress()==ZORN_SCANOUT_FRONT);
        const unsigned a=before.report[T::DsiUs]-1-done, b=after.report[T::DsiUs]-1-done;
        assert(b<=a);
        beforeTotal+=a; afterTotal+=b; beforeMax=std::max(beforeMax,a); afterMax=std::max(afterMax,b);
    }
    assert(beforeTotal==499500 && afterTotal==249500 && beforeMax==999 && afterMax==499);
    {
        ClockedWire wire(8001);
        Output output(wire,T::Mode::Live,true);
        assert(output.shown && !wire.fine && output.report[T::DsiUs]==9001);
    }
    for (unsigned fault = 0; fault < 4; ++fault) {
        ClockedWire wire(7501);
        wire.missingLatch=fault==0;
        wire.missingKickoff=fault==1;
        wire.loseLease=fault==2;
        wire.lateFineWake=fault==3;
        Output out(wire,one,true);
        assert(!out.shown && out.report[T::Status]==T::ObservationLost && out.report[T::Retain]);
        assert(out.buffers.uncertain() && !out.buffers.writableAddress());
        assert(wire.fine==(fault>=2 ? 1u : 0u));
    }
    for (bool stalled : {false,true}) {
        ClockedWire wire(200000);
        wire.stalled=stalled;
        Output out(wire,one,true);
        assert(!out.shown && out.report[T::Status]==T::Timeout && out.report[T::Retain]);
        assert(out.buffers.uncertain() && !out.buffers.writableAddress());
        assert(out.report[T::Polls]<=200);
        if (stalled) assert(out.report[T::Polls]==200);
        else assert(wire.time-wire.programmed==100000);
    }
    {
        ClockedWire wire(8000);
        wire.test=Case::BusyStays;
        Output out(wire,one,true);
        assert(!out.shown && out.report[T::Status]==T::PriorDsiNotIdle && !out.report[T::Retain]);
        assert(!wire.fine && !wire.sourceWrites && !wire.programmed && !wire.clears);
    }
    std::printf("1000 modeled edges: sum %u -> %u us, maximum %u -> %u us\n",
                beforeTotal,afterTotal,beforeMax,afterMax);
}
