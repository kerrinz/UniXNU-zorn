// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornQseedAdmission26.h"
#include "ZornSpiWake26.h"
#include <cassert>
#include <cstring>
#include <initializer_list>

namespace Q = ZornQseedAdmission26;
namespace C = ZornDpuCommandTransfer339;
namespace G = ZornVigMediaGeometry;

struct Port {
    bool clock = true, readable = true, flush = false, wrong = false;
    bool lease() { return clock; }
    bool readMdp(uint32_t reg, uint32_t &value)
    {
        if (!readable) return false;
        switch (reg) {
        case C::CtlTop: value = 1u << 17; break;
        case C::CtlIntfActive: value = 2; break;
        case C::CtlFetchActive: value = 0x30000; break;
        case C::CtlFlush: value = flush; break;
        case C::Vig0Source: case C::Vig1Source:
            value = wrong ? ZORN_SCANOUT_BACK : ZORN_SCANOUT_FRONT; break;
        case C::Vig0Stride: case C::Vig1Stride: value = ZORN_SCANOUT_STRIDE; break;
        default: value = 0;
        }
        return true;
    }
};

int main()
{
    using F = Q::Preflight;
    for (bool automatic : {false, true}) for (unsigned pass : {0u, 1u}) {
        for (bool copied : {false, true})
            assert(Q::preflight(false, copied, automatic, pass) == F::Closed);
        assert(Q::preflight(true, true, automatic, pass) == F::Accept);
        assert(Q::preflight(true, false, automatic, pass) ==
               (automatic || pass ? F::Missing : F::Retry));
    }
    Port port{};
    uint32_t before[G::Words]{}, after[G::Words]{};
    assert(Q::geometry(port, before) == Q::Ready && before[0] == G::Observed);
    port.flush = true;
    assert(Q::geometry(port, after) == Q::FlushPending);
    port.flush = false;
    assert(Q::geometry(port, after) == Q::Ready && !memcmp(before, after, sizeof(before)));
    port.wrong = true;
    assert(Q::geometry(port, after) == Q::RouteMismatch);
    port.readable = false;
    assert(Q::geometry(port, after) == Q::ReadFailed);
    port.clock = false;
    assert(Q::geometry(port, after) == Q::ClockLost);

    for (auto status : {Q::WriterPending, Q::WriterTimeout, Q::CopyPending, Q::FlushPending, Q::Unstable}) {
        unsigned calls = 0, delays = 0;
        auto attempt = [&](unsigned n, unsigned first) {
            assert(n == ++calls && first == (n == 1 ? 0u : unsigned(status)));
            return n == 2 ? Q::Ready : status;
        };
        assert(Q::run([]{return true;}, attempt, [&](unsigned why){assert(why == status); ++delays;}) == Q::Ready);
        assert(calls == 2 && delays == 1);
        delays = 0;
        assert(Q::run([]{return true;}, [=](unsigned, unsigned){return status;}, [&](unsigned why){assert(why == status); ++delays;}) == status);
        assert(delays == 2);
        delays = 0;
        assert(Q::run([&]{return !delays;}, [=](unsigned, unsigned){return status;}, [&](unsigned why){assert(why == status); ++delays;}) == Q::Closed);
    }
    for (auto status : {Q::Closed, Q::ClockLost, Q::ReadFailed, Q::RouteMismatch, Q::Ready, Q::Waiting})
        assert(Q::run([]{return true;}, [=](unsigned, unsigned){return status;}, [](unsigned){assert(false);}) == status);

    uint32_t record[] = {2, 1, 4, 2, 5, 5, 1, 1, 1, 1, 1, 30, 31, 1125, 2436, 4};
    assert(!Q::copyFailure(record, 31, 31) && Q::copyFailure(record, 31, 32) == 128);
    record[5] = 4;
    assert(Q::copyFailure(record, 0, 31) == 4);
    record[15] = 3;
    assert(Q::copyFailure(record, 0, 31) == (4 | 64));
    for (unsigned good : {0u, 4u, 100u}) {
        unsigned wakes = 0, stops = 0;
        bool armed = false;
        Q::awaitCopy([]{ return true; }, [&]{ assert(!armed); armed = true; return wakes; },
                     [&]{ assert(armed); return wakes == good; },
                     [&](unsigned epoch){ assert(armed && epoch == wakes); ++wakes; },
                     [&]{ assert(armed); armed = false; ++stops; });
        assert(!armed && wakes == (good < 32 ? good : 32) && stops == (good < 32 ? good + 1 : 32));
    }
    for (bool bench : {false, true}) for (unsigned pending : {0u, 1u, 2u, 3u}) {
        const auto b = Q::copyBudget(bench, pending);
        const bool extended = bench && pending == 2;
        assert(b.ms == (extended ? 3500u : 500u));
        assert(b.observations == (extended ? 448u : 32u));
        unsigned wakes = 0, stops = 0;
        Q::awaitCopy([]{ return true; }, [&]{ return wakes; },
                     [&]{ return wakes == 96; }, [&](unsigned old){ assert(old == wakes); ++wakes; },
                     [&]{ ++stops; }, b.observations);
        assert(wakes == (extended ? 96u : 32u) && stops == (extended ? 97u : 32u));
        wakes = stops = 0;
        Q::awaitCopy([&]{ return wakes < 17; }, [&]{ return wakes; }, []{ return false; },
                     [&](unsigned){ ++wakes; }, [&]{ ++stops; }, b.observations);
        assert(wakes == 17 && stops == 17);
    }
    bool open = true, stopped = false;
    Q::awaitCopy([&]{return open;}, []{return 42;}, [&]{open = false; return false;},
                 [](int){assert(false);}, [&]{stopped = true;});
    assert(stopped);

    ZornSpiWake26 spi{};
    for (int i = 0; i < 500; ++i) assert(!spi.polledFrame());
    spi.armed = true;
    for (int i = 0; i < 15; ++i) assert(spi.completion(false));
    assert(spi.completion(true) && !spi.misses);
    for (int i = 0; i < 15; ++i) assert(spi.completion(false));
    assert(!spi.completion(false));
    for (unsigned n = 1; n <= 2; ++n) {
        for (int i = 0; i < 255; ++i) assert(!spi.polledFrame());
        assert(spi.polledFrame() && spi.probes == n && spi.armed);
        auto recovered = spi;
        assert(recovered.completion(true) && !recovered.probing);
        assert(!spi.completion(false));
    }
    for (int i = 0; i < 1000; ++i) assert(!spi.polledFrame());
}
