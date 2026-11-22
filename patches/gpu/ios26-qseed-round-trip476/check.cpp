// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornQseedRoundTrip.h"
#include "inherited.inc"
#include <cassert>

namespace Q = ZornQseedRoundTrip;

struct Controller {
    uint32_t values[ZornDpuHandoff321::ReadExtent / sizeof(uint32_t)]{};
    unsigned writes = 0, transfers = 0, dwells = 0;
    unsigned failWrite = 0, failCompletion = 0, refuseTransfer = 0;
    bool powered = true, armed = false;

    bool lease() const { return powered; }
    bool readMdp(uint32_t offset, uint32_t &result) const {
        assert(!(offset & 3) && offset < sizeof(values));
        result = values[offset / 4];
        return true;
    }
    bool writeScale(uint32_t offset, uint32_t value) {
        assert(armed && !(offset & 3) && offset < sizeof(values));
        if (++writes == failWrite) return false;
        values[offset / 4] = value;
        return true;
    }

    void initialize(const Q::Configuration &plan) {
        for (const auto &pipe : plan.pipes)
            for (const auto &reg : pipe)
                values[reg.offset / 4] = reg.offset;
    }

    void test(const Q::Configuration &plan, uint32_t (&result)[Q::Words]) {
        Q::run(*this, plan,
            [&](uint32_t to, const auto &configure, uint32_t &status, uint32_t &elapsed) {
                ++transfers;
                assert(to == (transfers == 1 ? ZORN_SCANOUT_BACK : ZORN_SCANOUT_FRONT));
                if (transfers == refuseTransfer) return false;
                armed = true;
                const bool configured = configure();
                armed = false;
                if (!configured || transfers == failCompletion) return false;
                status = 12;
                elapsed = 8000;
                return true;
            }, [&] {
                assert(transfers == 1 && Q::matches(*this, plan));
                ++dwells;
            }, result);
    }
};

int main()
{
    Q::Configuration plan{};
    assert(ZornQseedScanout::build(inherited, ZORN_SCANOUT_BYTES, plan));
    Controller successful;
    successful.initialize(plan);
    uint32_t result[Q::Words]{};
    successful.test(plan, result);
    assert(result[Q::Status] == Q::Restored && !result[Q::Retain]);
    assert(successful.transfers == 2 && successful.dwells == 1);
    assert(successful.writes == 4 * ZornQseedScanout::PipeRegisters);
    for (const auto &pipe : plan.pipes)
        for (const auto &reg : pipe)
            assert(successful.values[reg.offset / 4] == reg.offset);

    Controller expired;
    expired.refuseTransfer = 1;
    uint32_t advanceRefused[Q::Words]{};
    expired.test(plan, advanceRefused);
    assert(advanceRefused[Q::Status] == Q::Ready && !advanceRefused[Q::Retain] && !expired.writes);

    Controller partial;
    partial.failWrite = 3;
    uint32_t partialResult[Q::Words]{};
    partial.test(plan, partialResult);
    assert(partialResult[Q::Status] == Q::TransferUncertain && partialResult[Q::Retain]);
    assert(partial.writes == 3 && partial.transfers == 1 && !partial.dwells);

    Controller timedOut;
    timedOut.failCompletion = 1;
    uint32_t timeoutResult[Q::Words]{};
    timedOut.test(plan, timeoutResult);
    assert(timeoutResult[Q::Status] == Q::TransferUncertain && timeoutResult[Q::Retain]);
    assert(timedOut.transfers == 1 && !timedOut.dwells);

    Controller restoreFailed;
    restoreFailed.refuseTransfer = 2;
    uint32_t restoreResult[Q::Words]{};
    restoreFailed.test(plan, restoreResult);
    assert(restoreResult[Q::Status] == Q::TransferUncertain && restoreResult[Q::Retain]);
    assert(restoreFailed.transfers == 2 && restoreFailed.dwells == 1 && Q::matches(restoreFailed, plan));
}
