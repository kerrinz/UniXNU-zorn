#!/usr/bin/env python3
"""Test the real K80 live-flip and buffer owner against the retained DSI bus fixture."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


FIXTURE = r'''
#define main inherited_transfer_regression
#include "reference-probe.cpp"
#undef main
#include "ZornScanoutLive348.h"
#ifdef ZORN_TEST_ONE_TE
#include "ZornK80AutorefreshPeriod347.h"
#endif

using ZornScanoutLive348::Ownership;
enum class Case {
    BusyStays, Idle, BusyClears, AutoRefreshClears, ReadFails,
    BusyBeforeAck, BusyBeforeSource, LateIdle, ShortWindow, NoDeadline,
    BusyAndRouteMismatch, AfterSourceFailure
};

struct Wire : Port {
    Case test;
    uint32_t pipe[2]{ZORN_SCANOUT_FRONT, ZORN_SCANOUT_FRONT};
    unsigned polls = 0, statusReads = 0, sourceWrites = 0;
    uint32_t period = T::LiveAutoConfig;

    bool readMdp(uint32_t off, uint32_t &value)
    {
        if (off != C::Vig0Source && off != C::Vig1Source) return Port::readMdp(off, value);
        value = off == C::Vig0Source ? pipe[0] : pipe[1];
        if (off == C::Vig1Source && test == Case::BusyAndRouteMismatch) value = 0;
        return true;
    }

    bool readIntf(uint32_t off, uint32_t &value)
    {
        switch (off) {
        case C::AutoRefreshConfig: value = period; return true;
        case C::AutoRefreshStatus: value = test == Case::AutoRefreshClears && polls < 3; return true;
        case C::InterfaceFrames: value = 139 + (pulses && tick >= 4); return true;
        default: return Port::readIntf(off, value);
        }
    }

    bool readDsi(uint32_t off, uint32_t &value)
    {
        // The inherited fixture reports all lanes stopped for every case.
        if (off != T::DsiStatus) return Port::readDsi(off, value);
        ++statusReads;
        if (test == Case::ReadFails) return false;
        const bool busy = test == Case::BusyStays || test == Case::BusyAndRouteMismatch ||
            test == Case::NoDeadline ||
            ((test == Case::BusyClears || test == Case::ShortWindow) && polls < 3) ||
            (test == Case::LateIdle && polls < 12) ||
            (test == Case::BusyBeforeAck && statusReads == 2) ||
            (test == Case::BusyBeforeSource && statusReads == 3);
        value = busy ? T::DsiCmdMdpBusy : 0;
        return true;
    }

    bool writeMdp(uint32_t off, uint32_t value)
    {
        if (off != C::Vig0Source && off != C::Vig1Source) return Port::writeMdp(off, value);
        ++sourceWrites;
        if (off == C::Vig0Source) pipe[0] = value;
        else if (test == Case::AfterSourceFailure) return false;
        else pipe[1] = value;
        return true;
    }

    void delayMs(unsigned ms)
    {
        if (pulses) { Port::delayMs(ms); return; }
        assert(ms == 1);
        ++polls;
        time += 1000;
    }
};

#ifdef ZORN_TEST_ONE_TE
namespace P = ZornK80AutorefreshPeriod347;

struct CadencePort {
    uint32_t config = P::Inherited, vsync = P::ExternalTe | 3;
    unsigned polls = 0, writes = 0, busyPolls = 0;
    bool readStatus = true;

    bool lease() const { return true; }
    bool readIntf(uint32_t off, uint32_t &value) const
    {
        switch (off) {
        case P::TearSyncVsync: value = vsync; return true;
        case C::AutoRefreshConfig: value = config; return true;
        case C::AutoRefreshStatus:
        case T::WriteLine: value = 0; return true;
        case C::InterfaceFrames: value = 139; return true;
        default: return false;
        }
    }
    bool writeIntf(uint32_t off, uint32_t value)
    {
        ++writes;
        if (off == P::TearSyncVsync && (value ^ vsync) == P::ExternalTe) {
            vsync = value;
            return true;
        }
        if (off == C::AutoRefreshConfig && P::cadenceWriteValue(value)) {
            config = value;
            return true;
        }
        return false;
    }
    bool readTear(uint32_t off, uint32_t &value) const
    {
        value = 0;
        return off == T::TearEnable;
    }
    bool readDsi(uint32_t off, uint32_t &value) const
    {
        if (off == C::DsiInterrupt) { value = 0; return true; }
        if (off != T::DsiStatus || !readStatus) return false;
        value = polls <= busyPolls ? T::DsiCmdMdpBusy : 0;
        return true;
    }
    uint64_t nowUs() const { return 1000 + polls * P::DrainPollMs * 1000; }
    void delayMs(unsigned ms) { assert(ms == P::DrainPollMs); ++polls; }
};

void cadenceControls()
{
    constexpr uint32_t one = uint32_t(T::Mode::LiveOneTe);
    static_assert(P::cadenceWriteValue(one) && P::cadenceWriteValue(1));
    static_assert(!P::cadenceWriteValue(0) && !P::cadenceWriteValue(3) &&
                  !P::cadenceWriteValue(one | (1u << 20)));

    const uint32_t periods[] = {one, P::Comparison};
    for (uint32_t period : periods) {
        CadencePort bus;
        bus.busyPolls = 3;
        const auto enter = P::change(bus, P::Inherited, period);
        assert(enter.state == P::State::Applied && enter.polls == 5 && bus.writes == 4);
        assert(bus.config == period && bus.vsync == (P::ExternalTe | 3));
        const auto exit = P::change(bus, period, P::Inherited);
        assert(exit.state == P::State::Applied && exit.polls == 2 && bus.writes == 8);
        assert(bus.config == P::Inherited && bus.vsync == (P::ExternalTe | 3));
    }

    CadencePort busy;
    busy.busyPolls = P::DrainPolls;
    const auto timedOut = P::change(busy, P::Inherited, one);
    assert(timedOut.state == P::State::Disabled && timedOut.keepResources &&
           timedOut.polls == P::DrainPolls && busy.writes == 2);
    assert(busy.config == 60 && !(busy.vsync & P::ExternalTe));

    CadencePort unreadable;
    unreadable.readStatus = false;
    const auto failedRead = P::change(unreadable, P::Inherited, one);
    assert(failedRead.state == P::State::Disabled && failedRead.keepResources &&
           failedRead.polls == 1 && unreadable.writes == 2);

    CadencePort live;
    live.config = one;
    const auto illegal = P::change(live, one, P::Comparison);
    assert(illegal.state == P::State::NotQualified && !illegal.keepResources && !live.writes);

    Wire mismatch{Port{Healthy}, Case::Idle};
    Ownership buffers;
    uint32_t report[T::Words]{};
    const auto start = mismatch.nowUs();
    assert(!ZornScanoutLive348::present(mismatch, buffers, 1, 17, ZORN_SCANOUT_BACK,
        start - 200, start - 100, report, start + 30000, nullptr, nullptr, T::Mode::LiveOneTe));
    assert(report[T::Status] == T::AutoConfigChanged && !mismatch.clears && !mismatch.sourceWrites &&
           !report[T::Sequence] && buffers.writableAddress() == ZORN_SCANOUT_BACK);
}
#endif

void transferControls(T::Mode mode)
{
    // First control reproduces the v374 lane-ready path with the MDP engine
    // still busy. The correct path stops before the first acknowledgement.
    const struct {
        Case scenario;
        T::Result expected;
        unsigned polls;
        unsigned clears;
    } tests[] = {
        {Case::BusyStays, T::PriorDsiNotIdle, T::MaxIdlePolls, 0},
        {Case::Idle, T::TransferObserved, 0, 4},
        {Case::BusyClears, T::TransferObserved, 3, 4},
        {Case::AutoRefreshClears, T::TransferObserved, 3, 4},
        {Case::ReadFails, T::ReadUnavailable, 0, 0},
        {Case::BusyBeforeAck, T::ArmFailed, 0, 0},
        {Case::BusyBeforeSource, T::ArmFailed, 0, 2},
        {Case::LateIdle, T::TransferObserved, 12, 4},
        {Case::ShortWindow, T::PriorDsiNotIdle, 2, 0},
        {Case::NoDeadline, T::PriorDsiNotIdle, 0, 0},
        {Case::BusyAndRouteMismatch, T::WrongTopology, 0, 0},
        {Case::AfterSourceFailure, T::ProgramUncertain, 0, 2},
    };
    for (const auto &entry : tests) {
        Wire bus{Port{Healthy}, entry.scenario};
        bus.period = uint32_t(mode);
        Ownership buffers;
        uint32_t report[T::Words]{};
        uint32_t guard = 0;
        T::IdleWait wait;
        const uint64_t start = bus.nowUs();
        const uint64_t deadline = entry.scenario == Case::NoDeadline ? 0 :
            start + (entry.scenario == Case::ShortWindow ? 2000 : 30000);
        const bool presented = ZornScanoutLive348::present(bus, buffers, 1, 17, ZORN_SCANOUT_BACK,
#ifdef ZORN_TEST_ONE_TE
            start - 200, start - 100, report, deadline, &guard, &wait, mode);
#else
            start - 200, start - 100, report, deadline, &guard, &wait);
#endif
        if (entry.scenario == Case::BusyStays) assert(!bus.clears && !bus.pulses && !bus.sourceWrites);
        assert(report[T::Status] == entry.expected && bus.polls == entry.polls && bus.clears == entry.clears);
        assert(wait.attempted == (entry.polls > 0) && wait.elapsedUs == entry.polls * 1000);
        assert(presented == (entry.expected == T::TransferObserved));
        if (presented) {
            assert(bus.sourceWrites == 2 && bus.pulses == 1 && report[T::FrameDelta] == 1);
            assert(buffers.shown().swap == 17 && buffers.writableAddress() == ZORN_SCANOUT_FRONT);
        } else if (entry.scenario == Case::AfterSourceFailure) {
            assert(!bus.pulses && bus.sourceWrites == 2 && report[T::Sequence] && report[T::Retain]);
            assert(buffers.uncertain() && !buffers.writableAddress());
        } else {
            assert(!bus.pulses && !bus.sourceWrites && !report[T::Sequence] && !report[T::Retain]);
            assert(!buffers.uncertain() && buffers.writableAddress() == ZORN_SCANOUT_BACK);
            if (entry.scenario == Case::BusyBeforeAck || entry.scenario == Case::BusyBeforeSource)
                assert(guard == T::ArmDirty);
            if (entry.scenario == Case::BusyAndRouteMismatch)
                assert(guard == T::ActiveSourceMismatch);
        }
    }
}

int main()
{
    transferControls(T::Mode::Live);
#ifdef ZORN_TEST_ONE_TE
    transferControls(T::Mode::LiveOneTe);
    cadenceControls();
#endif
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--reference-fixture', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    parser.add_argument('--one-te', action='store_true')
    args = parser.parse_args()
    args.out.mkdir()
    fixture = args.out / 'fixture.cpp'
    fixture.write_text(FIXTURE.replace('"reference-probe.cpp"',
        json.dumps(str(args.reference_fixture.resolve()))))
    binary = args.out / 'fixture'
    command = ['xcrun', 'clang++', '-g', '-std=c++17', '-fsanitize=' + args.sanitizer,
               '-I' + str(args.source.resolve()), str(fixture), '-o', str(binary)]
    if args.one_te:
        command.append('-DZORN_TEST_ONE_TE=1')
    env = os.environ | dict(ASAN_OPTIONS='symbolize=0', UBSAN_OPTIONS='symbolize=0:halt_on_error=1',
                            TSAN_OPTIONS='symbolize=0:halt_on_error=1')
    runs = []
    for argv in (command, [str(binary)]):
        result = subprocess.run(argv, env=env, capture_output=True, text=True, timeout=120)
        runs.append(dict(command=argv, exit=result.returncode, stdout=result.stdout, stderr=result.stderr))
        (args.out / 'commands.json').write_text(json.dumps(runs, indent=2) + '\n')
        if result.returncode:
            raise SystemExit(result.stderr or result.returncode)
    sources = [args.source / name for name in ('ZornDpuAutoRefreshTransfer340.h',
        'ZornScanoutLive348.h', 'ZornScanoutFlipOwnership348.h')]
    if args.one_te:
        sources.append(args.source / 'ZornK80AutorefreshPeriod347.h')
    sources.extend((args.reference_fixture, Path(__file__)))
    result = dict(passed=True, controls=32 if args.one_te else 12, sanitizer=args.sanitizer, phone_access=False,
                  sources={str(p.resolve()): hashlib.sha256(p.read_bytes()).hexdigest() for p in sources})
    (args.out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS live DSI busy qualification, bounded idle wait, and buffer reuse/retention controls')


if __name__ == '__main__':
    main()
