// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPresenterScope298.h"
#include <array>
#include <cassert>
#include <cstdio>

namespace {
struct Surface {
    uint32_t sid;
};

struct Fixture {
    static Fixture *active;
    int leaseState = 2; // ready GPU
    bool issuerHeld = false;
    bool writerHeld = false, writerBusy = false, reserved = false;
    unsigned rejectSID = 0, attempts = 0, caches = 0, shows = 0;
    uint64_t tick = 1, presented = 0, leaseObserved = 1;
    std::array<char, 16> order{};
    unsigned eventCount = 0;
    Surface a{17}, b{23};
    Surface *surfaces[4] = {&a, nullptr, &b, nullptr};

    void log(char event) { order.at(eventCount++) = event; }
    uint64_t now() { return tick++; }

    bool tryWriter()
    {
        assert(issuerHeld && !writerHeld);
        ++attempts;
        log('t');
        if (writerBusy || reserved) return false;
        writerHeld = true;
        return true;
    }

    void releaseWriter()
    {
        assert(writerHeld);
        writerHeld = false;
        log('w');
    }

    struct Lease {
        Fixture &f = *active;
        explicit Lease(uint32_t fence)
        {
            assert(fence == 5 && !f.issuerHeld);
            f.issuerHeld = true;
            f.log('g');
        }
        ~Lease()
        {
            assert(f.issuerHeld && !f.writerHeld);
            f.issuerHeld = false;
            f.log('u');
        }
        bool ready() const { return f.leaseState > 0; }
        bool gpu() const { return f.leaseState == 2; }
        bool failed() const { return f.leaseState < 0; }
    };

    struct Cost {
        enum Key { LeaseCall, LeaseWall, Acquire, Show };
        void attempt() {}
        void measure(Key, uint64_t start, uint64_t end, const Fixture &) { assert(start <= end); }
    };

    ZornPresenterOutcome298 run()
    {
        active = this;
        Cost cost;
        ZornSwapPhases349 phase{1, 1, 1};
        return zorn26_present_frame298<4, Lease>(41, 5, 1125, 2436, surfaces,
            leaseObserved, *this, cost,
#if CANDIDATE
            [&] { return tryWriter(); },
            [&] { releaseWriter(); },
#endif
            [&](Surface *surface) {
                assert(issuerHeld);
#if CANDIDATE
                assert(writerHeld && !writerBusy && !reserved);
#else
                assert(!writerHeld);
#endif
                ++caches;
                log('c');
                return surface->sid != rejectSID;
            },
            [](uint32_t *tail, uint32_t *retired) { *tail = *retired = 5; return true; },
            [](uint32_t sid) { assert(sid == 17); return 5u; },
            [&] { return presented; },
            [&](Lease *lease) {
#if !CANDIDATE
                if (lease && !tryWriter()) return false;
#endif
                assert(issuerHeld && bool(lease) == writerHeld);
                ++shows;
                ++presented;
                log('s');
                if (lease) releaseWriter();
#if !CANDIDATE
                return true;
#endif
            }, &phase);
    }
};

Fixture *Fixture::active;
}

int main()
{
    Fixture busy;
    busy.writerBusy = true;
    const auto blocked = busy.run();
    assert(!blocked.completed && !blocked.terminal && !blocked.waitingOnProducer);
    assert(!busy.issuerHeld && !busy.writerHeld && busy.attempts == 1 && busy.shows == 0);
    const unsigned blockedCaches = busy.caches;
    assert(blockedCaches == (CANDIDATE ? 0u : 2u));
    busy.writerBusy = false;
    auto ready = busy.run();
    assert(ready.completed && ready.copied && ready.record[1] == 41 && ready.record[6] == 2);
    assert(busy.caches == blockedCaches + 2 && busy.shows == 1 && !busy.writerHeld);

    Fixture reserved;
    reserved.reserved = true;
    assert(!reserved.run().completed && reserved.attempts == 1 && reserved.caches == blockedCaches);

    Fixture producer;
    producer.leaseState = 0;
    auto waiting = producer.run();
    assert(waiting.waitingOnProducer && !waiting.completed && producer.attempts == 0 && producer.caches == 0);
    producer.leaseState = -1;
    assert(producer.run().terminal && producer.attempts == 0 && producer.caches == 0);

    Fixture malformed;
    malformed.rejectSID = 23;
    assert(malformed.run().terminal && malformed.caches == 2 && malformed.shows == 0);
#if CANDIDATE
    assert(malformed.order[4] == 'w' && malformed.order[5] == 'u');
#else
    assert(malformed.attempts == 0 && malformed.order[3] == 'u');
#endif

    Fixture cpu;
    cpu.leaseState = 1;
    assert(cpu.run().completed && cpu.shows == 1 && cpu.caches == 0 && cpu.attempts == 0);
    std::printf("blocked_cache_calls=%u retry_show_calls=%u\n", blockedCaches, busy.shows);
}
