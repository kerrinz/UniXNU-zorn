// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornStreamTrace26.h"
#include <array>
#include <cassert>
#include <random>

using Trace = ZornStreamTrace26;
using Result = std::array<unsigned, Trace::Width>;
static Result split(const Trace &t, unsigned anchor, unsigned restored = 30)
{
    Result out{};
    t.split(anchor, 10, restored, 110, [&](unsigned i, unsigned n){ out[i] += n; });
    return out;
}
static void reject(const Trace &t)
{
    Result expected{};
    expected[Trace::Unknown] = 1;
    assert(split(t, 0) == expected);
}
int main()
{
    std::mt19937 rng(343);
    for (unsigned n = 0; n < 10000; ++n) {
        Trace t;
        unsigned count = n % 2 ? 8 : 6;
        for (unsigned j = 8 - count; j < 8; ++j) {
            unsigned start = 10 + j * 10 + (j >= 6 ? 10 : 0);
            t.record(start, start + rng() % 11, 12, 4, true);
        }
        t.walked(70, 79);
        unsigned anchor = rng() % 120;
        auto v = split(t, anchor);
        assert(v[Trace::Samples] == 1 && v[Trace::Calls] == count && v[Trace::Legacy] == count);
        assert(v[Trace::Skipped] == count * 4 && v[Trace::Peers] == count * 12);
        auto clip = [=](unsigned x) { return x > anchor ? x - anchor : 0; };
        assert(v[Trace::Restore] + v[Trace::OtherRestore] == clip(30) - clip(10));
        assert(v[Trace::Walk] == clip(79) - clip(70));
        assert(v[Trace::Select] + v[Trace::Before] + v[Trace::After] + v[Trace::Walk] +
               v[Trace::OtherSelect] == clip(110) - clip(30));
        assert(!v[Trace::Unknown]);
        if (count == 6) assert(!v[Trace::Restore]);
        auto bad = t;
        bad.walked(70, 79); reject(bad);
        bad = t; bad.record(101, 102, 1, 0, false); reject(bad);
        bad = t; bad.count--; reject(bad);
        bad = t; bad.audit = {}; reject(bad);
        bad = t; bad.audit.end = 82; reject(bad);
        bad = t; bad.audit.start = 56; reject(bad);
        bad = t; bad.scans[count-1].end = 111; reject(bad);
        assert(split(t, anchor, 35)[Trace::Unknown]);
    }
    Trace fail;
    fail.record(10, 11, 255, 0, false);
    assert(!fail.invalid);
    for (int i = 0; i < 6; ++i) {
        Trace t = fail;
        switch (i) {
            case 0: t.record(10, 12, 1, 0, false); break;
            case 1: t.record(11, 10, 1, 0, true); break;
            case 2: t.record(11, 12, 256, 0, true); break;
            case 3: t.record(11, 12, 1, 2, true); break;
            case 4: t.record(11, 12, 1, 1, false); break;
            default: t.walked(15, 14);
        }
        assert(t.invalid); reject(t);
    }
}
