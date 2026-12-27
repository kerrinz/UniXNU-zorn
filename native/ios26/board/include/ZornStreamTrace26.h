// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Per synchronous Submit, in its existing thread-owned trace slot. Record
// only durations and counts. No register values or context identifiers.
struct ZornStreamTrace26 {
    struct Interval { uint64_t start, end; };
    Interval scans[8]{}, audit{};
    unsigned count = 0, skipped = 0, slots = 0, legacy = 0;
    bool invalid = false;

    void record(uint64_t begin, uint64_t end, unsigned peers, unsigned omitted, bool isLegacy)
    {
        if (count == 8 || !begin || begin > end || (count && begin < scans[count - 1].end) ||
            peers > 255 || omitted > peers || (!isLegacy && omitted)) {
            invalid = true;
            return;
        }
        scans[count++] = {begin, end};
        skipped += omitted;
        slots += peers;
        legacy += isLegacy;
    }
    void walked(uint64_t begin, uint64_t end)
    {
        if (audit.start || !begin || begin > end) invalid = true;
        audit = {begin, end};
    }

    enum { Samples, Calls, Legacy, Peers, Skipped, Restore, Select, Before,
           Walk, After, OtherRestore, OtherSelect, Unknown, Width };
    // A complete select has one pair of transition checks and one pair on
    // either side of LiveAuditContext. A restore can be absent. Classify
    // only the proven order, never guess missing stages from aggregate time.
    template<class Add>
    void split(uint64_t anchor, uint64_t start, uint64_t restored, uint64_t dispatch, Add add) const
    {
        if (invalid || (count != 6 && count != 8) || start > restored || restored > dispatch ||
            scans[0].start < start || (count == 8 && scans[1].end > restored) ||
            scans[count - 6].start < restored || scans[count - 3].end > audit.start ||
            audit.end > scans[count - 2].start || scans[count - 1].end > dispatch) {
            add(Unknown, 1);
            return;
        }
        auto clip = [&](uint64_t t) { return t > anchor ? uint32_t(t - anchor) : 0u; };
        auto time = [&](Interval i) { return clip(i.end) - clip(i.start); };
        auto pair = [&](unsigned n) { return time(scans[n]) + time(scans[n + 1]); };
        const auto old = count == 8 ? pair(0) : 0u;
        const auto select = pair(count - 6), before = pair(count - 4), after = pair(count - 2);
        add(Samples, 1); add(Calls, count); add(Legacy, legacy); add(Peers, slots); add(Skipped, skipped);
        add(Restore, old); add(Select, select); add(Before, before); add(Walk, time(audit)); add(After, after);
        add(OtherRestore, clip(restored) - clip(start) - old);
        add(OtherSelect, clip(dispatch) - clip(restored) - select - before - time(audit) - after);
    }
};
