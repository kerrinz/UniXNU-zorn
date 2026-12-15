// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornSwipeBench26.h"
#include <cassert>

using namespace ZornSwipeBench26;
struct Mock {
    unsigned now = 1000, turns = 0, sends = 0, lifts = 0, delay = 0;
    unsigned cancelAt = 0, failAt = 0, hotAt = 0;
    bool active = false, badLift = false;
    unsigned nowMs() { return now; }
    void sleepMs(unsigned ms) { now += ms + delay; }
    Status guard() { return sends == cancelAt && cancelAt ? Physical : hotAt && sends == hotAt ? Heat : Ok; }
    void turn(unsigned ms) { assert(active && sends == 121 && ms == 961); ++turns; }
    void contact(bool down) { assert(down != active); active = down; }
    unsigned send(const ZornContacts::Frame &f)
    {
        assert(active);
        if (f.count) {
            assert(f.count == 1 && f.points[0].id == 1 && f.points[0].strength);
            assert(f.points[0].x < 32768 && f.points[0].y < 32768);
            ++sends;
            ++now;
            return sends == failAt ? 1 : 0;
        }
        ++lifts;
        return badLift;
    }
};

int main()
{
    for (unsigned i = 0; i < Count; ++i) {
        Mock io;
        Phase p = phase(i);
        const auto r = gesture(io, p);
        assert(!io.active && r.status == Ok && r.sent == steps(p) + 1 && io.lifts == 1);
        assert(io.turns == unsigned(p >= Notification));
        assert(r.ms == steps(p) * TickMs + 1 && r.maxLate == 0);
        auto a = point(p, 0).points[0], b = point(p, steps(p)).points[0];
        if (p == Home) assert(a.y > 32000 && b.y < 9000);
        if (p == Left) assert(a.x > b.x && b.x == point(Right, 0).points[0].x);
        if (p == Right) assert(a.x < b.x && b.x == point(Left, 0).points[0].x);
        if (p >= Notification) {
            assert(a.y == b.y && a.y < 512 && (a.x < 16384) == (p == Notification));
            assert(point(p, 120).points[0].y > 26000);
        }
    }
    assert(mayLock(Count, Ok, 64, true, true, true));
    assert(!mayLock(Count - 1, Ok, 64, true, true, true));
    assert(!mayLock(Count, Dispatch, 64, true, true, true));
    assert(!mayLock(Count, Ok, 0, true, true, true));
    assert(!mayLock(Count, Ok, -1, true, true, true));
    assert(!mayLock(Count, Ok, 1, false, true, true));
    assert(!mayLock(Count, Ok, 1, true, false, true));
    assert(!mayLock(Count, Ok, 1, true, true, false));
    Mock partial;
    partial.failAt = 121;
    assert(gesture(partial, Notification).status == Dispatch && !partial.turns && partial.lifts == 1);
    Mock cancel, fail, hot, slow, lift;
    cancel.cancelAt = fail.failAt = hot.hotAt = 5;
    slow.delay = 41;
    lift.badLift = true;
    assert(gesture(cancel, Left).status == Physical);
    assert(gesture(fail, Right).status == Dispatch);
    assert(gesture(hot, Notification).status == Heat);
    assert(gesture(slow, Control).status == Late);
    assert(gesture(lift, Control).status == Dispatch);
    assert(cancel.lifts == 1 && fail.lifts == 1 && hot.lifts == 1 && slow.lifts == 1 && lift.lifts == 1);
}
