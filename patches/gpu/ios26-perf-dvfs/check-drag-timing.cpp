#include "ZornDragTiming26.h"
#include "ZornBenchScan26.h"
#include <algorithm>
#include <cassert>
#include <numeric>
#include <vector>

int main()
{
    ZornBenchScan26 scan{};
    uint32_t counter = UINT32_MAX;
    scan.bind(&counter, [](void *cookie, uint32_t &n) {
        n = *static_cast<uint32_t *>(cookie);
        return true;
    });
    scan.copy(1, true, 800, 1000);
    ++counter;
    scan.copy(1, true, 1200, 9300);
    scan.copy(1, true, 9100, 9500);
    counter += 3;
    scan.copy(1, true, 15100, 34500);
    scan.copy(3, true, 60000, 61500);
    scan.copy(3, false, 62000, 63000);
    uint32_t samples[ZornBenchScan26::Fields]{};
    scan.snapshot(samples);
    assert(samples[0] == 3 && samples[1] == 33500 && samples[2] == 4);
    assert(samples[3] == 1 && samples[4] == 1 && samples[5] == 5800 && samples[6] == 1);
    assert(!scan.read && !scan.cookie);
    ZornBenchScan26 supply{};
    const uint64_t base = uint64_t(UINT32_MAX) - 5;
    supply.priorUs = base;
    supply.priorFence = 47;
    supply.submitted(48, base + 3);
    supply.submitted(49, base + 9);
    supply.split(49, base + 12);
    supply.split(48, base + 5);
    supply.split(49, base + 7);   // producer submitted after present entry
    supply.submitted(112, base + 4);
    supply.split(49, base + 12);  // first stamp overwritten
    supply.split(47, base + 10);  // duplicate
    supply.split(112, base + 11); // outside the retained sequence window
    supply.submitted(48, base - 1);
    supply.split(49, base + 12);  // overlaps previous copy
    supply.snapshot(samples);
    assert(samples[7] == 2 && samples[8] == 6 && samples[9] == 6 && samples[10] == 5);
    assert(samples[11] == 52 && samples[supply.Unknown] == 6);
    supply.submitted(48, base + 3);
    supply.observed(48, base + 4);
    supply.observed(48, base + 5); // retain first observation
    supply.observed(49, base + 12); // after next submit, before retirement
    supply.retired(48, base + 5);
    supply.submitted(50, base + 11);
    supply.retired(49, base + 15);
    supply.split(50, base + 13); // retirement before and after next submit
    supply.snapshot(samples);
    assert(samples[supply.Pending] == 4 && samples[supply.Retired] == 4);
    assert(samples[supply.ToObservation] == 3 && samples[supply.ToRetirement] == 1);
    assert(samples[supply.Unseen] == 0);
    supply.submitted(113, base + 8); // overwritten middle stamp
    supply.split(50, base + 13);
    supply.snapshot(samples);
    assert(samples[supply.Unknown] == 14 && samples[supply.Between] == 22);
    supply.submitted(49, base + 9);
    supply.observed(113, base + 13); // reused CP slot
    supply.observed(49, base + 10); // stale reader cannot replace newer stamp
    supply.retired(112, base + 5); // stale retirement slot
    supply.split(50, base + 13);
    supply.snapshot(samples);
    assert(samples[supply.Unknown] == 20 && samples[supply.Pending] == 6);
    assert(samples[supply.Unseen] == 2 && samples[supply.ToObservation] == 3);
    ZornBenchScan26 stages{};
    stages.bind(&counter, [](void *p, uint32_t &n) { n = *static_cast<uint32_t *>(p); return true; });
    stages.copy(1, true, 500, 1000);
    stages.copy(1, true, 800, 34333, 0, 900, 1000, 2000); // exactly 33333
    stages.clearStartUs = 34500;
    stages.clearEndUs = 35500;
    stages.copy(1, true, 33000, 72000, 0, 34000, 36000, 70000); // already queued
    stages.copy(1, true, 81000, 115000, 0, 82000, 83000, 112000);
    stages.copy(1, true, 120000, 151000, 0, 0, 130000, 140000); // absent admission
    stages.copy(3, true, 151100, 210000, 0, 152000, 153000, 155000); // epoch boundary
    stages.copy(3, true, 215000, 250000, 0, 216000, 220000, 219000); // reversed
    stages.snapshot(samples);
    assert(samples[stages.SlowPairs] == 2 && samples[stages.MissingPairs] == 2);
    assert(samples[stages.SlowUs] == 80667 && samples[stages.SupplyUs] == 9000);
    assert(samples[stages.AdmissionUs] == 1000 && samples[stages.HeadUs] == 2667);
    assert(samples[stages.ClearOverlapUs] == 1000);
    assert(samples[stages.LeaseUs] == 63000 && samples[stages.CopyUs] == 5000);
    ZornBenchScan26 path{};
    path.priorUs = base; // across the low 32-bit timestamp wrap
    path.picked = {base - 2, base + 5, base + 7, base + 10};
    path.admission(base - 4, base + 12);
    path.picked = {base + 1, base + 3, base + 2, base + 7}; // reversed
    path.admission(base + 1, base + 8);
    path.snapshot(samples);
    assert(!samples[path.Setup] && samples[path.Capture] == 5 && samples[path.SwapLock] == 2);
    assert(samples[path.Slot] == 3 && samples[path.Retain] == 2 && samples[path.UnmappedAdmission] == 7);
    path.priorFence = 7;
    path.submitted(8, base + 2);
    path.observed(8, base + 5);
    path.submitted(9, base + 7);
    path.observed(9, base + 15);
    path.submitted(10, base + 11); // during capture, beyond the supply gap
    path.supply(10, 10);
    path.snapshot(samples);
    assert(samples[path.BeforeSubmit] == 2 && samples[path.BeforeObserved] == 6);
    assert(samples[path.AfterObserved] == 2 && !samples[path.NoObservation]);
    path.submitted(11, base + 19);
    path.priorFence = 10;
    path.supply(11, 23);
    path.supply(11, 14); // all jobs issued after entry
    path.supply(10, 6);  // same producer
    path.supply(12, 7);  // missing stamp
    path.supply(75, 8);  // sequence too long
    path.submitted(75, base + 22);
    path.supply(11, 9); // stale slot
    path.snapshot(samples);
    assert(samples[path.BeforeSubmit] == 35 && samples[path.NoObservation] == 4);
    assert(samples[path.UnmappedSupply] == 30);
    path.submitted(11, base - 3);
    path.observed(11, base - 1);
    path.supply(11, 20); // in flight or completed before the previous copy
    path.snapshot(samples);
    assert(samples[path.AfterObserved] == 22);
    ZornDragTiming26 split{};
    split.consumed = split.published = UINT32_MAX - 1;
    const auto start = split.mark();
    split.present(1000, 1);
    split.present(18000, 1);
    const auto turn = split.mark();
    split.present(88000, 1);
    split.present(98000, 1);
    const auto end = split.mark();
    assert(split.range(start, turn).totalUs == 17000);
    assert(split.range(turn + 1, end).totalUs == 10000);
    const auto all = split.read();
    assert(all.totalUs == 97000 && all.count == 3 && all.over33 == 1 && !split.read().count);
    ZornDragTiming26 timing{};
    timing.present(1000, 0);
    timing.present(101000, 0);
    timing.present(201000, 1);
    timing.present(209333, 1);
    timing.present(409333, 3);
    timing.present(426000, 3);
    timing.present(500000, 4);
    auto first = timing.read();
    assert(first.over8 == 1);
    assert(first.count == 2 && first.totalUs == 25000 && first.slowUs == 16667);
    assert(!first.lost && !first.over16 && !timing.read().count);

    timing.consumed = timing.published = UINT32_MAX - 10;
    uint64_t now = UINT32_MAX - 1000;
    timing.present(now, 5);
    for (unsigned size : {1u, 99u, 100u, 101u, 720u, 1024u, 1100u}) {
        std::vector<uint32_t> reference;
        for (unsigned index = 0; index < size; ++index) {
            const uint32_t gap = index % 97 == 0 ? 100000 : 8000 + index * 71 % 26000;
            now += gap;
            timing.present(now, 5);
            if (size - index <= timing.Capacity) reference.push_back(gap);
        }
        const auto window = timing.read();
        std::sort(reference.rbegin(), reference.rend());
        assert(window.count == reference.size() && window.lost == size - reference.size());
        assert(window.maxUs == reference.front() && window.slowCount == (reference.size() + 99) / 100);
        assert(window.totalUs == std::accumulate(reference.begin(), reference.end(), 0ULL));
        assert(window.slowUs == std::accumulate(reference.begin(), reference.begin() + window.slowCount, 0ULL));
        assert(window.over16 == std::count_if(reference.begin(), reference.end(), [](uint32_t gap){ return gap > 16667; }));
        assert(window.over33 == std::count_if(reference.begin(), reference.end(), [](uint32_t gap){ return gap > 33333; }));
    }
}
