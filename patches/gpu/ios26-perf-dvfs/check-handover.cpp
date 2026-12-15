// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornHandover26.h"
#include <cassert>
#include <thread>

int main()
{
    using H = ZornHandover26;
    H h{};
    unsigned epoch = 1, calls = 0, seen = 0;
    uint64_t clock = 0;
    auto submit = [&](uintptr_t tag, unsigned duration = 200, bool change = false) {
        h.beforeSubmit(tag, [&] { return epoch; }, [&] { return clock; },
            [&](uint32_t fence, uint64_t budget) {
                assert(budget == 8000000);
                seen = fence;
                ++calls;
                clock += duration;
                if (change) epoch += 2;
                h.submitted(7, fence + 1); // Do not loop on a newer publication.
                return false; // Even a timeout only ends the hint.
            });
    };
    submit(1);
    h.submitted(1, 0);
    h.submitted(0, 9);
    submit(2);
    h.submitted(1, 11);
    submit(1);
    submit(0);
    submit(uintptr_t(1) + (uint64_t(1) << 32));
    epoch = 2;
    submit(2);
    assert(!calls);
    epoch = 3;
    submit(2);
    assert(calls == 1 && seen == 11);
    submit(2, 201);
    assert(calls == 2 && seen == 12);
    submit(2, 300, true);
    assert(calls == 3 && seen == 13);
    h.record(H::Drains, 200);
    h.record(H::Drains, 201);
    uint32_t out[H::Fields]{};
    h.snapshot(out);
    for (unsigned i : {unsigned(H::Hints), unsigned(H::Drains)})
        assert(out[i] == 2 && out[i+1] == 401 && out[i+2] == 1);
    H timed{};
    H::Drain d{};
    unsigned reads = 0, ran = 0;
    auto now = [&] { ++reads; return clock; };
    auto work = [&] { ++ran; clock += 205; return -11; };
    assert(d.measure(false, d.app, now, work) == -11 && !d.app && !reads && ran == 1);
    assert(d.measure(true, d.app, now, work) == -11 && d.app == 205 && reads == 2 && ran == 2);
    assert(d.measure(true, d.runtime, now, [&] { clock += 2; return 0; }) == 0);
    assert(d.measure(true, d.idle, now, [&] { clock += 8; return 7; }) == 7);
    timed.drained(H::Operation::Submit, d, 220);
    timed.drained(H::Operation::Map, {0, 11, 0}, 12);
    timed.drained(H::Operation::Other, {}, 3);
    timed.drained(H::Operation::Other, d, 214); // Impossible totals.
    timed.drained(H::Operation::Submit, {0, UINT64_MAX, 2}, 220);
    timed.drained(H::Operation::Map, {}, uint64_t(UINT32_MAX) + 1);
    timed.snapshot(out);
    assert(out[H::Drains] == 3 && out[H::DrainUs] == 235 && out[H::DrainOver200] == 1);
    assert(out[H::AppUs] == 205 && out[H::RuntimeUs] == 13 && out[H::IdleUs] == 8 && out[H::OtherUs] == 9);
    assert(out[H::SubmitCalls] == 1 && out[H::SubmitUs] == 220);
    assert(out[H::MapCalls] == 1 && out[H::MapUs] == 12);
    assert(out[H::OtherCalls] == 1 && out[H::OtherOpUs] == 3);

    H concurrent{};
    std::thread writer([&] {
        for (unsigned i = 1; i <= 50000; ++i)
            concurrent.submitted(i % 2 + 1, i % 2 + 1);
    });
    for (unsigned i = 0; i < 50000; ++i)
        concurrent.beforeSubmit(1, [] { return 1; }, [] { return 0; },
            [](uint32_t f, uint64_t) { assert(f == 2); });
    writer.join();
}
