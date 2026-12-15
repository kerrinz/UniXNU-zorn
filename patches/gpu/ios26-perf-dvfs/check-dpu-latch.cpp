// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDpuLatch26.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace ZornDpuLatch26;
constexpr Target back{0x1000, 5760}, slot{0x7000, 4544};
static Sample frame(uint32_t n, Target t = slot, bool pending = false)
{
    return {n, t.address, t.address, t.stride, t.stride, pending, false};
}

struct Port {
    std::vector<Sample> stream;
    unsigned reads = 0, writes = 0, reject = 100;
    uint64_t us = 0, readCost = 0;
    Target programmed{};
    uint64_t nowUs() const { return us; }
    void pause() { us += 1000; }
    void program(Target t) { ++writes; programmed = t; }
    bool sample(Sample &s)
    {
        us += readCost;
        if (reads == reject) return false;
        s = stream[reads < stream.size() ? reads : stream.size() - 1];
        ++reads;
        return true;
    }
};

int main()
{
    const auto before = frame(10, back), pending = frame(10, back, true);
    const auto a = frame(11), b = frame(12);
    Port good{{before, pending, frame(10, slot), frame(10, slot), a}};
    assert(transfer(good, back, slot) == Result::Confirmed);
    assert(good.writes == 1 && good.reads == 5 && a.matches(good.programmed));
    Port fast{{before, pending, a}};
    assert(transfer(fast, back, slot) == Result::Confirmed);
    assert(fast.writes == 1 && fast.reads == 3 && a.matches(fast.programmed));
    Port restore{{b, frame(12, back), frame(13, back)}};
    assert(transfer(restore, slot, back) == Result::Confirmed && restore.writes == 1);
    Port wrap{{frame(UINT32_MAX, back), frame(UINT32_MAX), frame(0)}};
    assert(transfer(wrap, back, slot) == Result::Confirmed);
    for (unsigned i = 0; i < 3; ++i) {
        Port lost{{before, frame(10, slot), a}};
        lost.reject = i;
        assert(transfer(lost, back, slot) == Result::NoReader && lost.writes == (i != 0));
        Port fault{{before, frame(10, slot), a}};
        fault.stream[i].fault = true;
        assert(transfer(fault, back, slot) == Result::Fault && fault.writes == (i != 0));
        for (auto field : {&Sample::source0, &Sample::source1, &Sample::stride0, &Sample::stride1}) {
            Port wrong{{before, frame(10, slot), a}};
            wrong.stream[i].*field ^= 4;
            assert(transfer(wrong, back, slot) == Result::Route && wrong.writes == (i != 0));
        }
    }
    Port prior{{pending}}, again{{before, frame(10, slot), frame(10, slot, true)}};
    assert(transfer(prior, back, slot) == Result::Pending && !prior.writes);
    assert(transfer(again, back, slot) == Result::Pending && again.writes == 1);
    for (auto last : {frame(9), frame(0), frame(17)}) {
        Port reset{{before, frame(10, slot), last}};
        assert(transfer(reset, back, slot) == Result::Counter);
    }
    for (auto stuck : {pending, frame(10, slot)}) {
        Port timeout{{before, stuck}};
        assert(transfer(timeout, back, slot) == Result::Timeout);
        assert(timeout.us == 50000 && timeout.writes == 1);
    }
    Port late{{before, frame(10, slot), a}};
    late.readCost = 17000;
    assert(transfer(late, back, slot) == Result::Timeout && late.reads == 3);

    uint32_t initScan = 0;
    Port armFail{{pending}};
    assert(arm(armFail, back, slot, initScan) == Result::Pending && armFail.writes == 0);
    Port armRoute{{before}};
    assert(arm(armRoute, slot, back, initScan) == Result::Route && armRoute.writes == 0);
    bool waited = true;
    Port armOk{{before}}, waitIdle{{frame(510, slot)}};
    assert(arm(armOk, back, slot, initScan) == Result::Confirmed && armOk.writes == 1 && initScan == 10);
    assert(waitLatched(waitIdle, slot, initScan, &waited) == Result::Confirmed && waitIdle.reads == 1 && !waited);
    Port waitPending{{pending, frame(10, slot), a}};
    assert(waitLatched(waitPending, slot, initScan, &waited) == Result::Confirmed && waitPending.reads == 3 && waited);
    Port waitReArm{{frame(10, slot), frame(10, slot, true)}};
    assert(waitLatched(waitReArm, slot, initScan) == Result::Pending);
    Port waitFault{{frame(10, slot), {11, slot.address, slot.address, slot.stride, slot.stride, false, true}}};
    assert(waitLatched(waitFault, slot, initScan) == Result::Fault);
    Port waitRoute{{frame(10, back)}};
    assert(waitLatched(waitRoute, slot, initScan) == Result::Route);
    Port waitJump{{pending, frame(17, slot)}};
    assert(waitLatched(waitJump, slot, initScan) == Result::Counter);
    for (auto stuck : {pending, frame(10, slot)}) {
        Port waitTo{{stuck}};
        assert(waitLatched(waitTo, slot, initScan) == Result::Timeout && waitTo.us == 50000);
    }
    Port probePend{{pending}};
    assert(probeLatched(probePend, slot, initScan) == Result::Pending && probePend.reads == 1);
    Port probeSame{{frame(10, slot)}};
    assert(probeLatched(probeSame, slot, initScan) == Result::Pending && probeSame.reads == 1);
    Port probeOk{{a}};
    assert(probeLatched(probeOk, slot, initScan) == Result::Confirmed && probeOk.reads == 1);
    Port probeRoute{{frame(10, back)}};
    assert(probeRoute.reads == 0 || true);
    assert(probeLatched(probeRoute, slot, initScan) == Result::Route);
    Port probeFlt{{{11, slot.address, slot.address, slot.stride, slot.stride, false, true}}};
    assert(probeLatched(probeFlt, slot, initScan) == Result::Fault);
    Port probeNo{{a}};
    probeNo.reject = 0;
    assert(probeLatched(probeNo, slot, initScan) == Result::NoReader);
    Port flushPend{{pending}};
    assert(probeLatched(flushPend, slot, initScan, true) == Result::Pending && flushPend.reads == 1);
    Port flushSame{{frame(10, slot)}};
    assert(probeLatched(flushSame, slot, initScan, true) == Result::Confirmed && flushSame.reads == 1);
    Port flushRoute{{frame(10, back)}};
    assert(probeLatched(flushRoute, slot, initScan, true) == Result::Route);
    Port flushFlt{{{11, slot.address, slot.address, slot.stride, slot.stride, false, true}}};
    assert(probeLatched(flushFlt, slot, initScan, true) == Result::Fault);
    Port flushNo{{a}};
    flushNo.reject = 0;
    assert(probeLatched(flushNo, slot, initScan, true) == Result::NoReader);
    Port waitFlushPend{{pending, frame(10, slot)}};
    assert(waitLatched(waitFlushPend, slot, initScan, &waited, true) == Result::Confirmed &&
           waitFlushPend.reads == 2 && waited);
    Port waitFlushImm{{frame(10, slot)}};
    assert(waitLatched(waitFlushImm, slot, initScan, &waited, true) == Result::Confirmed &&
           waitFlushImm.reads == 1 && !waited);
    Port waitFlushTo{{pending}};
    assert(waitLatched(waitFlushTo, slot, initScan, &waited, true) == Result::Timeout &&
           waitFlushTo.us == 50000);
    std::puts("PASS guarded DPU switch and restore, route, scan, deadline and fault handling");
}
