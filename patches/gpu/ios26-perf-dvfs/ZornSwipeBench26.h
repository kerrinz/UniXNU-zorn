// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchTypes.h"

// One synthetic HID source. Positions are in display space, never FT3683 reports.
namespace ZornSwipeBench26 {
enum Status : unsigned { Ok, NoClient, Physical, Heat, Display, Late, Dispatch, NoFrames, Start };
enum Phase : unsigned { Home, Left, Right, Notification, Control };
constexpr unsigned Rounds = 3, Count = 1 + 4 * Rounds, TickMs = 8;

static inline Phase phase(unsigned id) { return id ? Phase(1 + (id - 1) % 4) : Home; }
static inline unsigned steps(Phase p) { return p == Home ? 60 : (p <= Right ? 120 : 240); }

static inline ZornContacts::Frame point(Phase p, unsigned i)
{
    ZornContacts::Frame f{};
    auto &a = f.points[0];
    f.count = a.id = a.strength = 1;
    if (p == Home) {
        a.x = 16384;
        a.y = uint16_t(32112 - 23920 * i / steps(p));
    } else if (p == Left || p == Right) {
        const unsigned travel = 20480 * i / steps(p);
        a.x = uint16_t(p == Left ? 26624 - travel : 6144 + travel);
        a.y = 16384;
    } else {
        // Keep contact through the reversal. No taps on notifications or controls.
        a.x = p == Notification ? 7168 : 28672;
        a.y = uint16_t(256 + 26112 * (i <= 120 ? i : 240 - i) / 120);
    }
    return f;
}

struct Result {
    Status status = Ok;
    unsigned sent = 0, ms = 0, maxLate = 0, raw = 0, lift = 0;
};

// A Power event toggles the display. Never retry or press on a dark or
// unknown target, after an interrupted run, or when a human took over.
static inline bool mayLock(unsigned completed, Status status, int lit, bool untouched,
                           bool buttonsIdle, bool displayReady)
{
    return completed == Count && status == Ok && lit > 0 && lit <= 64 &&
           untouched && buttonsIdle && displayReady;
}

template<class IO> Result gesture(IO &io, Phase p)
{
    Result r;
    const uint64_t start = io.nowMs();
    for (unsigned i = 0; i <= steps(p); ++i) {
        const uint64_t target = start + TickMs * i;
        const uint64_t before = io.nowMs();
        if (before < target) io.sleepMs(unsigned(target - before));
        const uint64_t now = io.nowMs();
        if (now < target || now - target > 40) { r.status = Late; break; }
        if (now - target > r.maxLate) r.maxLate = unsigned(now - target);
        r.status = io.guard();
        if (r.status != Ok) break;
        if (!r.sent) io.contact(true);
        ++r.sent;
        r.raw = io.send(point(p, i));
        if (r.raw) { r.status = Dispatch; break; }
        if (p >= Notification && i == steps(p) / 2) io.turn(unsigned(io.nowMs() - start));
    }
    // Even a partially failed submission can leave a live contact.
    if (r.sent) {
        r.lift = io.send(ZornContacts::Frame{});
        io.contact(false);
        if (r.lift) r.status = Dispatch;
    }
    r.ms = unsigned(io.nowMs() - start);
    return r;
}
}
